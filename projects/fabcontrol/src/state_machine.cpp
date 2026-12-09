#include "fabcontrol/state_machine.hpp"

#include <array>
#include <stdexcept>

namespace fabcontrol {
namespace {

[[noreturn]] void bad_arg(const std::string& msg) {
    throw std::invalid_argument("fabcontrol/state_machine: " + msg);
}

// The nine states in a fixed order. enumerate_all() walks this, so the order is
// part of the exchange format the Rust oracle also uses.
constexpr std::array<EquipmentState, kStateCount> kStates = {
    EquipmentState::Offline, EquipmentState::Initializing, EquipmentState::Idle,
    EquipmentState::Ready,   EquipmentState::Processing,   EquipmentState::Paused,
    EquipmentState::Fault,   EquipmentState::Recovery,     EquipmentState::EmergencyStop,
};

// Interlocks required to begin or resume processing. Not all seven: a wafer
// does not have to be present to *initialize*, and requiring
// InitializationComplete to clear an emergency stop would deadlock the machine.
// Which interlocks gate which transition is the substance of the safety logic,
// so it is written once, here, and nowhere else.
constexpr std::uint32_t bit(Interlock i) {
    return 1U << static_cast<std::uint32_t>(i);
}

constexpr std::uint32_t kStartRequires =
    bit(Interlock::InitializationComplete) | bit(Interlock::PressureWithinWindow) |
    bit(Interlock::TemperatureWithinWindow) | bit(Interlock::NoActiveLimitViolation) |
    bit(Interlock::WaferPresent) | bit(Interlock::DoorClosed) | bit(Interlock::EmergencyStopClear);

// Resuming a paused process requires the same conditions as starting one.
// Treating resume as "less dangerous than start" is a classic and wrong
// simplification: the chamber has been sitting with gas and a wafer in it.
constexpr std::uint32_t kResumeRequires = kStartRequires;

// Initialization needs the equipment not to be in emergency stop and the door
// closed. It cannot require InitializationComplete, since that is what it
// produces.
constexpr std::uint32_t kInitializeRequires =
    bit(Interlock::DoorClosed) | bit(Interlock::EmergencyStopClear);

// Leaving IDLE for READY asserts that conditions are in spec, so the guard
// checks the condition interlocks but not wafer presence.
constexpr std::uint32_t kReadyRequires =
    bit(Interlock::InitializationComplete) | bit(Interlock::PressureWithinWindow) |
    bit(Interlock::TemperatureWithinWindow) | bit(Interlock::NoActiveLimitViolation) |
    bit(Interlock::EmergencyStopClear);

// Recovery may only be validated once nothing is still violated.
constexpr std::uint32_t kRecoveryRequires = bit(Interlock::NoActiveLimitViolation) |
                                            bit(Interlock::DoorClosed) |
                                            bit(Interlock::EmergencyStopClear);

// Builds an accepted state change.
Transition accept(EquipmentState from, EquipmentState to, Trigger trigger) {
    Transition t;
    t.from = from;
    t.to = to;
    t.trigger = trigger;
    t.accepted = true;
    t.reason = RejectReason::None;
    t.state_unchanged = (from == to);
    return t;
}

// Builds a rejection. The state does not move.
Transition reject(EquipmentState from, Trigger trigger, RejectReason reason,
                  std::vector<std::string> violated = {}) {
    Transition t;
    t.from = from;
    t.to = from;
    t.trigger = trigger;
    t.accepted = false;
    t.reason = reason;
    t.interlocks_violated = std::move(violated);
    t.state_unchanged = false;
    return t;
}

// Applies an interlock guard. Returns an accepted transition to `to` when every
// required interlock is satisfied, and a rejection naming the unsatisfied ones
// otherwise.
//
// This is the only path to a guarded transition. There is deliberately no
// variant that takes a bypass flag.
Transition guarded(EquipmentState from, EquipmentState to, Trigger trigger, std::uint32_t required,
                   InterlockStatus interlocks) {
    const std::uint32_t missing = required & ~interlocks.mask();
    if (missing == 0U) return accept(from, to, trigger);

    std::vector<std::string> violated;
    for (std::uint32_t i = 0; i < kInterlockCount; ++i) {
        if ((missing & (1U << i)) != 0U) {
            violated.emplace_back(to_string(static_cast<Interlock>(i)));
        }
    }
    return reject(from, trigger, RejectReason::InterlockNotSatisfied, std::move(violated));
}

}  // namespace

const char* to_string(Trigger t) {
    switch (t) {
        case Trigger::CmdInitialize: return "cmd.initialize";
        case Trigger::CmdStart: return "cmd.start";
        case Trigger::CmdPause: return "cmd.pause";
        case Trigger::CmdResume: return "cmd.resume";
        case Trigger::CmdStop: return "cmd.stop";
        case Trigger::CmdReset: return "cmd.reset";
        case Trigger::CmdEmergencyStop: return "cmd.emergency_stop";
        case Trigger::CmdClearEmergencyStop: return "cmd.clear_emergency_stop";
        case Trigger::CmdReadTelemetry: return "cmd.read_telemetry";
        case Trigger::CmdSetParameter: return "cmd.set_parameter";
        case Trigger::EvInitializeComplete: return "ev.initialize_complete";
        case Trigger::EvInitializeFailed: return "ev.initialize_failed";
        case Trigger::EvConditionsInSpec: return "ev.conditions_in_spec";
        case Trigger::EvConditionsOutOfSpec: return "ev.conditions_out_of_spec";
        case Trigger::EvRecipeComplete: return "ev.recipe_complete";
        case Trigger::EvLimitViolated: return "ev.limit_violated";
        case Trigger::EvRecoveryValidated: return "ev.recovery_validated";
        case Trigger::EvRecoveryFailed: return "ev.recovery_failed";
        case Trigger::kTriggerCount: break;
    }
    bad_arg("unknown Trigger value");
}

Trigger trigger_from_string(const std::string& s) {
    for (std::size_t i = 0; i < kTriggerCount; ++i) {
        const auto t = static_cast<Trigger>(i);
        if (s == to_string(t)) return t;
    }
    bad_arg("unknown trigger '" + s + "'");
}

bool is_command(Trigger t) {
    return static_cast<std::size_t>(t) <= static_cast<std::size_t>(Trigger::CmdSetParameter);
}

const char* to_string(Interlock i) {
    switch (i) {
        case Interlock::InitializationComplete: return "initialization_complete";
        case Interlock::PressureWithinWindow: return "pressure_within_window";
        case Interlock::TemperatureWithinWindow: return "temperature_within_window";
        case Interlock::NoActiveLimitViolation: return "no_active_limit_violation";
        case Interlock::WaferPresent: return "wafer_present";
        case Interlock::DoorClosed: return "door_closed";
        case Interlock::EmergencyStopClear: return "emergency_stop_clear";
        case Interlock::kInterlockCount: break;
    }
    bad_arg("unknown Interlock value");
}

const char* to_string(RejectReason r) {
    switch (r) {
        case RejectReason::None: return "none";
        case RejectReason::InvalidForState: return "invalid_for_state";
        case RejectReason::InterlockNotSatisfied: return "interlock_not_satisfied";
        case RejectReason::PhysicalResetRequired: return "physical_reset_required";
        case RejectReason::NotPermittedWhileProcessing: return "not_permitted_while_processing";
    }
    bad_arg("unknown RejectReason value");
}

std::vector<std::string> InterlockStatus::violated_names() const {
    std::vector<std::string> out;
    for (std::uint32_t i = 0; i < kInterlockCount; ++i) {
        if ((mask_ & (1U << i)) == 0U) out.emplace_back(to_string(static_cast<Interlock>(i)));
    }
    return out;
}

fabsim::Json Transition::to_payload() const {
    fabsim::StateChangePayload p;
    p.from_state = from;
    p.to_state = accepted ? to : from;
    p.trigger = to_string(trigger);
    p.accepted = accepted;
    if (!accepted) {
        // The shared schema requires a rejected change to carry a reason, and
        // its to_json() enforces that -- so a reason is never omitted by
        // accident.
        p.reject_reason = to_string(reason);
        p.interlocks_violated = interlocks_violated;
    }
    return p.to_json();
}

// ---------------------------------------------------------------------------
// The transition relation
//
// Written as a switch over the state and then over the trigger, with no
// `default` label anywhere. Compiled with -Wswitch promoted to an error, which
// means adding a state or a trigger breaks the build until every interaction
// with it has been considered. That is the C++ equivalent of an exhaustive
// Rust match, and it is why this file can be trusted to be total.
// ---------------------------------------------------------------------------

Transition evaluate(EquipmentState from, Trigger trigger, InterlockStatus interlocks,
                    bool physical_reset_asserted) {
    // Emergency stop first, and from every state. A safety stop that could be
    // refused because the machine happened to be in an inconvenient state
    // would not be a safety stop.
    if (trigger == Trigger::CmdEmergencyStop) {
        return accept(from, EquipmentState::EmergencyStop, trigger);
    }

    // Reading telemetry is permitted in every state, including emergency stop
    // -- it changes nothing, and refusing it would make a faulted machine
    // undiagnosable.
    if (trigger == Trigger::CmdReadTelemetry) {
        return accept(from, from, trigger);
    }

    switch (from) {
        case EquipmentState::Offline:
            switch (trigger) {
                case Trigger::CmdInitialize:
                    return guarded(from, EquipmentState::Initializing, trigger, kInitializeRequires,
                                   interlocks);
                case Trigger::EvLimitViolated: return accept(from, EquipmentState::Fault, trigger);
                case Trigger::CmdStart:
                case Trigger::CmdPause:
                case Trigger::CmdResume:
                case Trigger::CmdStop:
                case Trigger::CmdReset:
                case Trigger::CmdClearEmergencyStop:
                case Trigger::CmdSetParameter:
                case Trigger::EvInitializeComplete:
                case Trigger::EvInitializeFailed:
                case Trigger::EvConditionsInSpec:
                case Trigger::EvConditionsOutOfSpec:
                case Trigger::EvRecipeComplete:
                case Trigger::EvRecoveryValidated:
                case Trigger::EvRecoveryFailed:
                    return reject(from, trigger, RejectReason::InvalidForState);
                case Trigger::CmdEmergencyStop:
                case Trigger::CmdReadTelemetry:
                case Trigger::kTriggerCount: break;  // handled above
            }
            break;

        case EquipmentState::Initializing:
            switch (trigger) {
                case Trigger::EvInitializeComplete:
                    return accept(from, EquipmentState::Idle, trigger);
                // Two distinct real-world events, one identical consequence:
                // either way initialization did not succeed.
                case Trigger::EvInitializeFailed:
                case Trigger::EvLimitViolated: return accept(from, EquipmentState::Fault, trigger);
                case Trigger::CmdStop:
                    // Abandoning initialization returns the equipment offline.
                    return accept(from, EquipmentState::Offline, trigger);
                // Re-initializing while already initializing is accepted as a
                // no-op rather than rejected: a host retrying a command it is
                // not sure landed must not be punished for it (idempotence).
                case Trigger::CmdInitialize: return accept(from, from, trigger);
                case Trigger::CmdStart:
                case Trigger::CmdPause:
                case Trigger::CmdResume:
                case Trigger::CmdReset:
                case Trigger::CmdClearEmergencyStop:
                case Trigger::CmdSetParameter:
                case Trigger::EvConditionsInSpec:
                case Trigger::EvConditionsOutOfSpec:
                case Trigger::EvRecipeComplete:
                case Trigger::EvRecoveryValidated:
                case Trigger::EvRecoveryFailed:
                    return reject(from, trigger, RejectReason::InvalidForState);
                case Trigger::CmdEmergencyStop:
                case Trigger::CmdReadTelemetry:
                case Trigger::kTriggerCount: break;
            }
            break;

        case EquipmentState::Idle:
            switch (trigger) {
                case Trigger::EvConditionsInSpec:
                    return guarded(from, EquipmentState::Ready, trigger, kReadyRequires,
                                   interlocks);
                case Trigger::EvLimitViolated: return accept(from, EquipmentState::Fault, trigger);
                case Trigger::CmdSetParameter: return accept(from, from, trigger);
                case Trigger::CmdInitialize:
                    // Already initialized; re-running it is permitted and
                    // returns to INITIALIZING.
                    return guarded(from, EquipmentState::Initializing, trigger, kInitializeRequires,
                                   interlocks);
                case Trigger::CmdStop:
                    return accept(from, from, trigger);  // already stopped
                // A start command from IDLE is refused as invalid rather than
                // as an interlock failure: the machine has not asserted that
                // its conditions are in spec, so there is nothing to check yet.
                case Trigger::CmdStart:
                case Trigger::CmdPause:
                case Trigger::CmdResume:
                case Trigger::CmdReset:
                case Trigger::CmdClearEmergencyStop:
                case Trigger::EvInitializeComplete:
                case Trigger::EvInitializeFailed:
                case Trigger::EvConditionsOutOfSpec:
                case Trigger::EvRecipeComplete:
                case Trigger::EvRecoveryValidated:
                case Trigger::EvRecoveryFailed:
                    return reject(from, trigger, RejectReason::InvalidForState);
                case Trigger::CmdEmergencyStop:
                case Trigger::CmdReadTelemetry:
                case Trigger::kTriggerCount: break;
            }
            break;

        case EquipmentState::Ready:
            switch (trigger) {
                case Trigger::CmdStart:
                    return guarded(from, EquipmentState::Processing, trigger, kStartRequires,
                                   interlocks);
                case Trigger::EvConditionsOutOfSpec:
                    return accept(from, EquipmentState::Idle, trigger);
                case Trigger::EvLimitViolated: return accept(from, EquipmentState::Fault, trigger);
                case Trigger::CmdStop: return accept(from, EquipmentState::Idle, trigger);
                case Trigger::CmdSetParameter:
                case Trigger::EvConditionsInSpec:
                    return accept(from, from, trigger);  // still in spec
                case Trigger::CmdInitialize:
                case Trigger::CmdPause:
                case Trigger::CmdResume:
                case Trigger::CmdReset:
                case Trigger::CmdClearEmergencyStop:
                case Trigger::EvInitializeComplete:
                case Trigger::EvInitializeFailed:
                case Trigger::EvRecipeComplete:
                case Trigger::EvRecoveryValidated:
                case Trigger::EvRecoveryFailed:
                    return reject(from, trigger, RejectReason::InvalidForState);
                case Trigger::CmdEmergencyStop:
                case Trigger::CmdReadTelemetry:
                case Trigger::kTriggerCount: break;
            }
            break;

        case EquipmentState::Processing:
            switch (trigger) {
                case Trigger::CmdPause: return accept(from, EquipmentState::Paused, trigger);
                // A normal completion and an operator-requested stop land in
                // the same place: the process is over either way.
                case Trigger::CmdStop:
                case Trigger::EvRecipeComplete: return accept(from, EquipmentState::Idle, trigger);
                case Trigger::EvLimitViolated: return accept(from, EquipmentState::Fault, trigger);
                case Trigger::CmdSetParameter:
                    // Changing a process parameter mid-recipe is refused, and
                    // with its own reason so the refusal is not confused with
                    // an interlock failure.
                    return reject(from, trigger, RejectReason::NotPermittedWhileProcessing);
                case Trigger::CmdStart: return accept(from, from, trigger);  // already processing
                case Trigger::EvConditionsOutOfSpec:
                    // Conditions leaving spec during a recipe is a fault, not a
                    // quiet return to IDLE: material is already committed.
                    return accept(from, EquipmentState::Fault, trigger);
                case Trigger::CmdInitialize:
                case Trigger::CmdResume:
                case Trigger::CmdReset:
                case Trigger::CmdClearEmergencyStop:
                case Trigger::EvInitializeComplete:
                case Trigger::EvInitializeFailed:
                case Trigger::EvConditionsInSpec:
                case Trigger::EvRecoveryValidated:
                case Trigger::EvRecoveryFailed:
                    return reject(from, trigger, RejectReason::InvalidForState);
                case Trigger::CmdEmergencyStop:
                case Trigger::CmdReadTelemetry:
                case Trigger::kTriggerCount: break;
            }
            break;

        case EquipmentState::Paused:
            switch (trigger) {
                case Trigger::CmdResume:
                    return guarded(from, EquipmentState::Processing, trigger, kResumeRequires,
                                   interlocks);
                case Trigger::CmdStop: return accept(from, EquipmentState::Idle, trigger);
                case Trigger::EvLimitViolated:
                case Trigger::EvConditionsOutOfSpec:
                    return accept(from, EquipmentState::Fault, trigger);
                case Trigger::CmdPause: return accept(from, from, trigger);  // already paused
                case Trigger::CmdSetParameter:
                    return reject(from, trigger, RejectReason::NotPermittedWhileProcessing);
                case Trigger::CmdInitialize:
                case Trigger::CmdStart:
                case Trigger::CmdReset:
                case Trigger::CmdClearEmergencyStop:
                case Trigger::EvInitializeComplete:
                case Trigger::EvInitializeFailed:
                case Trigger::EvConditionsInSpec:
                case Trigger::EvRecipeComplete:
                case Trigger::EvRecoveryValidated:
                case Trigger::EvRecoveryFailed:
                    return reject(from, trigger, RejectReason::InvalidForState);
                case Trigger::CmdEmergencyStop:
                case Trigger::CmdReadTelemetry:
                case Trigger::kTriggerCount: break;
            }
            break;

        case EquipmentState::Fault:
            switch (trigger) {
                case Trigger::CmdReset: return accept(from, EquipmentState::Recovery, trigger);
                case Trigger::EvLimitViolated:
                case Trigger::CmdStop:
                    return accept(from, from, trigger);  // already faulted
                // Nothing else works from FAULT. In particular a start command
                // is refused as invalid: a faulted machine must be reset and
                // revalidated, and letting a start attempt be reported as an
                // interlock failure would invite retrying it.
                case Trigger::CmdInitialize:
                case Trigger::CmdStart:
                case Trigger::CmdPause:
                case Trigger::CmdResume:
                case Trigger::CmdClearEmergencyStop:
                case Trigger::CmdSetParameter:
                case Trigger::EvInitializeComplete:
                case Trigger::EvInitializeFailed:
                case Trigger::EvConditionsInSpec:
                case Trigger::EvConditionsOutOfSpec:
                case Trigger::EvRecipeComplete:
                case Trigger::EvRecoveryValidated:
                case Trigger::EvRecoveryFailed:
                    return reject(from, trigger, RejectReason::InvalidForState);
                case Trigger::CmdEmergencyStop:
                case Trigger::CmdReadTelemetry:
                case Trigger::kTriggerCount: break;
            }
            break;

        case EquipmentState::Recovery:
            switch (trigger) {
                case Trigger::EvRecoveryValidated:
                    // Recovery completes only if nothing is still violated.
                    // Without this guard, RECOVERY would be a way to launder a
                    // fault back into IDLE.
                    return guarded(from, EquipmentState::Idle, trigger, kRecoveryRequires,
                                   interlocks);
                case Trigger::EvRecoveryFailed:
                case Trigger::EvLimitViolated: return accept(from, EquipmentState::Fault, trigger);
                case Trigger::CmdReset:
                    return accept(from, from, trigger);  // recovery already running
                case Trigger::CmdInitialize:
                case Trigger::CmdStart:
                case Trigger::CmdPause:
                case Trigger::CmdResume:
                case Trigger::CmdStop:
                case Trigger::CmdClearEmergencyStop:
                case Trigger::CmdSetParameter:
                case Trigger::EvInitializeComplete:
                case Trigger::EvInitializeFailed:
                case Trigger::EvConditionsInSpec:
                case Trigger::EvConditionsOutOfSpec:
                case Trigger::EvRecipeComplete:
                    return reject(from, trigger, RejectReason::InvalidForState);
                case Trigger::CmdEmergencyStop:
                case Trigger::CmdReadTelemetry:
                case Trigger::kTriggerCount: break;
            }
            break;

        case EquipmentState::EmergencyStop:
            switch (trigger) {
                case Trigger::CmdClearEmergencyStop:
                    // The only way out, and it requires a physical reset that a
                    // command cannot assert. This is the whole point of the
                    // state: software alone must not be able to clear it.
                    if (!physical_reset_asserted) {
                        return reject(from, trigger, RejectReason::PhysicalResetRequired);
                    }
                    return accept(from, EquipmentState::Offline, trigger);
                case Trigger::CmdInitialize:
                case Trigger::CmdStart:
                case Trigger::CmdPause:
                case Trigger::CmdResume:
                case Trigger::CmdStop:
                case Trigger::CmdReset:
                case Trigger::CmdSetParameter:
                case Trigger::EvInitializeComplete:
                case Trigger::EvInitializeFailed:
                case Trigger::EvConditionsInSpec:
                case Trigger::EvConditionsOutOfSpec:
                case Trigger::EvRecipeComplete:
                case Trigger::EvLimitViolated:
                case Trigger::EvRecoveryValidated:
                case Trigger::EvRecoveryFailed:
                    return reject(from, trigger, RejectReason::InvalidForState);
                case Trigger::CmdEmergencyStop:
                case Trigger::CmdReadTelemetry:
                case Trigger::kTriggerCount: break;
            }
            break;
    }

    // Unreachable: every (state, trigger) pair above either returns or is one
    // of the two triggers handled before the switch. Reaching here means the
    // relation has a hole, which is a programming error rather than bad input.
    bad_arg(std::string("the transition relation has no entry for state ") +
            fabsim::to_string(from) + " and trigger " + to_string(trigger) +
            "; this is a bug in evaluate(), not invalid input");
}

std::vector<Transition> enumerate_all(bool physical_reset_asserted) {
    std::vector<Transition> out;
    out.reserve(kStateCount * kTriggerCount * (1U << kInterlockCount));
    for (EquipmentState state : kStates) {
        for (std::size_t t = 0; t < kTriggerCount; ++t) {
            for (std::uint32_t mask = 0; mask <= kAllInterlocksSatisfied; ++mask) {
                out.push_back(evaluate(state, static_cast<Trigger>(t), InterlockStatus(mask),
                                       physical_reset_asserted));
            }
        }
    }
    return out;
}

fabsim::Json enumerate_all_json() {
    fabsim::Json root = fabsim::Json::object();
    root["format"] = "fabcontrol.transition_enumeration";
    root["format_version"] = 1;
    root["state_count"] = static_cast<std::int64_t>(kStateCount);
    root["trigger_count"] = static_cast<std::int64_t>(kTriggerCount);
    root["interlock_count"] = static_cast<std::int64_t>(kInterlockCount);

    fabsim::Json states = fabsim::Json::array();
    for (EquipmentState s : kStates)
        states.push_back(fabsim::to_string(s));
    root["states"] = states;

    fabsim::Json triggers = fabsim::Json::array();
    for (std::size_t t = 0; t < kTriggerCount; ++t) {
        triggers.push_back(to_string(static_cast<Trigger>(t)));
    }
    root["triggers"] = triggers;

    fabsim::Json interlocks = fabsim::Json::array();
    for (std::uint32_t i = 0; i < kInterlockCount; ++i) {
        interlocks.push_back(to_string(static_cast<Interlock>(i)));
    }
    root["interlocks"] = interlocks;

    // Both reset positions are enumerated, because the physical-reset argument
    // is part of the relation and an oracle that only checked one half would
    // miss the emergency-stop rule entirely.
    fabsim::Json entries = fabsim::Json::array();
    for (bool reset : {false, true}) {
        for (const Transition& t : enumerate_all(reset)) {
            fabsim::Json e = fabsim::Json::object();
            e["physical_reset"] = reset;
            e["from"] = fabsim::to_string(t.from);
            e["trigger"] = to_string(t.trigger);
            e["to"] = fabsim::to_string(t.to);
            e["accepted"] = t.accepted;
            e["reason"] = to_string(t.reason);
            fabsim::Json violated = fabsim::Json::array();
            for (const auto& name : t.interlocks_violated)
                violated.push_back(name);
            e["interlocks_violated"] = violated;
            entries.push_back(e);
        }
    }
    root["entries"] = entries;
    return root;
}

Transition StateMachine::apply(Trigger trigger, InterlockStatus interlocks,
                               bool physical_reset_asserted) {
    const Transition t = evaluate(state_, trigger, interlocks, physical_reset_asserted);
    if (t.accepted) {
        ++accepted_;
        if (t.to == EquipmentState::EmergencyStop && state_ != EquipmentState::EmergencyStop) {
            ++estops_;
        }
        state_ = t.to;
    } else {
        ++rejected_;
    }
    history_.push_back(t);
    return t;
}

}  // namespace fabcontrol
