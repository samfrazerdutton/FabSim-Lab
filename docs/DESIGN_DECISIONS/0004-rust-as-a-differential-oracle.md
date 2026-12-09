# 0004 — Rust is a differential oracle for the state machine, not a linked dependency

* Status: accepted
* Date: 2026-12-09

## Context

The project brief asks for Rust "where it provides a meaningful advantage for
safe state management or subsystem interfaces", and explicitly says not to
introduce it for appearance. FabControl's equipment state machine is the
obvious candidate.

Two facts constrain what is actually possible here.

**The toolchains do not meet.** `cargo` 1.94 is installed on the Windows host
and **not** in WSL; the C++ and CUDA toolchain is in WSL and not usable on
Windows ([ADR 0001](0001-wsl-is-the-reference-build-environment.md)). A Rust
staticlib built on Windows cannot be linked into a `g++` build inside WSL — the
object formats and the C runtimes are different. The usual answer, "build the
Rust crate in the same environment", is unavailable: installing a toolchain in
WSL needs `sudo`, which requires a password.

**C++ already gets most of the safety benefit here.** The strongest argument for
Rust in a state machine is exhaustive matching: forget a state and the code does
not compile. But a C++ `switch` over an `enum class` with no `default` label,
compiled with `-Wswitch` promoted to an error, fails to compile for exactly the
same omission. That is already how this repository builds. Rust's remaining
advantages — ownership, `Result`, no data races — are real but are not what a
pure transition function needs; the function has no allocation, no aliasing and
no concurrency.

So linking Rust in is impossible in this environment, and the headline
justification for doing so is weaker than it first appears. Adding it anyway,
behind a C ABI that cannot actually be linked, would be exactly the decoration
the brief warns against.

## Decision

Rust implements the state machine **a second time, independently, as a
differential oracle** — not as a dependency of the C++ build.

* `projects/fabcontrol/src/state_machine.cpp` is the implementation FabControl
  uses. `EquipmentController` drives a real `fabtwin::Chamber` through it
  (demonstrated end to end in `projects/fabcontrol/src/main.cpp`); FabTwin's
  own `ClusterTool` scheduler does not yet issue its chamber commands through
  a controller, so that wiring remains future work, not a present fact.
* `projects/fabcontrol/rust/` is a standalone crate implementing the same
  transition relation from the same specification, with its own tests. It links
  into nothing.
* Each side can enumerate its **entire** transition relation — every (state,
  trigger, interlock-mask) triple and the outcome — and emit it as JSON.
* `tests/test_cross_language_transitions.py` compares the two enumerations and
  fails on any disagreement.

The transition table has 9 states x 18 triggers x 128 interlock masks x 2 physical-reset values = 41472
cases. Both implementations enumerate all of them, and the comparison is exact.

## Why this is worth doing

It is differential testing, which is a genuinely stronger check than either
implementation's own unit tests.

A unit test asserts what its author believed the specification said. Two
independent implementations by the same author still share that belief — but
they do **not** share transcription errors, off-by-one table indices, a
mishandled default case, or an interlock evaluated in the wrong order. Those are
the defects that actually occur in a hand-written transition table, and
comparing 41472 enumerated cases catches them where a few dozen hand-written
assertions would not.

Rust is the right language for the second implementation specifically because
`match` over a `(State, Trigger)` tuple is exhaustive by construction. If the
specification grows a state, the Rust side stops compiling until every
interaction with it is considered — so the oracle cannot silently fall behind
the implementation it is checking.

This also keeps the Rust honest about what it is for. It is not a safety
wrapper around C++, and the documentation does not claim one.

## What was rejected

| Option | Why not |
|---|---|
| Rust core linked into C++ over a C ABI | Impossible in this environment: the toolchains are in different operating systems. Claiming it works would be untestable. |
| Rust for the whole of FabControl | Then FabTwin — which is C++ and must link what drives it — could not be driven by it, for the same reason. |
| No Rust at all | Defensible, and it was the alternative. Rejected because the differential-oracle use is real engineering value rather than a box tick, and it costs nothing in build complexity since the crate links into nothing. |
| A Rust rewrite of the physics | The physics is numerical code with no ownership or concurrency problems. Rust would add nothing and would fragment the build. |

## Consequences

* **The Rust crate is optional.** `cargo test` in `projects/fabcontrol/rust/`
  runs it; nothing in the C++ build or the documented quick start needs it. A
  reviewer without Rust loses one cross-check and nothing else.
* **The cross-language test is conditional.** It skips with a stated reason if
  either enumeration is absent, rather than passing silently. CI has both
  toolchains, so it runs there.
* **Two implementations must be kept in step.** That is the point, and the
  mechanism is the comparison test rather than discipline. A change to one that
  is not mirrored in the other fails.
* The exchange format is JSON — data, not linkage — which is what makes this
  work across the WSL boundary at all.

## Revisit if

A Rust toolchain becomes available in the reference build environment, at which
point linking the Rust implementation and deleting the C++ one becomes possible
and should be reconsidered on its merits. The differential test would then
become a regression check during the migration rather than a permanent fixture.

## Erratum (2026-12-09)

`cargo`/`rustc` 1.94 were found to already be installed in WSL in this
environment, which contradicts the "toolchains do not meet" premise in
Context above. Per this record's own policy, that premise is left as written
rather than edited after the fact; this note is the correction.

This fires the condition named in "Revisit if," so linking Rust in and
retiring the duplicate C++ implementation is now a decision that *could* be
taken on its merits rather than one blocked by environment. It was not taken
in this phase — the differential-oracle architecture built under the old
premise still delivers its full safety value (two independent implementations
catching each other's transcription errors), and swapping the production
implementation is a deliberate migration for a later phase to weigh, not a
side effect of a documentation pass.
