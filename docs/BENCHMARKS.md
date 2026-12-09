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
| FabCrypt CKKS encrypt / add / multiply / decrypt | ⬜ **pending** — no code |
| FabCrypt CPU versus GPU backend | ⬜ **pending** — no code |
| Event serialization throughput | ⬜ pending |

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

Once the harness exists, each benchmark run appends a JSON record to
`benchmarks/history/` keyed by git commit, so a performance regression is
visible as a diff rather than as a vague recollection. The format will include
every metadata field in the table above.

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
| Full test suite, 17 suites / 292 cases | **1.55 s** median of 5 (min 1.49, max 1.58) |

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
