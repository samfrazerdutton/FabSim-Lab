#include "fabtwin/fault_recovery_experiment.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

#include "fabsim/rng.hpp"

namespace fabtwin {

namespace {

// Chamber::start_recipe() stores a non-owning pointer to its Recipe argument
// (see Chamber::recipe_, fabtwin/chamber.hpp) -- it does not copy it. The
// Recipe this returns must therefore outlive every chamber->step() call made
// against the chamber it was started on, which is why
// run_fault_recovery_experiment() keeps it alive in its own stack frame for
// the whole experiment rather than letting it live only inside
// build_settled_chamber().
Recipe make_soak_recipe() {
    Recipe recipe;
    recipe.id = "validation_soak";
    recipe.target_thickness_nm = 1.0e6;  // deliberately unreachable: this step must never
    recipe.spec_thickness_tolerance_pct =
        90.0;  // "complete" on its own during the observation window
    recipe.spec_nonuniformity_pct = 90.0;
    RecipeStep step;
    step.name = "soak";
    step.duration_s = 1200.0;  // long enough to hold through baseline + fault + observation
    step.pressure_target_pa =
        2.67;  // ~20 mTorr, the same operating point two_chamber_etch.json uses
    step.gas_flow_sccm = 200.0;
    step.rf_power_w = 1500.0;
    step.chuck_setpoint_k = 338.15;  // 65 degC
    step.he_pressure_pa = 1333.0;
    step.plasma_on = true;
    step.max_stabilize_s = 60.0;
    recipe.steps.push_back(step);
    return recipe;
}

// Builds one chamber, pumps it down, starts the given (caller-owned) soak
// recipe, and steps forward to a settled Processing baseline. Returns the
// chamber ready for a fault to be injected at the sim_time_s it reports.
std::unique_ptr<Chamber> build_settled_chamber(const fabsim::Rng& rng, const Recipe& recipe,
                                               double& sim_time_s) {
    ChamberConfig cfg;
    cfg.equipment_id = "ETCH-01";
    auto chamber = std::make_unique<Chamber>(cfg, rng);

    const double dt = 0.05;
    const FaultInjector no_faults;
    sim_time_s = 0.0;
    chamber->request_pumpdown();

    const double pumpdown_budget_s = 600.0;
    const double pumpdown_deadline = sim_time_s + pumpdown_budget_s;
    while (chamber->phase() != ChamberPhase::AtBasePressure && sim_time_s < pumpdown_deadline) {
        chamber->step(dt, sim_time_s, no_faults);
        sim_time_s += dt;
    }
    if (chamber->phase() != ChamberPhase::AtBasePressure) {
        throw std::runtime_error(
            "fault_recovery_experiment: pump-down did not complete within budget");
    }

    chamber->start_recipe(recipe, "VALIDATION-W1");

    const double processing_wait_budget_s = 200.0;
    const double processing_deadline = sim_time_s + processing_wait_budget_s;
    while (chamber->phase() != ChamberPhase::Processing && sim_time_s < processing_deadline) {
        chamber->step(dt, sim_time_s, no_faults);
        sim_time_s += dt;
    }
    if (chamber->phase() != ChamberPhase::Processing) {
        throw std::runtime_error("fault_recovery_experiment: never reached steady Processing");
    }

    // A settle buffer beyond the chamber's own stabilization gate, so the
    // fault is injected from a genuinely quiet baseline, not the moment the
    // gate just opened.
    const double settle_buffer_s = 30.0;
    const double settle_deadline = sim_time_s + settle_buffer_s;
    while (sim_time_s < settle_deadline) {
        chamber->step(dt, sim_time_s, no_faults);
        sim_time_s += dt;
    }
    return chamber;
}

}  // namespace

FaultRecoveryResult run_fault_recovery_experiment(FaultKind kind, const std::string& label,
                                                  double magnitude, std::uint64_t seed,
                                                  double observation_window_s) {
    fabsim::Rng rng(seed);
    double sim_time_s = 0.0;
    const Recipe recipe = make_soak_recipe();
    auto chamber = build_settled_chamber(rng, recipe, sim_time_s);

    FaultInjector faults;
    FaultSpec spec;
    spec.label = label;
    spec.kind = kind;
    spec.equipment_id = chamber->equipment_id();
    spec.profile = FaultProfile::Step;  // full severity instantly: the acute worst case
    spec.start_s = sim_time_s;
    spec.magnitude = magnitude;
    faults.add(spec);

    FaultRecoveryResult result;
    result.fault_label = label;
    result.kind = kind;
    result.magnitude = magnitude;

    const double dt = 0.05;
    const double fault_start_s = sim_time_s;
    const double observation_deadline = sim_time_s + observation_window_s;
    while (sim_time_s < observation_deadline) {
        chamber->step(dt, sim_time_s, faults);
        sim_time_s += dt;

        result.max_valve_position = std::max(result.max_valve_position, chamber->valve_position());
        result.max_abs_heater_power_w =
            std::max(result.max_abs_heater_power_w, std::fabs(chamber->heater_power_w()));
        if (chamber->pressure_loop_saturated()) result.ever_pressure_saturated = true;

        if (!result.limit_violated && !chamber->active_limit_violations().empty()) {
            result.limit_violated = true;
            result.time_to_violation_s = sim_time_s - fault_start_s;
            result.violation_name = chamber->active_limit_violations().front();
        }
        if (chamber->phase() == ChamberPhase::Faulted) break;  // terminal without FabControl
    }
    result.observed_duration_s = sim_time_s - fault_start_s;
    result.final_phase = chamber->phase();
    return result;
}

}  // namespace fabtwin
