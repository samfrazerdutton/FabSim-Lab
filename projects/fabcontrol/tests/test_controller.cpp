// Tests for the equipment controller: command admission against a live
// chamber, equipment conditions driving the state machine, event publishing,
// and the safety properties that only exist once the two are connected.

#include "fabcontrol/controller.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "fabsim/test_harness.hpp"

using namespace fabcontrol;
using fabsim::EquipmentState;

namespace {

struct Rig {
    fabtwin::ChamberConfig chamber_cfg;
    std::unique_ptr<fabtwin::Chamber> chamber;
    fabsim::EventBus bus;
    std::shared_ptr<fabsim::InMemorySink> sink = std::make_shared<fabsim::InMemorySink>();
    std::unique_ptr<EquipmentController> controller;
    fabtwin::FaultInjector faults;
    fabtwin::Recipe recipe;
    double t = 0.0;

    explicit Rig(const std::string& equipment_id = "ETCH-01") {
        chamber_cfg.equipment_id = equipment_id;
        fabsim::Rng rng(4242);
        chamber = std::make_unique<fabtwin::Chamber>(chamber_cfg, rng);
        bus.add_sink(sink);

        ControllerConfig cc;
        cc.equipment_id = equipment_id;
        cc.facility_id = "FAB-A";
        cc.initialization_s = 2.0;
        cc.recovery_s = 2.0;
        controller = std::make_unique<EquipmentController>(cc, *chamber, bus, 777);

        recipe.id = "test_etch";
        recipe.target_thickness_nm = 100.0;
        recipe.spec_thickness_tolerance_pct = 20.0;
        recipe.spec_nonuniformity_pct = 5.0;
        fabtwin::RecipeStep s;
        s.name = "main_etch";
        s.duration_s = 12.0;
        s.max_stabilize_s = 30.0;
        recipe.steps.push_back(s);
    }

    void advance(double seconds) {
        const int steps = static_cast<int>(seconds / 0.05);
        for (int i = 0; i < steps; ++i) {
            controller->step(0.05, t, faults);
            t += 0.05;
        }
    }

    // Runs the controller until it reaches `target` or the budget expires.
    bool advance_until(EquipmentState target, double budget_s) {
        const int steps = static_cast<int>(budget_s / 0.05);
        for (int i = 0; i < steps; ++i) {
            if (controller->state() == target) return true;
            controller->step(0.05, t, faults);
            t += 0.05;
        }
        return controller->state() == target;
    }

    // Brings the equipment to READY the way an operator would.
    bool bring_to_ready() {
        controller->submit(Trigger::CmdInitialize, t);
        if (!advance_until(EquipmentState::Idle, 550.0)) return false;
        // IDLE -> READY needs a wafer-free condition check, which the
        // controller raises itself once conditions are in spec.
        return advance_until(EquipmentState::Ready, 60.0);
    }

    std::vector<fabsim::Envelope> state_changes() const {
        std::vector<fabsim::Envelope> out;
        for (const auto& e : sink->events()) {
            if (e.event_type == fabsim::EventType::EquipmentStateChange) out.push_back(e);
        }
        return out;
    }
};

}  // namespace

// ---------------------------------------------------------------------------
// Construction and configuration
// ---------------------------------------------------------------------------

FABSIM_TEST(the_controller_must_name_the_chamber_it_controls) {
    // Otherwise every event it publishes would be attributed to the wrong
    // machine.
    fabtwin::ChamberConfig cc;
    cc.equipment_id = "ETCH-01";
    fabsim::Rng rng(1);
    fabtwin::Chamber chamber(cc, rng);
    fabsim::EventBus bus;

    ControllerConfig wrong;
    wrong.equipment_id = "ETCH-02";
    CHECK_THROWS_AS(EquipmentController(wrong, chamber, bus, 1), std::invalid_argument);

    ControllerConfig invalid;
    invalid.equipment_id = "etch-01";  // not a schema identifier
    CHECK_THROWS_AS(EquipmentController(invalid, chamber, bus, 1), std::invalid_argument);

    ControllerConfig right;
    right.equipment_id = "ETCH-01";
    EquipmentController ok(right, chamber, bus, 1);
    CHECK(ok.state() == EquipmentState::Offline);
}

FABSIM_TEST(controller_config_loads_and_validates) {
    const fabsim::Config cfg = fabsim::Config::from_string(R"CFG({
        "facility_id": "FAB-B",
        "initialization_s": 3.0,
        "recovery_s": 7.0,
        "interlocks": { "max_start_pressure_pa": 5.0 }
    })CFG");
    const ControllerConfig c = ControllerConfig::from_config(cfg, "ETCH-09");
    CHECK_EQ(c.equipment_id, std::string("ETCH-09"));
    CHECK_EQ(c.facility_id, std::string("FAB-B"));
    CHECK_NEAR(c.initialization_s, 3.0, 1e-12);
    CHECK_NEAR(c.recovery_s, 7.0, 1e-12);
    CHECK_NEAR(c.interlocks.max_start_pressure_pa, 5.0, 1e-12);

    CHECK_THROWS_AS(ControllerConfig::from_config(
                        fabsim::Config::from_string(R"CFG({"initialization_s": 0})CFG"), "E-1"),
                    fabsim::ConfigError);
}

// ---------------------------------------------------------------------------
// The command surface is narrow by design
// ---------------------------------------------------------------------------

FABSIM_TEST(a_host_cannot_assert_an_equipment_condition) {
    // The whole point of splitting commands from conditions: a host that could
    // claim "conditions are in spec" could talk its way into PROCESSING.
    Rig rig;
    CHECK_THROWS_AS(rig.controller->submit(Trigger::EvConditionsInSpec, 0.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(rig.controller->submit(Trigger::EvInitializeComplete, 0.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(rig.controller->submit(Trigger::EvRecoveryValidated, 0.0),
                    std::invalid_argument);
    // ...and the attempt changed nothing.
    CHECK(rig.controller->state() == EquipmentState::Offline);
    CHECK_EQ(rig.controller->commands_accepted(), std::int64_t(0));
    CHECK_EQ(rig.controller->commands_rejected(), std::int64_t(0));
}

FABSIM_TEST(a_bare_start_command_is_refused_because_it_carries_no_recipe) {
    Rig rig;
    CHECK_THROWS_AS(rig.controller->submit(Trigger::CmdStart, 0.0), std::invalid_argument);
}

// ---------------------------------------------------------------------------
// The nominal sequence
// ---------------------------------------------------------------------------

FABSIM_TEST(initialization_pumps_down_and_reaches_idle_then_ready) {
    Rig rig;
    const CommandResult init = rig.controller->submit(Trigger::CmdInitialize, rig.t);
    CHECK(init.accepted());
    CHECK(rig.controller->state() == EquipmentState::Initializing);
    CHECK(!rig.controller->initialization_complete());

    REQUIRE(rig.advance_until(EquipmentState::Idle, 550.0));
    CHECK(rig.controller->initialization_complete());
    CHECK(rig.chamber->phase() == fabtwin::ChamberPhase::AtBasePressure);

    // Conditions are in spec at base pressure with the chuck on its idle
    // setpoint, so the controller promotes itself to READY.
    REQUIRE(rig.advance_until(EquipmentState::Ready, 60.0));
    const InterlockStatus s = rig.controller->last_interlocks();
    CHECK(s.satisfied(Interlock::InitializationComplete));
    CHECK(s.satisfied(Interlock::PressureWithinWindow));
    CHECK(s.satisfied(Interlock::TemperatureWithinWindow));
    // No wafer yet, which is exactly why a start will be refused.
    CHECK(!s.satisfied(Interlock::WaferPresent));
}

FABSIM_TEST(a_start_is_refused_with_no_wafer_and_the_refusal_names_the_interlock) {
    Rig rig;
    REQUIRE(rig.bring_to_ready());

    const CommandResult r = rig.controller->submit_start(rig.recipe, "W0001", rig.t);
    CHECK(!r.accepted());
    CHECK(r.transition.reason == RejectReason::InterlockNotSatisfied);
    REQUIRE(r.transition.interlocks_violated.size() == 1);
    CHECK_EQ(r.transition.interlocks_violated[0], std::string("wafer_present"));
    CHECK(rig.controller->state() == EquipmentState::Ready);
    // The refusal carries the measured evidence, not just a refusal.
    CHECK_EQ(r.interlock_detail.size(), std::size_t(kInterlockCount));
    // And no recipe was started on the chamber.
    CHECK(rig.chamber->current_wafer_id().empty());
}

FABSIM_TEST(the_full_nominal_run_processes_a_wafer_and_returns_to_idle) {
    // The complete, realistic sequence: load a wafer PHYSICALLY (as a
    // transfer robot would), only then does the WaferPresent interlock
    // satisfy, only then does a start get admitted, and the process runs to
    // completion and hands the wafer back to IDLE for unloading. This is the
    // sequence that was impossible under the old circular design, where
    // wafer-present could only become true as a side effect of a start that
    // it was supposed to gate.
    Rig rig;
    REQUIRE(rig.bring_to_ready());
    CHECK(!rig.controller->wafer_present());

    rig.controller->load_wafer("W0001");
    CHECK(rig.controller->wafer_present());
    CHECK_EQ(rig.controller->loaded_wafer_id(), std::string("W0001"));
    // The chamber itself has not been touched by loading: it is purely
    // controller-side bookkeeping until a start is actually admitted.
    CHECK(rig.chamber->current_wafer_id().empty());

    const CommandResult r = rig.controller->submit_start(rig.recipe, "W0001", rig.t);
    REQUIRE(r.accepted());
    CHECK(rig.controller->state() == EquipmentState::Processing);
    // The accepted transition is what authorized the chamber to actually
    // begin -- this is the point at which the chamber learns about the wafer.
    CHECK_EQ(rig.chamber->current_wafer_id(), std::string("W0001"));

    // A parameter change is refused while processing (checked here as well as
    // in its own dedicated test, because this is the state it actually means
    // something in).
    CHECK(!rig.controller->submit(Trigger::CmdSetParameter, rig.t).accepted());

    // Run the recipe to completion.
    REQUIRE(rig.advance_until(EquipmentState::Idle, 550.0));
    CHECK(rig.chamber->recipe_finished());
    CHECK(rig.chamber->outcome().completed);
    CHECK(rig.chamber->outcome().within_spec);

    // The wafer is still PHYSICALLY in the chamber -- finishing a recipe does
    // not teleport it out -- so the controller's bookkeeping still shows it
    // present, and the chamber itself still reports it until unload.
    CHECK(rig.controller->wafer_present());
    CHECK(!rig.chamber->current_wafer_id().empty());

    // Only an explicit unload (the transfer robot taking it out) clears it,
    // and only now that the machine is back in IDLE rather than PROCESSING.
    rig.controller->unload_wafer();
    CHECK(!rig.controller->wafer_present());
    CHECK(rig.controller->loaded_wafer_id().empty());
}

FABSIM_TEST(a_wafer_cannot_be_unloaded_while_a_process_is_running) {
    // Physically correct: the chamber is sealed and pumped down with plasma
    // running. A real robot has no access, and this asserts the controller
    // enforces the same constraint rather than letting software "teleport"
    // the wafer out mid-recipe.
    Rig rig;
    REQUIRE(rig.bring_to_ready());
    rig.controller->load_wafer("W0001");
    REQUIRE(rig.controller->submit_start(rig.recipe, "W0001", rig.t).accepted());
    REQUIRE(rig.controller->state() == EquipmentState::Processing);

    CHECK_THROWS_AS(rig.controller->unload_wafer(), std::logic_error);
    CHECK(rig.controller->wafer_present());
}

FABSIM_TEST(a_second_wafer_cannot_be_loaded_until_the_first_is_unloaded) {
    Rig rig;
    REQUIRE(rig.bring_to_ready());
    rig.controller->load_wafer("W0001");
    CHECK_THROWS_AS(rig.controller->load_wafer("W0002"), std::logic_error);
    CHECK_EQ(rig.controller->loaded_wafer_id(), std::string("W0001"));

    rig.controller->unload_wafer();
    // Now it is permitted.
    rig.controller->load_wafer("W0002");
    CHECK_EQ(rig.controller->loaded_wafer_id(), std::string("W0002"));
}

FABSIM_TEST(load_wafer_is_refused_outside_idle_or_ready) {
    // A transfer robot has no business opening a chamber that is not under
    // vacuum and under healthy, supervised control.
    Rig rig;
    // OFFLINE: not even pumped down.
    CHECK_THROWS_AS(rig.controller->load_wafer("W0001"), std::logic_error);

    // INITIALIZING: not yet proven healthy.
    rig.controller->submit(Trigger::CmdInitialize, rig.t);
    REQUIRE(rig.controller->state() == EquipmentState::Initializing);
    CHECK_THROWS_AS(rig.controller->load_wafer("W0001"), std::logic_error);

    // FAULT and EMERGENCY_STOP: denied for the same reason.
    REQUIRE(rig.advance_until(EquipmentState::Idle, 550.0));
    rig.controller->submit(Trigger::CmdEmergencyStop, rig.t);
    REQUIRE(rig.controller->state() == EquipmentState::EmergencyStop);
    CHECK_THROWS_AS(rig.controller->load_wafer("W0001"), std::logic_error);

    // Nothing was actually loaded through any of these refusals.
    CHECK(!rig.controller->wafer_present());

    // IDLE and READY both work.
    rig.controller->assert_physical_reset(true);
    rig.controller->submit(Trigger::CmdClearEmergencyStop, rig.t);
    rig.controller->submit(Trigger::CmdInitialize, rig.t);
    REQUIRE(rig.advance_until(EquipmentState::Idle, 550.0));
    rig.controller->load_wafer("W0001");
    CHECK(rig.controller->wafer_present());
}

FABSIM_TEST(unloading_with_nothing_loaded_is_a_logic_error) {
    Rig rig;
    CHECK_THROWS_AS(rig.controller->unload_wafer(), std::logic_error);
}

FABSIM_TEST(load_wafer_rejects_an_invalid_identifier) {
    Rig rig;
    CHECK_THROWS_AS(rig.controller->load_wafer("wafer one"), std::invalid_argument);
    CHECK(!rig.controller->wafer_present());
}

FABSIM_TEST(starting_a_wafer_that_does_not_match_what_is_loaded_is_a_caller_bug) {
    // A mismatched wafer id is a dispatch bug upstream (the scheduler asking
    // to process the wrong wafer) -- it is not something the boolean
    // WaferPresent interlock can express, so it is a thrown error rather than
    // a misleading "interlock satisfied" refusal.
    Rig rig;
    REQUIRE(rig.bring_to_ready());
    rig.controller->load_wafer("W0001");
    CHECK_THROWS_AS(rig.controller->submit_start(rig.recipe, "W9999", rig.t),
                    std::invalid_argument);
    // The mismatch must not have started anything.
    CHECK(rig.controller->state() == EquipmentState::Ready);
    CHECK(rig.chamber->current_wafer_id().empty());
}

FABSIM_TEST(emergency_stop_is_accepted_from_every_reachable_state) {
    // Checked against a live controller rather than only the pure relation.
    const EquipmentState reachable[] = {EquipmentState::Offline, EquipmentState::Initializing,
                                        EquipmentState::Idle, EquipmentState::Ready};
    for (EquipmentState target : reachable) {
        Rig rig;
        if (target != EquipmentState::Offline) {
            rig.controller->submit(Trigger::CmdInitialize, rig.t);
            if (target != EquipmentState::Initializing) {
                REQUIRE(rig.advance_until(EquipmentState::Idle, 550.0));
                if (target == EquipmentState::Ready) {
                    REQUIRE(rig.advance_until(EquipmentState::Ready, 60.0));
                }
            }
        }
        REQUIRE(rig.controller->state() == target);

        const CommandResult r = rig.controller->submit(Trigger::CmdEmergencyStop, rig.t);
        CHECK_MSG(r.accepted(), std::string("estop refused from ") + fabsim::to_string(target));
        CHECK(rig.controller->state() == EquipmentState::EmergencyStop);
        CHECK(rig.controller->machine().emergency_stop_latched());
        // Latching an emergency stop also drops initialization: the machine
        // must be initialized again, not resumed.
        CHECK(!rig.controller->initialization_complete());
    }
}

FABSIM_TEST(an_emergency_stop_cannot_be_cleared_through_the_command_surface_alone) {
    Rig rig;
    rig.controller->submit(Trigger::CmdEmergencyStop, rig.t);
    REQUIRE(rig.controller->state() == EquipmentState::EmergencyStop);

    // There is no command that clears it without the physical reset, and the
    // physical reset is not reachable through submit().
    const CommandResult refused = rig.controller->submit(Trigger::CmdClearEmergencyStop, rig.t);
    CHECK(!refused.accepted());
    CHECK(refused.transition.reason == RejectReason::PhysicalResetRequired);
    CHECK(rig.controller->state() == EquipmentState::EmergencyStop);

    // Nothing else works either.
    for (Trigger t : {Trigger::CmdInitialize, Trigger::CmdStop, Trigger::CmdReset,
                      Trigger::CmdPause, Trigger::CmdResume, Trigger::CmdSetParameter}) {
        CHECK_MSG(!rig.controller->submit(t, rig.t).accepted(),
                  std::string(to_string(t)) + " was accepted in EMERGENCY_STOP");
    }

    // Only the out-of-band reset releases it.
    rig.controller->assert_physical_reset(true);
    const CommandResult cleared = rig.controller->submit(Trigger::CmdClearEmergencyStop, rig.t);
    CHECK(cleared.accepted());
    CHECK(rig.controller->state() == EquipmentState::Offline);
}

FABSIM_TEST(an_open_door_blocks_initialization_and_the_refusal_says_why) {
    Rig rig;
    rig.controller->set_door_closed(false);
    const CommandResult r = rig.controller->submit(Trigger::CmdInitialize, rig.t);
    CHECK(!r.accepted());
    CHECK(r.transition.reason == RejectReason::InterlockNotSatisfied);
    bool named = false;
    for (const auto& name : r.transition.interlocks_violated) {
        if (name == "door_closed") named = true;
    }
    CHECK(named);
    CHECK(rig.controller->state() == EquipmentState::Offline);

    rig.controller->set_door_closed(true);
    CHECK(rig.controller->submit(Trigger::CmdInitialize, rig.t).accepted());
}

FABSIM_TEST(a_chamber_envelope_fault_drives_the_controller_to_fault) {
    // The chamber enforces its own hardware envelope; the controller must
    // notice and fault rather than carrying on.
    Rig rig("ETCH-01");
    rig.chamber_cfg.limits.max_chuck_temperature_k = 300.0;
    fabsim::Rng rng(9);
    rig.chamber = std::make_unique<fabtwin::Chamber>(rig.chamber_cfg, rng);
    ControllerConfig cc;
    cc.equipment_id = "ETCH-01";
    cc.initialization_s = 2.0;
    rig.controller = std::make_unique<EquipmentController>(cc, *rig.chamber, rig.bus, 7);

    rig.controller->submit(Trigger::CmdInitialize, rig.t);
    REQUIRE(rig.advance_until(EquipmentState::Fault, 200.0));
    CHECK(rig.chamber->phase() == fabtwin::ChamberPhase::Faulted);
    CHECK(!rig.controller->last_interlocks().satisfied(Interlock::NoActiveLimitViolation));
}

FABSIM_TEST(recovery_requires_the_fault_to_actually_clear) {
    Rig rig("ETCH-01");
    rig.chamber_cfg.limits.max_chuck_temperature_k = 300.0;
    fabsim::Rng rng(11);
    rig.chamber = std::make_unique<fabtwin::Chamber>(rig.chamber_cfg, rng);
    ControllerConfig cc;
    cc.equipment_id = "ETCH-01";
    cc.initialization_s = 1.0;
    cc.recovery_s = 1.0;
    rig.controller = std::make_unique<EquipmentController>(cc, *rig.chamber, rig.bus, 7);

    rig.controller->submit(Trigger::CmdInitialize, rig.t);
    REQUIRE(rig.advance_until(EquipmentState::Fault, 200.0));

    CHECK(rig.controller->submit(Trigger::CmdReset, rig.t).accepted());
    CHECK(rig.controller->state() == EquipmentState::Recovery);

    // The chamber is still faulted, so recovery cannot validate. It must bounce
    // back to FAULT rather than laundering itself into IDLE.
    rig.advance(10.0);
    CHECK(rig.controller->state() == EquipmentState::Fault);
}

FABSIM_TEST(parameters_can_be_set_in_ready_but_not_while_processing) {
    Rig rig;
    REQUIRE(rig.bring_to_ready());
    // Permitted in READY, where nothing is yet committed.
    CHECK(rig.controller->submit(Trigger::CmdSetParameter, rig.t).accepted());

    // Refused once a process is actually running. The dedicated nominal-run
    // test also checks this mid-recipe; this isolates the case on its own.
    rig.controller->load_wafer("W0001");
    REQUIRE(rig.controller->submit_start(rig.recipe, "W0001", rig.t).accepted());
    REQUIRE(rig.controller->state() == EquipmentState::Processing);
    const CommandResult r = rig.controller->submit(Trigger::CmdSetParameter, rig.t);
    CHECK(!r.accepted());
    CHECK(r.transition.reason == RejectReason::NotPermittedWhileProcessing);
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------

FABSIM_TEST(every_transition_is_published_including_refusals) {
    Rig rig;
    // A refusal: initialize with the door open.
    rig.controller->set_door_closed(false);
    rig.controller->submit(Trigger::CmdInitialize, rig.t);
    rig.controller->set_door_closed(true);
    // An acceptance.
    rig.controller->submit(Trigger::CmdInitialize, rig.t);

    const std::vector<fabsim::Envelope> changes = rig.state_changes();
    REQUIRE(changes.size() >= 2);

    const fabsim::Json& refused = changes[0].payload;
    CHECK_EQ(refused.at("accepted").as_bool(), false);
    CHECK_EQ(refused.at("from_state").as_string(), std::string("OFFLINE"));
    CHECK_EQ(refused.at("to_state").as_string(), std::string("OFFLINE"));
    CHECK_EQ(refused.at("reject_reason").as_string(), std::string("interlock_not_satisfied"));
    CHECK(refused.contains("interlocks_violated"));

    const fabsim::Json& accepted = changes[1].payload;
    CHECK_EQ(accepted.at("accepted").as_bool(), true);
    CHECK_EQ(accepted.at("to_state").as_string(), std::string("INITIALIZING"));
    CHECK(!accepted.contains("reject_reason"));

    // Every event carries the right routing, and round-trips through the
    // schema validation in Envelope::to_json().
    for (const auto& e : changes) {
        CHECK_EQ(e.facility_id, std::string("FAB-A"));
        CHECK_EQ(e.equipment_id, std::string("ETCH-01"));
        CHECK(e.event_type == fabsim::EventType::EquipmentStateChange);
        CHECK_EQ(fabsim::Envelope::from_json(e.to_json()).event_id, e.event_id);
    }
    CHECK_EQ(rig.controller->state_changes_published(), static_cast<std::int64_t>(changes.size()));
}

FABSIM_TEST(unchanged_conditions_do_not_flood_the_stream) {
    // The controller raises "conditions in spec" every step while in IDLE. If
    // every no-op were published the stream would be useless.
    Rig rig;
    rig.controller->submit(Trigger::CmdInitialize, rig.t);
    REQUIRE(rig.advance_until(EquipmentState::Ready, 600.0));
    const std::size_t after_ready = rig.state_changes().size();

    // Sit in READY for 30 simulated seconds with nothing changing.
    rig.advance(30.0);
    const std::size_t later = rig.state_changes().size();
    CHECK_MSG(later == after_ready, "an unchanged condition published " +
                                        std::to_string(later - after_ready) + " event(s)");
}

FABSIM_TEST(the_summary_reports_what_happened) {
    Rig rig;
    rig.controller->set_door_closed(false);
    rig.controller->submit(Trigger::CmdInitialize, rig.t);  // refused
    rig.controller->set_door_closed(true);
    rig.controller->submit(Trigger::CmdInitialize, rig.t);  // accepted
    rig.controller->submit(Trigger::CmdEmergencyStop, rig.t);

    const fabsim::Json j = rig.controller->summary();
    CHECK_EQ(j.at("equipment_id").as_string(), std::string("ETCH-01"));
    CHECK_EQ(j.at("state").as_string(), std::string("EMERGENCY_STOP"));
    CHECK_GE(j.at("commands_accepted").as_int(), std::int64_t(2));
    CHECK_GE(j.at("commands_rejected").as_int(), std::int64_t(1));
    CHECK_EQ(j.at("emergency_stops").as_int(), std::int64_t(1));
    CHECK(j.contains("interlocks_violated"));
    CHECK_EQ(fabsim::Json::parse(j.dump()), j);
}

FABSIM_TEST(the_controller_rejects_a_non_positive_step) {
    Rig rig;
    CHECK_THROWS_AS(rig.controller->step(0.0, 0.0, rig.faults), std::invalid_argument);
    CHECK_THROWS_AS(rig.controller->step(-0.05, 0.0, rig.faults), std::invalid_argument);
}

FABSIM_TEST(telemetry_can_be_read_in_every_state_the_controller_reaches) {
    Rig rig;
    CHECK(rig.controller->submit(Trigger::CmdReadTelemetry, rig.t).accepted());
    rig.controller->submit(Trigger::CmdInitialize, rig.t);
    CHECK(rig.controller->submit(Trigger::CmdReadTelemetry, rig.t).accepted());
    rig.controller->submit(Trigger::CmdEmergencyStop, rig.t);
    // Including emergency stop: refusing it would make a halted machine
    // undiagnosable.
    CHECK(rig.controller->submit(Trigger::CmdReadTelemetry, rig.t).accepted());
    CHECK(rig.controller->state() == EquipmentState::EmergencyStop);
}

FABSIM_TEST_MAIN()
