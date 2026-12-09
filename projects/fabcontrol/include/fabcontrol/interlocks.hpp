// FabControl: deriving interlock status from observed equipment state.
//
// The state machine takes an InterlockStatus and never computes one. This file
// is the only place that does, and the separation is deliberate: the guard
// logic is a pure function of a bitmask, so it can be enumerated exhaustively
// and checked against an independent implementation, while the *measurement*
// of those conditions is an ordinary piece of code with a documented policy.
//
// The important property is that nothing in the command path can construct an
// all-satisfied InterlockStatus out of nothing. An InterlockStatus reaching the
// state machine during live operation comes from evaluate_interlocks() reading
// the equipment. `InterlockStatus::all_satisfied()` exists for tests and
// enumeration, and the controller does not call it.
//
// These are the PROCESS interlocks -- the conditions under which the equipment
// may operate. They are a separate, stricter layer than the hardware envelope
// limits fabtwin::Chamber enforces on itself. A chamber that trips its own
// envelope limit faults regardless of what the controller thinks; the
// controller additionally refuses to start a process whose conditions are not
// right in the first place.

#ifndef FABCONTROL_INTERLOCKS_HPP
#define FABCONTROL_INTERLOCKS_HPP

#include <string>
#include <vector>

#include "fabcontrol/state_machine.hpp"
#include "fabsim/config.hpp"
#include "fabtwin/chamber.hpp"

namespace fabcontrol {

// Windows the equipment must be inside for processing to be permitted.
//
// These are *process* windows and they are deliberately tighter than the
// chamber's own envelope limits. A chamber whose envelope limit is 13.3 Pa
// during plasma will fault at 13.3 Pa; the controller refuses to start above
// 8 Pa, so a drifting tool is stopped before it reaches the hardware limit.
struct InterlockConfig {
    // Pressure ceiling for starting a process, in Pa. A process does NOT begin
    // at its recipe pressure -- the chamber is at base pressure when the wafer
    // arrives, and the recipe ramps to the process pressure during its
    // stabilization step. So the interlock question is "is the chamber under
    // vacuum", which is a ceiling, not a band around the recipe target.
    //
    // Getting this wrong was a real bug: a window of [0.05, 8.0] Pa refused
    // every start, because a chamber at base pressure sits at about 1e-4 Pa --
    // three orders of magnitude BELOW the supposed minimum.
    double max_start_pressure_pa = 8.0;
    // The floor is a gauge-sanity check, not a minimum operating pressure. A
    // capacitance manometer reading exactly zero is a disconnected or failed
    // gauge, and starting a process on a dead pressure reading is worse than
    // refusing to start. Set well below any achievable base pressure.
    double min_start_pressure_pa = 1.0e-6;
    // Chuck temperature window for starting, in K.
    double min_start_chuck_k = 290.0;
    double max_start_chuck_k = 400.0;
    // How far the chuck may sit from its idle setpoint and still count as
    // in-window, in K. Tighter than the absolute window above and is what
    // actually catches a thermal drift.
    double max_chuck_setpoint_error_k = 5.0;

    static InterlockConfig from_config(const fabsim::Config& cfg);
};

// Everything the interlock evaluation reads. Passed as a struct rather than
// pulled from globals so the evaluation is testable without a chamber, and so
// it is obvious exactly which facts the safety decision depends on.
struct EquipmentObservation {
    bool initialization_complete = false;
    double pressure_pa = 0.0;
    double chuck_temperature_k = 0.0;
    double chuck_setpoint_k = 0.0;
    bool any_limit_violated = false;
    bool wafer_present = false;
    bool door_closed = true;
    bool emergency_stop_latched = false;
};

// The one function that turns observed equipment state into an interlock
// bitmask.
InterlockStatus evaluate_interlocks(const EquipmentObservation& obs, const InterlockConfig& cfg);

// Controller-side facts that the chamber does not know about itself.
//
// `wafer_present` is here rather than derived from the chamber for a reason
// worth recording: a chamber only reports a wafer once a recipe is running, so
// deriving the interlock from it would make the interlock circular -- a start
// could never be permitted, because the wafer-present condition would only
// become true after the start it was gating. On a real tool the transfer robot
// tells the controller a wafer has been placed, which is what this models.
struct ControllerKnowledge {
    bool initialization_complete = false;
    bool door_closed = true;
    bool emergency_stop_latched = false;
    bool wafer_present = false;
};

// Reads an observation from a live chamber, combined with what the controller
// knows that the chamber does not.
EquipmentObservation observe(const fabtwin::Chamber& chamber, const ControllerKnowledge& known);

// Human-readable explanation of why each interlock is or is not satisfied,
// including the measured value and the window it was compared against. This is
// what makes a refusal diagnosable instead of merely correct.
std::vector<std::string> explain_interlocks(const EquipmentObservation& obs,
                                            const InterlockConfig& cfg);

}  // namespace fabcontrol

#endif  // FABCONTROL_INTERLOCKS_HPP
