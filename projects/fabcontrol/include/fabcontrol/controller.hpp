// FabControl: the equipment controller.
//
// Owns the state machine, evaluates interlocks from live equipment state,
// admits or refuses commands, drives a fabtwin::Chamber, and publishes every
// transition -- accepted or refused -- as an equipment.state_change event.
//
// EDUCATIONAL SIMULATOR. Nothing here connects to real manufacturing
// equipment, and nothing here may be used to bypass a real industrial safety
// system.
//
// The command surface is the whole public API, and it is deliberately narrow.
// There is no method that sets the state, no method that supplies an interlock
// status, and no method that skips a guard. Every command goes through
// `submit()`, which:
//
//   1. observes the equipment,
//   2. computes the interlock status from that observation,
//   3. asks the state machine to evaluate the transition,
//   4. applies the equipment-side effect ONLY if the transition was accepted,
//   5. publishes the transition either way.
//
// Step 4 ordering matters: an accepted transition is what authorizes the
// effect, not the other way round. A controller that started the recipe and
// then asked whether it was allowed to would be exactly the architecture this
// project exists to argue against.

#ifndef FABCONTROL_CONTROLLER_HPP
#define FABCONTROL_CONTROLLER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "fabcontrol/interlocks.hpp"
#include "fabcontrol/state_machine.hpp"
#include "fabsim/event_bus.hpp"
#include "fabtwin/chamber.hpp"

namespace fabcontrol {

// Outcome of submitting a command. Carries the transition plus the interlock
// evidence that produced it, so a refusal can be audited rather than merely
// reported.
struct CommandResult {
    Transition transition;
    InterlockStatus interlocks;
    // Per-interlock explanation with measured values and windows. Populated
    // only on refusal, where it is actually needed.
    std::vector<std::string> interlock_detail;

    bool accepted() const { return transition.accepted; }
    EquipmentState state() const { return transition.accepted ? transition.to : transition.from; }
};

struct ControllerConfig {
    std::string facility_id = "FAB-A";
    std::string equipment_id = "ETCH-01";
    InterlockConfig interlocks;
    // Simulated seconds the equipment must hold AtBasePressure with nothing
    // violated before initialization succeeds. This is a settling/self-test
    // window, NOT a budget for pump-down itself: pump-down duration is
    // physically variable (FabTwin's own chamber tests see 10-400+ s
    // depending on configuration and fault state), so the clock for this
    // field does not start until the chamber has actually reached base
    // pressure. Getting this backwards -- treating it as a hard ceiling on
    // the whole INITIALIZING state -- was a real bug: a short
    // initialization_s made every initialization fail before pump-down
    // finished, regardless of whether the equipment was healthy.
    double initialization_s = 5.0;
    // Separate watchdog ceiling on total time spent in INITIALIZING,
    // including pump-down. Exists so a chamber that genuinely cannot reach
    // base pressure (a real equipment problem) eventually fails rather than
    // waiting forever; it must be well above any expected pump-down time.
    double max_initialization_wait_s = 900.0;
    // Simulated seconds spent revalidating conditions during RECOVERY.
    double recovery_s = 10.0;
    // How often the controller publishes equipment.telemetry for the chamber
    // it drives. This is what makes FabTwin and FabControl communicate
    // through the shared event architecture in practice, not just in theory:
    // when a controller owns a chamber directly (rather than FabTwin's own
    // ClusterTool driving it), the controller is the thing with a tick loop,
    // so it is the natural publisher -- mirroring ClusterTool::telemetry_interval_s.
    double telemetry_interval_s = 1.0;

    static ControllerConfig from_config(const fabsim::Config& cfg, const std::string& equipment_id);
};

class EquipmentController {
public:
    // The controller borrows the chamber and the bus; the caller owns both.
    EquipmentController(ControllerConfig cfg, fabtwin::Chamber& chamber, fabsim::EventBus& bus,
                        std::uint64_t run_seed);

    // --- the command surface ---------------------------------------------
    // Submits a command. `trigger` must be a command, not an equipment
    // condition: a host asserting a condition would be able to talk its way
    // into PROCESSING, so that is rejected with std::invalid_argument rather
    // than refused as a transition.
    CommandResult submit(Trigger command, double sim_time_s);

    // Starting a recipe needs the recipe, which a bare command cannot carry.
    // The recipe must outlive the run.
    // Requires load_wafer(wafer_id) to have been called first with a matching
    // id; see the wafer lifecycle section below.
    CommandResult submit_start(const fabtwin::Recipe& recipe, const std::string& wafer_id,
                               double sim_time_s);

    // Asserts the physical reset a human performs at the machine. Separate
    // from the command surface on purpose: a command must not be able to clear
    // an emergency stop, so this cannot be reached through submit().
    void assert_physical_reset(bool asserted) { physical_reset_ = asserted; }
    bool physical_reset_asserted() const { return physical_reset_; }

    // The simulated access door. Opening it while processing does not stop the
    // process by itself -- the chamber keeps running -- but it fails the
    // DoorClosed interlock, so nothing further can be started or resumed.
    void set_door_closed(bool closed) { door_closed_ = closed; }
    bool door_closed() const { return door_closed_; }

    // --- physical wafer lifecycle -----------------------------------------
    //
    // Wafer presence is PHYSICAL state, reported by whatever moves the wafer
    // (a transfer robot, in the full cluster tool) -- not a side effect of
    // the recipe that is about to run. Deriving "wafer present" from the
    // chamber's own recipe-running flag would make the WaferPresent interlock
    // circular: the interlock that gates CmdStart would only become true
    // *after* a start the interlock was supposed to gate. These two calls are
    // the seam a real transfer step (or FabTwin's robot) attaches to.
    //
    // load_wafer() must be called before submit_start() with the same wafer
    // id, or submit_start() throws std::invalid_argument -- that is a caller
    // bug (asking to process a wafer nobody loaded), not a refusable
    // transition. unload_wafer() must be called before a second wafer can be
    // loaded, and is refused while a recipe is actively running: a wafer
    // cannot be physically removed through a sealed, pumped-down chamber.
    void load_wafer(const std::string& wafer_id);
    void unload_wafer();
    bool wafer_present() const { return wafer_present_; }
    const std::string& loaded_wafer_id() const { return loaded_wafer_id_; }

    // --- driving the equipment -------------------------------------------
    // Advances the controller and the chamber by dt_s. This is where
    // equipment conditions are turned into triggers: initialization
    // completing, conditions entering or leaving spec, a recipe finishing, a
    // limit being violated, recovery validating. The controller feeds those to
    // the state machine itself, because they are facts rather than requests.
    void step(double dt_s, double sim_time_s, const fabtwin::FaultInjector& faults);

    // --- observation ------------------------------------------------------
    EquipmentState state() const { return machine_.state(); }
    const StateMachine& machine() const { return machine_; }
    const ControllerConfig& config() const { return cfg_; }
    // Interlock status as of the last observation. Recomputed by submit() and
    // step(); not a cached promise.
    InterlockStatus last_interlocks() const { return last_interlocks_; }
    std::vector<std::string> explain_last_interlocks() const;

    std::int64_t commands_accepted() const { return machine_.accepted_count(); }
    std::int64_t commands_rejected() const { return machine_.rejected_count(); }
    std::int64_t state_changes_published() const { return published_; }
    bool initialization_complete() const { return initialization_complete_; }

    fabsim::Json summary() const;

private:
    void publish(const Transition& t, double sim_time_s);
    InterlockStatus observe_now(double sim_time_s);
    // Feeds an equipment-originated condition to the state machine. Private:
    // only the controller, watching the equipment, may assert a condition.
    Transition raise(Trigger condition, double sim_time_s);

    ControllerConfig cfg_;
    fabtwin::Chamber& chamber_;
    fabsim::Publisher publisher_;
    StateMachine machine_;

    bool physical_reset_ = false;
    bool door_closed_ = true;
    bool initialization_complete_ = false;
    bool wafer_present_ = false;
    std::string loaded_wafer_id_;
    // Self-test settling timer: counts only while AtBasePressure and healthy
    // (reset to 0 otherwise). See ControllerConfig::initialization_s.
    double initializing_elapsed_s_ = 0.0;
    // Watchdog: counts all simulated time spent in INITIALIZING, pump-down
    // included. See ControllerConfig::max_initialization_wait_s.
    double initializing_total_elapsed_s_ = 0.0;
    double recovery_elapsed_s_ = 0.0;
    bool recipe_running_ = false;
    InterlockStatus last_interlocks_;
    EquipmentObservation last_observation_;
    std::int64_t published_ = 0;
    // Negative infinity so the very first step() call always publishes an
    // initial telemetry sample, matching fabtwin::ClusterTool's convention.
    double last_telemetry_s_ = -1.0e30;
};

}  // namespace fabcontrol

#endif  // FABCONTROL_CONTROLLER_HPP
