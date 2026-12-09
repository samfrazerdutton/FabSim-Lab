# Benchmarks

## Current state: no performance benchmarks exist yet

There is **no CUDA code and no benchmark harness in the repository**, so this
document currently contains the methodology that benchmarks will follow and the
small number of timings that have actually been measured. Nothing below is
estimated, extrapolated or projected.

| Benchmark | Status |
|---|---|
| FabTwin simulation throughput | ✅ measured (below) |
| Build and test wall clock | ✅ measured (below) |
| FabPredict detection latency and false-positive rate | ✅ measured (below) |
| WaferVision CPU filter / threshold / morphology | ⬜ **pending** — code exists and times each stage internally (`InspectionOutcome::timing_ms`), but is not yet in a dedicated benchmark harness meeting the methodology below |
| WaferVision CUDA kernels versus CPU | ⬜ **pending** — no CUDA code |
| Host-to-device and device-to-host transfer | ⬜ **pending** — no code |
| Connected-component labelling, CPU versus GPU | ⬜ **pending** — no code |
| FabCrypt CKKS approximation error (encrypt → add → decrypt) | ✅ measured (below); encrypt/add/decrypt wall-clock timing not yet benchmarked |
| FabCrypt CPU versus GPU backend | ⬜ **pending** — no GPU-Resident-Library-backed `CkksBackend` yet (ADR 0006) |
| Event serialization throughput | ⬜ pending |
| Benchmark history with regression detection | ✅ built (`scripts/record_benchmark.py`, see "Benchmark history" below) |
| GPU kernel optimization, before/after | ⬜ **pending** — no CUDA kernels exist yet to optimize |

**Pending means pending.** A benchmark that cannot run on available hardware is
listed as pending and left empty; it is never filled with a plausible-looking
number.

---

## Methodology

Every benchmark in this repository must record all of the following, or it does
not belong here.

### Required metadata

| Field | Why |
|---|---|
| CPU model and core count | obvious |
| GPU model, VRAM, compute capability | a 6 GiB sm_75 result does not transfer to an A100 |
| OS and kernel | |
| Compiler and exact version | |
| CUDA toolkit and driver version | |
| **Build type and optimization flags** | the single most common way a benchmark lies |
| Input size and shape | |
| Repetition count | |
| Warm-up procedure | |
| Timing mechanism | |
| Median and spread | a single number hides everything interesting |
| Peak memory where relevant | |

### Rules

**1. Never compare a Debug CPU build against a Release GPU build.** Both sides
of any CPU/GPU comparison are built with identical optimization. The root
`CMakeLists.txt` defaults `CMAKE_BUILD_TYPE` to `Release` with a message saying
so, specifically because an unoptimized build would make every comparison here
a lie.

**2. Construct operands outside the timed region.** Allocating and filling the
CPU input inside the CPU timer while the GPU input is prepared beforehand is a
standard way to manufacture a speedup. It is also a mistake that is easy to
make by accident — the author's `GPU-Resident-Library` project recorded making
and then correcting exactly it — so it gets its own rule.

**3. Report transfer time separately from kernel time, and report both plus
end-to-end.** A kernel that is 50x faster inside a pipeline that is 1.2x faster
end to end is an honest and useful result; reporting only the kernel number is
not.

**4. Warm up, then measure.** The first CUDA call pays context creation; the
first iteration of anything pays cache and page faults. Discard warm-up
iterations explicitly and say how many.

**5. Interleave the two sides when comparing.** Running all CPU reps then all
GPU reps lets thermal drift masquerade as a difference. Alternate them per
repetition so common-mode noise cancels in the paired difference.

**6. Report median and spread, not mean.** Wall-clock distributions have a long
right tail from scheduling. Median plus min/max, or a bootstrap confidence
interval where the number matters.

**7. Say what the limiter is.** A result is far more useful with "bandwidth
bound at 78% of peak" or "the SMs saturate at batch 16" attached than as a bare
multiplier.

**8. GPU clocks cannot be locked under WSL2.** This is a real limitation of the
reference environment and it must be stated alongside any GPU number taken
there, along with the interleaving that compensates for it.

**9. No speedup number appears in a README that is not reproduced by a
committed, runnable benchmark.** A number in prose with no harness behind it is
a claim, not a measurement.

### Benchmark history

Built in Phase 7: `scripts/record_benchmark.py` measures, on each real
invocation, the full C++ test suite's wall time (`scripts/run_tests.sh`)
and one FabTwin run's throughput and peak resident set size (under
`/usr/bin/time -v`), and appends one JSON line (not a directory keyed by
commit, as earlier planned here — NDJSON is this project's existing
convention everywhere else, so `benchmarks/history.jsonl` follows it) to
`benchmarks/history.jsonl`, including the git commit as one field. A
regression is flagged — printed by the script, and surfaced in the
dashboard's Benchmarks view (`dashboard/backend/app/benchmarks.py`, which
imports the script's own `regressions()` function so the two can never
disagree) — when a metric moves against its own trailing median by more
than a threshold (test-suite wall time or peak RSS up 20%, throughput down
10%), and only once at least 3 prior entries exist to form that baseline.
The file itself is gitignored: these numbers are machine-specific (see
"Reference environment" throughout this document), so the committed,
representative record stays this document's own measured tables; the
JSONL file is for this machine's own regression tracking across runs, not
a portable history.

---

## Measured: FabTwin simulation throughput

**Platform**

| | |
|---|---|
| OS | WSL Ubuntu 24.04.4 LTS on Windows 11 build 26300 |
| CPU | 16 logical cores |
| RAM | 15.8 GB |
| Compiler | g++ 13.3.0 |
| Build type | Release (`-O3 -DNDEBUG`) |
| Working tree | NTFS volume via `/mnt/c` (slower I/O than a native path) |
| Git commit | see `git log` for the commit this file was last updated in |

**Workload** — `projects/fabtwin/config/two_chamber_etch.json`: 25 wafers, two
chambers, two load locks, one robot, seed 20261208, physics step 50 ms,
telemetry every 1 s. 1520.25 simulated seconds, 7875 events published.

**Method** — wall clock from `date +%s.%N` either side of the process; peak RSS
from `/usr/bin/time -v`; median of the repetitions stated.

| Measurement | Result |
|---|---|
| End to end, writing the NDJSON log | **0.185 s** median of 7 (min 0.184, max 0.429) |
| End to end, no log written | **0.089 s** median of 5 (min 0.087, max 0.089) |
| Peak resident set size | **4.3 MB** |
| Simulated-time ratio | **≈8200x** real time |
| Event log produced | 7875 events, 5.9 MB |

**Interpretation.** The simulation itself costs 0.089 s for 30 405 physics steps
across five pieces of equipment — about 2.9 µs per step for the whole tool. The
remaining 0.096 s is JSON serialization and file I/O, so **more than half the
wall clock is spent writing the log, not simulating.** That is worth knowing
before optimizing the wrong half, and it is the quantitative basis for the claim
in [ADR 0003](DESIGN_DECISIONS/0003-ndjson-event-log.md) that the simulation is
not serialization-bound at these rates — it is, at about 12 µs per event, but
the absolute cost is small enough not to matter for the sizes this project
produces.

The 0.429 s outlier in the logging case is almost certainly `/mnt/c` I/O; the
no-log case shows no comparable tail.

**Not measured, and not claimed:** per-model cost breakdown, scaling with
chamber count, scaling with telemetry rate, or multi-threaded scaling (the
simulation is single-threaded by design, for determinism).

---

## Measured: build and test

Same platform as above.

| Measurement | Result |
|---|---|
| Clean configure + build, 16 jobs | **30.1 s** |
| Build tree on disk | **9.1 MB** |
| Full test suite, 22 suites / 327 cases | **3.99 s** median of 5 (min 3.88, max 4.06) |

A sub-second test suite is a deliberate property, not an accident: a suite that
takes a minute stops being run on every change.

---

## Measured: FabPredict detection latency and false-positive rate

**Workload** — `projects/fabtwin/config/faults_demo.json`: the same 7-fault,
25-wafer, two-chamber lot used throughout this repository, seed 20261208,
1638.25 simulated seconds. Five detectors (`static_threshold`,
`rolling_zscore`, `ewma_drift`, `isolation_forest`, `multivariate_residual`)
scored against the run's real fault manifest by `fabpredict.evaluate`;
ground truth is read only by the scoring step, never by a detector.

| Detector | Recall | Mean latency | False positives | FP/hour |
|---|---|---|---|---|
| `static_threshold` | 57% | 58.1 s | 36 | 79.14 |
| `rolling_zscore` | 71% | 48.6 s | 181 | 397.89 |
| `ewma_drift` | 71% | 42.0 s | 190 | 417.67 |
| `isolation_forest` | 43% | 171.6 s | 29 | 63.75 |
| `multivariate_residual` | 14% | 405.7 s | 0 | 0.00 |

**Not a monotonic improvement, and that is the real result.** The naive
baseline has a *lower* false-positive rate than the two stages immediately
above it in sophistication. Why, and the real bug this measurement exposed
(two monotonic counters and a binary flag being fed to detectors structurally
unable to score them), are explained in
[`projects/fabpredict/README.md`](../projects/fabpredict/README.md#reading-the-comparison-table-honestly) —
restated here only as a reminder not to read this table as a simple ranking.

**Method** — a single run, not interleaved repetitions: this is a
deterministic, seeded simulation feeding deterministic detector code, so
(unlike the wall-clock numbers elsewhere in this document) there is no
run-to-run variance to average out. Re-running the exact command in the
Quick Start of `projects/fabpredict/README.md` reproduces this table
exactly.

---

## Measured: FabCrypt CKKS approximation error

**Workload** — two real `wafervision_demo` runs against
`projects/fabtwin/config/two_chamber_etch.json` (facility `FAB-A`, default
seed; facility `FAB-B`, seed 7), each contributing its final
`defect.statistics.metrics` vector (`defects_per_wafer`, `pass_rate`,
`review_rate`, `reject_rate`) to one `fabcrypt_demo` aggregation. Backend:
real OpenFHE 1.5.1 CKKS (`openfhe_cpu`), `OPENFHE_GPU=0` forced.

Unweighted sum (ring dimension 8192, scaling 45 bits, multiplicative depth 0):

| Metric | True sum | Decrypted | Absolute error |
|---|---|---|---|
| `defects_per_wafer` | 4.160000 | 4.160000 | 2.123e-13 |
| `pass_rate` | 0.560000 | 0.560000 | 1.318e-12 |
| `review_rate` | 0.720000 | 0.720000 | 1.725e-13 |
| `reject_rate` | 0.720000 | 0.720000 | 2.879e-13 |

Worst absolute error across all four metrics: **1.318e-12**.

Weighted sum by `wafers_inspected` (`--weighted`, multiplicative depth 1):
worst absolute error **3.726e-11** — larger, as expected from the extra
`EvalMult` by a plaintext scalar, but still far inside CKKS's own
approximation budget, and reported as measured, not asserted to be zero.

**A real constraint this surfaced**: depth 1 at ring dimension 8192 is
*refused* by OpenFHE's default `HEStd_128_classic` security level
(`ParamsGenCKKSRNSInternal(): ... does not comply with HE standards
recommendation (16384)`) — confirmed by running it and reading the
rejection, not assumed from documentation. The weighted measurement above
uses ring dimension 16384, as the unweighted one could not.

**Method** — a single run, not interleaved repetitions. The decrypted
*values* reproduce exactly (CKKS's encoding of a given plaintext under given
scheme parameters is deterministic), but the *error magnitude* does not:
OpenFHE generates a fresh keypair with its own internal randomness on every
`OpenfheBackend` construction — unlike this project's own `fabsim::Rng`,
it is not seeded from this project's deterministic seed — so re-running the
Quick Start in
[`projects/fabcrypt/README.md`](../projects/fabcrypt/README.md) reproduces
the same experiment and the same order of magnitude, but not this exact
digit sequence (confirmed directly: a second run measured 1.432e-12 and
3.823e-11 for the two cases above, both still comfortably inside CKKS's
approximation budget).

No encrypt/add/decrypt timing numbers are reported yet — see
[`ROADMAP.md`](../ROADMAP.md) for GPU-Resident-Library's deferred backend,
which is where a CPU-versus-GPU CKKS timing comparison belongs.

---

## When GPU benchmarks arrive

The reference GPU is an **RTX 2060 Max-Q: 6 GiB, sm_75 (Turing), CUDA 13.2,
driver 595.97**, in a laptop, under WSL2. Three consequences that will be
stated alongside every GPU result rather than discovered by a reader:

* **6 GiB VRAM is a real constraint.** It bounds the largest image that can be
  held device-resident, which is why WaferVision is designed for tiled
  processing rather than assuming an image fits.
* **Max-Q means thermally limited.** Sustained clocks are lower than a desktop
  part of the same name, and sustained throughput will differ from a short
  burst. Long-run numbers will be reported as such.
* **Clock locking is unavailable under WSL2**, so run-to-run variance is higher
  than on bare metal. Interleaved paired comparison is the mitigation, and the
  spread will be reported.

A GPU result will be reported as the full set — CPU time, kernel time, H2D
time, D2H time, end-to-end time, peak device memory, achieved bandwidth or
occupancy where it explains the result — and never as a single multiplier.

**CI will not produce GPU numbers.** GitHub-hosted runners have no NVIDIA GPU.
CI compiles the CUDA sources for sm_75 and links them, and its own output says
explicitly that no GPU test ran. Every GPU execution figure in this file comes
from the hardware above and is labelled with it.
