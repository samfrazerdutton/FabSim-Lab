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
| **2** | FabControl: equipment state machine, interlocks, command admission | ✅ **done** |
| **3** | WaferVision: inspection pipeline, CPU path then custom CUDA kernels | ✅ CPU / ⬜ CUDA |
| **4** | FabPredict: telemetry ingestion, staged anomaly detection, evaluation | ✅ |
| **5** | FabCrypt: CKKS backend interface, encrypted aggregation, measurements | ✅ **done** |
| **6** | Unified integration: one end-to-end pipeline across all five | ✅ **done** |
| **7** | Optimization, dashboard, benchmark history, regression suite | ⚠️ **3 of 8 views** |
| **8** | Release audit: verify every documented command, tag a stable version | ⬜ |

---

## Phase 0 — foundation ✅

Delivered:

* Eight JSON Schema documents defining the envelope and seven payload types,
  with explicit versioning rules.
* `fabsim_shared`: JSON value/parser/serializer, deterministic RNG with
  hand-written distributions, typed event builders, event bus with NDJSON sink
  and replay reader, strict config loader, structured logging, test harness.
  5 test suites.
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
5 test suites.

Measured: healthy 25-wafer lot 25/25 within spec at 59.2 wafers/hour; the same
lot with seven injected faults 14/25 at 54.9 wafers/hour.

Details and the five real bugs this phase exposed are in
[`projects/fabtwin/README.md`](projects/fabtwin/README.md).

---

## Phase 2 — FabControl ✅

FabTwin is already structured around the boundary FabControl occupies —
`Chamber` deliberately does not decide whether it is allowed to process — so
the interface existed and was unexercised until this phase closed it.

**Delivered**

* Nine-state deterministic state machine
  (`OFFLINE · INITIALIZING · IDLE · READY · PROCESSING · PAUSED · FAULT ·
  RECOVERY · EMERGENCY_STOP`), driven by an explicit `Trigger` enum (10
  commands, 8 equipment-originated conditions) with no default case in any
  switch — totality is enforced by `-Werror=switch`, not by convention.
* A seven-bit `Interlock` mask (`InitializationComplete · PressureWithinWindow
  · TemperatureWithinWindow · NoActiveLimitViolation · WaferPresent ·
  DoorClosed · EmergencyStopClear`) evaluated **inside the transition guard**,
  so no ordinary application command can bypass one. Emergency stop reachable
  from every state, leaving only through an explicit, physically-gated clear.
* A narrow `EquipmentController` command surface (`submit` / `submit_start`)
  that observes the chamber plus controller-side knowledge the chamber cannot
  know about itself (door, e-stop latch, and — critically — physical wafer
  presence via `load_wafer` / `unload_wafer`), and publishes
  `equipment.state_change` and periodic `equipment.telemetry` events into the
  same event bus FabTwin uses.
* A hand-written Rust crate (`projects/fabcontrol/rust/`,
  `#![forbid(unsafe_code)]`) that re-derives the identical transition relation
  independently and exhaustively, used purely as a differential oracle — never
  linked into the production binary. See
  [ADR 0004](docs/DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md).
  `tests/test_cross_language_transitions.py` dumps all 9 × 18 × 128 × 2 =
  41,472 enumerated `(state, trigger, interlock mask, physical-reset)` cases
  from both implementations and fails on any disagreement; currently 41,472 /
  41,472 agree.
* 3 test suites (state machine, interlocks, controller), exhaustive over the
  full interlock mask where the property is about safety rather than about one
  example, plus a full load → start → process-to-completion → unload lifecycle
  test and a working demonstration executable.

**Two real bugs found and fixed while building this, not designed in from the
start:**

* `wafer_present` was originally *derived from* the chamber's own recipe
  state — but a recipe only starts running after the `WaferPresent` interlock
  is satisfied, so the interlock could never become true. Fixed by making
  wafer presence a controller-side fact (`ControllerKnowledge`), set by
  `load_wafer` / `unload_wafer` as an independent physical transfer-robot
  action, never inferred from whether a recipe happens to be running.
* The start-pressure interlock was modeled as a band around the recipe's
  *operating* pressure (`0.05–8.0 Pa`) — but a chamber at base pressure,
  waiting to receive a wafer, sits around `1e-4 Pa`, below that floor, so a
  start could never be admitted at the moment it should be. Fixed by
  re-deriving it as a ceiling (is the chamber under vacuum at all), with a
  `1e-6 Pa` floor kept only as a dead-gauge sanity check, not an operating
  minimum.

**Done when** the state machine has a documented diagram, exhaustive
transition tests, and interlocks that provably cannot be bypassed from the
command surface — all true as of this phase closing.

**Not done in this phase.** `EquipmentController` drives a real
`fabtwin::Chamber` directly (the demo does exactly this, including a full
load → start → process-to-completion → unload cycle) and publishes into the
same event bus FabTwin uses, with schema, ordering and identifier
compatibility verified against FabTwin's own emitted events. What is *not*
yet true: `ClusterTool` (used by `fabtwin_sim` for multi-chamber lots) still
calls `Chamber::start_recipe` directly rather than through a controller —
rewiring the scheduler itself to issue commands through one
`EquipmentController` per chamber is deferred rather than claimed done. It is
real remaining work, carried forward rather than silently dropped.

## Phase 3 — WaferVision ✅ (CPU path) / ⬜ (CUDA)

**Delivered (CPU path)**

* Own PGM/PPM image I/O — keeps the zero-dependency rule, and OpenCV is not
  installable on the development machine anyway.
* Synthetic wafer-image generator driven by FabTwin's **per-zone** process
  result: zones that deviate further from the mean thickness get a higher
  defect probability, and an out-of-spec recipe always leaves a visible
  defect in its worst zone. Ground truth never reaches the published event,
  the same separation FabTwin's fault injector keeps.
* CPU pipeline, tested stage by stage against known analytic properties
  (a rendered disk of known radius, a blob of known elongation, two disjoint
  components of known area): Otsu segmentation + connected components →
  deviation threshold → morphological open → connected-component labelling
  → feature extraction (area, centroid, bounding box, second-moment
  elongation) → rule-based classification (scratch · particle ·
  surface_irregularity · missing_region) → radial defect map (the same
  equal-area zone formula `fabtwin::RateModel` uses) → statistics.
* `inspection.result` and `defect.statistics` events, published for real and
  validated against the shipped schemas.
* `wafervision_demo`: a real FabTwin lot through a real `ClusterTool`,
  inspected through `set_inspection_hook` as each wafer reaches
  `inspection_queued` — not a standalone image fed in by hand.
* 4 test suites (image I/O, generator, pipeline, inspector), including a
  false-positive control (zero defects detected on a defect-free wafer
  across many seeds) and a true-positive control (an injected defect is
  actually detected).

**Not yet done**

* Custom CUDA kernels for the data-parallel stages (threshold, morphology,
  connected-component labelling), each to be validated against the CPU
  implementation for bit-identical or documented-tolerance agreement before
  any timing is taken. Every current result carries `backend: "cpu_scalar"`;
  nothing here claims GPU acceleration that does not exist yet.
* Benchmarks following [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md): CPU, kernel,
  H2D, D2H, end-to-end, peak device memory, across several image sizes, with
  warm-up and repetitions.
* Tiled processing, because 6 GiB of VRAM is a real bound.

**Explicitly not** calling a GPU library and describing it as CUDA
acceleration. Connected-component labelling on the GPU is the genuinely hard
one and will be approached as a real problem.

**Done when** a defect map is produced by both paths with matching results, and
the benchmark table is populated with measured numbers on the documented
hardware. The CPU half of that is true today; the CUDA half is not.

## Phase 4 — FabPredict ✅

**Delivered**, staged from reliable to complex so each step earns its place:

1. Static threshold — the baseline any detector must beat.
2. Rolling-window z-score.
3. EWMA drift detection.
4. Isolation forest, implemented from scratch in numpy rather than taken
   from scikit-learn — [ADR 0005](docs/DESIGN_DECISIONS/0005-isolation-forest-from-scratch.md).
5. Multivariate residual model (ordinary least squares over the correlated
   pump-health signals -- vibration, rotor speed, motor current -- that
   three independent thresholds cannot see).

All five evaluated on **detection latency and false-positive rate** against
a real `fabtwin_sim` fault-injected lot's ground-truth manifest, which no
detector sees -- `evaluate.py` reads it only to score findings after the
fact. Measured, not estimated (7 faults, 1638 simulated seconds):

```
detector                 recall   mean latency  false positives   FP/hour
ewma_drift                 71%         42.0 s              190   417.67
isolation_forest           43%        171.6 s               29    63.75
multivariate_residual      14%        405.7 s                0     0.00
rolling_zscore             71%         48.6 s              181   397.89
static_threshold           57%         58.1 s               36    79.14
```

The naive baseline has a *lower* false-positive rate than the two stages
above it -- it watches five hand-picked signals, while they sweep every
continuous sensor including actuators with large, entirely normal duty-cycle
swings. That trade-off, and a real bug it exposed (two monotonic counters
and a binary flag were being fed to statistical detectors structurally
unable to score them, fixed by exclusion, not by tuning), are recorded in
full in [`projects/fabpredict/README.md`](projects/fabpredict/README.md#reading-the-comparison-table-honestly).

* `maintenance.alert` events carrying the signal evidence that produced
  them, published for real and validated against the shipped schema
  (953 events from the run above, 1938 checks, zero failures).
* Composite health score, documented as a heuristic aggregate and **not** a
  validated remaining-useful-life estimate.
* 7 test suites (`projects/fabpredict/tests/`, stdlib `unittest`), 44 test
  methods in total.

**Not done:** historical replay beyond reading a static NDJSON log (there is
no live/streaming mode), and no consumer for `maintenance.alert` on the
FabControl side yet -- the producer is built and tested, the loop back to
FabControl is not wired.

**Done when** each detector has measured latency and false-positive numbers
on a labelled run, and the staged comparison shows what each stage actually
bought -- all true as of this phase closing, including the part where the
comparison's honest answer is "broader coverage costs more false positives,"
not a tidy monotonic improvement.

## Phase 5 — FabCrypt ✅

Several simulated facilities each encrypt their own `defect.statistics`
metrics under real CKKS (OpenFHE 1.5.1); an `Aggregator` sums the
ciphertexts with no decryption at any point in between; an `Evaluator` — the
only caller of `decrypt()` anywhere in this codebase — reveals just the
final aggregate.

[GPU-Resident-Library](https://github.com/samfrazerdutton/GPU-Resident-Library)
was read, but not modified, confirming both the integration target (its
primitives are kernel-level, one layer below a usable encrypt/add/decrypt
API — a second backend wiring them in is deferred, see
[ADR 0006](docs/DESIGN_DECISIONS/0006-openfhe-cpu-backend-for-fabcrypt.md))
and a real environment finding: this OpenFHE build is silently
GPU-shadow-accelerated unless `OPENFHE_GPU=0` is set before the crypto
context is created, found in that project's own CPU-baseline benchmark.
`OpenfheBackend`'s constructor sets this itself, unconditionally.

Measured end to end against two real `wafervision_demo` runs, not estimated:

```
backend ............. openfhe_cpu (ring=8192, scaling_bits=45, depth=0)
metric                   true sum    decrypted    abs error
defects_per_wafer        4.160000     4.160000    2.123e-13
pass_rate                0.560000     0.560000    1.318e-12
review_rate              0.720000     0.720000    1.725e-13
reject_rate              0.720000     0.720000    2.879e-13
worst absolute error across all metrics: 1.318e-12
```

Weighted aggregation (multiplicative depth 1) measures worst-case error
3.726e-11 — and required raising the ring dimension to 16384, after running
at 8192 first and reading OpenFHE's own rejection
("does not comply with HE standards recommendation (16384)"), a real
constraint hit and documented, not assumed in advance.

* A **precise threat model**
  ([`projects/fabcrypt/docs/THREAT_MODEL.md`](projects/fabcrypt/docs/THREAT_MODEL.md)):
  what stays public by construction (metric names, slot count, weight,
  scheme parameters, request routing), why the SHA-256 digest is
  integrity-only and not sender authentication (demonstrated, not just
  asserted — a test shows a substituted ciphertext gets its own
  valid-looking digest), and what an honest-but-curious aggregator versus a
  malicious contributor versus a compromised evaluator can each still do.
  "We used homomorphic encryption" is stated as not, by itself, a privacy
  guarantee.
* `encrypted_analytics_request` events published for real
  (`fabcrypt_demo`, two per run) and validated against the shipped schema.
* `ReferenceBackend`, an explicitly-fake plaintext-passthrough
  implementation of the same `CkksBackend` interface, used only to test
  `Aggregator`/`Facility` validation logic in isolation from real CKKS
  noise — never used by the demo, and tested to confirm it genuinely is not
  encryption.
* 4 test suites (`projects/fabcrypt/tests/`), 23 test cases in total.

**Not done:** a GPU-Resident-Library-backed `CkksBackend` implementation
(deferred, same honest-gap treatment as WaferVision's CUDA kernels), and no
consumer yet for `analytics.encrypted_request` on the dashboard or
FabControl side.

**Done when** genuine CKKS encrypt/add/decrypt is measured end to end
against a real plaintext computation with real error numbers, and the
threat model states precisely what is and is not protected rather than
claiming CKKS alone guarantees privacy — both true as of this phase
closing.

## Phase 6 — unified integration ✅

One process (`fabsim_unified_demo`, `projects/integration/`), one event bus,
one run: two simulated facilities, each a full multi-chamber FabTwin
`ClusterTool` lot with WaferVision inspecting every wafer, plus a real
FabControl-driven qualification chamber — a genuine interlocked refusal, a
genuine accepted initialization, a genuine completed recipe — all
publishing onto one shared bus and one combined NDJSON log. FabPredict and
FabCrypt then run as separate steps against that one log, orchestrated by
one command, `scripts/integrated_demo.sh`.

Real measured output, two facilities, a fault-injected lot:

```
FAB-A  wafers completed=6 inspected=6 sim_time=369.2s
FAB-B  wafers completed=6 inspected=6 sim_time=369.2s
FabControl qualification scenario: accepted=2 refused=1 completed=true
total events published ..... 3933
```

All 3933 events, both facilities' 490 `maintenance.alert` findings, and
FabCrypt's 2 `analytics.encrypted_request` events from this one run
validate against the shipped schemas.

* **FabPredict runs per facility, never against the combined log directly.**
  It matches findings to ground truth by `equipment_id` alone, and this
  demo's two facilities reuse the same chamber-naming convention
  (`ETCH-01`, `ETCH-02`, ...); scoring the combined log as one run would be
  a real cross-facility correctness bug, not a cosmetic one.
  `scripts/split_integrated_log.py` filters the one combined log and
  manifest back into a per-facility view first — a pure filter, not a
  transformation, and the only new Python in this phase.
* **FabCrypt aggregates straight from the combined log** (`fabcrypt_demo
  --combined-log`, new this phase): it keys on `facility_id`, which stays
  unambiguous in the combined file regardless of equipment-id overlap.
* **`ClusterTool`'s own scheduler is unchanged.** It is not rewired through
  FabControl's command surface. Investigated directly (not assumed): the
  two meaningful "commands" `ClusterTool` ever issues to a chamber are
  `request_pumpdown()` once at `initialize()` and `start_recipe()` once per
  wafer — both map cleanly onto FabControl's `CmdInitialize` and
  `submit_start()` — but FabControl's `EquipmentController` has no concept
  of a robot or loadlock at all, and never vents or releases a wafer; that
  is `ClusterTool`'s transport choreography, a layer FabControl's model was
  never built to cover. Rewiring `ClusterTool`'s two pumpdown/start command
  moments through a real per-chamber `EquipmentController` while leaving
  transport alone is a real, bounded, separately-scoped decision — listed
  as such in every handover since Phase 2 — not something this phase's
  "FabControl coordinates" needed to resolve by rewriting a well-tested,
  deterministic scheduler to get a genuine result. "FabControl coordinates"
  is satisfied here by FabControl genuinely running, genuinely refusing and
  accepting real commands, and genuinely publishing into the one shared log
  — not by claiming authority over transport it was never designed to have.

**Not done:** the `ClusterTool` ↔ FabControl command-surface wiring above;
WaferVision's CUDA kernels; a GPU-Resident-Library FabCrypt backend;
FabPredict regime-awareness; a consumer for `maintenance.alert` or
`analytics.encrypted_request` outside their own producers.

**Done when** a single command runs FabTwin, WaferVision and FabControl
together in one process on one combined log, and FabPredict and FabCrypt
both produce real, schema-valid results from that one run across multiple
facilities — true as of this phase closing.

## Phase 7 — optimization and dashboard ⚠️ (3 of 8 views)

React + TypeScript frontend (`dashboard/frontend/`), FastAPI backend
(`dashboard/backend/`), WebSocket telemetry, REST for configuration and
history. Every endpoint is real: `POST /api/runs` starts a genuine
`fabtwin_sim` subprocess; `WS /api/runs/{id}/stream` tails its real NDJSON
log live, one message per event, as the simulator writes it — verified
against a real run that streamed 418 events to completion; `GET/POST
/api/benchmarks` reads and records real measured history
(`scripts/record_benchmark.py`).

Three of the eight named views are built and wired to that live data:
**Overview** (configs, start a run, past runs), **Digital Twin** (a live
WebSocket chart of chamber pressure plus a sensor snapshot table),
**Benchmarks** (history table, regression warnings, a button that
triggers a real measurement). The other five — wafer inspection,
predictive maintenance, equipment control, encrypted analytics, system
health — are not built.

**Every element wired to real backend behaviour. No fake buttons, no hardcoded
success messages.** An unimplemented control is absent, not decorative —
the five unbuilt views are not in the nav bar at all, and navigating to
one of their paths directly shows an honest "not built yet" page rather
than a broken link or a disabled-looking stub.

Benchmark history with regression detection and memory profiling: done
(`scripts/record_benchmark.py` measures the full C++ test suite's wall
time plus a FabTwin run's throughput and peak RSS under `/usr/bin/time
-v`; regressions are flagged against the trailing median of prior
entries). GPU kernel optimization with before/after measurements: **not
attempted** — it needs real CUDA kernels to measure a genuine before/after
against, and WaferVision's CUDA kernels do not exist yet (Phase 3's own
status); claiming one without the other would be exactly the kind of
unearned GPU claim this project's own rule forbids.

A real environment finding from building the frontend: Vite's default
file watcher does not reliably see changes written through the Windows
filesystem path to a file on this WSL2 VM's Windows-mounted drive —
confirmed directly (an edit did not trigger hot-reload until the dev
server was restarted), worked around with polling
(`dashboard/frontend/vite.config.ts`).

**Not done:** the other 5 dashboard views; GPU kernel optimization; a
frontend automated test suite (the backend has one, 16 cases; the
frontend was verified with a real headless-browser pass instead, not
checked into CI).

**Done when** a reviewer can start a real simulation from the dashboard,
watch it stream live, and see real benchmark history with regression
detection — true for 3 of 8 views as of this phase closing, with the
remaining 5 and GPU optimization explicitly listed as not done rather than
silently skipped.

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
