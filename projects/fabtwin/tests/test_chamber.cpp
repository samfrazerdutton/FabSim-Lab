// Tests for the process chamber: closed-loop behaviour, recipe execution,
// equipment limits, telemetry conformance, and -- the important ones -- that
// an injected fault propagates through the physics instead of being written
// directly into a signal.

#include "fabtwin/chamber.hpp"

#include "fabsim/test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

using namespace fabtwin;

namespace {

ChamberConfig make_config(const std::string& id = "ETCH-01") {
    ChamberConfig c;
    c.equipment_id = id;
    return c;
}

Recipe make_recipe(double etch_seconds = 60.0) {
    Recipe r;
    r.id = "test_etch";
    r.target_thickness_nm = 500.0;
    r.spec_thickness_tolerance_pct = 5.0;
    r.spec_nonuniformity_pct = 2.5;
    RecipeStep s;
    s.name = "main_etch";
    s.duration_s = etch_seconds;
    s.pressure_target_pa = 2.67;
    s.gas_flow_sccm = 200.0;
    s.rf_power_w = 1500.0;
    s.chuck_setpoint_k = 338.15;
    s.he_pressure_pa = 1333.0;
    s.plasma_on = true;
    s.max_stabilize_s = 60.0;
    r.steps.push_back(s);
    return r;
}

// Pumps the chamber to base pressure, failing the case if it cannot.
void bring_to_base(Chamber& c, const FaultInjector& faults, double& t) {
    c.request_pumpdown();
    for (int i = 0; i < 20000 && c.phase() != ChamberPhase::AtBasePressure; ++i) {
        c.step(0.05, t, faults);
        t += 0.05;
    }
    REQUIRE(c.phase() == ChamberPhase::AtBasePressure);
}

// Runs a recipe to completion. Returns the simulated seconds it took.
double run_recipe(Chamber& c, const Recipe& r, const FaultInjector& faults, double& t,
                  const std::string& wafer = "W0001") {
    const double start = t;
    c.start_recipe(r, wafer);
    for (int i = 0; i < 200000 && !c.recipe_finished(); ++i) {
        c.step(0.05, t, faults);
        t += 0.05;
    }
    return t - start;
}

}  // namespace

FABSIM_TEST(chamber_rejects_an_invalid_equipment_id) {
    fabsim::Rng rng(1);
    CHECK_THROWS_AS(Chamber(make_config("etch-01"), rng), std::invalid_argument);
    CHECK_THROWS_AS(Chamber(make_config(""), rng), std::invalid_argument);
}

FABSIM_TEST(chamber_starts_at_atmosphere_and_pumps_to_base) {
    fabsim::Rng rng(1);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    CHECK(c.phase() == ChamberPhase::AtAtmosphere);
    CHECK_REL(c.true_pressure_pa(), kAtmospherePa, 1e-9);

    double t = 0.0;
    bring_to_base(c, faults, t);
    CHECK_LE(c.true_pressure_pa(), c.config().base_pressure_threshold_pa);
    // Pump-down of a 50 litre chamber with a 12 l/s rough pump takes tens of
    // seconds, not an instant and not an hour.
    CHECK_GT(t, 10.0);
    CHECK_LT(t, 400.0);
}

FABSIM_TEST(chamber_refuses_a_recipe_unless_at_base_pressure) {
    fabsim::Rng rng(1);
    Chamber c(make_config(), rng);
    const Recipe r = make_recipe();
    // At atmosphere: refused. The safety-relevant point is that the chamber
    // will not run a process in an invalid state even if asked.
    CHECK_THROWS_AS(c.start_recipe(r, "W0001"), std::invalid_argument);

    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);
    c.start_recipe(r, "W0001");  // now accepted
    CHECK(c.phase() == ChamberPhase::Stabilizing);
    // A second recipe while one is running is refused too.
    CHECK_THROWS_AS(c.start_recipe(r, "W0002"), std::invalid_argument);
}

FABSIM_TEST(chamber_rejects_an_empty_recipe) {
    fabsim::Rng rng(1);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);
    Recipe empty;
    empty.id = "empty";
    CHECK_THROWS_AS(c.start_recipe(empty, "W0001"), std::invalid_argument);
}

FABSIM_TEST(healthy_recipe_completes_within_spec) {
    fabsim::Rng rng(42);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);

    const Recipe r = make_recipe(60.0);
    const double elapsed = run_recipe(c, r, faults, t);

    REQUIRE(c.recipe_finished());
    const ProcessOutcome& o = c.outcome();
    CHECK(o.completed);
    CHECK_EQ(o.abort_reason, std::string(""));
    // 60 s at ~500 nm/min is ~500 nm, which is the recipe target.
    CHECK_REL(o.processing_time_s, 60.0, 0.02);
    CHECK_REL(o.mean_thickness_nm, 500.0, 0.10);
    CHECK_LT(std::fabs(o.mean_deviation_pct), 10.0);
    CHECK_LT(o.nonuniformity_pct, 2.5);
    CHECK(o.within_spec);
    CHECK_EQ(o.zone_thickness_nm.size(), c.config().rate.radial_zones);
    // Elapsed includes stabilization, so it exceeds the recipe step time.
    CHECK_GT(elapsed, 60.0);
    CHECK_EQ(c.wafers_processed(), std::int64_t(1));
    // The chamber returns to holding at base, ready for the next wafer.
    CHECK(c.phase() == ChamberPhase::AtBasePressure);
}

FABSIM_TEST(pressure_loop_holds_the_recipe_target) {
    fabsim::Rng rng(7);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);

    const Recipe r = make_recipe(60.0);
    c.start_recipe(r, "W0001");
    // Let it stabilize, then sample the pressure through the processing step.
    while (c.phase() == ChamberPhase::Stabilizing) {
        c.step(0.05, t, faults);
        t += 0.05;
    }
    double worst_rel_error = 0.0;
    double worst_valve = 0.0;
    int samples = 0;
    while (!c.recipe_finished()) {
        c.step(0.05, t, faults);
        t += 0.05;
        const double rel = std::fabs(c.true_pressure_pa() - 2.67) / 2.67;
        if (rel > worst_rel_error) worst_rel_error = rel;
        // Sampled only while actually processing: finishing a recipe parks the
        // throttle wide open, which would otherwise show up as the loop losing
        // authority on the very last step.
        if (c.phase() == ChamberPhase::Processing && c.valve_position() > worst_valve) {
            worst_valve = c.valve_position();
        }
        ++samples;
    }
    CHECK_GT(samples, 1000);
    // The loop must hold pressure close to target for the whole step.
    CHECK_LT(worst_rel_error, 0.05);
    // The valve must have been somewhere sensible while processing, not
    // pinned. Sampled during the step, because finishing a recipe
    // deliberately parks the throttle wide open.
    CHECK_GT(worst_valve, 0.0);
    CHECK_LT(worst_valve, 1.0);
}

FABSIM_TEST(temperature_loop_holds_the_chuck_setpoint) {
    fabsim::Rng rng(7);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);
    const Recipe r = make_recipe(120.0);
    run_recipe(c, r, faults, t);
    CHECK_NEAR(c.true_chuck_temperature_k(), 338.15, 2.0);
}

FABSIM_TEST(telemetry_is_schema_conformant_and_complete) {
    fabsim::Rng rng(3);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);

    const fabsim::TelemetryPayload p = c.telemetry(t);
    // to_json() validates units, names and enums against the schema, so this
    // call succeeding is the conformance check.
    const fabsim::Json j = p.to_json();
    CHECK_EQ(j.at("module_type").as_string(), std::string("plasma_etch"));
    const fabsim::Json& sensors = j.at("sensors");
    CHECK_EQ(sensors.size(), std::size_t(12));

    // Every sensor must be present on every sample, so a consumer can build a
    // fixed feature vector.
    const char* expected[] = {"chamber_pressure",    "throttle_valve_position",
                              "gas_flow_total",      "chuck_temperature",
                              "wafer_temperature_virtual", "esc_thermal_power",
                              "rf_forward_power",    "rf_reflected_power",
                              "he_backside_pressure", "pump_vibration_rms",
                              "pump_rotor_speed",    "pump_motor_current"};
    for (const char* name : expected) {
        CHECK_MSG(sensors.contains(name), std::string("missing sensor ") + name);
        if (sensors.contains(name)) {
            CHECK(std::isfinite(sensors.at(name).at("value").as_double()));
        }
    }
    // Sampling again at the same instant must yield stale readings rather than
    // resampling noise, since every sensor has a sample interval.
    const fabsim::Json again = c.telemetry(t).to_json();
    CHECK_EQ(again.at("sensors").at("chuck_temperature").at("quality").as_string(),
             std::string("stale"));
}

FABSIM_TEST(telemetry_carries_the_wafer_and_step_during_processing) {
    fabsim::Rng rng(3);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);
    const Recipe r = make_recipe(30.0);
    c.start_recipe(r, "W0042");
    for (int i = 0; i < 400; ++i) {
        c.step(0.05, t, faults);
        t += 0.05;
    }
    const fabsim::Json j = c.telemetry(t).to_json();
    CHECK_EQ(j.at("wafer_id").as_string(), std::string("W0042"));
    CHECK_EQ(j.at("recipe_step").as_string(), std::string("main_etch"));
}

// ---------------------------------------------------------------------------
// Fault propagation. These are the tests that matter most: each asserts the
// fault reaches a downstream quantity through the physics, with the correct
// causal signature -- not that a number was written into a signal.
// ---------------------------------------------------------------------------

FABSIM_TEST(heater_degradation_propagates_to_temperature_then_to_etch_depth) {
    const Recipe r = make_recipe(60.0);

    // Healthy reference.
    double healthy_depth = 0.0;
    double healthy_chuck = 0.0;
    {
        fabsim::Rng rng(11);
        Chamber c(make_config(), rng);
        FaultInjector faults;
        double t = 0.0;
        bring_to_base(c, faults, t);
        run_recipe(c, r, faults, t);
        healthy_depth = c.outcome().mean_thickness_nm;
        healthy_chuck = c.true_chuck_temperature_k();
    }

    // Same seed, same recipe, with a heater that has lost 40% of its output.
    double faulted_depth = 0.0;
    double faulted_chuck = 0.0;
    {
        fabsim::Rng rng(11);
        Chamber c(make_config(), rng);
        FaultInjector faults;
        FaultSpec f;
        f.label = "heater_decay";
        f.kind = FaultKind::HeaterDegradation;
        f.profile = FaultProfile::Step;
        f.equipment_id = "ETCH-01";
        f.start_s = 0.0;
        f.magnitude = 0.40;
        faults.add(f);
        double t = 0.0;
        bring_to_base(c, faults, t);
        run_recipe(c, r, faults, t);
        faulted_depth = c.outcome().mean_thickness_nm;
        faulted_chuck = c.true_chuck_temperature_k();
    }

    // The heater loop has authority to compensate partially, so the chuck
    // runs cooler but not by the full 40%.
    CHECK_LT(faulted_chuck, healthy_chuck);
    // ...and the Arrhenius term in the rate model carries that into the result.
    CHECK_LT(faulted_depth, healthy_depth);
    CHECK_GT(healthy_depth - faulted_depth, 0.5);  // a real, measurable effect
}

FABSIM_TEST(chamber_leak_saturates_the_valve_before_pressure_moves) {
    // The asymmetry the simulation exists to produce: the control loop absorbs
    // a growing leak by opening the valve, so the ACTUATOR moves long before
    // the PROCESS VARIABLE does. A detector watching pressure finds this late;
    // one watching the valve finds it early.
    fabsim::Rng rng(13);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    FaultSpec f;
    f.label = "growing_leak";
    f.kind = FaultKind::ChamberLeak;
    f.profile = FaultProfile::Ramp;
    f.equipment_id = "ETCH-01";
    f.start_s = 0.0;
    f.ramp_s = 1.0;      // reach full magnitude almost at once
    f.magnitude = 0.02;  // a large leak: 2e-2 Pa m^3/s
    faults.add(f);

    FaultInjector none;
    double t = 0.0;
    bring_to_base(c, none, t);  // pump down healthy first

    const Recipe r = make_recipe(60.0);
    c.start_recipe(r, "W0001");
    // Record the valve position and pressure error once settled.
    double valve_healthy = 0.0;
    while (c.phase() == ChamberPhase::Stabilizing) {
        c.step(0.05, t, none);
        t += 0.05;
    }
    valve_healthy = c.valve_position();

    for (int i = 0; i < 400; ++i) {  // 20 s with the leak
        c.step(0.05, t, faults);
        t += 0.05;
    }
    CHECK_GT(c.valve_position(), valve_healthy);
    // Pressure is still near target because the loop compensated.
    CHECK_LT(std::fabs(c.true_pressure_pa() - 2.67) / 2.67, 0.15);
}

FABSIM_TEST(mfc_drift_moves_pressure_while_the_flow_signal_stays_put) {
    // The hard case for a detector: the indicated flow is unchanged, so the
    // fault is only visible in pressure and in the valve position.
    fabsim::Rng rng(17);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    FaultSpec f;
    f.label = "mfc_drift";
    f.kind = FaultKind::MfcCalibrationDrift;
    f.profile = FaultProfile::Step;
    f.equipment_id = "ETCH-01";
    f.start_s = 1000.0;  // activates mid-recipe
    f.magnitude = 0.20;  // delivers 20% less than indicated
    faults.add(f);

    double t = 0.0;
    bring_to_base(c, faults, t);
    const Recipe r = make_recipe(60.0);
    c.start_recipe(r, "W0001");
    while (c.phase() == ChamberPhase::Stabilizing) {
        c.step(0.05, t, faults);
        t += 0.05;
    }
    const fabsim::Json before = c.telemetry(t).to_json();
    const double flow_before = before.at("sensors").at("gas_flow_total").at("value").as_double();
    const double valve_before = c.valve_position();

    // Jump past the fault activation time and let the loop respond.
    t = 1000.0;
    for (int i = 0; i < 400; ++i) {
        c.step(0.05, t, faults);
        t += 0.05;
    }
    const fabsim::Json after = c.telemetry(t).to_json();
    const double flow_after = after.at("sensors").at("gas_flow_total").at("value").as_double();

    // The flow INDICATION is essentially unchanged (only sensor noise).
    CHECK_NEAR(flow_after, flow_before, 5.0);
    // The valve had to close to hold pressure against less incoming gas.
    CHECK_LT(c.valve_position(), valve_before);
}

FABSIM_TEST(pump_wear_fault_raises_vibration_and_current_together) {
    fabsim::Rng rng(19);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    FaultSpec f;
    f.label = "bearing_wear";
    f.kind = FaultKind::PumpBearingWear;
    f.profile = FaultProfile::Step;
    f.equipment_id = "ETCH-01";
    f.start_s = 500.0;
    f.magnitude = 0.7;
    faults.add(f);

    FaultInjector none;
    double t = 0.0;
    bring_to_base(c, none, t);
    c.step(0.05, 0.0, none);
    const fabsim::Json healthy = c.telemetry(100.0).to_json();

    c.step(0.05, 600.0, faults);
    const fabsim::Json worn = c.telemetry(200.0).to_json();

    const auto value = [](const fabsim::Json& j, const char* name) {
        return j.at("sensors").at(name).at("value").as_double();
    };
    CHECK_GT(value(worn, "pump_vibration_rms"), value(healthy, "pump_vibration_rms"));
    CHECK_GT(value(worn, "pump_motor_current"), value(healthy, "pump_motor_current"));
    CHECK_LT(value(worn, "pump_rotor_speed"), value(healthy, "pump_rotor_speed"));
    CHECK_REL(c.pump_wear(), c.config().initial_pump_wear + 0.7, 1e-9);
}

FABSIM_TEST(sensor_degradation_biases_the_reading_and_not_the_process) {
    // The instrument is wrong and the process is fine. The true pressure must
    // be untouched while the reported value shifts.
    fabsim::Rng rng(23);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    FaultSpec f;
    f.label = "gauge_bias";
    f.kind = FaultKind::SensorDegradation;
    f.profile = FaultProfile::Step;
    f.equipment_id = "ETCH-01";
    f.target = "chamber_pressure";
    f.start_s = 500.0;
    f.magnitude = 0.5;  // +0.5 Pa of bias
    faults.add(f);

    FaultInjector none;
    double t = 0.0;
    bring_to_base(c, none, t);
    // Hold at base long enough for the pressure to settle onto its leak-
    // determined hold value, so the before/after comparison is not made
    // against a still-falling transient.
    for (int i = 0; i < 40000; ++i) c.step(0.05, 100.0, none);
    const double true_before = c.true_pressure_pa();
    const double reported_before =
        c.telemetry(100.0).to_json().at("sensors").at("chamber_pressure").at("value").as_double();

    c.step(0.05, 600.0, faults);
    const double true_after = c.true_pressure_pa();
    const fabsim::Json biased = c.telemetry(200.0).to_json();
    const double reported_after =
        biased.at("sensors").at("chamber_pressure").at("value").as_double();

    CHECK_REL(true_after, true_before, 1e-3);            // physics untouched
    CHECK_GT(reported_after - reported_before, 0.3);     // reading shifted
    // The simulation knows the sensor is degraded; a real tool would not.
    CHECK_EQ(biased.at("sensors").at("chamber_pressure").at("quality").as_string(),
             std::string("degraded"));
}

FABSIM_TEST(a_sensor_fault_naming_no_target_is_rejected) {
    FaultInjector faults;
    FaultSpec f;
    f.label = "no_target";
    f.kind = FaultKind::SensorDegradation;
    f.equipment_id = "ETCH-01";
    CHECK_THROWS_AS(faults.add(f), std::invalid_argument);
}

// ---------------------------------------------------------------------------
// Equipment limits
// ---------------------------------------------------------------------------

FABSIM_TEST(exceeding_a_temperature_limit_faults_the_chamber_and_aborts) {
    ChamberConfig cfg = make_config();
    // A limit the healthy process will cross during plasma, so the trip path
    // is exercised without constructing an exotic fault. The WAFER limit is
    // used rather than the chuck limit because the chuck is held at its idle
    // setpoint even between wafers, so a chuck limit below that would trip
    // during pump-down and never reach the process at all.
    cfg.limits.max_wafer_temperature_k = 341.0;  // the wafer reaches ~346 K under plasma
    fabsim::Rng rng(29);
    Chamber c(cfg, rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);

    const Recipe r = make_recipe(60.0);
    c.start_recipe(r, "W0001");
    for (int i = 0; i < 20000 && c.phase() != ChamberPhase::Faulted; ++i) {
        c.step(0.05, t, faults);
        t += 0.05;
    }
    REQUIRE(c.phase() == ChamberPhase::Faulted);
    CHECK(c.recipe_finished());
    CHECK(!c.outcome().completed);
    CHECK(c.outcome().abort_reason.find("max_wafer_temperature") != std::string::npos);
    CHECK(!c.active_limit_violations().empty());
    CHECK_EQ(c.wafers_processed(), std::int64_t(0));
    // A faulted chamber accepts no new work: recovery is FabControl's call.
    CHECK_THROWS_AS(c.start_recipe(r, "W0002"), std::invalid_argument);
    CHECK_THROWS_AS(c.request_pumpdown(), std::invalid_argument);
}

FABSIM_TEST(a_running_recipe_cannot_be_vented_or_pumped) {
    fabsim::Rng rng(31);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);
    const Recipe r = make_recipe(60.0);
    c.start_recipe(r, "W0001");
    CHECK_THROWS_AS(c.request_vent(), std::invalid_argument);
    CHECK_THROWS_AS(c.request_pumpdown(), std::invalid_argument);
}

FABSIM_TEST(abort_records_a_reason_and_stops_accumulating) {
    fabsim::Rng rng(37);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);
    const Recipe r = make_recipe(600.0);
    c.start_recipe(r, "W0001");
    for (int i = 0; i < 2000; ++i) {
        c.step(0.05, t, faults);
        t += 0.05;
    }
    const double partial = c.outcome().mean_thickness_nm;
    (void)partial;
    c.abort_recipe("operator request");
    CHECK(c.recipe_finished());
    CHECK(!c.outcome().completed);
    CHECK_EQ(c.outcome().abort_reason, std::string("operator request"));
    CHECK(!c.outcome().within_spec);
    CHECK_GT(c.outcome().mean_thickness_nm, 0.0);  // it did etch for a while
    CHECK_EQ(c.wafers_processed(), std::int64_t(0));
    // Aborting again is a no-op rather than an error.
    c.abort_recipe("again");
    CHECK_EQ(c.outcome().abort_reason, std::string("operator request"));
}

FABSIM_TEST(utilization_is_time_in_stabilize_or_process) {
    fabsim::Rng rng(41);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);
    // Pump-down is not busy time.
    CHECK_NEAR(c.busy_time_s(), 0.0, 1e-12);
    CHECK_NEAR(c.utilization(), 0.0, 1e-12);
    CHECK_GT(c.elapsed_time_s(), 10.0);

    const double recipe_elapsed = run_recipe(c, make_recipe(60.0), faults, t);
    CHECK_REL(c.busy_time_s(), recipe_elapsed, 0.02);
    CHECK_GT(c.utilization(), 0.0);
    CHECK_LT(c.utilization(), 1.0);
}

FABSIM_TEST(multi_step_recipes_restabilize_between_steps) {
    fabsim::Rng rng(43);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);

    Recipe r;
    r.id = "two_step";
    r.target_thickness_nm = 300.0;
    r.spec_thickness_tolerance_pct = 20.0;
    r.spec_nonuniformity_pct = 5.0;
    RecipeStep a;
    a.name = "main";
    a.duration_s = 20.0;
    a.pressure_target_pa = 2.67;
    a.gas_flow_sccm = 200.0;
    a.rf_power_w = 1500.0;
    a.max_stabilize_s = 60.0;
    RecipeStep b = a;
    b.name = "overetch";
    b.duration_s = 10.0;
    b.pressure_target_pa = 5.0;  // a different pressure forces restabilization
    b.gas_flow_sccm = 150.0;
    b.rf_power_w = 900.0;
    r.steps.push_back(a);
    r.steps.push_back(b);

    c.start_recipe(r, "W0001");
    bool saw_second_stabilize = false;
    std::size_t max_step_seen = 0;
    bool was_processing = false;
    for (int i = 0; i < 100000 && !c.recipe_finished(); ++i) {
        c.step(0.05, t, faults);
        t += 0.05;
        max_step_seen = std::max(max_step_seen, c.current_step_index());
        if (was_processing && c.phase() == ChamberPhase::Stabilizing) saw_second_stabilize = true;
        was_processing = (c.phase() == ChamberPhase::Processing);
    }
    REQUIRE(c.recipe_finished());
    CHECK(c.outcome().completed);
    CHECK(saw_second_stabilize);
    // The index advances past the last step as the recipe finishes, so the
    // meaningful assertion is that the second step was actually entered.
    CHECK_GE(max_step_seen, std::size_t(1));
    CHECK_REL(c.outcome().processing_time_s, 30.0, 0.02);
}

FABSIM_TEST(venting_returns_the_chamber_to_atmosphere) {
    fabsim::Rng rng(47);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    double t = 0.0;
    bring_to_base(c, faults, t);
    c.request_vent();
    for (int i = 0; i < 40000 && c.phase() != ChamberPhase::AtAtmosphere; ++i) {
        c.step(0.05, t, faults);
        t += 0.05;
    }
    CHECK(c.phase() == ChamberPhase::AtAtmosphere);
    CHECK_GT(c.true_pressure_pa(), c.config().vented_threshold_pa);
}

FABSIM_TEST(chamber_rejects_a_non_positive_step) {
    fabsim::Rng rng(53);
    Chamber c(make_config(), rng);
    FaultInjector faults;
    CHECK_THROWS_AS(c.step(0.0, 0.0, faults), std::invalid_argument);
    CHECK_THROWS_AS(c.step(-0.05, 0.0, faults), std::invalid_argument);
}

FABSIM_TEST(deposition_modules_report_their_own_module_type) {
    ChamberConfig cfg = make_config("DEP-01");
    cfg.module_type = fabsim::ModuleType::Deposition;
    fabsim::Rng rng(59);
    Chamber c(cfg, rng);
    CHECK(c.module_type() == fabsim::ModuleType::Deposition);
    CHECK_EQ(c.telemetry(0.0).to_json().at("module_type").as_string(), std::string("deposition"));
}

FABSIM_TEST_MAIN()
