# Architecture

How the pieces of FabSim-Lab fit together, what is built, and what the
boundaries between the parts are.

> Status markers: ✅ implemented and tested · 🔲 designed, not built. The root
> [README status table](../README.md#honest-status) is the authority.

---

## The shape of the system

```mermaid
flowchart TB
    subgraph contract ["The contract — shared/ ✅"]
        direction LR
        SCHEMA["schemas/v1/<br/>8 JSON Schema documents<br/><b>single source of truth</b>"]
        CPP["fabsim_shared (C++)<br/>Envelope + typed payload builders"]
        PY["fabsim_schema (Python) 🔲"]
        CONF["tests/test_schema_conformance.py ✅<br/>validates real emitted events"]
        SCHEMA -.->|"hand-written to match"| CPP
        SCHEMA -.->|"hand-written to match"| PY
        CPP --> CONF
        SCHEMA --> CONF
    end

    subgraph producers ["Producers"]
        TWIN["<b>FabTwin ✅</b><br/>equipment.telemetry<br/>wafer.process_event"]
        CTRL["<b>FabControl ✅</b><br/>equipment.state_change<br/>equipment.telemetry"]
        VIS["<b>WaferVision ✅</b><br/>inspection.result<br/>defect.statistics"]
        PRED["<b>FabPredict ✅</b><br/>maintenance.alert"]
        FAC["<b>FabCrypt ✅</b><br/>analytics.encrypted_request"]
    end

    BUS(("<b>EventBus ✅</b><br/>in-process fan-out<br/>+ NDJSON sink"))

    subgraph consumers ["Consumers"]
        VIS2["WaferVision 🔲<br/>reads wafer.process_event"]
        PRED2["<b>FabPredict ✅</b><br/>reads telemetry<br/>(state_change not yet used)"]
        CRYPT["<b>FabCrypt ✅</b><br/>reads defect.statistics"]
        DASH["dashboard 🔲"]
        REPLAY["replay / regression ✅<br/>NdjsonFileReader"]
    end

    TWIN --> BUS
    CTRL --> BUS
    VIS --> BUS
    PRED --> BUS
    FAC --> BUS
    BUS --> VIS2
    BUS --> PRED2
    BUS --> CRYPT
    BUS --> DASH
    BUS --> REPLAY

    CPP --> producers

    style contract fill:#e8f4ea,stroke:#2d6a4f
    style TWIN fill:#e8f4ea,stroke:#2d6a4f
    style CTRL fill:#e8f4ea,stroke:#2d6a4f
    style VIS fill:#e8f4ea,stroke:#2d6a4f
    style PRED fill:#e8f4ea,stroke:#2d6a4f
    style PRED2 fill:#e8f4ea,stroke:#2d6a4f
    style BUS fill:#e8f4ea,stroke:#2d6a4f
    style REPLAY fill:#e8f4ea,stroke:#2d6a4f
```

`VIS2` ("WaferVision reads wafer.process_event") is left 🔲 deliberately: the
real integration FabTwin → WaferVision uses is `ClusterTool::set_inspection_hook`,
an in-process function call at `inspection_queued`, not a bus subscription to
`wafer.process_event`. WaferVision never parses that event type; it receives
the wafer's identity and per-zone process result directly. See the seam table
below.

Three structural choices define the platform.

**One schema, three implementations, one conformance test.** The JSON Schema
documents under `shared/schemas/v1/` are the source of truth. The C++ and
Python representations are hand-written to match. Hand-written code drifts from
its spec, so `tests/test_schema_conformance.py` runs the real simulator and
validates **every event it emits** against the shipped schemas — 1,289 events
on the current fault-demo configuration, cross-checked by two independent
validators that must agree.

**Transport and durability are the same bytes.** `EventBus` fans `Envelope`
objects out to in-process subscribers without serializing, so the integrated
pipeline runs in one process with no transport overhead. A `NdjsonFileSink`
runs alongside it, so the run is fully recorded at the same time, and that
recording is the replay format, the dashboard's history source, and the input
to offline evaluation. See
[ADR 0003](DESIGN_DECISIONS/0003-ndjson-event-log.md).

**Physics and safety live in different components.** `fabtwin::Chamber`
deliberately does not decide whether it is allowed to process. That decision —
command admission, interlocking, the equipment state machine — belongs to
FabControl. A simulator in which the physics can bypass the interlocks teaches
exactly the wrong lesson about equipment software.

---

## The event contract

Every message is an **envelope** with a typed payload. Common fields live on
the envelope so a consumer can route, order and filter a stream without
understanding the payload type.

```json
{
  "schema_version": "1.1.0",
  "event_type": "equipment.telemetry",
  "event_id": "b1d013c0dbba095eba311c46f30a2da1",
  "timestamp_utc": "2026-12-09T00:28:57.217918Z",
  "sim_time_s": 123.45,
  "facility_id": "FAB-A",
  "equipment_id": "ETCH-01",
  "sequence": 1024,
  "producer": "fabtwin",
  "payload": { "...": "type-specific" }
}
```

| Field | Why it is on the envelope |
|---|---|
| `schema_version` | A consumer must reject an incompatible major version rather than guess. |
| `event_type` | Routing without parsing the payload. |
| `event_id` | **Derived**, not random: `f(run_seed, producer, sequence)`. A replay of the same run reproduces the same ids, which is what makes two runs byte-diffable. |
| `timestamp_utc` | Wall-clock emission time. The one field that cannot be reproducible. |
| `sim_time_s` | Simulated time, unaffected by acceleration or replay. The field analysis should use. |
| `facility_id` / `equipment_id` | Routing and filtering. `equipment_id` is absent for facility-level events. |
| `sequence` | Monotonic **per producer**. A gap means a genuinely dropped event. |
| `producer` | Which `Publisher` emitted it, e.g. `fabtwin`, `wafervision`. Added in 1.1.0 once a second real producer started sharing a bus with FabTwin -- without it, "per producer" in the row above was not externally checkable, only true by construction. |

Seven payload types, each with its own schema:

| `event_type` | Producer | Consumers | Status |
|---|---|---|---|
| `equipment.telemetry` | FabTwin, FabControl | FabPredict, dashboard | ✅ |
| `wafer.process_event` | FabTwin | WaferVision, dashboard | ✅ |
| `equipment.state_change` | FabControl | FabTwin, FabPredict, dashboard | ✅ |
| `inspection.result` | WaferVision | FabTwin, FabPredict, dashboard | ✅ |
| `defect.statistics` | WaferVision | FabCrypt, dashboard | ✅ |
| `maintenance.alert` | FabPredict | FabControl, dashboard | ✅ |
| `analytics.encrypted_request` | FabCrypt (`Facility`) | FabCrypt (`Aggregator`) | ✅ (no consumer outside FabCrypt yet) |

### Versioning

`MAJOR.MINOR.PATCH`, with rules in
[`shared/schemas/v1/README.md`](../shared/schemas/v1/README.md). A **minor**
bump adds optional fields and consumers of an earlier minor must keep working;
a **major** bump lands in a new directory (`v2/`) while `v1` stays on disk and
keeps being validated. `fabsim::Envelope::from_json` rejects a foreign major
version rather than attempting to interpret it.

---

## Shared C++ foundation ✅

`fabsim_shared` is a static library with no third-party dependencies
([ADR 0002](DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md)).

| Component | Responsibility | Notable property |
|---|---|---|
| `json.hpp/cpp` | value type, parser, serializer | insertion-ordered objects, so output is byte-stable and diffable; doubles round-trip; integers stay integers; non-finite values are rejected rather than silently becoming `null` |
| `rng.hpp` | xoshiro256++ with SplitMix64 seeding, own distributions | both engine *and* distributions are specified here, because the C++ standard specifies only the former and the three major standard libraries genuinely differ |
| `events.hpp/cpp` | envelope, typed payload builders | validates what the schema constrains and throws **at the emission site**, so a producer bug surfaces there and not in a consumer hours later |
| `event_bus.hpp/cpp` | pub/sub, NDJSON sink, bounded memory sink, replay reader | a throwing subscriber is counted, not hidden; a malformed log line is reported with its line number |
| `config.hpp/cpp` | JSON config with dotted paths | strict: a present key of the wrong type is an error, never a silent default |
| `logging.hpp/cpp` | leveled structured logging, text or JSON | operational diagnostics only — anything a consumer should analyse goes through the schema instead |
| `test_harness.hpp` | ~230-line test framework | see ADR 0002 for why not GoogleTest |

### Determinism

The guarantee is: **one seed reproduces one run exactly, including every event
id.** It is load-bearing — it is what makes a regression baseline possible, what
lets two detector configurations be compared on identical telemetry, and what
makes a recorded log a faithful replay rather than an approximation.

It rests on three mechanisms:

1. **A specified PRNG and specified distributions.**
2. **Per-label derived streams.** Each sensor draws from
   `Rng::derive("ETCH-01.chamber_pressure")`, so adding a sensor does not
   perturb the numbers an existing sensor sees — which keeps regression
   baselines stable as the simulation grows.
3. **A single fixed advance order** in the simulation loop: plant, then
   transport, then scheduling. No threads inside the simulation.

Asserted at the level that matters: `test_determinism` writes two runs to disk
and compares them line by line, with only `timestamp_utc` permitted to differ,
and separately asserts that two *different* seeds do diverge — so
reproducibility is not being achieved by the simulation being degenerate.

---

## FabTwin ✅

The digital twin. Detail in
[`projects/fabtwin/README.md`](../projects/fabtwin/README.md) and
[`projects/fabtwin/docs/MODELS.md`](../projects/fabtwin/docs/MODELS.md).

```mermaid
flowchart LR
    subgraph chamber ["Chamber — one process module"]
        direction TB
        PI1["pressure PI<br/>→ throttle position"]
        PI2["temperature PI<br/>→ ESC thermal power"]
        VAC["VacuumModel"]
        THERM["ThermalModel"]
        MFC["MfcModel"]
        RF["RfModel"]
        RATE["RateModel<br/>+ RateIntegrator"]
        PUMP["PumpHealthModel"]
        SENS["12 Sensors<br/>noise · bias · quantization · staleness"]

        PI1 --> VAC
        MFC -->|delivered flow| VAC
        PI2 --> THERM
        RF -->|delivered power| THERM
        VAC -->|pressure| PI1
        THERM -->|chuck temp| PI2
        THERM -->|wafer temp| RATE
        RF --> RATE
        MFC --> RATE
        VAC --> RATE
        VAC -->|load| PUMP
        VAC --> SENS
        THERM --> SENS
        MFC --> SENS
        RF --> SENS
        PUMP --> SENS
    end

    FAULTS["FaultInjector"] -.->|"perturbs MODEL PARAMETERS"| VAC
    FAULTS -.-> THERM
    FAULTS -.-> MFC
    FAULTS -.-> RF
    FAULTS -.-> PUMP
    SENS --> OUT["TelemetryPayload"]
    RATE --> RESULT["ProcessOutcome<br/>per-zone thickness"]
```

The key architectural property: **faults enter at the model parameters, and the
sensor layer is the last stage.** Nothing can write directly into a telemetry
value, so every fault signature a detector sees has been produced by the
physics.

### Cluster tool

The `ClusterTool` owns the load locks, one vacuum robot and N chambers, and
advances them all on a fixed step while a scheduler allocates the serialized
resources.

```mermaid
sequenceDiagram
    participant S as scheduler
    participant L as LL-01
    participant R as ROBOT-01
    participant C as ETCH-01
    participant B as EventBus

    Note over S: priority 1 — unload before load,<br/>because a chamber holding a<br/>finished wafer is blocked
    S->>L: load_wafer(W01) when at atmosphere
    L->>B: wafer.process_event loadlock_enter
    L->>L: pump down to transfer pressure
    L->>B: wafer.process_event chamber_pumpdown
    S->>R: begin_move(LL-01 → ETCH-01)
    R->>B: wafer.process_event robot_transfer_in
    Note over R: the robot is SERIALIZED —<br/>no other move can start
    R->>C: start_recipe(W01)
    C->>B: wafer.process_event recipe_stabilize
    C->>C: loops settle, then process
    C->>B: wafer.process_event processing
    C->>B: wafer.process_event recipe_complete + process_result
    S->>R: begin_move(ETCH-01 → LL-01)
    R->>C: release_wafer()
    Note over C: only now is the module free
    L->>L: vent
    L->>B: wafer.process_event complete
    Note over S: inspection hook fires → WaferVision
```

`Chamber::release_wafer()` exists because of a real bug: without it the module
kept reporting an occupant forever and the scheduler stalled the lot after one
wafer.

---

## Integration seams

The points at which each project attaches to another. Most are built and
demonstrated end to end; `FabPredict → FabControl` is the one still waiting
on a consumer.

| Seam | Mechanism | Status |
|---|---|---|
| FabTwin → WaferVision | `ClusterTool::set_inspection_hook(fn)` — receives the wafer identity and its **per-zone** process result, so an inspector can place process-signature defects where the physics says they belong instead of scattering them at random | ✅ built and demonstrated end to end (`wafervision_demo`) |
| FabTwin → FabPredict | the `equipment.telemetry` stream, in-process via `EventBus::subscribe` or offline from the NDJSON log | ✅ built and demonstrated against a real fault-injected lot |
| FabControl ↔ FabTwin | `EquipmentController` drives a `fabtwin::Chamber` through `request_pumpdown` (on `CmdInitialize`) and `start_recipe`/`abort_recipe` (on `submit_start`/stop-family commands), plus the `ChamberPhase` and limit-violation accessors, and publishes into the same event bus. It never calls `request_vent` or `release_wafer` -- it has no concept of a robot or loadlock at all, so venting and physical wafer removal are `ClusterTool`'s transport choreography, not something this seam covers | ✅ built and demonstrated end to end (`fabcontrol_demo`, and Phase 6's qualification-chamber scenario in `fabsim_unified_demo`); `ClusterTool`'s own scheduler does not issue its two command moments (pumpdown-initiate, per-wafer start) through a controller -- a real, bounded, deliberately deferred decision, not an oversight (see `NEXT_SESSION.md`) |
| FabPredict → FabControl | `maintenance.alert` events | ✅ producer exists and is tested; no consumer yet |
| WaferVision → FabCrypt | `defect.statistics` events, whose `metrics` object is exactly the vector FabCrypt encrypts | ✅ built and demonstrated end to end (`fabcrypt_demo` reads real `wafervision_demo` logs) |

### Ground truth stays outside the data

Injected fault labels and activation times go to the **run manifest**, never to
the telemetry stream. This is enforced, not merely intended:
`faults_appear_in_the_summary_manifest_and_not_in_telemetry` scans the entire
published stream and fails if a label leaks, and the schema conformance test
does the same on the written log.

Without that separation, any detection latency or false-positive rate measured
against those labels would be worthless.

---

## Components built after the foundation

### FabControl ✅

Built in Phase 2 ([ROADMAP](../ROADMAP.md#phase-2--fabcontrol-), the real bugs
it caught are in
[ADR 0004](DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md)).
Listed here because the diagram below predates the implementation and the
actual transition table (18 triggers, not the 9 labelled below) is the
authority; this stays as the simplified illustration it always was.

```mermaid
stateDiagram-v2
    [*] --> OFFLINE
    OFFLINE --> INITIALIZING: cmd.initialize
    INITIALIZING --> IDLE: self-test passes
    INITIALIZING --> FAULT: self-test fails
    IDLE --> READY: conditions inside limits
    READY --> IDLE: conditions leave limits
    READY --> PROCESSING: cmd.start (interlocks pass)
    PROCESSING --> PAUSED: cmd.pause
    PAUSED --> PROCESSING: cmd.resume
    PAUSED --> IDLE: cmd.stop
    PROCESSING --> IDLE: recipe complete
    PROCESSING --> FAULT: interlock or limit violated
    FAULT --> RECOVERY: cmd.reset
    RECOVERY --> IDLE: conditions revalidated
    RECOVERY --> FAULT: revalidation fails
    OFFLINE --> EMERGENCY_STOP: estop
    INITIALIZING --> EMERGENCY_STOP: estop
    IDLE --> EMERGENCY_STOP: estop
    READY --> EMERGENCY_STOP: estop
    PROCESSING --> EMERGENCY_STOP: estop
    PAUSED --> EMERGENCY_STOP: estop
    FAULT --> EMERGENCY_STOP: estop
    RECOVERY --> EMERGENCY_STOP: estop
    EMERGENCY_STOP --> OFFLINE: cmd.clear_estop + physical reset
```

Emergency stop is reachable from every state and leaves only through an
explicit clear; `READY → PROCESSING` is the interlocked transition. The design
rule is that **no ordinary application command can bypass an interlock** — the
interlock evaluation sits inside the transition guard, not alongside it.

> Educational simulator only. It will not connect to real manufacturing
> equipment and will contain nothing that could bypass a real industrial safety
> system.

### WaferVision ✅ (CPU path)

Pipeline: ingest → preprocess → wafer-region segmentation (Otsu + connected
components) → threshold → morphology (open) → connected-component labelling
→ feature extraction (area, bbox, centroid, second-moment elongation) →
classification (rule-based: scratch / particle / surface_irregularity /
missing_region) → radial defect map → statistics → report. Full detail,
including the equal-area radial zone formula shared with FabTwin, in
[`projects/wafervision/README.md`](../projects/wafervision/README.md).

Two decisions already fixed: **custom CUDA kernels compared against genuine CPU
implementations** rather than library calls relabelled as acceleration, and its
**own PGM/PPM image I/O** to keep the zero-dependency rule. The absence of
OpenCV on the development machine turns the first from a discipline into a
necessity. The CPU path above is complete and tested; CUDA kernels are not yet
written -- see the project README for what that means for the "cpu_scalar"
backend label every current result carries.

### FabPredict ✅

Built in Phase 4 ([ROADMAP](../ROADMAP.md#phase-4--fabpredict-), real numbers
and the bug they exposed in
[`projects/fabpredict/README.md`](../projects/fabpredict/README.md)). Staged
detectors — static threshold, rolling z-score, EWMA drift, isolation forest
(from scratch, [ADR 0005](DESIGN_DECISIONS/0005-isolation-forest-from-scratch.md)),
multivariate residual — each scored on detection latency and false-positive
rate against a real fault-injected lot's ground-truth manifest, which no
detector sees: `evaluate.py` reads it only to score findings after the fact.
The `maintenance_alert` schema already requires every alert to carry the
**signal evidence** that produced it, so a finding can be audited rather
than trusted.

### FabCrypt ✅

```mermaid
flowchart LR
    A["Facility A<br/>defect.statistics"] -->|"encrypt under CKKS"| CA["ct_A"]
    B["Facility B"] -->|encrypt| CB["ct_B"]
    C["Facility C"] -->|encrypt| CC["ct_C"]
    CA --> SVC["Aggregator<br/><b>sees only ciphertexts</b><br/>homomorphic add / mul"]
    CB --> SVC
    CC --> SVC
    SVC --> AGG["ct_aggregate"]
    AGG -->|"only the Evaluator holds<br/>the secret key"| EVAL["Evaluator<br/>decrypt → aggregate result"]

    style SVC fill:#fff3cd,stroke:#856404
```

Built in Phase 5 ([ROADMAP](../ROADMAP.md#phase-5--fabcrypt-), real measured
error numbers in [`projects/fabcrypt/README.md`](../projects/fabcrypt/README.md)).
Backend behind the `CkksBackend` interface: real OpenFHE 1.5.1 CKKS
(`OpenfheBackend`, `"openfhe_cpu"`), with `OPENFHE_GPU=0` forced
unconditionally in its constructor — this OpenFHE build is silently
GPU-shadow-accelerated otherwise, a finding surfaced by reading (read-only)
[GPU-Resident-Library](https://github.com/samfrazerdutton/GPU-Resident-Library)'s
own CPU-baseline benchmark. That library's own primitives are kernel-level,
one layer below a usable encrypt/add/decrypt API; a second backend wiring
them in — as a **separate project, used unmodified** — is deferred rather
than attempted this phase; see
[ADR 0006](DESIGN_DECISIONS/0006-openfhe-cpu-backend-for-fabcrypt.md).

The threat model is stated precisely, in
[`projects/fabcrypt/docs/THREAT_MODEL.md`](../projects/fabcrypt/docs/THREAT_MODEL.md),
rather than claiming CKKS alone guarantees privacy: only ciphertext metadata
is in the clear, the SHA-256 digest is an **integrity check and not sender
authentication** (a test demonstrates a substituted ciphertext gets its own
valid-looking digest), and aggregation weights are public by construction
because the Aggregator needs them to compute the weighted sum.

### Unified integration ✅

Built in Phase 6 ([ROADMAP](../ROADMAP.md#phase-6--unified-integration-)).
`projects/integration/` adds no new library -- one demonstration binary,
`fabsim_unified_demo`, composing `fabtwin_core`, `wafervision_core` and
`fabcontrol_core` exactly as `wafervision_demo` and `fabcontrol_demo`
already compose a subset of them, just with two simulated facilities and
one FabControl-driven qualification chamber sharing a single `EventBus`
instead of one. `scripts/integrated_demo.sh` is the single command: it
runs that one binary, then FabPredict (per facility, via
`scripts/split_integrated_log.py` -- FabPredict's ground-truth matching
keys on `equipment_id` alone, so it must never see more than one
facility's events in one call) and FabCrypt (`fabcrypt_demo
--combined-log`, which keys on `facility_id` and has no such ambiguity)
against the one log the binary wrote.

`ClusterTool`'s own scheduler is untouched -- it is not rewired through
FabControl's command surface. That deeper integration remains a
deliberately scoped, separately-tracked decision (see "Integration seams"
above and `NEXT_SESSION.md`): FabControl's `EquipmentController` has no
concept of a robot or loadlock and never vents or releases a wafer, so
"FabControl coordinates" is demonstrated here by running FabControl for
real against its own equipment on the shared bus, not by claiming
authority over `ClusterTool`'s transport choreography it was never built
to have.

### Unified dashboard ⚠️ (3 of 8 views)

Built in Phase 7. `dashboard/backend/` is FastAPI serving real data: `POST
/api/runs` starts a genuine `fabtwin_sim` subprocess (`app/runs.py`,
`RunManager`); `WS /api/runs/{id}/stream` tails that run's real NDJSON log
live, one message per event, as the simulator writes it; `GET/POST
/api/benchmarks` reads and records real measured history
(`app/benchmarks.py` imports `scripts/record_benchmark.py`'s own
`regressions()` function directly, so the CLI and the API can never
disagree about what counts as a regression). `dashboard/frontend/` is
React + TypeScript (Vite): three of the eight views ROADMAP.md names are
wired to that live data (Overview, Digital Twin, Benchmarks); the other
five are not in the nav bar at all and resolve to an explicit "not built
yet" page rather than a disguised stub, per this project's own rule that
an unimplemented control is absent, not decorative.

A real environment finding from building it: Vite's default file watcher
does not reliably see changes written through the Windows filesystem path
to a file on this WSL2 VM's Windows-mounted drive (`/mnt/c/...`) — fixed
with polling (`dashboard/frontend/vite.config.ts`).

---

## Build architecture

```
CMakeLists.txt (root)
├── options: FABSIM_ENABLE_CUDA (OFF) · FABSIM_ENABLE_OPENMP (ON)
│            FABSIM_BUILD_TESTS (ON) · FABSIM_WERROR (OFF)
├── fabsim_warnings   INTERFACE target carrying the warning flags, so
│                     generated or third-party sources can opt out
├── shared/           fabsim_shared + 6 test binaries
└── projects/*/       added ONLY if the directory has a CMakeLists.txt
```

That last line is deliberate. A project directory without a build file is one
whose C++ component is not implemented, and the configuration summary printed
at the end of every configure reports which components were actually compiled —
so the build never claims more than exists.

CUDA and OpenMP are **detected, not assumed**. `FABSIM_ENABLE_CUDA=ON` with no
`nvcc` present emits a warning and builds the CPU paths; it does not fail, and
nothing then claims GPU results.

An unset `CMAKE_BUILD_TYPE` defaults to `Release` with a message saying so,
because an unoptimized build would make every CPU-versus-GPU number in
[`BENCHMARKS.md`](BENCHMARKS.md) a lie.
