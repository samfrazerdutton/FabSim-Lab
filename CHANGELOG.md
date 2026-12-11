# Changelog

Release notes. [`README.md`](README.md#honest-status) is the live authority on
what works right now; this file is the record of what each tagged version
actually contained, verified by running it, not copied from a plan. Format
loosely follows [Keep a Changelog](https://keepachangelog.com/).

## [Unreleased]

### Added

* **FabTwin** — quantitative fault-containment / interlock-trip validation:
  `fabtwin_fault_recovery_demo` and the new `fabtwin.fault_recovery` test
  suite (6 cases) settle a chamber into steady processing, inject one acute
  fault at a swept severity, and measure — from the chamber's own simulated
  physics, never hardcoded — whether the control loop contains it or the
  equipment's hard-limit interlock genuinely trips. 24 real measured
  scenarios across 5 fault kinds; results, methodology, and the one
  structural finding (two fault kinds that physically cannot trip an
  upper-bound limit) are in
  [`projects/fabtwin/docs/FAULT_RECOVERY_VALIDATION.md`](projects/fabtwin/docs/FAULT_RECOVERY_VALIDATION.md).
  The experiment itself was extracted into `fabtwin_core`
  (`fabtwin::run_fault_recovery_experiment`) so the demo binary and the test
  suite drive exactly the same code, matching this project's existing
  library-plus-thin-binary convention.

## [0.2.0] — 2026-12-09

Five of eight planned applications working end to end, plus a unified
multi-facility pipeline and the start of a real dashboard. Verified by
auditing every command in this file from a fresh `git clone`, not assumed
from the working tree it was developed in — see "How this was verified"
below.

### Added

* **FabTwin** — coupled-physics equipment digital twin: vacuum, thermal,
  MFC, RF and etch-rate models; closed-loop PI control; multi-chamber
  cluster-tool scheduling (robot, load locks); fault injection; a full,
  schema-validated event stream. 5 test suites.
* **WaferVision** (CPU path) — Otsu + connected-component inspection
  pipeline, driven by FabTwin's real per-zone process result through a
  documented hook, not synthetic data invented for the demo. 4 test
  suites. CUDA kernels not yet written — the CPU path is complete and
  honestly labelled `cpu_scalar`, nothing claims GPU results.
* **FabPredict** — five staged anomaly detectors (static threshold through
  a from-scratch isolation forest, [ADR
  0005](docs/DESIGN_DECISIONS/0005-isolation-forest-from-scratch.md)),
  scored for real detection latency and false-positive rate against a
  fault-injected lot. 7 Python test suites, 44 test methods.
* **FabControl** — equipment state machine, interlocks, command-admission
  controller, cross-checked bit-for-bit against an independent Rust
  implementation across all 41,472 enumerated (state, trigger, interlock)
  cases. 3 test suites.
* **FabCrypt** — genuine CKKS homomorphic encryption (OpenFHE 1.5.1, CPU),
  never plaintext arithmetic relabelled. A real environment finding this
  OpenFHE build is silently GPU-shadow-accelerated unless disabled
  ([ADR 0006](docs/DESIGN_DECISIONS/0006-openfhe-cpu-backend-for-fabcrypt.md)).
  A precise threat model
  (`projects/fabcrypt/docs/THREAT_MODEL.md`), checked by its own tests,
  not just asserted. 4 test suites.
* **Unified integration** — one process, one event bus, one combined log:
  two simulated facilities (multi-chamber FabTwin + WaferVision each) plus
  a real FabControl-driven qualification chamber, then FabPredict (per
  facility) and FabCrypt (across facilities, from the one combined log) as
  a single command, `scripts/integrated_demo.sh`.
* **Dashboard** (3 of 8 planned views) — a FastAPI backend serving real
  data (starts real simulator subprocesses, streams their real NDJSON logs
  live over WebSocket, records real benchmark measurements) and a React +
  TypeScript frontend wired to it for Overview, Digital Twin and
  Benchmarks. The other 5 views are honestly absent, not faked.
* **Benchmark history with regression detection** —
  `scripts/record_benchmark.py` measures real wall time, throughput and
  peak memory on each invocation and flags a metric that regresses
  against its own trailing median.
* Shared foundation: 8 versioned JSON Schemas, a dependency-free C++ core
  (JSON, RNG, config, logging, event bus, SHA-256). 6 test suites.

**Total: 22 C++ test suites / 327 cases, plus FabPredict (7 suites / 44
methods) and the dashboard backend (16 cases) in Python — all passing, from
a clean clone (see below).**

### Known limitations (not done, stated so rather than left implicit)

* WaferVision's CUDA kernels; a GPU-Resident-Library-backed FabCrypt
  backend; GPU kernel optimization (no CUDA kernels exist yet to optimize).
* 5 of the dashboard's 8 named views (wafer inspection, predictive
  maintenance, equipment control, encrypted analytics, system health).
* `ClusterTool`'s own scheduler is not rewired through FabControl's command
  surface — a precisely scoped, deliberately deferred decision (see
  `NEXT_SESSION.md`), not an oversight.
* No consumer yet for `maintenance.alert` or `analytics.encrypted_request`
  outside their own producers; no unified dashboard consumer for either.
* CI (`.github/workflows/ci.yml`) has never executed on GitHub — the repo
  has no remote yet. Every job that can run locally passes via
  `scripts/ci_local.sh`; the two that cannot (`no-dependency-build`,
  `secret-scan`) are untested.
* No sanitizer run (ASan/UBSan/Valgrind). No automated frontend test suite
  (the dashboard frontend was verified with a real one-time
  headless-browser pass, not a suite wired into CI).
* The physical models are uncalibrated and the rate law is phenomenological
  — documented thoroughly in `projects/fabtwin/docs/MODELS.md`, restated
  here because it is the single most important caveat for the whole
  platform.

See `README.md`'s status table and `NEXT_SESSION.md` for the complete,
current, living picture — this entry is a snapshot of this tag, not a
substitute for either.

### How this was verified

Every command in this changelog, and every one in the Quick Starts
throughout `README.md`, `ROADMAP.md`'s phase sections, and each
project's own README, was re-run from a **fresh `git clone`** of this
commit (not the working tree it was developed in) before tagging:
`scripts/build.sh`, `scripts/run_tests.sh` (327/327), `scripts/demo.sh`,
`scripts/integrated_demo.sh`, `python3 scripts/check_docs.py`,
`python3 tests/test_cross_language_transitions.py` (41,472/41,472), the
dashboard backend's test suite (16/16), `npm install && npm run build &&
npm run lint` in `dashboard/frontend` — all genuinely passed, with no
hidden dependency on leftover state from the original working tree.

## [0.1.0] — repository foundation

Versioned event schemas, the dependency-free shared C++ core, build and
test infrastructure. See `git log` for the detail predating this file.

[0.2.0]: https://github.com/samfrazerdutton/FabSim-Lab/releases/tag/v0.2.0
