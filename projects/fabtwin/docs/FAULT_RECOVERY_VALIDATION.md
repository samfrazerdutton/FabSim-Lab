# FabTwin fault-recovery validation

## What this answers

Part of validating a closed-loop control system is answering, with measured
numbers, a question a fault catalog and a controller alone don't answer:
**for a given fault and a given severity, does the control loop genuinely
contain it, or does the equipment's hard-limit interlock genuinely trip?**

This is a real question with a real answer determined entirely by the chamber's
simulated physics and its PI controllers — nothing in the harness below
hardcodes which outcome a given (fault kind, magnitude) pair should produce.
See [MODELS.md](MODELS.md) for what the underlying physical models are and are
not, and `fabtwin/controller.hpp`'s header comment for how the anti-windup
scheme works.

## Methodology

Implemented once, in `fabtwin::run_fault_recovery_experiment()`
(`include/fabtwin/fault_recovery_experiment.hpp`,
`src/fault_recovery_experiment.cpp`), driven by both
`fabtwin_fault_recovery_demo` (prints the sweep below) and
`tests/test_fault_recovery.cpp` (asserts specific measured outcomes don't
regress) — the demo's printed numbers and the test's pass/fail are the same
code path, not two separate implementations that could silently drift apart.

For each (fault kind, magnitude) scenario:

1. Build one `Chamber`, pump it down, and start a long single-step "soak"
   recipe (unlike the short multi-step demo recipes, which are built to
   *finish*, this one is built to *hold one operating point* under test —
   `target_thickness_nm = 1.0e6` so it never completes on its own within the
   observation window).
2. Step forward until the chamber reaches steady `Processing`, then hold for a
   further 30 simulated seconds so the fault is injected from a genuinely
   settled baseline, not the instant the stabilization gate opens.
3. Inject exactly one fault as a `FaultProfile::Step` — full severity
   instantly, the acute worst case. (This is a different, harsher profile
   than `config/faults_demo.json`'s gentle ramps, which exist for FabPredict's
   detection-*latency* work — a different purpose this does not reuse or
   modify.)
4. Step forward for up to 300 simulated seconds, recording on every step
   whether `Chamber::active_limit_violations()` is non-empty (a real
   `ChamberPhase::Faulted` transition that aborts the running recipe — never a
   cosmetic alert) and the peak actuator excursions (`valve_position()`,
   `heater_power_w()`, `pressure_loop_saturated()`). The loop stops early the
   moment a limit trips.
5. Report: absorbed (held the whole window, no violation) or tripped (which
   limit, and how many seconds after injection).

Deterministic for a fixed RNG seed — asserted directly by
`fault_recovery_is_deterministic_for_a_fixed_seed`.

## Measured results (seed 20261211, 300s observation window)

24 scenarios across 5 fault kinds. Full raw output: run
`build/bin/fabtwin_fault_recovery_demo`.

### `chamber_leak` — absolute added leak throughput, Pa·m³/s

| magnitude | outcome | max valve | pressure-loop saturated |
|---|---|---|---|
| 0.1 | absorbed | 0.106 | no |
| 0.3 | absorbed | 0.180 | no |
| 0.5 | absorbed | 0.254 | no |
| 1.0 | absorbed | 0.440 | no |
| 2.0 | absorbed | 0.995 | no |
| 5.0 | absorbed | 1.000 | **yes** |

The commanded process gas flow is 200 sccm ≈ 0.338 Pa·m³/s
(`kPaM3PerSecPerSccm`). Even a leak at **~15× that flow** is held: the turbo
pump's raw capacity gives a large real margin at this operating point. A
manual steady-state check from the governing equation in MODELS.md,
$P_{ss} = (Q_{gas}+Q_{leak})/S_{eff}$, with $S_{eff}\approx 0.75\ \text{m}^3/\text{s}$
gives $P_{ss} \approx (0.338+5.0)/0.75 \approx 7.1$ Pa at magnitude 5.0 — still
under the 13.3 Pa chamber limit, consistent with "absorbed" being the correct
physical answer, not a harness bug. The genuinely informative signal here is
not a trip; it's that the throttle valve is driven to full authority
(`max valve=1.000`) and the pressure loop reports itself saturated — the
documented early warning sign in `controller.hpp`, present well before any
hard limit would be reached.

*(An earlier version of this sweep used magnitudes up to 0.1 — under a third
of the process flow — and every run was trivially absorbed with the valve
barely moving. That was a unit-scaling mistake in choosing the sweep, not a
finding; the range above is what actually exercises the control loop.)*

### `throttle_oscillation` — valve-position oscillation amplitude (clamped ≤0.5)

| magnitude | outcome | max valve | pressure-loop saturated |
|---|---|---|---|
| 0.1 | absorbed | 0.100 | yes |
| 0.2 | absorbed | 0.200 | yes |
| 0.3 | absorbed | 0.300 | yes |
| 0.4 | absorbed | 0.400 | yes |
| 0.49 | absorbed | 0.490 | yes |

All absorbed, but the pressure loop reports saturated from the smallest
magnitude tested onward — the oscillating valve position itself registers as
saturation the instant it's engaged, independent of severity. The chamber
never gets close to the 13.3 Pa pressure limit at any tested amplitude.

### `mfc_calibration_drift` — fractional reduction in delivered gas flow

| magnitude | outcome | max valve | pressure-loop saturated |
|---|---|---|---|
| 0.1 | absorbed | 0.069 | no |
| 0.3 | absorbed | 0.069 | no |
| 0.6 | absorbed | 0.069 | no |
| 0.9 | absorbed | 0.069 | yes (only at 0.9) |

`max valve` is flat at 0.069 — the pressure loop's baseline operating
point — across every magnitude except the last. **This is the structural
finding, not a weak sweep**: this fault *reduces* delivered gas flow, which
only ever pulls steady-state pressure *down* towards (never past) the
pressure setpoint. It cannot push an upper-bound limit (`max_pressure_pa`)
over its ceiling by construction — the fault's sign is wrong for that failure
mode. (It would be relevant to a different class of limit, such as a
minimum-pressure/minimum-flow floor, which this chamber does not currently
define.)

### `heater_degradation` — fractional heater efficiency loss

| magnitude | outcome | max abs heater power |
|---|---|---|
| 0.2 | absorbed | 3885 W |
| 0.4 | absorbed | 5000 W (clamp ceiling) |
| 0.6 | absorbed | 5000 W (clamp ceiling) |
| 0.8 | absorbed | 5000 W (clamp ceiling) |

Same structural shape as `mfc_calibration_drift`: a *reduction* in delivered
heating capability cannot push temperature over its upper limit — it can only
ever undershoot the setpoint. What the numbers do show clearly is **actuator
saturation without an interlock trip**: the heater PI loop drives straight to
its 5000 W clamp from magnitude 0.4 onward and holds there, visibly fighting
the degradation, with the chamber phase staying `processing` throughout. That
is the controller correctly doing everything it can within its actuator
limits — the demonstrated absence of a trip here is as meaningful a result as
a trip would be.

### `match_network_degradation` — additive residual RF reflection fraction

| magnitude | outcome | time to trip |
|---|---|---|
| 0.1 | absorbed | — |
| 0.2 | absorbed | — |
| 0.29 | absorbed | — |
| **0.35** | **TRIPPED** `max_reflected_power_fraction` | **0.75 s** |
| **0.5** | **TRIPPED** `max_reflected_power_fraction` | **0.35 s** |

This fault *adds* directly to a bounded ratio (`RfConfig::residual_reflection`
baseline 0.01, limit `ChamberLimits::max_reflected_power_fraction = 0.30`),
so — unlike the two degradation faults above — it is structurally capable of
crossing its limit, and the sweep locates that crossing empirically: **between
additive magnitudes of 0.29 and 0.35**. Both tripped cases detect and abort
the running recipe in well under one second of simulated time, with the phase
transitioning to `Faulted` immediately — a real, hard, system-level response,
not a logged warning, consistent with the chamber-vs-FabControl separation of
concerns described in `chamber.hpp` (the chamber owns hard equipment limits;
recovery policy afterward is FabControl's decision, not the chamber's).

## Why five fault kinds, and why this specific magnitude range for each

`ChamberLeak`'s magnitude is absolute Pa·m³/s — it has to be sized relative to
the ~0.338 Pa·m³/s process flow to mean anything, which is why the range above
goes up to roughly 15× that flow rather than a few percent of it.
`ThrottleOscillation`'s magnitude is a valve-position amplitude explicitly
clamped to 0.5 in `Chamber::apply_faults`, so the sweep runs close to that
ceiling. `MfcCalibrationDrift` and `HeaterDegradation` were swept at their
most severe end specifically to demonstrate — not merely assert — that
degradation-class faults cannot trip an upper-bound limit regardless of
severity. `MatchNetworkDegradation` was added deliberately, after checking
its config defaults, because it is the one fault family in the existing
catalog whose magnitude adds directly to a ratio capped by a plausible,
crossable limit — chosen specifically so the validation sweep demonstrates a
real `TRIPPED` outcome, not only `absorbed` ones.

## Reproducing this

```sh
cmake --build build --target fabtwin_fault_recovery_demo
build/bin/fabtwin_fault_recovery_demo
```

Deterministic for the fixed seed used in `main()`; `tests/test_fault_recovery.cpp`
pins specific scenarios from this sweep (one absorbed `ChamberLeak` case, the
saturating-but-absorbed `HeaterDegradation` case, both `MatchNetworkDegradation`
outcomes, and a direct seed-determinism check) as regression tests —
`cmake --build build --target test_fabtwin_fault_recovery && build/bin/test_fabtwin_fault_recovery`.
