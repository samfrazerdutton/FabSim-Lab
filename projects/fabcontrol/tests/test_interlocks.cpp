// Tests for interlock evaluation.
//
// The state machine takes an interlock bitmask; this is the code that produces
// one from observed equipment state. The two are separate so the guard logic
// can be enumerated exhaustively while the measurement can be tested against
// specific physical conditions, which is what this file does.

#include "fabcontrol/interlocks.hpp"

#include <string>

#include "fabsim/test_harness.hpp"

using namespace fabcontrol;

namespace {

// An observation in which every interlock is satisfied, so each test can
// perturb exactly one thing.
EquipmentObservation healthy() {
    EquipmentObservation obs;
    obs.initialization_complete = true;
    obs.pressure_pa = 2.67;
    obs.chuck_temperature_k = 338.15;
    obs.chuck_setpoint_k = 338.15;
    obs.any_limit_violated = false;
    obs.wafer_present = true;
    obs.door_closed = true;
    obs.emergency_stop_latched = false;
    return obs;
}

bool contains(const std::vector<std::string>& lines, const std::string& needle) {
    for (const auto& line : lines) {
        if (line.find(needle) != std::string::npos) return true;
    }
    return false;
}

}  // namespace

FABSIM_TEST(a_healthy_observation_satisfies_every_interlock) {
    const InterlockConfig cfg;
    const InterlockStatus s = evaluate_interlocks(healthy(), cfg);
    CHECK(s.all_satisfied_now());
    CHECK_EQ(s.mask(), kAllInterlocksSatisfied);
    CHECK_EQ(s.violated_names().size(), std::size_t(0));
}

FABSIM_TEST(each_condition_fails_exactly_its_own_interlock) {
    const InterlockConfig cfg;

    struct Case {
        const char* what;
        Interlock expected;
        void (*perturb)(EquipmentObservation&);
    };

    const Case cases[] = {
        {"not initialized", Interlock::InitializationComplete,
         [](EquipmentObservation& o) { o.initialization_complete = false; }},
        {"pressure too high", Interlock::PressureWithinWindow,
         [](EquipmentObservation& o) { o.pressure_pa = 50.0; }},
        // The floor is a gauge-sanity check (a dead/disconnected manometer
        // reads exactly or near zero), not a minimum operating pressure --
        // the chamber legitimately sits at ~1e-4 Pa at base pressure, which
        // must stay INSIDE the window. 1e-9 is below any achievable pressure
        // and is what a failed gauge actually reads.
        {"pressure gauge reads as failed/disconnected", Interlock::PressureWithinWindow,
         [](EquipmentObservation& o) { o.pressure_pa = 1.0e-9; }},
        {"chuck too hot", Interlock::TemperatureWithinWindow,
         [](EquipmentObservation& o) {
             o.chuck_temperature_k = 450.0;
             o.chuck_setpoint_k = 450.0;  // on setpoint but outside the window
         }},
        {"chuck too cold", Interlock::TemperatureWithinWindow,
         [](EquipmentObservation& o) {
             o.chuck_temperature_k = 280.0;
             o.chuck_setpoint_k = 280.0;
         }},
        {"chuck off setpoint", Interlock::TemperatureWithinWindow,
         [](EquipmentObservation& o) { o.chuck_temperature_k = o.chuck_setpoint_k - 20.0; }},
        {"a limit is violated", Interlock::NoActiveLimitViolation,
         [](EquipmentObservation& o) { o.any_limit_violated = true; }},
        {"no wafer", Interlock::WaferPresent,
         [](EquipmentObservation& o) { o.wafer_present = false; }},
        {"door open", Interlock::DoorClosed,
         [](EquipmentObservation& o) { o.door_closed = false; }},
        {"estop latched", Interlock::EmergencyStopClear,
         [](EquipmentObservation& o) { o.emergency_stop_latched = true; }},
    };

    for (const Case& c : cases) {
        EquipmentObservation obs = healthy();
        c.perturb(obs);
        const InterlockStatus s = evaluate_interlocks(obs, cfg);
        CHECK_MSG(!s.satisfied(c.expected),
                  std::string(c.what) + " should fail " + to_string(c.expected));
        // Exactly one interlock fails: a condition must not have side effects
        // on unrelated interlocks.
        const std::vector<std::string> violated = s.violated_names();
        CHECK_MSG(violated.size() == 1, std::string(c.what) + " failed " +
                                            std::to_string(violated.size()) +
                                            " interlocks, expected 1");
        if (violated.size() == 1) {
            CHECK_EQ(violated[0], std::string(to_string(c.expected)));
        }
    }
}

FABSIM_TEST(the_temperature_interlock_needs_both_the_window_and_the_setpoint) {
    const InterlockConfig cfg;

    // In the absolute window but far from setpoint: this is the case that
    // catches a slow thermal drift while the temperature is still nominally
    // reasonable, and it is why the interlock has two conditions.
    EquipmentObservation drifted = healthy();
    drifted.chuck_temperature_k = 320.0;  // inside [290, 400]
    drifted.chuck_setpoint_k = 338.15;    // but 18 K off setpoint
    CHECK(!evaluate_interlocks(drifted, cfg).satisfied(Interlock::TemperatureWithinWindow));

    // On setpoint but outside the absolute window: a grossly wrong setpoint
    // must not be laundered into acceptance by the chuck tracking it.
    EquipmentObservation wrong_setpoint = healthy();
    wrong_setpoint.chuck_temperature_k = 500.0;
    wrong_setpoint.chuck_setpoint_k = 500.0;
    CHECK(!evaluate_interlocks(wrong_setpoint, cfg).satisfied(Interlock::TemperatureWithinWindow));

    // Just inside the setpoint tolerance passes.
    EquipmentObservation close = healthy();
    close.chuck_temperature_k = 338.15 + cfg.max_chuck_setpoint_error_k - 0.01;
    CHECK(evaluate_interlocks(close, cfg).satisfied(Interlock::TemperatureWithinWindow));

    // Just outside it does not.
    EquipmentObservation past = healthy();
    past.chuck_temperature_k = 338.15 + cfg.max_chuck_setpoint_error_k + 0.01;
    CHECK(!evaluate_interlocks(past, cfg).satisfied(Interlock::TemperatureWithinWindow));
}

FABSIM_TEST(the_pressure_window_is_inclusive_at_both_ends) {
    const InterlockConfig cfg;
    EquipmentObservation obs = healthy();

    obs.pressure_pa = cfg.min_start_pressure_pa;
    CHECK(evaluate_interlocks(obs, cfg).satisfied(Interlock::PressureWithinWindow));
    obs.pressure_pa = cfg.max_start_pressure_pa;
    CHECK(evaluate_interlocks(obs, cfg).satisfied(Interlock::PressureWithinWindow));

    obs.pressure_pa = cfg.min_start_pressure_pa * 0.99;
    CHECK(!evaluate_interlocks(obs, cfg).satisfied(Interlock::PressureWithinWindow));
    obs.pressure_pa = cfg.max_start_pressure_pa * 1.01;
    CHECK(!evaluate_interlocks(obs, cfg).satisfied(Interlock::PressureWithinWindow));
}

FABSIM_TEST(the_process_window_is_tighter_than_the_chamber_envelope_limit) {
    // The point of having two layers. A chamber faults at its envelope limit;
    // the controller refuses to start well before that, so a drifting tool is
    // stopped before it reaches the hardware limit.
    const InterlockConfig cfg;
    const fabtwin::ChamberLimits limits;
    CHECK_LT(cfg.max_start_pressure_pa, limits.max_pressure_during_plasma_pa);
    CHECK_LT(cfg.max_start_chuck_k, limits.max_chuck_temperature_k);
}

FABSIM_TEST(config_loading_validates_the_windows) {
    const fabsim::Config good = fabsim::Config::from_string(R"CFG({
        "min_start_pressure_pa": 0.1,
        "max_start_pressure_pa": 6.0,
        "min_start_chuck_k": 300.0,
        "max_start_chuck_k": 390.0,
        "max_chuck_setpoint_error_k": 3.0
    })CFG");
    const InterlockConfig cfg = InterlockConfig::from_config(good);
    CHECK_NEAR(cfg.min_start_pressure_pa, 0.1, 1e-12);
    CHECK_NEAR(cfg.max_start_pressure_pa, 6.0, 1e-12);
    CHECK_NEAR(cfg.max_chuck_setpoint_error_k, 3.0, 1e-12);

    // An inverted window would silently admit nothing, so it is an error.
    CHECK_THROWS_AS(InterlockConfig::from_config(fabsim::Config::from_string(
                        R"CFG({"min_start_pressure_pa": 9.0, "max_start_pressure_pa": 1.0})CFG")),
                    fabsim::ConfigError);
    CHECK_THROWS_AS(InterlockConfig::from_config(fabsim::Config::from_string(
                        R"CFG({"min_start_chuck_k": 400.0, "max_start_chuck_k": 300.0})CFG")),
                    fabsim::ConfigError);
    CHECK_THROWS_AS(InterlockConfig::from_config(fabsim::Config::from_string(
                        R"CFG({"max_chuck_setpoint_error_k": 0.0})CFG")),
                    fabsim::ConfigError);
    // An empty config is valid: every field has a default.
    const InterlockConfig defaults =
        InterlockConfig::from_config(fabsim::Config::from_string("{}"));
    CHECK_NEAR(defaults.max_start_pressure_pa, InterlockConfig{}.max_start_pressure_pa, 1e-12);
}

FABSIM_TEST(the_explanation_names_the_measured_value_and_the_window) {
    // A refusal that says only "interlock failed" is not diagnosable.
    const InterlockConfig cfg;
    EquipmentObservation obs = healthy();
    obs.pressure_pa = 42.0;

    const std::vector<std::string> lines = explain_interlocks(obs, cfg);
    CHECK_EQ(lines.size(), std::size_t(kInterlockCount));
    CHECK(contains(lines, "FAIL pressure_within_window"));
    CHECK(contains(lines, "42.000"));  // the measured value
    CHECK(contains(lines, "8.000"));   // the window it was compared against
    // Everything else passed, and says so.
    CHECK(contains(lines, "OK   wafer_present"));
    CHECK(contains(lines, "OK   door_closed"));
}

FABSIM_TEST(the_explanation_shows_the_temperature_setpoint_error) {
    const InterlockConfig cfg;
    EquipmentObservation obs = healthy();
    obs.chuck_temperature_k = 320.0;
    obs.chuck_setpoint_k = 338.15;
    const std::vector<std::string> lines = explain_interlocks(obs, cfg);
    CHECK(contains(lines, "FAIL temperature_within_window"));
    CHECK(contains(lines, "setpoint 338.15"));
    CHECK(contains(lines, "error -18.15"));
    CHECK(contains(lines, "allowed 5.00"));
}

// ---------------------------------------------------------------------------
// Observing a live chamber
// ---------------------------------------------------------------------------

namespace {
ControllerKnowledge known(bool init_complete, bool door_closed, bool estop_latched,
                          bool wafer_present = false) {
    ControllerKnowledge k;
    k.initialization_complete = init_complete;
    k.door_closed = door_closed;
    k.emergency_stop_latched = estop_latched;
    k.wafer_present = wafer_present;
    return k;
}
}  // namespace

FABSIM_TEST(observing_a_chamber_reads_the_right_facts) {
    fabtwin::ChamberConfig cc;
    cc.equipment_id = "ETCH-01";
    fabsim::Rng rng(1);
    fabtwin::Chamber chamber(cc, rng);
    const fabtwin::FaultInjector none;

    // At atmosphere, before initialization, no wafer loaded.
    EquipmentObservation obs = observe(chamber, known(false, true, false));
    CHECK(!obs.initialization_complete);
    CHECK_REL(obs.pressure_pa, fabtwin::kAtmospherePa, 1e-9);
    CHECK(!obs.wafer_present);
    CHECK(obs.door_closed);
    CHECK(!obs.any_limit_violated);
    // Atmosphere is far above the ceiling, as it must be: the chamber must be
    // under vacuum before processing, not merely "in some pressure range".
    CHECK(!evaluate_interlocks(obs, InterlockConfig{}).satisfied(Interlock::PressureWithinWindow));

    // Pump down and observe again.
    chamber.request_pumpdown();
    double t = 0.0;
    for (int i = 0; i < 20000 && chamber.phase() != fabtwin::ChamberPhase::AtBasePressure; ++i) {
        chamber.step(0.05, t, none);
        t += 0.05;
    }
    REQUIRE(chamber.phase() == fabtwin::ChamberPhase::AtBasePressure);

    obs = observe(chamber, known(true, true, false));
    const InterlockStatus s = evaluate_interlocks(obs, InterlockConfig{});
    CHECK(s.satisfied(Interlock::InitializationComplete));
    // At base pressure (~1e-4 Pa) the chamber IS under the ceiling: this is
    // the case that was broken when the floor was 0.05 Pa.
    CHECK(s.satisfied(Interlock::PressureWithinWindow));
    CHECK(s.satisfied(Interlock::TemperatureWithinWindow));
    CHECK(s.satisfied(Interlock::NoActiveLimitViolation));
    // Still no wafer -- that is controller-side bookkeeping no chamber
    // observation can supply -- so a start would be refused even now.
    CHECK(!s.satisfied(Interlock::WaferPresent));

    // And loading one (the controller-side fact) satisfies it, with nothing
    // about the chamber itself having changed.
    const EquipmentObservation with_wafer = observe(chamber, known(true, true, false, true));
    CHECK(evaluate_interlocks(with_wafer, InterlockConfig{}).satisfied(Interlock::WaferPresent));
}

FABSIM_TEST(a_faulted_chamber_fails_the_limit_interlock) {
    fabtwin::ChamberConfig cc;
    cc.equipment_id = "ETCH-01";
    // A limit the idle hold exceeds, so the chamber faults immediately.
    cc.limits.max_chuck_temperature_k = 300.0;
    fabsim::Rng rng(2);
    fabtwin::Chamber chamber(cc, rng);
    const fabtwin::FaultInjector none;

    chamber.request_pumpdown();
    double t = 0.0;
    for (int i = 0; i < 100 && chamber.phase() != fabtwin::ChamberPhase::Faulted; ++i) {
        chamber.step(0.05, t, none);
        t += 0.05;
    }
    REQUIRE(chamber.phase() == fabtwin::ChamberPhase::Faulted);

    const EquipmentObservation obs = observe(chamber, known(true, true, false));
    CHECK(obs.any_limit_violated);
    CHECK(
        !evaluate_interlocks(obs, InterlockConfig{}).satisfied(Interlock::NoActiveLimitViolation));
}

FABSIM_TEST(the_estop_and_door_flags_come_from_the_controller_not_the_chamber) {
    // A chamber has no notion of either; they are controller-side bookkeeping,
    // which is why observe() takes them as arguments.
    fabtwin::ChamberConfig cc;
    cc.equipment_id = "ETCH-01";
    fabsim::Rng rng(3);
    const fabtwin::Chamber chamber(cc, rng);

    CHECK(observe(chamber, known(true, true, false)).door_closed);
    CHECK(!observe(chamber, known(true, false, false)).door_closed);
    CHECK(!observe(chamber, known(true, true, false)).emergency_stop_latched);
    CHECK(observe(chamber, known(true, true, true)).emergency_stop_latched);
    // wafer_present is likewise purely a function of what is passed in.
    CHECK(!observe(chamber, known(true, true, false, false)).wafer_present);
    CHECK(observe(chamber, known(true, true, false, true)).wafer_present);
}

FABSIM_TEST_MAIN()
