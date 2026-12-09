# Roadmap

Where the project is and what comes next. The
[README status table](README.md#honest-status) is the authority on what works;
this is the plan.

---

## Progress

| Phase | Deliverable | Status |
|---|---|---|
| **0** | Repository, versioned schemas, shared C++ foundation, build and test infrastructure | ✅ **done** |
| **1** | FabTwin: coupled physics, closed-loop control, cluster tool, fault injection | ✅ **done** |
| **2** | FabControl: equipment state machine, interlocks, command admission | ⬜ next |
| **3** | WaferVision: inspection pipeline, CPU path then custom CUDA kernels | ⬜ |
| **4** | FabPredict: telemetry ingestion, staged anomaly detection, evaluation | ⬜ |
| **5** | FabCrypt: CKKS backend interface, encrypted aggregation, measurements | ⬜ |
| **6** | Unified integration: one end-to-end pipeline across all five | ⬜ |
| **7** | Optimization, dashboard, benchmark history, regression suite | ⬜ |
| **8** | Release audit: verify every documented command, tag a stable version | ⬜ |

---

## Phase 0 — foundation ✅

Delivered:

* Eight JSON Schema documents defining the envelope and seven payload types,
  with explicit versioning rules.
* `fabsim_shared`: JSON value/parser/serializer, deterministic RNG with
  hand-written distributions, typed event builders, event bus with NDJSON sink
  and replay reader, strict config loader, structured logging, test harness.
  **80 test cases.**
* CMake build: CPU-only by default, CUDA and OpenMP both detected rather than
  assumed, projects added only once they have a build file.
* Schema conformance test validating real emitted events against the shipped
  schemas, cross-checked by two independent validators.
* ADRs 0001–0003.

## Phase 1 — FabTwin ✅

Delivered: six coupled physical models, two PI control loops with sign-agnostic
anti-windup, a twelve-sensor observation layer, eight fault kinds that perturb
model parameters, load locks, a serialized vacuum robot, concurrent chambers, a
scheduler, the eleven-stage wafer lifecycle, and byte-level determinism.
**112 test cases.**

Measured: healthy 25-wafer lot 25/25 within spec at 59.2 wafers/hour; the same
lot with seven injected faults 14/25 at 54.9 wafers/hour.

Details and the five real bugs this phase exposed are in
[`projects/fabtwin/README.md`](projects/fabtwin/README.md).

---

## Phase 2 — FabControl ⬜ (next)

**Why this is next rather than WaferVision.** FabTwin is already structured
around the boundary FabControl occupies — `Chamber` deliberately does not decide
whether it is allowed to process — so the interface exists and is unexercised.
An unexercised interface is a guess. Closing it now, while the design rationale
is fresh, is cheaper than closing it after three more projects have been built
against the assumption.

**Scope**

* Nine-state deterministic state machine
  (`OFFLINE · INITIALIZING · IDLE · READY · PROCESSING · PAUSED · FAULT ·
  RECOVERY · EMERGENCY_STOP`), with the full transition table and every invalid
  transition explicitly rejected and reported.
* Command admission: `initialize · start · pause · resume · stop · reset ·
  read_telemetry · set_parameter`.
* Simulated safety interlocks evaluated **inside the transition guard**, so no
  ordinary application command can bypass one. Emergency stop reachable from
  every state, leaving only through an explicit clear.
* `equipment.state_change` events, including `interlocks_violated`.
* A versioned command API between FabControl and FabTwin, replacing the tool's
  direct scheduling calls.
* Rust for the state machine core, exposed over a C ABI, with the C++ side
  owning command processing and telemetry. Rust is used here because exhaustive
  matching over a state × command product and `#[non_exhaustive]`-style
  evolution are exactly what it is good at — not for appearance. If that
  justification does not survive implementation, it will be recorded as a
  reversal rather than quietly kept.
* Deterministic tests: every valid transition, every invalid transition,
  concurrent command handling, fault injection, emergency stop from each state,
  recovery gating, repeated initialization, invalid input, shutdown.

**Build note:** `cargo` is installed on the Windows host and not in WSL
([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)),
so the Rust crate is built and tested on Windows and in CI, and the C++ side
links its C ABI.

**Done when** the state machine has a documented diagram, exhaustive transition
tests, interlocks that provably cannot be bypassed from the command surface,
and FabTwin driven through it rather than directly.

## Phase 3 — WaferVision ⬜

**Scope**

* Own PGM/PPM image I/O — keeps the zero-dependency rule, and OpenCV is not
  installable on the development machine anyway.
* Synthetic wafer-image generator driven by FabTwin's **per-zone** process
  result, so a process-signature defect lands where the physics says it should
  rather than at random. Synthetic data will be labelled synthetic everywhere
  it appears.
* CPU pipeline first, correct and tested: preprocess → wafer-region
  segmentation → threshold → morphology → connected-component labelling →
  feature extraction (area, centroid, bounding box, second-moment elongation) →
  rule-based classification → radial defect map → statistics → report.
* **Then** custom CUDA kernels for the data-parallel stages, each validated
  against the CPU implementation for bit-identical or documented-tolerance
  agreement before any timing is taken. Correctness first, every time.
* Benchmarks following [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md): CPU, kernel,
  H2D, D2H, end-to-end, peak device memory, across several image sizes, with
  warm-up and repetitions.
* Tiled processing, because 6 GiB of VRAM is a real bound.
* `inspection.result` and `defect.statistics` events.

**Explicitly not** calling a GPU library and describing it as CUDA
acceleration. Connected-component labelling on the GPU is the genuinely hard
one and will be approached as a real problem.

**Done when** a defect map is produced by both paths with matching results, and
the benchmark table is populated with measured numbers on the documented
hardware.

## Phase 4 — FabPredict ⬜

**Scope**, staged from reliable to complex so each step earns its place:

1. Static thresholds — the baseline any detector must beat.
2. Rolling-window z-score.
3. EWMA drift detection.
4. Isolation forest (implemented in numpy; justified in an ADR).
5. Multivariate residual model, to exploit the correlated pump-health signals
   that three independent thresholds cannot.

Each evaluated on **detection latency and false-positive rate** against
FabTwin's ground-truth manifest — which the detector cannot see, because labels
never enter the telemetry stream.

* `maintenance.alert` events carrying the signal evidence that produced them,
  so a finding is auditable rather than trusted.
* Composite health score, documented as a heuristic aggregate and **not** a
  validated remaining-useful-life estimate.
* Historical replay from a recorded log.

**Done when** each detector has measured latency and false-positive numbers on
labelled runs, and the staged comparison shows what each stage actually bought.

## Phase 5 — FabCrypt ⬜

**Scope**

* A backend interface with two implementations: OpenFHE CPU (portable, always
  available where OpenFHE is installed) and
  [GPU-Resident-Library](https://github.com/samfrazerdutton/GPU-Resident-Library)
  where present. That library is a **separate project**, used unmodified,
  preserving its own build and test system.
* Several simulated facilities encrypting their `defect.statistics` metrics;
  the analytics service computing aggregates on ciphertexts; an authorized
  evaluator decrypting only the final result.
* A **precise threat model** — what an honest-but-curious analytics service
  learns, what the public metadata reveals, what the scheme does *not* protect
  against. "We used homomorphic encryption" is not a privacy guarantee.
* CKKS limitations documented as first-class results: approximation error
  against the plaintext computation, multiplicative depth budget, scale
  management, key custody.
* Measured encrypt / add / multiply / decrypt times, memory, approximation
  error, and scaling with input size; CPU versus GPU where comparable.

**Explicitly not** substituting plaintext arithmetic for encrypted arithmetic
anywhere, and not claiming a GPU result the hardware did not produce.

## Phase 6 — unified integration ⬜

One process, one event bus, one run: FabTwin simulates, FabControl coordinates,
WaferVision inspects, FabPredict analyses, FabCrypt aggregates across simulated
facilities. Multiple facilities and multiple chambers. A single command that
executes the whole pipeline and writes one readable log.

## Phase 7 — optimization and dashboard ⬜

React + TypeScript frontend, FastAPI backend, WebSocket telemetry, REST for
configuration and history. Eight views: overview, digital twin, wafer
inspection, predictive maintenance, equipment control, encrypted analytics,
benchmarks, system health.

Every element wired to real backend behaviour. **No fake buttons, no hardcoded
success messages.** An unimplemented control is absent, not decorative.

Also: benchmark history with regression detection, GPU kernel optimization with
before/after measurements, and memory profiling.

## Phase 8 — release ⬜

Audit every documented command by running it from a clean clone. Re-run the
full suite. Capture genuine screenshots of real output. Write release notes
that distinguish implemented from planned. Tag.

---

## Things deliberately deferred

Recorded so they read as decisions rather than oversights.

| Deferred | Why |
|---|---|
| Spatial physics (CFD, plasma sheath, species transport) | a research project in itself, and the lumped models already produce the causal coupling the platform needs |
| A message broker | the in-process bus plus an NDJSON log serves every current consumer; `EventSink` is the seam one would plug into ([ADR 0003](docs/DESIGN_DECISIONS/0003-ndjson-event-log.md)) |
| Deep learning defect classification | the rule-based classifier has to work and be measured first, or there is no baseline to beat |
| Real CKKS bootstrapping | out of scope here; it is in progress in GPU-Resident-Library, where it belongs |
| Windows-native build | no usable MSVC/CUDA combination on the development host ([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)) |
| Chamber-matching and seasoning drift over hundreds of wafers | needs a longer-horizon simulation mode; interesting, and not needed for any current consumer |

---

## How this document stays honest

Three mechanisms, so the roadmap cannot drift from the code:

* `scripts/check_docs.py` fails if the README status table marks a project as
  working while its source directory is empty, or marks one as not started
  while it quietly contains an implementation.
* The same script fails if any document claims a test-case count the suites do
  not report.
* `NEXT_SESSION.md` records the actual state at the end of each working
  session: commit, what was verified, what failed, and the next concrete tasks.
