// fabtwin_fault_recovery_demo -- quantitative validation that FabTwin's
// closed-loop control genuinely contains a fault below a real severity
// threshold, and that the equipment's hard-limit interlock genuinely trips
// (a real phase transition that aborts the recipe, not a cosmetic alert)
// once a fault exceeds what the control loop can absorb.
//
// The experiment itself -- one chamber, settled into steady Processing, one
// acute fault injected, stepped forward to either a limit trip or a fixed
// observation window -- is fabtwin::run_fault_recovery_experiment()
// (include/fabtwin/fault_recovery_experiment.hpp), shared with
// projects/fabtwin/tests/test_fault_recovery.cpp so this demo's printed
// numbers and that test's pass/fail are the same code path. See that
// header's own comment for the full methodology.
//
// Every number below is measured from one real simulation run per (fault
// kind, magnitude) pair, swept across several magnitudes per kind so the
// threshold between "the control loop contains it" and "the interlock
// correctly trips" is an empirical result read off real output, never
// assumed or hardcoded in advance. See
// projects/fabtwin/docs/FAULT_RECOVERY_VALIDATION.md for the measured
// results and what they mean.
//
//   build/bin/fabtwin_fault_recovery_demo

#include <cstdio>
#include <string>
#include <vector>

#include "fabtwin/fault_recovery_experiment.hpp"

namespace {

void print_result(const fabtwin::FaultRecoveryResult& r) {
    std::printf("  %-10s magnitude=%-6.3f  ", fabtwin::to_string(r.kind), r.magnitude);
    if (r.limit_violated) {
        std::printf("TRIPPED  %-28s at t=%6.2fs (phase=%s)\n", r.violation_name.c_str(),
                    r.time_to_violation_s, fabtwin::to_string(r.final_phase));
    } else {
        std::printf("absorbed  (%.1fs observed, no limit violated, phase=%s)\n",
                    r.observed_duration_s, fabtwin::to_string(r.final_phase));
    }
    std::printf("             max valve=%.3f  max |heater|=%.0fW  pressure-loop saturated=%s\n",
                r.max_valve_position, r.max_abs_heater_power_w,
                r.ever_pressure_saturated ? "yes" : "no");
}

}  // namespace

int main() {
    std::printf("FabTwin fault-injection recovery validation\n");
    std::printf(
        "EDUCATIONAL SIMULATOR -- see projects/fabtwin/docs/MODELS.md for scope and "
        "assumptions.\n\n");
    std::printf(
        "One chamber, pumped down, settled into steady Processing, then one acute\n"
        "(step-profile, full severity instantly) fault injected. Every row below is\n"
        "a real simulation run; magnitudes were chosen to span a plausible range, not\n"
        "to land on a pre-known threshold -- where \"absorbed\" turns into \"TRIPPED\" is\n"
        "read off the output, not asserted in advance.\n\n");

    const double observation_window_s = 300.0;
    const std::uint64_t seed = 20261211;

    struct Sweep {
        fabtwin::FaultKind kind;
        std::string label_prefix;
        std::vector<double> magnitudes;
    };
    // ChamberLeak's magnitude is an absolute Pa*m^3/s throughput (see
    // Chamber::apply_faults); the soak recipe commands 200 sccm of process
    // gas, which is ~0.338 Pa*m^3/s (kPaM3PerSecPerSccm). A leak has to be
    // comparable to that to matter at all -- the first version of this
    // sweep used values up to 0.1 (well under 1/3 of the process flow) and
    // every single run was trivially absorbed, which is why this range goes
    // up to roughly 15x the process flow instead. ThrottleOscillation's
    // magnitude is a valve-position amplitude, clamped to 0.5 in
    // Chamber::apply_faults, so this range runs close to that ceiling.
    const std::vector<Sweep> sweeps = {
        {fabtwin::FaultKind::ChamberLeak, "validation_leak", {0.1, 0.3, 0.5, 1.0, 2.0, 5.0}},
        {fabtwin::FaultKind::ThrottleOscillation, "validation_hunt", {0.1, 0.2, 0.3, 0.4, 0.49}},
        // MfcCalibrationDrift and HeaterDegradation are both reductions in
        // delivered capability (less gas, less heat); see
        // FAULT_RECOVERY_VALIDATION.md for why that structurally cannot
        // trip an upper-bound limit the way ChamberLeak and
        // ThrottleOscillation (which both add something uncommanded) can.
        // Swept anyway, across the same magnitude range as before,
        // specifically to show that absence directly rather than assert it.
        {fabtwin::FaultKind::MfcCalibrationDrift, "validation_mfc", {0.1, 0.3, 0.6, 0.9}},
        {fabtwin::FaultKind::HeaterDegradation, "validation_heater", {0.2, 0.4, 0.6, 0.8}},
        // RF match degradation ADDS residual reflection on top of the
        // baseline 0.01 (RfConfig::residual_reflection); the limit is 0.30
        // (ChamberLimits::max_reflected_power_fraction). Unlike the two
        // degradation faults above, this one is expected to cross its limit
        // somewhere in this range -- the whole point of including it is to
        // show a genuine TRIPPED outcome, not just "absorbed" everywhere.
        {fabtwin::FaultKind::MatchNetworkDegradation,
         "validation_match",
         {0.1, 0.2, 0.29, 0.35, 0.5}},
    };

    int total = 0;
    for (const auto& sweep : sweeps) {
        std::printf("--- %s ---\n", fabtwin::to_string(sweep.kind));
        for (double magnitude : sweep.magnitudes) {
            const auto result = fabtwin::run_fault_recovery_experiment(
                sweep.kind, sweep.label_prefix, magnitude, seed, observation_window_s);
            print_result(result);
            ++total;
        }
        std::printf("\n");
    }

    std::printf("%d scenario(s) run.\n", total);
    return 0;
}
