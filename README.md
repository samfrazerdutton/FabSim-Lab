# FabSim-Lab

**Semiconductor Manufacturing Simulation & Intelligence Laboratory**

A platform for simulating semiconductor processing equipment and building the
software that would sit around it: a physics-coupled equipment digital twin, a
GPU-accelerated wafer inspection pipeline, predictive maintenance, an equipment
control-system simulator, and privacy-preserving cross-facility analytics —
communicating through one versioned event schema.

---

## Honest status

This is an in-progress portfolio project, and the table below is the single
place to find out what actually runs. Nothing is listed as working unless it
builds, executes and has tests that pass.

| # | Project | Status | What exists today |
|---|---|---|---|
| 1 | **FabTwin** — equipment digital twin | ✅ **working** | Coupled physics, closed-loop control, cluster-tool scheduling, fault injection, full event stream. 5 test suites. |
| 2 | **WaferVision** — GPU defect detection | ✅ **working** (CPU path; CUDA not yet written) | Full inspection pipeline, synthetic generator driven by FabTwin's per-zone process result, demonstrated end to end against a real lot. 4 test suites. |
| 3 | **FabPredict** — predictive maintenance | ✅ **working** | Five staged detectors, scored on detection latency and false-positive rate against a real fault-injected lot. 7 test suites. |
| 4 | **FabControl** — equipment control simulator | ✅ **working** | Equipment state machine, interlocks, controller, fault/recovery/e-stop handling, C++/Rust differential oracle, demo. 3 test suites. |
| 5 | **FabCrypt** — encrypted analytics (CKKS) | ✅ **working** | Genuine CKKS cross-facility aggregation via OpenFHE (CPU, `OPENFHE_GPU=0` forced), honest-but-curious threat model, demonstrated end to end against real WaferVision defect statistics (measured error ~1e-11, see below). 4 test suites. |
| — | **Shared foundation** | ✅ **working** | 8 JSON Schemas, dependency-free C++ JSON/RNG/config/logging/event bus/SHA-256. 6 test suites. |
| — | **Unified integration** (Phase 6) | ✅ **working** | One process, one event bus, one combined log: two simulated facilities (FabTwin + WaferVision each) plus a real FabControl-driven qualification chamber, then FabPredict (per facility) and FabCrypt (straight from the combined log) as a single command, `scripts/integrated_demo.sh`. See below. |
| — | **Unified dashboard** | ⚠️ **partially working** | FastAPI backend (real runs, real WebSocket telemetry, real benchmark history) and a React + TypeScript frontend with 3 of 8 named views wired to live data; the other 5 are honestly absent, not faked. See below. |
| — | CI | ✅ **running on GitHub, 12/12 jobs passing** | [`.github/workflows/ci.yml`](.github/workflows/ci.yml): C++ build/test (gcc Release, gcc Debug, clang Release), CUDA compile (sm_75, no execution), clang-tidy/clang-format, Python lint/types, the Rust differential oracle, schema conformance, determinism, docs checks, a bare-container build, and a gitleaks secret scan — all genuinely green on the current commit, not merely configured. See [Actions](https://github.com/samfrazerdutton/FabSim-Lab/actions). |

**Total: 22 C++ test suites, 327 cases, 0 failures.** Verify with
`scripts/run_tests.sh`. Python test suites live outside that C++-only tally:
FabPredict's own 7 suites / 44 test methods, and the dashboard backend's 16
test cases (`dashboard/backend/README.md`).

The sections below describe the whole intended platform, with the status of
each part marked. See [`ROADMAP.md`](ROADMAP.md) for the plan and
[`NEXT_SESSION.md`](NEXT_SESSION.md) for exactly where work stopped.

---

## Why this project exists

Semiconductor equipment software is an unusual engineering problem. It is
hardware-adjacent and real-time-ish; it has hard safety requirements that must
not be bypassable from application code; its performance problems are genuinely
in the data path rather than in the framework; and its data is commercially
sensitive enough that cross-facility analysis is a cryptography problem rather
than a database problem.

FabSim-Lab is an attempt to build something in each of those areas and connect
them, rather than five unrelated demos. The connective tissue — one versioned
event schema, one reproducibility guarantee, one honest benchmark methodology —
is as much the point as the individual applications.

### Semiconductor manufacturing context

A 300 mm wafer passes through hundreds of process steps. The ones modelled here
are **plasma etch** and **thin-film deposition**, performed in vacuum chambers
clustered around a central transfer robot — a *cluster tool*. A wafer leaves its
atmospheric carrier (FOUP), passes through a load lock into vacuum, is moved by
the robot into a process module, is processed against a *recipe* (a timed
sequence of pressure, gas flow, RF power and temperature setpoints), and comes
back out to be inspected.

The things that go wrong are mostly slow: a heater loses efficiency, a seal
starts leaking, a mass flow controller drifts out of calibration, a pump bearing
wears. They are detectable long before they cause a scrapped wafer, *if* you are
watching the right signal — which is often the **actuator**, not the process
variable. A longer treatment is in
[`docs/SEMICONDUCTOR_PROCESS_OVERVIEW.md`](docs/SEMICONDUCTOR_PROCESS_OVERVIEW.md).

> **This project simulates a class of equipment, not any company's product.** The
> models are simplified and uncalibrated, they reproduce no vendor's tool, and
> they use no proprietary recipe. Each model documents its governing equation,
> its assumptions and its limits. Nothing here should be used to predict the
> behaviour of real hardware, and nothing here is intended to control it.

---

## Architecture

```mermaid
flowchart TB
    subgraph shared ["shared/ — the contract (✅ working)"]
        SCHEMA["schemas/v1/<br/>8 JSON Schemas<br/><i>single source of truth</i>"]
        CORE["fabsim_shared<br/>JSON · deterministic RNG<br/>config · logging · event bus"]
    end

    subgraph twin ["FabTwin (✅ working)"]
        MODELS["physical models<br/>vacuum · thermal · MFC<br/>RF · rate · pump health"]
        LOOPS["PI control loops"]
        TOOL["cluster tool<br/>robot · load locks<br/>scheduler"]
        FAULTS["fault injection<br/><i>perturbs model parameters</i>"]
        MODELS --> LOOPS --> TOOL
        FAULTS -.-> MODELS
    end

    subgraph control ["FabControl (✅ working)"]
        CONTROL["state machine · interlocks<br/>command admission"]
    end
    VISION["<b>WaferVision ✅</b><br/>CPU done · CUDA not yet<br/>defect detection"]
    PREDICT["<b>FabPredict ✅</b><br/>5 staged detectors<br/>health scoring"]
    CRYPT["<b>FabCrypt ✅</b><br/>CKKS aggregate<br/>across facilities"]
    DASH["dashboard ⚠️<br/>3 of 8 views"]

    SCHEMA -.->|validates| CORE
    CORE --> twin
    TOOL -->|"equipment.telemetry<br/>wafer.process_event"| BUS(("event bus<br/>+ NDJSON log"))
    CONTROL -->|equipment.state_change| BUS
    VISION -->|"inspection.result<br/>defect.statistics"| BUS
    PREDICT -->|maintenance.alert| BUS
    TOOL -.->|"inspection hook<br/>(direct call, not the bus)"| VISION
    BUS --> PREDICT
    BUS --> DASH
    CONTROL <-->|commands| TOOL
    BUS --> CRYPT
    PREDICT -->|alerts| CONTROL

    style shared fill:#e8f4ea,stroke:#2d6a4f
    style twin fill:#e8f4ea,stroke:#2d6a4f
    style control fill:#e8f4ea,stroke:#2d6a4f
    style VISION fill:#e8f4ea,stroke:#2d6a4f
    style PREDICT fill:#e8f4ea,stroke:#2d6a4f
    style CRYPT fill:#f5f5f5,stroke:#999,stroke-dasharray: 4 4
    style DASH fill:#f5f5f5,stroke:#999,stroke-dasharray: 4 4
```

Green is implemented and tested. Dashed grey is designed but not built. The
`CONTROL <--> TOOL` edge is the target design: FabControl's `EquipmentController`
already drives a real `fabtwin::Chamber` end to end (see its demo), but
FabTwin's `ClusterTool` scheduler still calls the chamber directly rather than
through a controller — that rewiring is still open, not yet done. WaferVision
receives a wafer's identity and process result through `TOOL`'s inspection
hook directly, not by subscribing to the bus — it never parses
`wafer.process_event` itself, which is why that edge points at `VISION`
rather than from `BUS`. `PREDICT -->|alerts| CONTROL` is also a target
design, not yet wired: FabPredict publishes real `maintenance.alert`
events, but nothing in FabControl consumes them yet.

Full detail in [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

---

## Quick start

Needs a C++20 compiler and CMake 3.22+. **Nothing else** — no package manager,
no network access, no GPU. (See
[ADR 0002](docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md) for
why the C++ core carries no third-party dependencies.)

```bash
git clone https://github.com/samfrazerdutton/FabSim-Lab.git
cd FabSim-Lab

scripts/build.sh                 # configure + build, Release, CPU-only
scripts/run_tests.sh             # 22 suites, 327 cases
scripts/demo.sh                  # the demonstration
```

`scripts/demo.sh` runs a healthy 25-wafer lot and then the same lot with seven
injected faults, and prints them side by side:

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

  faults: 7 injected fault(s), ground truth
    etch01_pump_bearing_wear     pump_bearing_wear          ETCH-01    from    60.0 s
    etch01_heater_decay          heater_degradation         ETCH-01    from   200.0 s
    etch02_slow_leak             chamber_leak               ETCH-02    from   350.0 s
    ...
```

The output is readable with ordinary tools, which is deliberate:

```bash
head -1 runs/healthy.ndjson | python3 -m json.tool
grep '"stage":"recipe_complete"' runs/faults.ndjson | grep -c '"within_spec":false'
```

Optional CUDA build (needs `nvcc`; falls back to CPU and says so if absent):

```bash
scripts/build.sh --cuda
```

---

## The five applications

### 1. FabTwin — equipment digital twin ✅

**[`projects/fabtwin/`](projects/fabtwin/) · [models and assumptions](projects/fabtwin/docs/MODELS.md)**

A cluster tool with load locks, a serialized vacuum robot and concurrent plasma
chambers. Six coupled physical models under two PI control loops, scheduled
fault injection, and the full run published as schema-conformant NDJSON.

The design claim worth checking is that **faults perturb model parameters, not
signals.** A heater fault reduces heater efficiency; the control loop
compensates by raising ESC thermal power from 3217 W until it **saturates at
5000 W**; only then does chuck temperature fall from 338.2 K to 333.0 K; the
Arrhenius term in the rate law then drops and the wafer comes out of spec. The
actuator moves before the process variable — which is what makes actuator
telemetry a genuine leading indicator, and it only exists because the loops are
actually simulated.

Measured: healthy lot 25/25 within spec at 59.2 wafers/hour; the same lot with
faults 14/25 at 54.9 wafers/hour. A healthy wafer lands at −0.1% deviation from
its 500 nm target with 0.28% non-uniformity.

### 2. WaferVision — defect detection ✅ (CPU path; CUDA not yet written)

Wafer inspection pipeline: Otsu segmentation + connected components to find
the wafer disk, deviation thresholding, morphological open, connected-
component labelling, feature extraction (area, bbox, centroid, second-moment
elongation), rule-based classification (scratch · particle ·
surface_irregularity · missing_region), radial defect mapping (the same
equal-area zone formula FabTwin's rate model uses, so a defect's zone means
the same physical annulus), and aggregated statistics.

A synthetic generator places defects according to FabTwin's real per-zone
process result — zones that deviate further from the mean thickness get a
higher defect probability — rather than scattering them uniformly at random,
and an out-of-spec recipe always leaves a visible defect in its worst zone.
`wafervision_demo` runs a real FabTwin lot through a real `ClusterTool` and
inspects every wafer as it reaches `inspection_queued`, through the same
`InspectionHook` seam documented in `docs/ARCHITECTURE.md`.

Two decisions already made. First, **custom CUDA kernels compared against
genuine CPU implementations**, not library calls relabelled as acceleration —
which the absence of OpenCV on the development machine turns from a discipline
into a necessity. Second, **its own image I/O** (PGM/PPM), keeping the
zero-dependency rule. Every result currently carries `backend: "cpu_scalar"`;
no CUDA kernel exists yet, and none will be claimed until one actually
executes successfully on the target GPU.

Benchmarks will record hardware, build mode, input size, repetition count,
warm-up procedure, and transfer time separately from kernel time. Any benchmark
that cannot run on available hardware will be marked pending, not estimated.
Target GPU: RTX 2060 Max-Q, 6 GiB, sm_75, CUDA 13.2.

### 3. FabPredict — predictive maintenance ✅

Reads `equipment.telemetry` from a real NDJSON log (in-process `EventBus`
subscription or offline from the log — both are valid per the event
contract); emits real `maintenance.alert` events. Five detectors, staged
reliable to complex: static threshold, rolling z-score, EWMA drift,
isolation forest (implemented from scratch in numpy — see
[ADR 0005](docs/DESIGN_DECISIONS/0005-isolation-forest-from-scratch.md)),
and a multivariate residual model purpose-built for the correlated
pump-health signals (vibration, rotor speed, motor current) three
independent thresholds cannot see.

Measured against a real fault-injected lot (7 faults, 1638 s), not
estimated:

```
detector                 recall   mean latency  false positives   FP/hour
ewma_drift                 71%         42.0 s              190   417.67
isolation_forest           43%        171.6 s               29    63.75
multivariate_residual      14%        405.7 s                0     0.00
rolling_zscore             71%         48.6 s              181   397.89
static_threshold           57%         58.1 s               36    79.14
```

The naive `static_threshold` baseline has a *lower* false-positive rate than
the two detectors staged above it — because it watches five hand-picked
signals while they sweep every continuous sensor, including actuator
signals with large, entirely normal duty-cycle swings a point-anomaly
detector cannot distinguish from a fault. That trade-off, and a genuine bug
it exposed (two monotonic counters and a binary flag were being fed to
statistical detectors that cannot meaningfully score them, fixed by
excluding them on that structural basis, not by tuning thresholds), are
recorded in [`projects/fabpredict/README.md`](projects/fabpredict/README.md#reading-the-comparison-table-honestly).

The `maintenance_alert` schema already requires every alert to carry the
**signal evidence** that produced it, so a finding can be audited rather than
trusted. The schema's `health_score` field is documented as a heuristic
aggregate and explicitly **not** a validated remaining-useful-life estimate.

### 4. FabControl — equipment control simulator ✅

A nine-state deterministic equipment state machine
(`OFFLINE · INITIALIZING · IDLE · READY · PROCESSING · PAUSED · FAULT ·
RECOVERY · EMERGENCY_STOP`), command admission, and simulated safety
interlocks evaluated inside the transition guard, so no application command
can bypass one. `EquipmentController` drives a real `fabtwin::Chamber` end to
end, through a load → start → process-to-completion → unload lifecycle
demonstrated in `fabcontrol_demo`.

Its boundary with FabTwin was designed before it was built, and is the reason
`Chamber` deliberately does *not* decide whether it is allowed to process: the
physics and the safety logic live in different components, because a
simulator where the physics can bypass the interlocks teaches the wrong
lesson. The transition relation is also implemented a second time,
independently, in Rust, and used as a differential oracle: both
implementations enumerate their complete transition table and a comparison
test fails on any disagreement — currently 41472 / 41472 agree. See
[ROADMAP.md](ROADMAP.md#phase-2--fabcontrol-) for the two real bugs this
caught (a circular `wafer_present` dependency, a pressure interlock modeled
as a band instead of a ceiling) and
[ADR 0004](docs/DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md) for
why the oracle is a separate implementation rather than a linked dependency.

> **This is an educational simulator.** It will not connect to real
> manufacturing equipment, and it will not contain anything that could bypass a
> real industrial safety system.

### 5. FabCrypt — privacy-preserving analytics ✅

Several simulated facilities each encrypt their own `defect.statistics`
metrics under CKKS; a central `Aggregator` sums the ciphertexts with **no
decryption at any point in between**; only the final aggregate is revealed,
by a separate `Evaluator` role that is the only caller of `decrypt()` in the
whole codebase. The backend is real OpenFHE 1.5.1
(`CryptoContextCKKSRNS`) — not a plaintext stand-in — selected via the
`CkksBackend` interface (`ReferenceBackend` is a separate, explicitly-labelled
plaintext-passthrough implementation used only to test the aggregation and
validation logic in isolation from CKKS noise).

[GPU-Resident-Library](https://github.com/samfrazerdutton/GPU-Resident-Library)
was read, but not modified, to confirm the integration target and surface a
real environment finding: this machine's OpenFHE build is silently
GPU-shadow-accelerated unless `OPENFHE_GPU=0` is set before the crypto
context is created (found in that project's own CPU-baseline benchmark).
`OpenfheBackend`'s constructor sets this itself, unconditionally, so the
`"openfhe_cpu"` label this project publishes is true regardless of what the
calling process's environment already has set. GPU-Resident-Library's own
headers are device-resident kernel primitives one level below a usable
encrypt/add/decrypt API; wiring them in as a second backend is deferred (see
[`ROADMAP.md`](ROADMAP.md)), the same honest-gap treatment WaferVision's CUDA
kernels got.

Measured end to end against two real `wafervision_demo` runs (different
facilities, different seeds), not estimated:

```
backend ............. openfhe_cpu (ring=8192, scaling_bits=45, depth=0)
metric                   true sum    decrypted    abs error
defects_per_wafer        4.160000     4.160000    2.123e-13
pass_rate                0.560000     0.560000    1.318e-12
review_rate              0.720000     0.720000    1.725e-13
reject_rate              0.720000     0.720000    2.879e-13
worst absolute error across all metrics: 1.318e-12
```

Weighted aggregation (by `wafers_inspected`, needs multiplicative depth 1,
which OpenFHE's own 128-bit security standard requires ring dimension 16384
for — confirmed by running it at 8192 first and reading the rejection)
measures worst-case error 3.7e-11 — still far inside CKKS's approximation
budget, and reported as measured error, not asserted to be zero.

The `encrypted_analytics_request` schema is explicit that only ciphertext
*metadata* is in the clear (metric names, slot count, scheme parameters,
weight), that the SHA-256 digest is an integrity check and **not** sender
authentication, and that aggregation weights are public by construction.
[`projects/fabcrypt/docs/THREAT_MODEL.md`](projects/fabcrypt/docs/THREAT_MODEL.md)
states precisely what this buys and does not — including a test
(`test_threat_model.cpp`) that demonstrates a substituted ciphertext gets
its own perfectly valid-looking digest, because a digest alone is not
authentication.

### 6. Unified integration ✅

`scripts/integrated_demo.sh` is the single command: one process
(`fabsim_unified_demo`) simulates two facilities — each a full
multi-chamber FabTwin `ClusterTool` lot with WaferVision inspecting every
wafer — plus a real, trimmed FabControl scenario against its own
qualification chamber (a genuine interlocked refusal, a genuine accepted
initialization, a genuine completed recipe), all publishing onto **one
shared `EventBus`** and writing **one combined NDJSON log**.

Everything after that composes already-independent, already-tested pieces
against that one log, not new coupling: FabPredict scores each facility
*separately* (`scripts/split_integrated_log.py` filters the one log back
into per-facility views first — FabPredict matches findings to ground truth
by `equipment_id` alone, and this demo's two facilities reuse the same
chamber-naming convention, so skipping the split would be a real
cross-facility correctness bug, not a cosmetic one), while FabCrypt
aggregates both facilities' real defect statistics straight from the one
combined log (`fabcrypt_demo --combined-log`, new this phase), since it
keys on `facility_id`, which the combined log never leaves ambiguous.

Real measured output, two facilities, a fault-injected lot:

```
FAB-A  wafers completed=6 inspected=6 sim_time=369.2s
FAB-B  wafers completed=6 inspected=6 sim_time=369.2s
FabControl qualification scenario: accepted=2 refused=1 completed=true
total events published ..... 3933
```

All 3933 events (plus FabPredict's 490 alerts and FabCrypt's 2 encrypted
requests from this one run) validate against the shipped schemas.
`ClusterTool`'s own internal scheduler is unchanged and untouched — it is
not rewired through FabControl's command surface, which is a narrower
command-admission model (initialize, start, stop) with no concept of the
robot/loadlock transport choreography `ClusterTool` owns; that deeper
wiring remains a separately-tracked, deliberately deferred decision (see
`NEXT_SESSION.md`), not something this phase's "FabControl coordinates"
needed to resolve to be real.

### 7. Unified dashboard ⚠️ (3 of 8 views)

A FastAPI backend (`dashboard/backend/`) serving real data — no mock mode
anywhere: `POST /api/runs` starts a real `fabtwin_sim` subprocess, `WS
/api/runs/{id}/stream` tails its real NDJSON log live as it's written,
`GET/POST /api/benchmarks` reads and records real measured history
(`scripts/record_benchmark.py`: the full C++ test suite's wall time plus a
FabTwin run's throughput and peak RSS under `/usr/bin/time -v`) — and a
React + TypeScript frontend (`dashboard/frontend/`) talking to it.

Three of the eight views ROADMAP.md's Phase 7 names are built: **Overview**
(configs, start a run, past runs), **Digital Twin** (a live WebSocket chart
of chamber pressure plus a sensor snapshot table, verified against a real
418-event run), and **Benchmarks** (history table, regression warnings, a
button that triggers a real new measurement). The other five — Wafer
Inspection, Predictive Maintenance, Equipment Control, Encrypted Analytics,
System Health — are not built, and are not disguised as working: they are
absent from the nav bar entirely, and navigating to one of their paths
directly shows an honest "not built yet" page rather than a broken link or
a fake control. Verified end to end with a headless browser: started a
real run, watched it stream live to completion, recorded a real benchmark,
loaded the placeholder — zero console errors.

**GPU kernel optimization** (the other half of Phase 7's "optimization and
dashboard" scope) is explicitly not attempted: it needs real CUDA kernels
to measure a genuine before/after against, and WaferVision's CUDA kernels
do not exist yet (§2 above) — this project's rule against claiming GPU
acceleration without kernels that actually execute applies here too.
Benchmark history with regression detection and memory profiling, the
scope line's other two items, are real and built.

A real environment finding from building this: Vite's default file watcher
does not reliably see changes written through the Windows filesystem path
to a file on this WSL2 VM's Windows-mounted drive — confirmed directly,
and worked around with polling (`dashboard/frontend/vite.config.ts`).

---

## Technology stack

| Layer | Choice | Why |
|---|---|---|
| Simulation core | **C++20** | the performance-sensitive and hardware-adjacent parts |
| GPU | **CUDA** (optional, detected) | custom kernels with measured CPU comparison |
| Parallel CPU | **OpenMP** (optional, detected) | fair multi-threaded CPU baseline |
| Build | **CMake 3.22+** | CPU-only by default; CUDA opt-in |
| Differential oracle | **Rust** (FabControl's state machine, re-implemented independently) | catches transcription errors a single implementation's own tests cannot; never linked, links into nothing |
| ML / analysis | **Python 3.11+**, numpy | FabPredict's detectors, including a from-scratch isolation forest (ADR 0005) |
| Cryptography | **CKKS** via OpenFHE 1.5.1 (CPU) | real homomorphic arithmetic, never substituted; GPU-Resident-Library surveyed read-only (see FabCrypt above) |
| Dashboard | **React + TypeScript + FastAPI** | real REST + WebSocket backend, 3 of 8 views wired (§7) |
| C++ dependencies | **none** | [ADR 0002](docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md) |

The no-dependency rule is a real constraint with a real cost — roughly 1,100
lines of JSON parser, test harness, RNG, config loader and logger that a
dependency would have provided. It was taken because `sudo` needs a password on
the development machine (so `apt install` is unavailable to an automated build)
and because a reviewer should be able to clone and run with a compiler and
nothing else. The judgement is that a reviewer can read all 1,100 lines, and
cannot read nlohmann/json.

---

## Hardware and software requirements

Full detail in [`docs/HARDWARE_REQUIREMENTS.md`](docs/HARDWARE_REQUIREMENTS.md).

**To build and run everything that currently exists:** a C++20 compiler
(g++ 13+ or clang 16+) and CMake 3.22+. No GPU, no network, no package manager.

**Reference environment**, which is what every documented command and every
benchmark records:

| | |
|---|---|
| OS | WSL Ubuntu 24.04.4 on Windows 11 ([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)) |
| Compiler | g++ 13.3.0 |
| CMake | 3.28.3 |
| CPU | 16 logical cores |
| RAM | 15.8 GB |
| GPU | NVIDIA RTX 2060 Max-Q, 6 GiB, **sm_75** |
| CUDA | 13.2, driver 595.97 |

A Windows-native build is **not claimed to work** and is not tested: the host
has no usable MSVC/CUDA combination. Claiming an untested platform is exactly
what this repository must not do.

---

## Engineering practices

**Reproducibility.** One seed reproduces one run exactly, including every event
id. Both the PRNG *and* its distributions are implemented here, because the C++
standard specifies engines but not distributions and the three major standard
libraries genuinely differ. `test_determinism` asserts it by writing two runs to
disk and diffing them line by line. **The one exception is FabCrypt**: OpenFHE
generates each CKKS keypair with its own internal randomness, not this
project's seeded `fabsim::Rng`, so the *decrypted values* reproduce exactly
but the CKKS *approximation error magnitude* varies run to run (both
measurements in §5 and `docs/BENCHMARKS.md` are real, just not bit-exact on
a re-run).

**Tests assert relations, not remembered output.** The vacuum model is checked
against $P = Q/S_{eff}$ from the throughput equation; the thermal model against
the 63.2% first-order crossing after one computed time constant; the rate model
against its configured power-law exponent. A failure therefore means the physics
is wrong, not that a number moved.

**Benchmarks will be honest.** Every measurement records hardware, software
versions, compiler flags, build mode, input size, repetitions, warm-up and
variation. No Debug-CPU-versus-Release-GPU comparisons. No invented numbers. A
benchmark that cannot run on the available hardware is marked **pending**, not
estimated. See [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md).

**Ground truth stays out of the data.** Injected fault labels go to the run
manifest, never the telemetry stream — a test scans the whole stream and fails
if one leaks. Otherwise any detection result measured against them would be
worthless.

**Bugs are recorded, not quietly fixed.** Five real defects that running the
simulation exposed are documented in
[`projects/fabtwin/README.md`](projects/fabtwin/README.md#bugs-this-caught),
each with the regression test that now covers it. The most instructive: the ESC
heater was undersized at 3000 W against a 3375 W steady requirement, so it
saturated permanently and the temperature loop had no authority at all — and it
*looked* fine because the saturated equilibrium happened to land near the
setpoint.

---

## Repository layout

```
shared/              the cross-project contract
  schemas/v1/        8 JSON Schemas — the single source of truth
  include/ src/      fabsim_shared: JSON, RNG, config, logging, event bus, SHA-256
  tests/             6 suites
projects/
  fabtwin/           ✅ the digital twin
  wafervision/       ✅ the inspection pipeline (CPU path)
  fabpredict/        ✅ the staged detectors (Python)
  fabcontrol/        ✅ the equipment controller
  fabcrypt/          ✅ CKKS cross-facility aggregation (OpenFHE CPU)
  integration/       ✅ fabsim_unified_demo -- Phase 6's single process
docs/
  ARCHITECTURE.md    how the pieces fit
  SEMICONDUCTOR_PROCESS_OVERVIEW.md
  HARDWARE_REQUIREMENTS.md
  BENCHMARKS.md      methodology, and results as they are measured
  DESIGN_DECISIONS/  numbered ADRs
scripts/             build.sh, run_tests.sh, demo.sh, compare_runs.py,
                     integrated_demo.sh, split_integrated_log.py
dashboard/           ⚠️ backend real (FastAPI); frontend 3 of 8 views wired
  backend/           app/{main,runs,benchmarks}.py + tests/
  frontend/          React + TypeScript (Vite)
benchmarks/          history.jsonl -- gitignored, measured local history (scripts/record_benchmark.py)
```

---

## Testing status

```
$ scripts/run_tests.sh
[build/bin/test_fabcontrol_controller]     24 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabcontrol_interlocks]     11 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabcontrol_state_machine]  30 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabtwin_chamber]           23 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabtwin_controller]        11 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabtwin_determinism]        8 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabtwin_models]            46 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabtwin_tool]              24 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_config]             17 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_event_bus]          14 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_events]             16 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_json]               17 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_rng]                16 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_wafervision_generator]      6 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_wafervision_image]          6 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_wafervision_inspector]      3 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_wafervision_pipeline]      20 case(s), 0 failed, 0 assertion failure(s)
---
suites: 22 | cases: 327 | failed cases: 0 | assertion failures: 0
```

Clean build under `-Wall -Wextra -Wpedantic -Wshadow -Wconversion
-Wsign-conversion -Wold-style-cast -Wdouble-promotion` with no warnings —
verified with **gcc 13.3 Release, gcc Debug and clang Release, all with
`-Werror`**, via `scripts/ci_local.sh`.

That script mirrors the CI workflow so it can be verified before CI has ever
run, and it reports a check whose tool is missing as SKIP with the reason rather
than as a silent pass. It has already earned its place: it caught two real
portability defects that would otherwise have failed the first push — a GNU
variadic-macro extension (`,##__VA_ARGS__`) that clang rejects under `-Werror`,
and an unused lambda capture.

```
  PASS  cpp-release build (-Werror) and ctest
  PASS  cpp-debug build (-Werror) and ctest
  PASS  cpp-clang build (-Werror) and ctest
  PASS  schemas-json (every file parses)
  PASS  schema-conformance (real events)
  PASS  determinism (two processes, identical logs)
  PASS  clang-format (pinned 19.1.7)
  PASS  clang-tidy (pinned 19.1.0)
  PASS  docs (links, required files, declared counts)
  PASS  ruff check / ruff format / mypy
  PASS  fabpredict unit tests
  PASS  dashboard backend unit tests
  PASS  cross-language (C++ vs Rust transition table)
  PASS  demo smoke configuration runs
  PASS  integrated pipeline (Phase 6)
```

**CI runs on GitHub and is green.** `.github/workflows/ci.yml` has executed
successfully on `main` — 12/12 jobs passing as of the current commit (see
[Actions](https://github.com/samfrazerdutton/FabSim-Lab/actions)). Exactly
two of those jobs cannot be exercised through `scripts/ci_local.sh` on this
dev machine: the bare-container build (needs a clean container with nothing
but a compiler and CMake) and the gitleaks secret scan (not wired into
`ci_local.sh` as a standing local check, though it has been run manually
against this repository's full history and found zero leaks — see
`NEXT_SESSION.md`'s publication-status entry). Both pass on GitHub itself.

**No CUDA execution tests have run yet** — there is no CUDA code yet. When there
is, GPU tests will be marked as requiring local or self-hosted hardware, because
GitHub-hosted runners have no NVIDIA GPU and pretending otherwise would be
dishonest. The schema conformance test additionally validates **1289 real
emitted events** against the shipped schemas, cross-checked by two independent
validators that must agree, and its own negative control is verified: a log with
one corrupted field is detected and the test exits non-zero.

---

## Known limitations

* **No GPU-Resident-Library-backed FabCrypt backend; 5 of the dashboard's 8
  named views are not built; no GPU kernel optimization (no CUDA kernels
  exist yet to optimize).** The status table above is the authority.
* `ClusterTool`'s own scheduler is not rewired through FabControl's command
  surface — a deliberately scoped, separately-tracked decision (see
  `NEXT_SESSION.md`), not a gap this phase's unified pipeline needed to
  close.
* The physical models are simplified and uncalibrated. The etch-rate law is
  phenomenological with illustrative coefficients; absolute magnitudes are
  arbitrary and only the response structure is meaningful.
* No spatial fields anywhere — no CFD, plasma sheath, species transport or
  surface chemistry. Centre-to-edge behaviour is imposed, not computed.
* `wafer_temperature_virtual` is a model estimate, not an instrument.
* The cluster-tool scheduler is a simple priority rule, not an optimizing
  dispatcher.
* No cross-process or cross-machine transport. The event bus is in-process plus
  an NDJSON file; `EventSink` is the seam a broker would plug into.
* Windows-native builds are untested.

---

## Roadmap

[`ROADMAP.md`](ROADMAP.md) has the full plan.
[`NEXT_SESSION.md`](NEXT_SESSION.md) records exactly where work stopped, what
was verified, and the next concrete tasks.

Near term, in order: the remaining 5 of 8 dashboard views → release audit.
WaferVision's CUDA kernels (the CPU path is done and tested; GPU
acceleration is the open part, and a prerequisite for genuine GPU kernel
optimization numbers) remain an open, scoped item alongside them.
FabControl, WaferVision's CPU path, FabPredict, FabCrypt's CKKS (CPU)
backend, the unified multi-facility integration, and the dashboard's
backend plus its first 3 views are all done.

## Contributing & security

[`CONTRIBUTING.md`](CONTRIBUTING.md) · [`SECURITY.md`](SECURITY.md) ·
[`CHANGELOG.md`](CHANGELOG.md)

## License

MIT — see [`LICENSE`](LICENSE).

`GPU-Resident-Library` is a **separate project** by the same author and is not
vendored here. It will be integrated through a documented interface, unmodified,
preserving its own build and test system.
