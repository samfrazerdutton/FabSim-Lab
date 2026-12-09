// FabControl: the equipment control state machine.
//
// EDUCATIONAL SIMULATOR. This models the *software architecture* of an
// interlocked equipment controller so that architecture can be studied. It does
// not connect to real manufacturing equipment, it contains nothing that could
// bypass a real industrial safety system, and it must not be used as a
// description of how to do either.
//
// The design property this file exists to guarantee:
//
//     There is no way to reach PROCESSING without an interlock evaluation
//     having returned "all satisfied".
//
// That is enforced structurally rather than by convention. `evaluate()` is a
// pure function of (current state, trigger, interlock status, physical reset)
// and is the only way to compute a transition. It has no overload that skips
// the guard, no "force" parameter, and no setter for the state. A caller
// holding an EquipmentState cannot change it; only applying a trigger through
// evaluate() produces a new one. See the state diagram in
// docs/ARCHITECTURE.md under "FabControl".
//
// The transition relation is total and enumerable: every (state, trigger,
// interlock-mask, physical-reset) quadruple has exactly one defined outcome.
// `enumerate_all()` produces all 9 * 18 * 128 = 20736 of them for one fixed
// physical-reset value; `enumerate_all_json()` emits both, 41472 entries in
// total. That full enumeration is what lets an independent Rust
// implementation be used as a differential oracle
// (docs/DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md).

#ifndef FABCONTROL_STATE_MACHINE_HPP
#define FABCONTROL_STATE_MACHINE_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "fabsim/events.hpp"

namespace fabcontrol {

// The nine equipment states. Deliberately the same set, and the same wire
// names, as shared/schemas/v1/equipment_state_change.schema.json, so a state
// change is representable on the event bus without translation.
using EquipmentState = fabsim::EquipmentState;

// What can be applied to the state machine. Split into two groups because the
// distinction is safety-relevant: a Command is operator- or host-originated and
// is *requested*, while a Condition is reported by the equipment and is a
// *fact*. A controller that let a command claim to be a fact would be able to
// talk its way into PROCESSING.
enum class Trigger : std::uint8_t {
    // --- commands: requested by an operator or host ---------------------
    CmdInitialize,
    CmdStart,
    CmdPause,
    CmdResume,
    CmdStop,
    CmdReset,
    CmdEmergencyStop,
    CmdClearEmergencyStop,
    CmdReadTelemetry,
    CmdSetParameter,

    // --- conditions: reported by the equipment --------------------------
    EvInitializeComplete,
    EvInitializeFailed,
    EvConditionsInSpec,
    EvConditionsOutOfSpec,
    EvRecipeComplete,
    EvLimitViolated,
    EvRecoveryValidated,
    EvRecoveryFailed,

    kTriggerCount,
};

inline constexpr std::size_t kTriggerCount = static_cast<std::size_t>(Trigger::kTriggerCount);
inline constexpr std::size_t kStateCount = 9;

const char* to_string(Trigger t);
// Throws std::invalid_argument on an unknown name rather than guessing.
Trigger trigger_from_string(const std::string& s);
// True for the command group above. Used to reject a host attempting to assert
// an equipment condition.
bool is_command(Trigger t);

// ---------------------------------------------------------------------------
// Interlocks
//
// Seven simulated interlocks. These are the *process* interlocks -- the
// conditions under which the equipment is permitted to operate -- and they are
// a separate, stricter layer than the hardware envelope limits that
// fabtwin::Chamber enforces on itself.
//
// Represented as a bitmask so the entire interlock space (2^7 = 128 states) is
// enumerable, which is what makes the transition relation finite and the
// differential comparison exhaustive.
// ---------------------------------------------------------------------------

enum class Interlock : std::uint8_t {
    InitializationComplete = 0,   // the equipment has completed initialization
    PressureWithinWindow = 1,     // chamber pressure inside the recipe window
    TemperatureWithinWindow = 2,  // chuck temperature inside the recipe window
    NoActiveLimitViolation = 3,   // no hardware envelope limit currently exceeded
    WaferPresent = 4,             // a wafer is actually in the chamber
    DoorClosed = 5,               // simulated access door / slit valve closed
    EmergencyStopClear = 6,       // the emergency stop is not latched
    kInterlockCount = 7,
};

inline constexpr std::size_t kInterlockCount = 7;
inline constexpr std::uint32_t kAllInterlocksSatisfied = (1U << kInterlockCount) - 1U;

const char* to_string(Interlock i);

// A set of satisfied interlocks. A bit set means satisfied.
class InterlockStatus {
public:
    InterlockStatus() = default;
    explicit InterlockStatus(std::uint32_t mask) : mask_(mask & kAllInterlocksSatisfied) {}

    static InterlockStatus all_satisfied() { return InterlockStatus(kAllInterlocksSatisfied); }
    static InterlockStatus none_satisfied() { return InterlockStatus(0); }

    bool satisfied(Interlock i) const {
        return (mask_ & (1U << static_cast<std::uint32_t>(i))) != 0U;
    }
    void set(Interlock i, bool value) {
        const std::uint32_t bit = 1U << static_cast<std::uint32_t>(i);
        mask_ = value ? (mask_ | bit) : (mask_ & ~bit);
    }
    bool all_satisfied_now() const { return mask_ == kAllInterlocksSatisfied; }
    std::uint32_t mask() const { return mask_; }

    // Names of the interlocks that are NOT satisfied, in declaration order.
    // This is what goes into the event payload, so a rejection is auditable
    // rather than just a refusal.
    std::vector<std::string> violated_names() const;

private:
    std::uint32_t mask_ = 0;
};

// ---------------------------------------------------------------------------
// Transitions
// ---------------------------------------------------------------------------

// Why a transition was refused. An enum rather than a string so the reason is
// comparable across the two implementations.
enum class RejectReason : std::uint8_t {
    None,
    // The trigger has no meaning in this state at all.
    InvalidForState,
    // The transition exists but its interlock guard failed.
    InterlockNotSatisfied,
    // Clearing an emergency stop requires an out-of-band physical reset, which
    // by design cannot be asserted by a command.
    PhysicalResetRequired,
    // A parameter change is not permitted while a process is running.
    NotPermittedWhileProcessing,
};

const char* to_string(RejectReason r);

struct Transition {
    EquipmentState from = EquipmentState::Offline;
    EquipmentState to = EquipmentState::Offline;
    Trigger trigger = Trigger::CmdReadTelemetry;
    bool accepted = false;
    RejectReason reason = RejectReason::None;
    // Which interlocks blocked it. Non-empty only when reason is
    // InterlockNotSatisfied.
    std::vector<std::string> interlocks_violated;
    // True when the trigger was accepted but is not a state change (telemetry
    // reads and permitted parameter changes). `to` then equals `from`.
    bool state_unchanged = false;

    // Converted to the shared schema payload, so a transition is publishable
    // without translation. Throws if the transition is self-inconsistent.
    fabsim::Json to_payload() const;
};

// The whole transition relation as a pure function.
//
// `physical_reset_asserted` models a physical reset that a human performs at
// the machine. It is a separate argument rather than a trigger precisely
// because it must not be assertable by a command -- which is the one thing
// that makes an emergency stop meaningful.
Transition evaluate(EquipmentState from, Trigger trigger, InterlockStatus interlocks,
                    bool physical_reset_asserted = false);

// Every (state, trigger, interlock-mask) triple and its outcome: 9 * 18 * 128 =
// 20736 entries, in a fixed order. Used by the differential test against the
// Rust implementation.
std::vector<Transition> enumerate_all(bool physical_reset_asserted = false);

// Serializes enumerate_all() in the exchange format the Rust crate also
// produces. Compared by tests/test_cross_language_transitions.py.
fabsim::Json enumerate_all_json();

// ---------------------------------------------------------------------------
// StateMachine
//
// Thin stateful wrapper around evaluate(). It holds the current state and
// applies triggers; it has no way to assign a state directly, which is what
// makes the guarantee at the top of this file structural.
// ---------------------------------------------------------------------------

class StateMachine {
public:
    StateMachine() = default;
    // A machine may be constructed in a given state only for testing and
    // replay. It still cannot be *moved* to a state except by a trigger.
    explicit StateMachine(EquipmentState initial) : state_(initial) {}

    EquipmentState state() const { return state_; }

    // Applies a trigger. On acceptance the state advances; on rejection it does
    // not. Either way a Transition describing what happened is returned, so a
    // rejection is as observable as an acceptance.
    Transition apply(Trigger trigger, InterlockStatus interlocks,
                     bool physical_reset_asserted = false);

    // Counters, so a test or a run summary can assert on behaviour without
    // scraping a log.
    std::int64_t accepted_count() const { return accepted_; }
    std::int64_t rejected_count() const { return rejected_; }
    std::int64_t emergency_stop_count() const { return estops_; }
    const std::vector<Transition>& history() const { return history_; }
    void clear_history() { history_.clear(); }

    // True once the machine has latched an emergency stop. Cleared only by a
    // CmdClearEmergencyStop accompanied by a physical reset.
    bool emergency_stop_latched() const { return state_ == EquipmentState::EmergencyStop; }

private:
    EquipmentState state_ = EquipmentState::Offline;
    std::int64_t accepted_ = 0;
    std::int64_t rejected_ = 0;
    std::int64_t estops_ = 0;
    std::vector<Transition> history_;
};

}  // namespace fabcontrol

#endif  // FABCONTROL_STATE_MACHINE_HPP
