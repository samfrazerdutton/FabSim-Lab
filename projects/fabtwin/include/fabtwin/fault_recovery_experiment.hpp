// FabTwin: quantitative fault-containment / interlock-trip experiment.
//
// Answers one question with a real simulation run, not an assertion: for a
// given fault kind and magnitude, does the chamber's closed-loop control
// genuinely contain the disturbance, or does the equipment's hard-limit
// interlock genuinely trip -- a real ChamberPhase::Faulted transition that
// aborts the running recipe, not a cosmetic alert?
//
// Methodology: one chamber is pumped down, started on a long single-step
// "soak" recipe chosen specifically so it settles into steady Processing and
// stays there (unlike the short, multi-step recipes the demos run, which are
// built to finish a lot, not to hold one operating point under test); held
// there for a real settled baseline window; then ONE fault is injected as a
// FaultProfile::Step (full severity instantly -- the acute worst case;
// projects/fabtwin/config/faults_demo.json's own faults are deliberately
// gentle ramps for FabPredict's detection-latency work, a different,
// unrelated purpose this does not reuse or modify). The chamber is then
// stepped forward until either check_limits() trips ChamberPhase::Faulted or
// a fixed observation window elapses with the controller having absorbed
// the disturbance.
//
// Used by both build/bin/fabtwin_fault_recovery_demo (prints a magnitude
// sweep across several fault kinds) and
// projects/fabtwin/tests/test_fault_recovery.cpp (asserts the measurement
// itself is correct against known-absorbed and known-tripped cases), so the
// demo's printed numbers and the test's pass/fail are the same code path.

#ifndef FABTWIN_FAULT_RECOVERY_EXPERIMENT_HPP
#define FABTWIN_FAULT_RECOVERY_EXPERIMENT_HPP

#include <cstdint>
#include <string>

#include "fabtwin/chamber.hpp"
#include "fabtwin/faults.hpp"

namespace fabtwin {

struct FaultRecoveryResult {
    std::string fault_label;
    FaultKind kind = FaultKind::HeaterDegradation;
    double magnitude = 0.0;
    // True once active_limit_violations() was ever non-empty during the
    // observation window -- a real equipment-limit trip, not a threshold a
    // sensor alone decided on.
    bool limit_violated = false;
    // Seconds from fault injection to the first violation. -1 when
    // limit_violated is false.
    double time_to_violation_s = -1.0;
    std::string violation_name;
    double max_valve_position = 0.0;
    double max_abs_heater_power_w = 0.0;
    bool ever_pressure_saturated = false;
    double observed_duration_s = 0.0;
    ChamberPhase final_phase = ChamberPhase::AtAtmosphere;
};

// Runs one (fault kind, magnitude) scenario to completion and returns what
// was actually measured. Deterministic for a given seed. Throws
// std::runtime_error if the chamber cannot even reach a settled Processing
// baseline within generous budgets (a real setup failure, not a fault
// outcome -- see the .cpp for the exact budgets).
FaultRecoveryResult run_fault_recovery_experiment(FaultKind kind, const std::string& label,
                                                  double magnitude, std::uint64_t seed,
                                                  double observation_window_s);

}  // namespace fabtwin

#endif  // FABTWIN_FAULT_RECOVERY_EXPERIMENT_HPP
