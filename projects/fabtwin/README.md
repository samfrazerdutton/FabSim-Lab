# FabTwin — Semiconductor Equipment Digital Twin

A software digital twin of a semiconductor **cluster tool**: load locks, a
serialized vacuum transfer robot, and concurrent plasma process chambers, with
coupled physical models under closed-loop control, scheduled fault injection,
and a full event stream published against the versioned schemas in
`shared/schemas/v1/`.

This is the foundational project of FabSim-Lab. The other four consume what it
produces.

> **Scope.** These are simplified, **uncalibrated** lumped-parameter models of a
> *class* of equipment. They reproduce no vendor's tool and no proprietary
> recipe. Every model, its governing equation, its assumptions and its limits
> are documented in [`docs/MODELS.md`](docs/MODELS.md) — including the parts
> that are phenomenological rather than derived. What the simulation is good
> for is internally consistent, causally coupled, reproducible telemetry.

---

## Quick start

```bash
scripts/build.sh                 # CPU-only Release build, no dependencies
scripts/run_tests.sh             # 23 suites, 333 cases
scripts/demo.sh                  # healthy lot, then the same lot with faults
```

Or drive it directly:

```bash
build/bin/fabtwin_sim \
    --config projects/fabtwin/config/two_chamber_etch.json \
    --out runs/healthy.ndjson \
    --manifest runs/healthy.manifest.json
```

```
FabTwin run complete
  facility / tool ..... FAB-A / TOOL-A
  seed ................ 20261208
  simulated time ...... 1520.25 s
  wafers completed .... 25 / 25 (25 within spec, 0 aborted)
  throughput .......... 59.20 wafers/hour
  robot ............... 50 moves, 14.3% utilization
  chamber ETCH-01      80.3% utilization
  chamber ETCH-02      73.7% utilization
  events published .... 7875
```

Every run writes two files you can read with ordinary tools: an NDJSON event
log, and a JSON manifest holding the configuration that produced it, the run
summary, and the ground-truth fault schedule.

```bash
head -1 runs/healthy.ndjson | python3 -m json.tool
grep '"stage":"recipe_complete"' runs/healthy.ndjson | wc -l
```

---

## The tool being simulated

```mermaid
flowchart LR
    FOUP[("FOUP carrier<br/>25 slots, atmosphere")]

    subgraph LL ["Load locks (atmosphere ↔ vacuum)"]
        LL1["LL-01<br/>4 L, pump/vent cycle"]
        LL2["LL-02<br/>4 L, pump/vent cycle"]
    end

    ROBOT{{"ROBOT-01<br/>vacuum transfer<br/><b>serialized resource</b>"}}

    subgraph CH ["Process modules (always under vacuum)"]
        E1["ETCH-01<br/>50 L, turbo + rough<br/>ESC + chiller, RF + match"]
        E2["ETCH-02<br/>50 L, turbo + rough<br/>ESC + chiller, RF + match"]
    end

    INSP["inspection hook<br/>→ WaferVision"]

    FOUP -->|slot 1..25| LL1
    FOUP --> LL2
    LL1 <--> ROBOT
    LL2 <--> ROBOT
    ROBOT <--> E1
    ROBOT <--> E2
    LL1 -->|vented| INSP
    LL2 -->|vented| INSP
```

Two things about this topology drive everything interesting in the simulation:

* **The robot is a serialized resource.** One wafer moves at a time, so
  scheduling matters and chamber utilization is bounded by transport rather than
  by recipe time. A `robot_slowdown` fault costs 7% throughput while no chamber
  looks unhealthy at all.
* **The load lock is usually the bottleneck**, because it pumps down and vents
  for every wafer. Two locks let one pump while the other vents, which is why
  real tools have two and why the count is configurable here.

---

## Wafer lifecycle

Each wafer publishes eleven ordered `wafer.process_event` stages. The ordering
is asserted for every wafer in `every_wafer_visits_the_lifecycle_stages_in_order`.

```mermaid
stateDiagram-v2
    [*] --> queued: in the carrier
    queued --> loadlock_enter: lock at atmosphere, slit valve cycles
    loadlock_enter --> chamber_pumpdown: lock pumping to transfer pressure
    chamber_pumpdown --> robot_transfer_in: robot free AND a chamber idle
    robot_transfer_in --> recipe_stabilize: recipe starts
    recipe_stabilize --> processing: pressure, temperature and RF all settled
    processing --> recipe_complete: material accumulated, result measured
    processing --> aborted: equipment limit exceeded
    recipe_complete --> robot_transfer_out: a lock is at vacuum and empty
    robot_transfer_out --> chamber_vent: lock venting
    chamber_vent --> loadlock_exit: lock back at atmosphere
    loadlock_exit --> inspection_queued: <b>hook fires → WaferVision</b>
    inspection_queued --> complete
    complete --> [*]
    aborted --> [*]
```

`recipe_stabilize → processing` is gated on all three loops being inside
tolerance. If the gate times out, the step **runs anyway and the timeout is
recorded** on the wafer — which is what a real tool with a loose spec does, and
hiding it would hide the earliest symptom of a slow drift.

---

## How a fault propagates

This is the design claim worth checking. A fault perturbs a **model parameter**,
never a signal, and the physics carries it downstream:

```mermaid
flowchart TD
    F["fault: heater_degradation<br/>magnitude 0.45, ramp over 500 s"]
    F -->|"heater efficiency 1.0 → 0.55"| TM["ThermalModel"]
    TM -->|"heat balance"| PI["temperature PI loop<br/>raises ESC power to compensate"]
    PI -->|"3217 W → 5000 W<br/><b>saturates: no authority left</b>"| SAT["actuator telemetry moves FIRST"]
    SAT --> TC["chuck temperature<br/>338.2 K → 333.0 K"]
    TC -->|"τ ≈ 1.3 s"| TW["wafer temperature falls"]
    TW -->|"Arrhenius term"| RATE["RateModel: rate drops"]
    RATE --> DEPTH["etch depth comes in low<br/>→ wafer out of spec"]

    style SAT fill:#fff3cd,stroke:#856404
    style F fill:#f8d7da,stroke:#721c24
```

The highlighted step is the point. **The actuator saturates before the process
variable moves.** A detector watching chuck temperature finds this fault late;
one watching ESC power finds it early. That asymmetry is real on a production
tool, and it exists here only because the control loops are genuinely simulated
rather than snapping the process variable to its setpoint.

The same structure holds for the other faults. The hardest one is
`mfc_calibration_drift`, which moves *delivered* flow while the *indicated*
flow stays exactly at setpoint — invisible in the flow sensor, visible only in
pressure and valve position.

---

## Measured results

Reproducible: g++ 13.3.0, Release, WSL Ubuntu 24.04 on an x86-64 laptop,
seed `20261208`, config as shipped. Re-run with `scripts/demo.sh`.

```
  metric                       healthy      faults
  ------------------------------------------------
  simulated time              1520.2 s    1638.2 s
  wafers completed                  25          25
  wafers within spec                25          14
  wafers aborted                     0           0
  throughput                 59.20 wph   54.94 wph
  robot moves                       50          50
  robot utilization              14.3%       14.9%
  events published                7875        8465
  ETCH-01 utilization            80.3%       79.7%
  ETCH-02 utilization            73.7%       77.0%
```

Fault signatures, averaged over the first 200 s versus after 1300 s:

| Equipment | Sensor | Healthy | Faulted | Cause |
|---|---|---|---|---|
| ETCH-01 | `pump_vibration_rms` | 0.46 → 0.50 | 0.47 → **1.89** | bearing wear |
| ETCH-01 | `esc_thermal_power` | 3217 → 3147 | 3217 → **5000** (saturated) | heater decay |
| ETCH-01 | `chuck_temperature` | 338.21 → 338.23 | 338.21 → **333.03** | heater decay, *after* saturation |
| ETCH-02 | `throttle_valve_position` | 0.42 → 0.59 | 0.42 → **0.23** | MFC drift closing the valve |

A healthy wafer comes out at **−0.1% deviation** from its 500 nm target with
**0.28% non-uniformity**, against a 3.0% / 2.5% spec.

Steady-state operating point during the main etch step, as an internal
consistency check against the models:

| Quantity | Simulated | Hand-calculated from the model |
|---|---|---|
| Throttle position | 0.07 | 0.0707 from $S_{eff} = Q/P$ and series conductance |
| Wafer temperature | 346.4 K | 346.2 K from the two-node heat balance |
| Chuck temperature | 338.7 K | 338.15 K setpoint |
| Reflected power | 15.5 W | 1.0% of 1496 W forward |

---

## Configuration

Everything is driven by a JSON config so a run is reproducible from a file a
reviewer can read. Four are shipped:

| Config | What it is |
|---|---|
| `smoke.json` | fastest run that still exercises every path; used by CI |
| `single_chamber_etch.json` | one chamber, three wafers — the simplest complete run |
| `two_chamber_etch.json` | the healthy reference: 25 wafers, two chambers |
| `faults_demo.json` | the same lot with seven labelled faults |

Any value can be overridden from the command line, which is how sweeps and
benchmarks are run:

```bash
build/bin/fabtwin_sim --config projects/fabtwin/config/two_chamber_etch.json \
                      --set run.seed=7 --set lot.size=5 --out runs/sweep7.ndjson

build/bin/fabtwin_sim --config .../two_chamber_etch.json --print-config  # resolved config
```

Config loading is **strict**. A missing required key, a value of the wrong
type, an out-of-range number, a duplicate equipment id, a recipe whose key
disagrees with its `id` field, or a lot id long enough to overflow the wafer-id
pattern are all errors that name the offending path — never a silent default.

### Fault schedule

```json
{
  "label": "etch01_heater_decay",
  "kind": "heater_degradation",
  "profile": "ramp",
  "equipment_id": "ETCH-01",
  "start_s": 200.0,
  "ramp_s": 500.0,
  "magnitude": 0.45
}
```

Eight fault kinds, three severity profiles (`step`, `ramp`, `recurring`). The
full table of what each kind perturbs, what its magnitude means and what
signature it produces is in [`docs/MODELS.md §9`](docs/MODELS.md).

**Labels never enter the telemetry stream.** They go to the run manifest, so an
evaluation can score detection latency against something the detector could not
have seen. A test scans the whole published stream and fails if a label leaks.

---

## Code layout

```
include/fabtwin/
  models.hpp       vacuum, thermal, MFC, RF, rate, pump health
  controller.hpp   PI with sign-agnostic anti-windup (header-only)
  sensor.hpp       noise, bias, quantization, staleness (header-only)
  faults.hpp       scheduled model-parameter perturbations
  chamber.hpp      a process module: models + loops + recipe + limits
  robot.hpp        vacuum transfer robot and load locks
  tool.hpp         the cluster tool: scheduler, lifecycle, publishing
src/               the matching implementations, plus main.cpp (the CLI)
tests/             5 suites
config/            4 runnable configurations
docs/MODELS.md     every model, its equation, assumptions and limits
```

`fabtwin_core` is a library so the simulator binary, the tests, the benchmarks
and the integrated pipeline all drive exactly the same code. Nothing in the
library writes to stdout or reads argv.

### Separation of concerns

A `Chamber` deliberately does **not** decide whether it is allowed to process.
Command admission, interlocking and the equipment state machine belong to
FabControl, which drives the chamber through a documented interface. Keeping
the physics and the safety logic in different components is the point — a
simulator where the physics can bypass the interlocks teaches the wrong lesson.

The chamber does enforce its own **equipment limits** (the physical envelope
the hardware must not leave: pressure during plasma, chuck and wafer
temperature, reflected power, vibration). Exceeding one puts the chamber in
`Faulted`, aborts the recipe with a reason, and refuses further work —
recovery is FabControl's decision, not the chamber's.

---

## Determinism

One seed reproduces one run exactly, including every event id. That claim is
load-bearing: it is what makes a regression baseline possible, what lets two
detector configurations be compared on identical telemetry, and what makes a
recorded log a faithful replay rather than an approximation.

It rests on three things:

1. **A specified PRNG and specified distributions** (`fabsim::Rng`). The C++
   standard specifies its *engines* but not its *distributions*, and libstdc++,
   libc++ and MSVC genuinely differ — so both are implemented here.
2. **Per-label derived streams.** Each sensor draws from
   `Rng::derive("ETCH-01.chamber_pressure")`, so adding a sensor does not
   perturb the numbers an existing sensor sees.
3. **A single fixed advance order** in the simulation loop: plant, then
   transport, then scheduling. No threads inside the simulation.

`test_determinism` asserts it at the level that matters — two runs written to
disk and compared line by line, with only the wall-clock `timestamp_utc`
permitted to differ — and separately asserts that two *different* seeds do
diverge, so reproducibility is not being achieved by the simulation being
degenerate.

Time acceleration changes how fast the loop runs against real time, not the
step size, so accelerating a run does not change its results. Coarsening
`run.dt_s` **does**, and the config validator warns when it is set above the
fastest modelled time constant (the 0.15 s MFC lag).

---

## Tests

```bash
scripts/run_tests.sh
```

| Suite | Cases | What it covers |
|---|---|---|
| `fabtwin.models` | 46 | each model against the relation it claims to implement |
| `fabtwin.controller` | 11 | PI behaviour, both gain signs, anti-windup, closed loop |
| `fabtwin.chamber` | 23 | recipes, limits, telemetry conformance, fault propagation |
| `fabtwin.tool` | 24 | config validation, lot execution, lifecycle, scheduling |
| `fabtwin.determinism` | 8 | byte-level reproducibility and replay fidelity |
| `fabtwin.fault_recovery` | 6 | quantitative fault-containment / interlock-trip validation (below) |

The physics tests assert against **governing relations, not remembered output**:
steady state equals $Q/S$ from the throughput equation; the thermal step
response crosses 63.2% after one computed time constant; doubling RF power
multiplies the rate by exactly $2^{\alpha}$. A failure therefore means the
physics is wrong, not that a number moved.

### Bugs this caught

Recorded because they are the useful part of the history. Each now has a
regression test:

* The **reflected-power interlock tripped on every healthy recipe**, because a
  matching network starts each setpoint change detuned by design (0.35 against
  a 0.30 limit).
* The **chamber never released its wafer id**, so the scheduler saw every
  module as permanently occupied and the lot stalled after one wafer.
* The **chuck started at coolant temperature**, so every recipe timed out
  stabilization waiting out a 60 s thermal time constant. A real tool holds its
  chuck at temperature continuously.
* The **rate model's reference temperature was the chuck setpoint** rather than
  the wafer temperature the nominal recipe produces, biasing every result ~14%
  high.
* The **heater was undersized at 3000 W** against a 3375 W steady requirement,
  so it saturated permanently and the temperature loop had no authority at all
  — it only *looked* fine because the saturated equilibrium happened to land
  near the setpoint.
* The **fault-recovery validation harness held a dangling pointer to its own
  recipe**: `Chamber::start_recipe` stores a non-owning pointer to its
  `Recipe` argument by design (matching how `ClusterTool` already uses it),
  and a helper built that `Recipe` as a local variable, started it, and
  returned — leaving the chamber referencing an already-destroyed stack
  frame. A Release build's freed stack memory happened to survive long enough
  to never crash; GitHub's `gcc, Debug` CI job caught the real bug the local
  Release-only build never would have. Now fixed by keeping the recipe alive
  in the experiment's own scope for its whole run.

### Quantitative fault-containment / interlock validation

A fault catalog and a controller are not, by themselves, evidence that the
controller does anything — that has to be measured. `fabtwin_fault_recovery_demo`
settles one chamber into steady processing, injects a single acute fault at
one of several severities, and reports — from the chamber's own simulated
physics, never asserted in advance — whether the control loop contained it or
the equipment's hard-limit interlock genuinely tripped (a real
`ChamberPhase::Faulted` transition that aborts the recipe, not a logged
warning):

```bash
cmake --build build --target fabtwin_fault_recovery_demo
build/bin/fabtwin_fault_recovery_demo
```

24 real measured scenarios across 5 fault kinds: a chamber leak at up to ~15×
process gas flow and a hunting throttle valve are both absorbed, with the
pressure loop's own saturation flag as the genuine early-warning signature; an
MFC calibration drift and a degraded heater are both absorbed for a
structural reason specific to each (a reduction in delivered capability
cannot push an upper-bound limit over its ceiling) rather than a weak sweep,
with the heater visibly saturating its 5000 W clamp fighting the fault; and a
degrading RF matching network is the one fault family that genuinely trips
`max_reflected_power_fraction`, with the real threshold located empirically
between additive magnitudes of 0.29 (absorbed) and 0.35 (tripped at t=0.75s).
Full numbers, methodology, and why each magnitude range was chosen:
[`docs/FAULT_RECOVERY_VALIDATION.md`](docs/FAULT_RECOVERY_VALIDATION.md).

---

## Known limitations

* No spatial fields. No CFD, plasma sheath, species transport or surface
  chemistry; centre-to-edge behaviour is imposed, not computed.
* The etch-rate law is phenomenological and its coefficients are illustrative.
  Absolute magnitudes are arbitrary; only the response structure is meaningful.
* No chamber-wall condition memory — no seasoning, no chamber-matching drift
  over hundreds of wafers.
* A single lumped gas flow, not per-species MFCs with a real mixture.
* `wafer_temperature_virtual` is a model estimate, not an instrument. A
  production tool does not measure wafer temperature directly during
  processing.
* The scheduler is a simple priority rule (unload before load, configuration
  order within each), not an optimizing dispatcher.
* FabControl's `EquipmentController` drives a `Chamber` directly and is
  demonstrated end to end, but `ClusterTool` itself still calls
  `Chamber::start_recipe` and friends directly rather than issuing commands
  through a controller — that rewiring of the scheduler is still open.

## Next

See the root [`ROADMAP.md`](../../ROADMAP.md). The immediate FabTwin item is
wiring `ClusterTool` to issue its chamber commands through FabControl instead
of calling the chamber directly; historical replay driven from a recorded log
and the dashboard telemetry feed remain further out.
