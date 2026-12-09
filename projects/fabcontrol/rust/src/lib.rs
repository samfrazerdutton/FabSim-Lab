//! Independent implementation of the FabControl equipment state machine.
//!
//! This crate links into nothing. It exists to be a **differential oracle**: it
//! implements the same transition relation as
//! `projects/fabcontrol/src/state_machine.cpp` from the same specification, and
//! `tests/test_cross_language_transitions.py` compares the two enumerations —
//! all 9 × 18 × 128 × 2 = 41 472 cases — and fails on any disagreement.
//!
//! See `docs/DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md` for why
//! this is the shape the Rust takes rather than a linked dependency.
//!
//! Why Rust specifically for the second implementation: `match` over a
//! `(State, Trigger)` tuple is exhaustive by construction, and
//! `unreachable_patterns` is denied in `Cargo.toml`. If the specification grows
//! a state, this crate stops compiling until every interaction with it has been
//! considered — so the oracle cannot silently fall behind the implementation it
//! is checking. A hand-maintained table could.
//!
//! EDUCATIONAL SIMULATOR. Nothing here connects to real manufacturing
//! equipment, and nothing here may be used to bypass a real industrial safety
//! system.

#![forbid(unsafe_code)]

use std::fmt::Write as _;

/// The nine equipment states. Wire names match
/// `shared/schemas/v1/equipment_state_change.schema.json`.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum State {
    Offline,
    Initializing,
    Idle,
    Ready,
    Processing,
    Paused,
    Fault,
    Recovery,
    EmergencyStop,
}

impl State {
    /// In the same order as the C++ `kStates` table, because the enumeration
    /// order is part of the exchange format.
    pub const ALL: [State; 9] = [
        State::Offline,
        State::Initializing,
        State::Idle,
        State::Ready,
        State::Processing,
        State::Paused,
        State::Fault,
        State::Recovery,
        State::EmergencyStop,
    ];

    #[must_use]
    pub const fn as_str(self) -> &'static str {
        match self {
            State::Offline => "OFFLINE",
            State::Initializing => "INITIALIZING",
            State::Idle => "IDLE",
            State::Ready => "READY",
            State::Processing => "PROCESSING",
            State::Paused => "PAUSED",
            State::Fault => "FAULT",
            State::Recovery => "RECOVERY",
            State::EmergencyStop => "EMERGENCY_STOP",
        }
    }
}

/// What can be applied to the state machine.
///
/// Split into commands (requested by an operator or host) and conditions
/// (reported by the equipment). The distinction is safety-relevant: a
/// controller that let a command claim to be a fact could talk its way into
/// `Processing`.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum Trigger {
    // commands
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
    // equipment conditions
    EvInitializeComplete,
    EvInitializeFailed,
    EvConditionsInSpec,
    EvConditionsOutOfSpec,
    EvRecipeComplete,
    EvLimitViolated,
    EvRecoveryValidated,
    EvRecoveryFailed,
}

impl Trigger {
    /// Declaration order, matching the C++ enum. Part of the exchange format.
    pub const ALL: [Trigger; 18] = [
        Trigger::CmdInitialize,
        Trigger::CmdStart,
        Trigger::CmdPause,
        Trigger::CmdResume,
        Trigger::CmdStop,
        Trigger::CmdReset,
        Trigger::CmdEmergencyStop,
        Trigger::CmdClearEmergencyStop,
        Trigger::CmdReadTelemetry,
        Trigger::CmdSetParameter,
        Trigger::EvInitializeComplete,
        Trigger::EvInitializeFailed,
        Trigger::EvConditionsInSpec,
        Trigger::EvConditionsOutOfSpec,
        Trigger::EvRecipeComplete,
        Trigger::EvLimitViolated,
        Trigger::EvRecoveryValidated,
        Trigger::EvRecoveryFailed,
    ];

    #[must_use]
    pub const fn as_str(self) -> &'static str {
        match self {
            Trigger::CmdInitialize => "cmd.initialize",
            Trigger::CmdStart => "cmd.start",
            Trigger::CmdPause => "cmd.pause",
            Trigger::CmdResume => "cmd.resume",
            Trigger::CmdStop => "cmd.stop",
            Trigger::CmdReset => "cmd.reset",
            Trigger::CmdEmergencyStop => "cmd.emergency_stop",
            Trigger::CmdClearEmergencyStop => "cmd.clear_emergency_stop",
            Trigger::CmdReadTelemetry => "cmd.read_telemetry",
            Trigger::CmdSetParameter => "cmd.set_parameter",
            Trigger::EvInitializeComplete => "ev.initialize_complete",
            Trigger::EvInitializeFailed => "ev.initialize_failed",
            Trigger::EvConditionsInSpec => "ev.conditions_in_spec",
            Trigger::EvConditionsOutOfSpec => "ev.conditions_out_of_spec",
            Trigger::EvRecipeComplete => "ev.recipe_complete",
            Trigger::EvLimitViolated => "ev.limit_violated",
            Trigger::EvRecoveryValidated => "ev.recovery_validated",
            Trigger::EvRecoveryFailed => "ev.recovery_failed",
        }
    }

    #[must_use]
    pub const fn is_command(self) -> bool {
        matches!(
            self,
            Trigger::CmdInitialize
                | Trigger::CmdStart
                | Trigger::CmdPause
                | Trigger::CmdResume
                | Trigger::CmdStop
                | Trigger::CmdReset
                | Trigger::CmdEmergencyStop
                | Trigger::CmdClearEmergencyStop
                | Trigger::CmdReadTelemetry
                | Trigger::CmdSetParameter
        )
    }
}

/// The seven simulated process interlocks.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Interlock {
    InitializationComplete = 0,
    PressureWithinWindow = 1,
    TemperatureWithinWindow = 2,
    NoActiveLimitViolation = 3,
    WaferPresent = 4,
    DoorClosed = 5,
    EmergencyStopClear = 6,
}

pub const INTERLOCK_COUNT: u32 = 7;
pub const ALL_INTERLOCKS: u32 = (1 << INTERLOCK_COUNT) - 1;

impl Interlock {
    pub const ALL: [Interlock; 7] = [
        Interlock::InitializationComplete,
        Interlock::PressureWithinWindow,
        Interlock::TemperatureWithinWindow,
        Interlock::NoActiveLimitViolation,
        Interlock::WaferPresent,
        Interlock::DoorClosed,
        Interlock::EmergencyStopClear,
    ];

    #[must_use]
    pub const fn as_str(self) -> &'static str {
        match self {
            Interlock::InitializationComplete => "initialization_complete",
            Interlock::PressureWithinWindow => "pressure_within_window",
            Interlock::TemperatureWithinWindow => "temperature_within_window",
            Interlock::NoActiveLimitViolation => "no_active_limit_violation",
            Interlock::WaferPresent => "wafer_present",
            Interlock::DoorClosed => "door_closed",
            Interlock::EmergencyStopClear => "emergency_stop_clear",
        }
    }

    #[must_use]
    pub const fn bit(self) -> u32 {
        1 << (self as u32)
    }
}

/// Why a transition was refused.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum RejectReason {
    None,
    InvalidForState,
    InterlockNotSatisfied,
    PhysicalResetRequired,
    NotPermittedWhileProcessing,
}

impl RejectReason {
    #[must_use]
    pub const fn as_str(self) -> &'static str {
        match self {
            RejectReason::None => "none",
            RejectReason::InvalidForState => "invalid_for_state",
            RejectReason::InterlockNotSatisfied => "interlock_not_satisfied",
            RejectReason::PhysicalResetRequired => "physical_reset_required",
            RejectReason::NotPermittedWhileProcessing => "not_permitted_while_processing",
        }
    }
}

/// The outcome of applying a trigger.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Transition {
    pub from: State,
    pub to: State,
    pub trigger: Trigger,
    pub accepted: bool,
    pub reason: RejectReason,
    pub interlocks_violated: Vec<&'static str>,
    pub state_unchanged: bool,
}

// --- interlock requirements, mirroring the C++ constants ------------------
//
// Which interlocks gate which transition is the substance of the safety logic.
// If these disagree with the C++ side, the differential test fails -- which is
// precisely the class of transcription error this crate exists to catch.

const START_REQUIRES: u32 = Interlock::InitializationComplete.bit()
    | Interlock::PressureWithinWindow.bit()
    | Interlock::TemperatureWithinWindow.bit()
    | Interlock::NoActiveLimitViolation.bit()
    | Interlock::WaferPresent.bit()
    | Interlock::DoorClosed.bit()
    | Interlock::EmergencyStopClear.bit();

/// Resuming a paused process requires the same conditions as starting one.
/// Treating resume as "less dangerous than start" is a classic and wrong
/// simplification: the chamber has been sitting with gas and a wafer in it.
const RESUME_REQUIRES: u32 = START_REQUIRES;

const INITIALIZE_REQUIRES: u32 = Interlock::DoorClosed.bit() | Interlock::EmergencyStopClear.bit();

const READY_REQUIRES: u32 = Interlock::InitializationComplete.bit()
    | Interlock::PressureWithinWindow.bit()
    | Interlock::TemperatureWithinWindow.bit()
    | Interlock::NoActiveLimitViolation.bit()
    | Interlock::EmergencyStopClear.bit();

const RECOVERY_REQUIRES: u32 = Interlock::NoActiveLimitViolation.bit()
    | Interlock::DoorClosed.bit()
    | Interlock::EmergencyStopClear.bit();

fn accept(from: State, to: State, trigger: Trigger) -> Transition {
    Transition {
        from,
        to,
        trigger,
        accepted: true,
        reason: RejectReason::None,
        interlocks_violated: Vec::new(),
        state_unchanged: from == to,
    }
}

fn reject(from: State, trigger: Trigger, reason: RejectReason) -> Transition {
    Transition {
        from,
        to: from,
        trigger,
        accepted: false,
        reason,
        interlocks_violated: Vec::new(),
        state_unchanged: false,
    }
}

/// Applies an interlock guard. The only path to a guarded transition; there is
/// deliberately no variant taking a bypass flag.
fn guarded(from: State, to: State, trigger: Trigger, required: u32, interlocks: u32) -> Transition {
    let missing = required & !interlocks;
    if missing == 0 {
        return accept(from, to, trigger);
    }
    let violated = Interlock::ALL
        .iter()
        .filter(|i| missing & i.bit() != 0)
        .map(|i| i.as_str())
        .collect();
    Transition {
        from,
        to: from,
        trigger,
        accepted: false,
        reason: RejectReason::InterlockNotSatisfied,
        interlocks_violated: violated,
        state_unchanged: false,
    }
}

/// The transition relation, as a pure function.
///
/// `physical_reset` models a reset a human performs at the machine. It is a
/// separate argument rather than a trigger precisely because it must not be
/// assertable by a command — which is the one thing that makes an emergency
/// stop meaningful.
#[must_use]
pub fn evaluate(from: State, trigger: Trigger, interlocks: u32, physical_reset: bool) -> Transition {
    let interlocks = interlocks & ALL_INTERLOCKS;

    // Emergency stop first, and from every state. A safety stop that could be
    // refused because the machine happened to be in an inconvenient state
    // would not be a safety stop.
    if trigger == Trigger::CmdEmergencyStop {
        return accept(from, State::EmergencyStop, trigger);
    }

    // Reading telemetry is permitted everywhere, including emergency stop: it
    // changes nothing, and refusing it would make a faulted machine
    // undiagnosable.
    if trigger == Trigger::CmdReadTelemetry {
        return accept(from, from, trigger);
    }

    match (from, trigger) {
        // --- OFFLINE ------------------------------------------------------
        (State::Offline, Trigger::CmdInitialize) => guarded(
            from,
            State::Initializing,
            trigger,
            INITIALIZE_REQUIRES,
            interlocks,
        ),
        (State::Offline, Trigger::EvLimitViolated) => accept(from, State::Fault, trigger),

        // --- INITIALIZING -------------------------------------------------
        (State::Initializing, Trigger::EvInitializeComplete) => accept(from, State::Idle, trigger),
        (State::Initializing, Trigger::EvInitializeFailed)
        | (State::Initializing, Trigger::EvLimitViolated) => accept(from, State::Fault, trigger),
        (State::Initializing, Trigger::CmdStop) => accept(from, State::Offline, trigger),
        // Idempotent: a host retrying a command it is not sure landed must not
        // be punished for it.
        (State::Initializing, Trigger::CmdInitialize) => accept(from, from, trigger),

        // --- IDLE ---------------------------------------------------------
        (State::Idle, Trigger::EvConditionsInSpec) => {
            guarded(from, State::Ready, trigger, READY_REQUIRES, interlocks)
        }
        (State::Idle, Trigger::EvLimitViolated) => accept(from, State::Fault, trigger),
        (State::Idle, Trigger::CmdSetParameter) | (State::Idle, Trigger::CmdStop) => {
            accept(from, from, trigger)
        }
        (State::Idle, Trigger::CmdInitialize) => guarded(
            from,
            State::Initializing,
            trigger,
            INITIALIZE_REQUIRES,
            interlocks,
        ),

        // --- READY --------------------------------------------------------
        (State::Ready, Trigger::CmdStart) => {
            guarded(from, State::Processing, trigger, START_REQUIRES, interlocks)
        }
        (State::Ready, Trigger::EvConditionsOutOfSpec) | (State::Ready, Trigger::CmdStop) => {
            accept(from, State::Idle, trigger)
        }
        (State::Ready, Trigger::EvLimitViolated) => accept(from, State::Fault, trigger),
        (State::Ready, Trigger::CmdSetParameter) | (State::Ready, Trigger::EvConditionsInSpec) => {
            accept(from, from, trigger)
        }

        // --- PROCESSING ---------------------------------------------------
        (State::Processing, Trigger::CmdPause) => accept(from, State::Paused, trigger),
        (State::Processing, Trigger::CmdStop) | (State::Processing, Trigger::EvRecipeComplete) => {
            accept(from, State::Idle, trigger)
        }
        // Conditions leaving spec during a recipe is a fault, not a quiet
        // return to IDLE: material is already committed.
        (State::Processing, Trigger::EvLimitViolated)
        | (State::Processing, Trigger::EvConditionsOutOfSpec) => accept(from, State::Fault, trigger),
        (State::Processing, Trigger::CmdSetParameter) => {
            reject(from, trigger, RejectReason::NotPermittedWhileProcessing)
        }
        (State::Processing, Trigger::CmdStart) => accept(from, from, trigger),

        // --- PAUSED -------------------------------------------------------
        (State::Paused, Trigger::CmdResume) => {
            guarded(from, State::Processing, trigger, RESUME_REQUIRES, interlocks)
        }
        (State::Paused, Trigger::CmdStop) => accept(from, State::Idle, trigger),
        (State::Paused, Trigger::EvLimitViolated)
        | (State::Paused, Trigger::EvConditionsOutOfSpec) => accept(from, State::Fault, trigger),
        (State::Paused, Trigger::CmdPause) => accept(from, from, trigger),
        (State::Paused, Trigger::CmdSetParameter) => {
            reject(from, trigger, RejectReason::NotPermittedWhileProcessing)
        }

        // --- FAULT --------------------------------------------------------
        (State::Fault, Trigger::CmdReset) => accept(from, State::Recovery, trigger),
        (State::Fault, Trigger::EvLimitViolated) | (State::Fault, Trigger::CmdStop) => {
            accept(from, from, trigger)
        }

        // --- RECOVERY -----------------------------------------------------
        // Guarded, because without the guard RECOVERY would be a way to
        // launder a fault back into IDLE.
        (State::Recovery, Trigger::EvRecoveryValidated) => {
            guarded(from, State::Idle, trigger, RECOVERY_REQUIRES, interlocks)
        }
        (State::Recovery, Trigger::EvRecoveryFailed)
        | (State::Recovery, Trigger::EvLimitViolated) => accept(from, State::Fault, trigger),
        (State::Recovery, Trigger::CmdReset) => accept(from, from, trigger),

        // --- EMERGENCY_STOP -----------------------------------------------
        // The only way out, and it requires a physical reset that a command
        // cannot assert. Software alone must not be able to clear it.
        (State::EmergencyStop, Trigger::CmdClearEmergencyStop) => {
            if physical_reset {
                accept(from, State::Offline, trigger)
            } else {
                reject(from, trigger, RejectReason::PhysicalResetRequired)
            }
        }

        // Everything else is invalid for its state. Spelled as a catch-all
        // only after every meaningful pair above; the `unreachable_patterns`
        // lint is denied, so a pair that is already handled cannot be
        // silently duplicated here.
        _ => reject(from, trigger, RejectReason::InvalidForState),
    }
}

/// A stateful wrapper. It holds the current state and applies triggers; it has
/// no way to assign a state directly.
#[derive(Debug, Clone)]
pub struct StateMachine {
    state: State,
    accepted: u64,
    rejected: u64,
    estops: u64,
}

impl Default for StateMachine {
    fn default() -> Self {
        Self {
            state: State::Offline,
            accepted: 0,
            rejected: 0,
            estops: 0,
        }
    }
}

impl StateMachine {
    #[must_use]
    pub fn new() -> Self {
        Self::default()
    }

    #[must_use]
    pub fn with_state(state: State) -> Self {
        Self {
            state,
            ..Self::default()
        }
    }

    #[must_use]
    pub const fn state(&self) -> State {
        self.state
    }
    #[must_use]
    pub const fn accepted_count(&self) -> u64 {
        self.accepted
    }
    #[must_use]
    pub const fn rejected_count(&self) -> u64 {
        self.rejected
    }
    #[must_use]
    pub const fn emergency_stop_count(&self) -> u64 {
        self.estops
    }

    pub fn apply(&mut self, trigger: Trigger, interlocks: u32, physical_reset: bool) -> Transition {
        let t = evaluate(self.state, trigger, interlocks, physical_reset);
        if t.accepted {
            self.accepted += 1;
            if t.to == State::EmergencyStop && self.state != State::EmergencyStop {
                self.estops += 1;
            }
            self.state = t.to;
        } else {
            self.rejected += 1;
        }
        t
    }
}

/// Every (state, trigger, interlock-mask) triple and its outcome, in the same
/// fixed order the C++ side uses.
#[must_use]
pub fn enumerate_all(physical_reset: bool) -> Vec<Transition> {
    let mut out = Vec::with_capacity(
        State::ALL.len() * Trigger::ALL.len() * (1 << INTERLOCK_COUNT) as usize,
    );
    for state in State::ALL {
        for trigger in Trigger::ALL {
            for mask in 0..=ALL_INTERLOCKS {
                out.push(evaluate(state, trigger, mask, physical_reset));
            }
        }
    }
    out
}

fn push_json_string(out: &mut String, s: &str) {
    out.push('"');
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => {
                let _ = write!(out, "\\u{:04x}", c as u32);
            }
            c => out.push(c),
        }
    }
    out.push('"');
}

/// The enumeration in the exchange format the C++ side also produces.
///
/// Hand-written rather than via serde, to keep the crate dependency-free. The
/// format is flat and small, so this is a few dozen lines rather than a reason
/// to take a dependency.
#[must_use]
pub fn enumerate_all_json() -> String {
    let mut out = String::with_capacity(8 * 1024 * 1024);
    out.push_str("{\"format\":\"fabcontrol.transition_enumeration\",\"format_version\":1");
    let _ = write!(out, ",\"state_count\":{}", State::ALL.len());
    let _ = write!(out, ",\"trigger_count\":{}", Trigger::ALL.len());
    let _ = write!(out, ",\"interlock_count\":{INTERLOCK_COUNT}");

    out.push_str(",\"states\":[");
    for (i, s) in State::ALL.iter().enumerate() {
        if i > 0 {
            out.push(',');
        }
        push_json_string(&mut out, s.as_str());
    }
    out.push_str("],\"triggers\":[");
    for (i, t) in Trigger::ALL.iter().enumerate() {
        if i > 0 {
            out.push(',');
        }
        push_json_string(&mut out, t.as_str());
    }
    out.push_str("],\"interlocks\":[");
    for (i, k) in Interlock::ALL.iter().enumerate() {
        if i > 0 {
            out.push(',');
        }
        push_json_string(&mut out, k.as_str());
    }
    out.push_str("],\"entries\":[");

    let mut first = true;
    for reset in [false, true] {
        for t in enumerate_all(reset) {
            if !first {
                out.push(',');
            }
            first = false;
            out.push_str("{\"physical_reset\":");
            out.push_str(if reset { "true" } else { "false" });
            out.push_str(",\"from\":");
            push_json_string(&mut out, t.from.as_str());
            out.push_str(",\"trigger\":");
            push_json_string(&mut out, t.trigger.as_str());
            out.push_str(",\"to\":");
            push_json_string(&mut out, t.to.as_str());
            out.push_str(",\"accepted\":");
            out.push_str(if t.accepted { "true" } else { "false" });
            out.push_str(",\"reason\":");
            push_json_string(&mut out, t.reason.as_str());
            out.push_str(",\"interlocks_violated\":[");
            for (i, name) in t.interlocks_violated.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                push_json_string(&mut out, name);
            }
            out.push_str("]}");
        }
    }
    out.push_str("]}");
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    const ALL: u32 = ALL_INTERLOCKS;
    const NONE: u32 = 0;

    #[test]
    fn emergency_stop_is_reachable_from_every_state() {
        for state in State::ALL {
            // With no interlocks satisfied at all, which is the worst case.
            let t = evaluate(state, Trigger::CmdEmergencyStop, NONE, false);
            assert!(t.accepted, "estop refused from {state:?}");
            assert_eq!(t.to, State::EmergencyStop, "estop did not halt from {state:?}");
        }
    }

    #[test]
    fn emergency_stop_cannot_be_cleared_by_software_alone() {
        let t = evaluate(
            State::EmergencyStop,
            Trigger::CmdClearEmergencyStop,
            ALL,
            false,
        );
        assert!(!t.accepted);
        assert_eq!(t.reason, RejectReason::PhysicalResetRequired);
        assert_eq!(t.to, State::EmergencyStop);

        let t = evaluate(
            State::EmergencyStop,
            Trigger::CmdClearEmergencyStop,
            NONE,
            true,
        );
        assert!(t.accepted);
        assert_eq!(t.to, State::Offline);
    }

    #[test]
    fn nothing_but_clear_and_telemetry_works_in_emergency_stop() {
        for trigger in Trigger::ALL {
            let t = evaluate(State::EmergencyStop, trigger, ALL, false);
            match trigger {
                Trigger::CmdEmergencyStop | Trigger::CmdReadTelemetry => assert!(t.accepted),
                Trigger::CmdClearEmergencyStop => {
                    assert!(!t.accepted);
                    assert_eq!(t.reason, RejectReason::PhysicalResetRequired);
                }
                _ => {
                    assert!(!t.accepted, "{trigger:?} was accepted in EMERGENCY_STOP");
                    assert_eq!(t.reason, RejectReason::InvalidForState);
                }
            }
        }
    }

    #[test]
    fn processing_is_unreachable_without_every_start_interlock() {
        // The central safety claim: there is no interlock mask short of the
        // full START_REQUIRES set that admits a start.
        for mask in 0..=ALL_INTERLOCKS {
            let t = evaluate(State::Ready, Trigger::CmdStart, mask, false);
            let expected = (START_REQUIRES & !mask) == 0;
            assert_eq!(
                t.accepted, expected,
                "start with mask {mask:#09b} was {}, expected {}",
                t.accepted, expected
            );
            if t.accepted {
                assert_eq!(t.to, State::Processing);
            } else {
                assert_eq!(t.reason, RejectReason::InterlockNotSatisfied);
                assert!(!t.interlocks_violated.is_empty());
            }
        }
    }

    #[test]
    fn resume_is_gated_exactly_as_tightly_as_start() {
        for mask in 0..=ALL_INTERLOCKS {
            let start = evaluate(State::Ready, Trigger::CmdStart, mask, false);
            let resume = evaluate(State::Paused, Trigger::CmdResume, mask, false);
            assert_eq!(
                start.accepted, resume.accepted,
                "start and resume disagree at mask {mask:#09b}"
            );
            assert_eq!(start.interlocks_violated, resume.interlocks_violated);
        }
    }

    #[test]
    fn processing_is_only_reachable_from_ready_or_paused() {
        for state in State::ALL {
            for trigger in Trigger::ALL {
                for mask in [NONE, ALL] {
                    let t = evaluate(state, trigger, mask, true);
                    if t.accepted && t.to == State::Processing && t.from != State::Processing {
                        assert!(
                            matches!(state, State::Ready | State::Paused),
                            "reached PROCESSING from {state:?} via {trigger:?}"
                        );
                        assert_eq!(mask, ALL, "reached PROCESSING without every interlock");
                    }
                }
            }
        }
    }

    #[test]
    fn a_fault_requires_reset_then_validated_recovery() {
        let mut m = StateMachine::with_state(State::Fault);
        // No start from a fault, however good the interlocks are.
        assert!(!m.apply(Trigger::CmdStart, ALL, true).accepted);
        assert_eq!(m.state(), State::Fault);

        assert!(m.apply(Trigger::CmdReset, ALL, false).accepted);
        assert_eq!(m.state(), State::Recovery);

        // Recovery cannot validate while a limit is still violated.
        let still_violated = ALL & !Interlock::NoActiveLimitViolation.bit();
        let t = m.apply(Trigger::EvRecoveryValidated, still_violated, false);
        assert!(!t.accepted);
        assert_eq!(t.reason, RejectReason::InterlockNotSatisfied);
        assert_eq!(m.state(), State::Recovery);

        assert!(m.apply(Trigger::EvRecoveryValidated, ALL, false).accepted);
        assert_eq!(m.state(), State::Idle);
    }

    #[test]
    fn parameters_cannot_be_changed_while_processing_or_paused() {
        for state in [State::Processing, State::Paused] {
            let t = evaluate(state, Trigger::CmdSetParameter, ALL, true);
            assert!(!t.accepted);
            assert_eq!(t.reason, RejectReason::NotPermittedWhileProcessing);
        }
        for state in [State::Idle, State::Ready] {
            assert!(evaluate(state, Trigger::CmdSetParameter, ALL, true).accepted);
        }
    }

    #[test]
    fn telemetry_is_readable_in_every_state_and_changes_nothing() {
        for state in State::ALL {
            let t = evaluate(state, Trigger::CmdReadTelemetry, NONE, false);
            assert!(t.accepted);
            assert_eq!(t.to, state);
            assert!(t.state_unchanged);
        }
    }

    #[test]
    fn a_rejected_transition_never_moves_the_state() {
        for state in State::ALL {
            for trigger in Trigger::ALL {
                for mask in 0..=ALL_INTERLOCKS {
                    for reset in [false, true] {
                        let t = evaluate(state, trigger, mask, reset);
                        if !t.accepted {
                            assert_eq!(t.to, t.from, "{state:?} + {trigger:?} moved on rejection");
                            assert_ne!(t.reason, RejectReason::None);
                        } else {
                            assert_eq!(t.reason, RejectReason::None);
                            assert!(t.interlocks_violated.is_empty());
                        }
                    }
                }
            }
        }
    }

    #[test]
    fn the_relation_is_total() {
        // Every triple has exactly one outcome and evaluate() never panics.
        let mut n = 0_usize;
        for reset in [false, true] {
            for state in State::ALL {
                for trigger in Trigger::ALL {
                    for mask in 0..=ALL_INTERLOCKS {
                        let _ = evaluate(state, trigger, mask, reset);
                        n += 1;
                    }
                }
            }
        }
        assert_eq!(n, 9 * 18 * 128 * 2);
    }

    #[test]
    fn enumeration_has_the_expected_size_and_is_stable() {
        let a = enumerate_all(false);
        assert_eq!(a.len(), 9 * 18 * 128);
        let b = enumerate_all(false);
        assert_eq!(a, b);
        let json = enumerate_all_json();
        assert!(json.starts_with("{\"format\":\"fabcontrol.transition_enumeration\""));
        assert!(json.ends_with("]}"));
    }

    #[test]
    fn commands_and_conditions_are_correctly_classified() {
        assert!(Trigger::CmdStart.is_command());
        assert!(Trigger::CmdSetParameter.is_command());
        assert!(!Trigger::EvInitializeComplete.is_command());
        assert!(!Trigger::EvRecoveryFailed.is_command());
        let commands = Trigger::ALL.iter().filter(|t| t.is_command()).count();
        assert_eq!(commands, 10);
    }

    #[test]
    fn wire_names_are_unique() {
        let mut names: Vec<&str> = Trigger::ALL.iter().map(|t| t.as_str()).collect();
        names.sort_unstable();
        let before = names.len();
        names.dedup();
        assert_eq!(names.len(), before);

        let mut states: Vec<&str> = State::ALL.iter().map(|s| s.as_str()).collect();
        states.sort_unstable();
        let before = states.len();
        states.dedup();
        assert_eq!(states.len(), before);
    }
}
