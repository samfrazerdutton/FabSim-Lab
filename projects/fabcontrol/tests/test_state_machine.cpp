// Tests for the equipment control state machine.
//
// The important ones are exhaustive rather than illustrative. "Processing is
// unreachable without every start interlock" is checked against all 128
// interlock masks, not against two hand-picked ones, because the interesting
// failure is a guard that happens to admit one combination nobody thought to
// write a test for.

#include "fabcontrol/state_machine.hpp"

#include <set>
#include <stdexcept>
#include <string>

#include "fabsim/test_harness.hpp"

using namespace fabcontrol;
using fabsim::EquipmentState;

namespace {

constexpr std::uint32_t kAll = kAllInterlocksSatisfied;

const EquipmentState kStates[] = {
    EquipmentState::Offline, EquipmentState::Initializing, EquipmentState::Idle,
    EquipmentState::Ready,   EquipmentState::Processing,   EquipmentState::Paused,
    EquipmentState::Fault,   EquipmentState::Recovery,     EquipmentState::EmergencyStop,
};

std::uint32_t without(std::uint32_t mask, Interlock i) {
    return mask & ~(1U << static_cast<std::uint32_t>(i));
}

}  // namespace

// ---------------------------------------------------------------------------
// Enum plumbing
// ---------------------------------------------------------------------------

FABSIM_TEST(trigger_names_round_trip_and_are_unique) {
    std::set<std::string> names;
    for (std::size_t i = 0; i < kTriggerCount; ++i) {
        const auto t = static_cast<Trigger>(i);
        const std::string name = to_string(t);
        names.insert(name);
        CHECK(trigger_from_string(name) == t);
    }
    CHECK_EQ(names.size(), kTriggerCount);
    CHECK_EQ(kTriggerCount, std::size_t(18));
    CHECK_THROWS_AS(trigger_from_string("cmd.launch"), std::invalid_argument);
}

FABSIM_TEST(commands_and_conditions_are_correctly_classified) {
    int commands = 0;
    for (std::size_t i = 0; i < kTriggerCount; ++i) {
        if (is_command(static_cast<Trigger>(i))) ++commands;
    }
    CHECK_EQ(commands, 10);
    CHECK(is_command(Trigger::CmdStart));
    CHECK(is_command(Trigger::CmdSetParameter));
    CHECK(!is_command(Trigger::EvInitializeComplete));
    CHECK(!is_command(Trigger::EvRecoveryFailed));
}

FABSIM_TEST(interlock_names_are_unique) {
    std::set<std::string> names;
    for (std::uint32_t i = 0; i < kInterlockCount; ++i) {
        names.insert(to_string(static_cast<Interlock>(i)));
    }
    CHECK_EQ(names.size(), std::size_t(kInterlockCount));
    CHECK_EQ(kInterlockCount, std::size_t(7));
    CHECK_EQ(kAllInterlocksSatisfied, 0x7FU);
}

FABSIM_TEST(interlock_status_set_and_query) {
    InterlockStatus s;
    CHECK(!s.all_satisfied_now());
    CHECK_EQ(s.violated_names().size(), std::size_t(7));

    s.set(Interlock::DoorClosed, true);
    CHECK(s.satisfied(Interlock::DoorClosed));
    CHECK(!s.satisfied(Interlock::WaferPresent));
    CHECK_EQ(s.violated_names().size(), std::size_t(6));

    s.set(Interlock::DoorClosed, false);
    CHECK(!s.satisfied(Interlock::DoorClosed));

    CHECK(InterlockStatus::all_satisfied().all_satisfied_now());
    CHECK_EQ(InterlockStatus::all_satisfied().violated_names().size(), std::size_t(0));
    CHECK_EQ(InterlockStatus::none_satisfied().mask(), 0U);
    // Bits above the interlock count are discarded rather than retained.
    CHECK_EQ(InterlockStatus(0xFFFFFFFFU).mask(), kAll);
}

// ---------------------------------------------------------------------------
// Safety properties, checked exhaustively
// ---------------------------------------------------------------------------

FABSIM_TEST(processing_is_unreachable_without_every_start_interlock) {
    // The central claim of this component. Checked against all 128 masks.
    int accepted = 0;
    for (std::uint32_t mask = 0; mask <= kAll; ++mask) {
        const Transition t =
            evaluate(EquipmentState::Ready, Trigger::CmdStart, InterlockStatus(mask));
        if (t.accepted) {
            ++accepted;
            CHECK_EQ(mask, kAll);
            CHECK(t.to == EquipmentState::Processing);
        } else {
            CHECK(t.reason == RejectReason::InterlockNotSatisfied);
            CHECK(!t.interlocks_violated.empty());
            CHECK(t.to == EquipmentState::Ready);  // a refusal never moves the state
        }
    }
    // Exactly one mask -- the full set -- admits a start.
    CHECK_EQ(accepted, 1);
}

FABSIM_TEST(every_single_missing_interlock_blocks_a_start_and_is_named) {
    for (std::uint32_t i = 0; i < kInterlockCount; ++i) {
        const auto lock = static_cast<Interlock>(i);
        const Transition t = evaluate(EquipmentState::Ready, Trigger::CmdStart,
                                      InterlockStatus(without(kAll, lock)));
        CHECK_MSG(!t.accepted,
                  std::string("start was accepted with ") + to_string(lock) + " unsatisfied");
        REQUIRE(t.interlocks_violated.size() == 1);
        CHECK_EQ(t.interlocks_violated[0], std::string(to_string(lock)));
    }
}

FABSIM_TEST(resume_is_gated_exactly_as_tightly_as_start) {
    // Treating resume as safer than start is a classic and wrong
    // simplification: the chamber has been sitting with gas and a wafer in it.
    for (std::uint32_t mask = 0; mask <= kAll; ++mask) {
        const Transition start =
            evaluate(EquipmentState::Ready, Trigger::CmdStart, InterlockStatus(mask));
        const Transition resume =
            evaluate(EquipmentState::Paused, Trigger::CmdResume, InterlockStatus(mask));
        CHECK_EQ(start.accepted, resume.accepted);
        CHECK_EQ(start.interlocks_violated.size(), resume.interlocks_violated.size());
    }
}

FABSIM_TEST(processing_is_only_ever_entered_from_ready_or_paused) {
    for (EquipmentState from : kStates) {
        for (std::size_t t = 0; t < kTriggerCount; ++t) {
            for (std::uint32_t mask = 0; mask <= kAll; ++mask) {
                for (bool reset : {false, true}) {
                    const Transition tr =
                        evaluate(from, static_cast<Trigger>(t), InterlockStatus(mask), reset);
                    if (!tr.accepted) continue;
                    if (tr.to != EquipmentState::Processing) continue;
                    if (from == EquipmentState::Processing) continue;  // self-transition
                    CHECK_MSG(from == EquipmentState::Ready || from == EquipmentState::Paused,
                              std::string("reached PROCESSING from ") + fabsim::to_string(from));
                    CHECK_MSG(mask == kAll, "reached PROCESSING without every interlock");
                }
            }
        }
    }
}

FABSIM_TEST(emergency_stop_is_reachable_from_every_state_with_no_interlocks) {
    // A safety stop that could be refused because the machine happened to be
    // in an inconvenient state would not be a safety stop.
    for (EquipmentState from : kStates) {
        const Transition t =
            evaluate(from, Trigger::CmdEmergencyStop, InterlockStatus::none_satisfied());
        CHECK_MSG(t.accepted,
                  std::string("emergency stop refused from ") + fabsim::to_string(from));
        CHECK(t.to == EquipmentState::EmergencyStop);
    }
}

FABSIM_TEST(emergency_stop_cannot_be_cleared_by_software_alone) {
    // The whole point of the state.
    const Transition refused =
        evaluate(EquipmentState::EmergencyStop, Trigger::CmdClearEmergencyStop,
                 InterlockStatus::all_satisfied(), false);
    CHECK(!refused.accepted);
    CHECK(refused.reason == RejectReason::PhysicalResetRequired);
    CHECK(refused.to == EquipmentState::EmergencyStop);

    // Even with no interlocks satisfied at all, a physical reset clears it:
    // the operator at the machine has the final say.
    const Transition allowed =
        evaluate(EquipmentState::EmergencyStop, Trigger::CmdClearEmergencyStop,
                 InterlockStatus::none_satisfied(), true);
    CHECK(allowed.accepted);
    CHECK(allowed.to == EquipmentState::Offline);
}

FABSIM_TEST(nothing_but_clear_and_telemetry_works_in_emergency_stop) {
    for (std::size_t i = 0; i < kTriggerCount; ++i) {
        const auto trigger = static_cast<Trigger>(i);
        const Transition t = evaluate(EquipmentState::EmergencyStop, trigger,
                                      InterlockStatus::all_satisfied(), false);
        if (trigger == Trigger::CmdEmergencyStop || trigger == Trigger::CmdReadTelemetry) {
            CHECK(t.accepted);
        } else if (trigger == Trigger::CmdClearEmergencyStop) {
            CHECK(!t.accepted);
            CHECK(t.reason == RejectReason::PhysicalResetRequired);
        } else {
            CHECK_MSG(!t.accepted,
                      std::string(to_string(trigger)) + " was accepted in EMERGENCY_STOP");
            CHECK(t.reason == RejectReason::InvalidForState);
        }
    }
}

FABSIM_TEST(a_fault_cannot_be_started_out_of_however_good_the_interlocks) {
    for (bool reset : {false, true}) {
        const Transition t = evaluate(EquipmentState::Fault, Trigger::CmdStart,
                                      InterlockStatus::all_satisfied(), reset);
        CHECK(!t.accepted);
        // Refused as invalid, not as an interlock failure: a faulted machine
        // must be reset and revalidated, and reporting an interlock failure
        // would invite retrying the start.
        CHECK(t.reason == RejectReason::InvalidForState);
    }
}

FABSIM_TEST(recovery_cannot_launder_a_fault_back_into_idle) {
    // Without a guard on EvRecoveryValidated, RECOVERY would be a way to
    // return to IDLE while a limit was still violated.
    const std::uint32_t still_violated = without(kAll, Interlock::NoActiveLimitViolation);
    const Transition t = evaluate(EquipmentState::Recovery, Trigger::EvRecoveryValidated,
                                  InterlockStatus(still_violated));
    CHECK(!t.accepted);
    CHECK(t.reason == RejectReason::InterlockNotSatisfied);
    CHECK(t.to == EquipmentState::Recovery);

    const Transition ok = evaluate(EquipmentState::Recovery, Trigger::EvRecoveryValidated,
                                   InterlockStatus::all_satisfied());
    CHECK(ok.accepted);
    CHECK(ok.to == EquipmentState::Idle);
}

FABSIM_TEST(parameters_cannot_be_changed_while_processing_or_paused) {
    for (EquipmentState from : {EquipmentState::Processing, EquipmentState::Paused}) {
        const Transition t =
            evaluate(from, Trigger::CmdSetParameter, InterlockStatus::all_satisfied(), true);
        CHECK(!t.accepted);
        // Its own reason, so the refusal is not confused with an interlock
        // failure that a retry might clear.
        CHECK(t.reason == RejectReason::NotPermittedWhileProcessing);
    }
    for (EquipmentState from : {EquipmentState::Idle, EquipmentState::Ready}) {
        const Transition t =
            evaluate(from, Trigger::CmdSetParameter, InterlockStatus::all_satisfied());
        CHECK(t.accepted);
        CHECK(t.state_unchanged);
    }
}

FABSIM_TEST(telemetry_is_readable_in_every_state_and_changes_nothing) {
    for (EquipmentState from : kStates) {
        const Transition t =
            evaluate(from, Trigger::CmdReadTelemetry, InterlockStatus::none_satisfied());
        CHECK(t.accepted);
        CHECK(t.to == from);
        CHECK(t.state_unchanged);
    }
}

FABSIM_TEST(a_rejected_transition_never_moves_the_state) {
    // Checked over the entire relation: 9 * 18 * 128 * 2 cases.
    std::int64_t checked = 0;
    for (bool reset : {false, true}) {
        for (EquipmentState from : kStates) {
            for (std::size_t i = 0; i < kTriggerCount; ++i) {
                for (std::uint32_t mask = 0; mask <= kAll; ++mask) {
                    const Transition t =
                        evaluate(from, static_cast<Trigger>(i), InterlockStatus(mask), reset);
                    ++checked;
                    if (t.accepted) {
                        CHECK(t.reason == RejectReason::None);
                        CHECK(t.interlocks_violated.empty());
                    } else {
                        CHECK(t.to == t.from);
                        CHECK(t.reason != RejectReason::None);
                    }
                }
            }
        }
    }
    CHECK_EQ(checked, std::int64_t(9) * 18 * 128 * 2);
}

FABSIM_TEST(the_relation_is_total_and_deterministic) {
    // Every triple has exactly one outcome, evaluate() never throws, and
    // calling it twice gives the same answer.
    for (EquipmentState from : kStates) {
        for (std::size_t i = 0; i < kTriggerCount; ++i) {
            for (std::uint32_t mask = 0; mask <= kAll; mask += 7) {  // sample for speed
                const Transition a = evaluate(from, static_cast<Trigger>(i), InterlockStatus(mask));
                const Transition b = evaluate(from, static_cast<Trigger>(i), InterlockStatus(mask));
                CHECK(a.accepted == b.accepted);
                CHECK(a.to == b.to);
                CHECK(a.reason == b.reason);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// The happy path and the stateful wrapper
// ---------------------------------------------------------------------------

FABSIM_TEST(the_nominal_sequence_reaches_processing_and_returns_to_idle) {
    StateMachine m;
    const auto all = InterlockStatus::all_satisfied();
    CHECK(m.state() == EquipmentState::Offline);

    CHECK(m.apply(Trigger::CmdInitialize, all).accepted);
    CHECK(m.state() == EquipmentState::Initializing);
    CHECK(m.apply(Trigger::EvInitializeComplete, all).accepted);
    CHECK(m.state() == EquipmentState::Idle);
    CHECK(m.apply(Trigger::EvConditionsInSpec, all).accepted);
    CHECK(m.state() == EquipmentState::Ready);
    CHECK(m.apply(Trigger::CmdStart, all).accepted);
    CHECK(m.state() == EquipmentState::Processing);
    CHECK(m.apply(Trigger::EvRecipeComplete, all).accepted);
    CHECK(m.state() == EquipmentState::Idle);

    CHECK_EQ(m.accepted_count(), std::int64_t(5));
    CHECK_EQ(m.rejected_count(), std::int64_t(0));
    CHECK_EQ(m.emergency_stop_count(), std::int64_t(0));
    CHECK_EQ(m.history().size(), std::size_t(5));
}

FABSIM_TEST(pause_and_resume_round_trip) {
    StateMachine m(EquipmentState::Processing);
    const auto all = InterlockStatus::all_satisfied();
    CHECK(m.apply(Trigger::CmdPause, all).accepted);
    CHECK(m.state() == EquipmentState::Paused);
    CHECK(m.apply(Trigger::CmdResume, all).accepted);
    CHECK(m.state() == EquipmentState::Processing);
}

FABSIM_TEST(the_full_fault_recovery_cycle) {
    StateMachine m(EquipmentState::Processing);
    const auto all = InterlockStatus::all_satisfied();
    const std::uint32_t violated = without(kAll, Interlock::NoActiveLimitViolation);

    CHECK(m.apply(Trigger::EvLimitViolated, InterlockStatus(violated)).accepted);
    CHECK(m.state() == EquipmentState::Fault);
    CHECK(m.apply(Trigger::CmdReset, InterlockStatus(violated)).accepted);
    CHECK(m.state() == EquipmentState::Recovery);
    // Still violated: recovery is refused and the machine stays in RECOVERY.
    CHECK(!m.apply(Trigger::EvRecoveryValidated, InterlockStatus(violated)).accepted);
    CHECK(m.state() == EquipmentState::Recovery);
    // Cleared: recovery completes.
    CHECK(m.apply(Trigger::EvRecoveryValidated, all).accepted);
    CHECK(m.state() == EquipmentState::Idle);
    CHECK_EQ(m.rejected_count(), std::int64_t(1));
}

FABSIM_TEST(emergency_stop_from_processing_then_clear_then_reinitialize) {
    StateMachine m(EquipmentState::Processing);
    const auto all = InterlockStatus::all_satisfied();

    CHECK(m.apply(Trigger::CmdEmergencyStop, all).accepted);
    CHECK(m.state() == EquipmentState::EmergencyStop);
    CHECK(m.emergency_stop_latched());
    CHECK_EQ(m.emergency_stop_count(), std::int64_t(1));

    // Software alone cannot clear it.
    CHECK(!m.apply(Trigger::CmdClearEmergencyStop, all, false).accepted);
    CHECK(m.state() == EquipmentState::EmergencyStop);

    // With a physical reset it clears, to OFFLINE -- not back to PROCESSING.
    CHECK(m.apply(Trigger::CmdClearEmergencyStop, all, true).accepted);
    CHECK(m.state() == EquipmentState::Offline);
    CHECK(!m.emergency_stop_latched());

    // And the machine must be initialized again before it can do anything.
    CHECK(m.apply(Trigger::CmdInitialize, all).accepted);
    CHECK(m.state() == EquipmentState::Initializing);
}

FABSIM_TEST(a_second_emergency_stop_is_not_double_counted) {
    StateMachine m(EquipmentState::Idle);
    const auto all = InterlockStatus::all_satisfied();
    m.apply(Trigger::CmdEmergencyStop, all);
    m.apply(Trigger::CmdEmergencyStop, all);
    CHECK_EQ(m.emergency_stop_count(), std::int64_t(1));
    CHECK(m.state() == EquipmentState::EmergencyStop);
}

FABSIM_TEST(repeated_initialization_is_idempotent_not_an_error) {
    // A host retrying a command it is not sure landed must not be punished.
    StateMachine m;
    const auto all = InterlockStatus::all_satisfied();
    CHECK(m.apply(Trigger::CmdInitialize, all).accepted);
    const Transition again = m.apply(Trigger::CmdInitialize, all);
    CHECK(again.accepted);
    CHECK(again.state_unchanged);
    CHECK(m.state() == EquipmentState::Initializing);
}

FABSIM_TEST(initialization_is_refused_with_the_door_open_or_estop_latched) {
    const std::uint32_t door_open = without(kAll, Interlock::DoorClosed);
    const Transition t1 =
        evaluate(EquipmentState::Offline, Trigger::CmdInitialize, InterlockStatus(door_open));
    CHECK(!t1.accepted);
    CHECK(t1.reason == RejectReason::InterlockNotSatisfied);

    const std::uint32_t estop = without(kAll, Interlock::EmergencyStopClear);
    const Transition t2 =
        evaluate(EquipmentState::Offline, Trigger::CmdInitialize, InterlockStatus(estop));
    CHECK(!t2.accepted);
}

FABSIM_TEST(idle_to_ready_requires_the_condition_interlocks_but_not_a_wafer) {
    // A chamber can be READY with no wafer in it; it just cannot start.
    const std::uint32_t no_wafer = without(kAll, Interlock::WaferPresent);
    const Transition t =
        evaluate(EquipmentState::Idle, Trigger::EvConditionsInSpec, InterlockStatus(no_wafer));
    CHECK(t.accepted);
    CHECK(t.to == EquipmentState::Ready);

    const Transition start =
        evaluate(EquipmentState::Ready, Trigger::CmdStart, InterlockStatus(no_wafer));
    CHECK(!start.accepted);
    REQUIRE(start.interlocks_violated.size() == 1);
    CHECK_EQ(start.interlocks_violated[0], std::string("wafer_present"));
}

FABSIM_TEST(conditions_leaving_spec_during_processing_is_a_fault_not_a_return_to_idle) {
    // Material is already committed, so this is not a quiet step back.
    const Transition t = evaluate(EquipmentState::Processing, Trigger::EvConditionsOutOfSpec,
                                  InterlockStatus::all_satisfied());
    CHECK(t.accepted);
    CHECK(t.to == EquipmentState::Fault);

    // From READY, the same condition is a harmless step back to IDLE.
    const Transition ready = evaluate(EquipmentState::Ready, Trigger::EvConditionsOutOfSpec,
                                      InterlockStatus::all_satisfied());
    CHECK(ready.accepted);
    CHECK(ready.to == EquipmentState::Idle);
}

FABSIM_TEST(a_start_from_idle_is_invalid_rather_than_an_interlock_failure) {
    // The machine has not asserted that conditions are in spec, so there is
    // nothing to check yet. Reporting an interlock failure would be misleading.
    const Transition t =
        evaluate(EquipmentState::Idle, Trigger::CmdStart, InterlockStatus::all_satisfied());
    CHECK(!t.accepted);
    CHECK(t.reason == RejectReason::InvalidForState);
    CHECK(t.interlocks_violated.empty());
}

// ---------------------------------------------------------------------------
// Event payloads and the enumeration
// ---------------------------------------------------------------------------

FABSIM_TEST(transitions_convert_to_schema_conformant_payloads) {
    const Transition accepted =
        evaluate(EquipmentState::Ready, Trigger::CmdStart, InterlockStatus::all_satisfied());
    // to_json() inside to_payload() validates against the shared schema, so a
    // successful call is the conformance check.
    const fabsim::Json a = accepted.to_payload();
    CHECK_EQ(a.at("from_state").as_string(), std::string("READY"));
    CHECK_EQ(a.at("to_state").as_string(), std::string("PROCESSING"));
    CHECK_EQ(a.at("trigger").as_string(), std::string("cmd.start"));
    CHECK_EQ(a.at("accepted").as_bool(), true);
    CHECK(!a.contains("reject_reason"));

    const Transition refused =
        evaluate(EquipmentState::Ready, Trigger::CmdStart, InterlockStatus::none_satisfied());
    const fabsim::Json r = refused.to_payload();
    CHECK_EQ(r.at("from_state").as_string(), std::string("READY"));
    CHECK_EQ(r.at("to_state").as_string(), std::string("READY"));
    CHECK_EQ(r.at("accepted").as_bool(), false);
    CHECK_EQ(r.at("reject_reason").as_string(), std::string("interlock_not_satisfied"));
    CHECK_EQ(r.at("interlocks_violated").size(), std::size_t(7));
}

FABSIM_TEST(the_enumeration_has_the_expected_shape) {
    const std::vector<Transition> all = enumerate_all(false);
    CHECK_EQ(all.size(), std::size_t(9) * 18 * 128);

    const fabsim::Json j = enumerate_all_json();
    CHECK_EQ(j.at("format").as_string(), std::string("fabcontrol.transition_enumeration"));
    CHECK_EQ(j.at("format_version").as_int(), 1);
    CHECK_EQ(j.at("state_count").as_int(), 9);
    CHECK_EQ(j.at("trigger_count").as_int(), 18);
    CHECK_EQ(j.at("interlock_count").as_int(), 7);
    CHECK_EQ(j.at("states").size(), std::size_t(9));
    CHECK_EQ(j.at("triggers").size(), std::size_t(18));
    CHECK_EQ(j.at("interlocks").size(), std::size_t(7));
    // Both physical-reset positions, because the reset argument is part of the
    // relation and an oracle checking only one half would miss the
    // emergency-stop rule entirely.
    CHECK_EQ(j.at("entries").size(), std::size_t(9) * 18 * 128 * 2);
    // Reparseable, so the differential comparison has something well-formed.
    CHECK_EQ(fabsim::Json::parse(j.dump()), j);
}

FABSIM_TEST(the_enumeration_is_stable_across_calls) {
    // The differential test compares two files; if the enumeration were not
    // stable, the comparison would be meaningless.
    CHECK_EQ(enumerate_all_json().dump(), enumerate_all_json().dump());
}

FABSIM_TEST_MAIN()
