// Tests for the fault-containment / interlock-trip experiment harness
// itself (fabtwin::run_fault_recovery_experiment). These assert against the
// same real simulation path fabtwin_fault_recovery_demo prints from, using
// magnitudes already measured (see
// projects/fabtwin/docs/FAULT_RECOVERY_VALIDATION.md) to land clearly on
// each side of the real, empirically-found threshold -- not assumed ones.

#include "fabtwin/fault_recovery_experiment.hpp"

#include "fabsim/test_harness.hpp"

using namespace fabtwin;

FABSIM_TEST(fault_recovery_mild_chamber_leak_is_absorbed) {
    // A small leak well under the process gas flow: the pressure loop should
    // contain it with throttle-valve authority to spare, never tripping a
    // hard limit.
    const auto result =
        run_fault_recovery_experiment(FaultKind::ChamberLeak, "test_leak_mild", 0.1,
                                      /*seed=*/4242, /*observation_window_s=*/120.0);
    CHECK(!result.limit_violated);
    CHECK(result.final_phase != ChamberPhase::Faulted);
    CHECK_LT(result.max_valve_position, 1.0);
}

FABSIM_TEST(fault_recovery_severe_chamber_leak_saturates_the_valve_without_tripping) {
    // A leak far beyond the process flow drives the throttle valve to its
    // authority ceiling -- the correct early signature of a contained but
    // severe disturbance -- while the turbo pump's raw capacity still keeps
    // steady-state pressure under the hard limit, so this must not trip.
    const auto result =
        run_fault_recovery_experiment(FaultKind::ChamberLeak, "test_leak_severe", 5.0,
                                      /*seed=*/4242, /*observation_window_s=*/120.0);
    CHECK(!result.limit_violated);
    CHECK(result.final_phase != ChamberPhase::Faulted);
    CHECK_GE(result.max_valve_position, 0.99);
}

FABSIM_TEST(fault_recovery_degradation_faults_cannot_trip_an_upper_bound_limit) {
    // MfcCalibrationDrift and HeaterDegradation both REDUCE delivered
    // capability (less gas, less heat); they cannot physically push a
    // variable over an upper-bound limit (pressure, temperature), only
    // ever shift it down towards (never over) setpoint. This is a genuine
    // structural property of the fault, not a weak magnitude -- swept at
    // its most severe end here.
    const auto mfc =
        run_fault_recovery_experiment(FaultKind::MfcCalibrationDrift, "test_mfc_severe", 0.9,
                                      /*seed=*/4242, /*observation_window_s=*/120.0);
    CHECK(!mfc.limit_violated);
    CHECK(mfc.final_phase != ChamberPhase::Faulted);

    const auto heater =
        run_fault_recovery_experiment(FaultKind::HeaterDegradation, "test_heater_severe", 0.8,
                                      /*seed=*/4242, /*observation_window_s=*/120.0);
    CHECK(!heater.limit_violated);
    CHECK(heater.final_phase != ChamberPhase::Faulted);
    // The heater actuator saturates at the clamp ceiling trying to
    // compensate -- actuator saturation without a trip, not the absence of
    // any response to the fault.
    CHECK_GE(heater.max_abs_heater_power_w, 4999.0);
}

FABSIM_TEST(fault_recovery_mild_match_network_degradation_is_absorbed) {
    const auto result =
        run_fault_recovery_experiment(FaultKind::MatchNetworkDegradation, "test_match_mild", 0.1,
                                      /*seed=*/4242, /*observation_window_s=*/120.0);
    CHECK(!result.limit_violated);
    CHECK(result.final_phase != ChamberPhase::Faulted);
}

FABSIM_TEST(fault_recovery_severe_match_network_degradation_trips_the_reflected_power_limit) {
    // Residual reflection (baseline 0.01) plus a 0.5 additive fault
    // magnitude comfortably clears the 0.30 max_reflected_power_fraction
    // limit -- the one fault kind in the sweep chosen specifically to
    // demonstrate a genuine interlock trip, measured at magnitude=0.35 and
    // above in the validation sweep.
    const auto result =
        run_fault_recovery_experiment(FaultKind::MatchNetworkDegradation, "test_match_severe", 0.5,
                                      /*seed=*/4242, /*observation_window_s=*/120.0);
    CHECK(result.limit_violated);
    CHECK_EQ(result.violation_name, std::string("max_reflected_power_fraction"));
    CHECK(result.final_phase == ChamberPhase::Faulted);
    // Measured in the validation sweep at well under a second; generous
    // bounds here so the test tracks a real regression, not sim noise.
    CHECK_GT(result.time_to_violation_s, 0.0);
    CHECK_LT(result.time_to_violation_s, 30.0);
}

FABSIM_TEST(fault_recovery_is_deterministic_for_a_fixed_seed) {
    const auto a =
        run_fault_recovery_experiment(FaultKind::ThrottleOscillation, "test_determinism", 0.3,
                                      /*seed=*/777, /*observation_window_s=*/60.0);
    const auto b =
        run_fault_recovery_experiment(FaultKind::ThrottleOscillation, "test_determinism", 0.3,
                                      /*seed=*/777, /*observation_window_s=*/60.0);
    CHECK_EQ(a.limit_violated, b.limit_violated);
    CHECK_EQ(a.final_phase == ChamberPhase::Faulted, b.final_phase == ChamberPhase::Faulted);
    CHECK_REL(a.max_valve_position, b.max_valve_position, 1e-12);
    CHECK_REL(a.max_abs_heater_power_w, b.max_abs_heater_power_w, 1e-12);
    CHECK_REL(a.observed_duration_s, b.observed_duration_s, 1e-12);
}

FABSIM_TEST_MAIN()
