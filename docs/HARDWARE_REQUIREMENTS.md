# Hardware and software requirements

## To build and run what exists today

| | |
|---|---|
| **C++ compiler** | C++20: g++ 13+ or clang 16+ |
| **CMake** | 3.22 or newer |
| **Everything else** | nothing |

No GPU. No network access at configure or build time. No package manager. No
Python needed for the C++ build and tests. This is a deliberate constraint —
see [ADR 0002](DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md) — and
CI is configured to verify it in a bare `ubuntu:24.04` container with only
`g++`, `cmake` and `make` installed -- though that job has not executed yet, so
the claim rests on the dependency audit rather than on a container run. The
local equivalent (`scripts/ci_local.sh`) does pass with gcc and clang, Release
and Debug, all with `-Werror`.

```bash
scripts/build.sh && scripts/run_tests.sh && scripts/demo.sh
```

### Optional extras

| For | Needs | Behaviour if absent |
|---|---|---|
| Schema conformance test | Python 3.11+ | the test is skipped; it bundles its own JSON Schema validator so `pip install` is not required |
| Cross-checking that validator | `jsonschema` | the bundled validator runs alone |
| Multi-threaded CPU paths | OpenMP | detected; CPU paths run single-threaded and the configure summary says so |
| CUDA paths (WaferVision, FabCrypt GPU backend) | CUDA 11.8+ with `nvcc`, an NVIDIA GPU of compute capability 7.0+ | detected; the build succeeds CPU-only and **nothing claims GPU results** |
| FabCrypt CPU backend | OpenFHE | FabCrypt will not build; the rest of the repository does |
| Formatting check | `clang-format==19.1.7` (pinned, from PyPI) | `scripts/format.sh` says what is missing and how to get it |
| Dashboard frontend | Node 20+ (confirmed: v22.22.1 / npm 10.9.4 in the reference environment) | `npm install`/`npm run dev` fail; the backend and the rest of the repository are unaffected |
| Dashboard backend | `fastapi==0.135.1`, `uvicorn==0.41.0` | `scripts/ci_local.sh` SKIPs the dashboard backend test check with a reason; nothing else depends on it |

Nothing optional is required by anything non-optional. The repository builds,
tests and demonstrates with a compiler and CMake alone.

---

## Resource usage, measured

Measured on the reference machine below, not estimated.

| | Measured |
|---|---|
| Clean configure + build, 16 jobs | **30.1 s** |
| Build tree on disk | **9.1 MB** |
| Full test suite (22 suites, 327 cases) | **3.99 s** median of 5 (min 3.88, max 4.06) |
| `fabtwin_sim`, 25-wafer lot (1520 simulated s), writing a log | **0.185 s** median of 7 (min 0.184, max 0.429) |
| the same run with no log written | **0.089 s** median of 5 |
| Peak resident set size for that run | **4.3 MB** |
| Event log it produced | 7875 events, **5.9 MB** |

A 25-wafer lot simulating 1520 seconds of equipment time in 0.185 s of wall
clock is roughly **8000x faster than real time**, which is what makes parameter
sweeps and regression runs practical. The simulation is single-threaded; the
speed comes from the models being cheap, not from parallelism.

Note that more than half the wall clock goes on serializing and writing the
NDJSON log rather than on the simulation itself (0.185 s with a log against
0.089 s without) -- worth knowing before optimizing the wrong half.

Method: wall clock from `date +%s.%N` either side of the process, 5-7
repetitions, median reported; peak RSS from `/usr/bin/time -v`. The working
tree sits on an NTFS volume reached through `/mnt/c`, which is slower for I/O
than a native path and is the likely cause of the 0.429 s outlier.

**4 GB of RAM and 2 cores are comfortably enough** for everything that exists.

---

## Reference environment

Every documented command and every benchmark records this platform. Captured
during Phase 0 reconnaissance.

| | |
|---|---|
| Host OS | Windows 11 Home, build 26300 |
| **Build environment** | **WSL Ubuntu 24.04.4 LTS** |
| C++ compiler | g++ 13.3.0 |
| CMake | 3.28.3 |
| CPU | 16 logical cores |
| RAM | 15.8 GB |
| GPU | NVIDIA GeForce RTX 2060 with Max-Q Design |
| VRAM | 6144 MiB |
| Compute capability | **sm_75** (Turing) |
| CUDA toolkit | 13.2 (`/usr/local/cuda-13.2`) |
| NVIDIA driver | 595.97 |
| Python | 3.12.3 |
| OpenFHE | installed under `/usr/local` |

### Why WSL and not Windows

Recorded in full in
[ADR 0001](DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md). In
short, as measured on this host:

| | Windows host | WSL Ubuntu |
|---|---|---|
| C++ compiler | no `cl.exe` on PATH; only Visual Studio **2019**, which CUDA 13.x does not support as a host compiler | g++ 13.3.0 |
| CUDA `nvcc` | 13.2 present but unusable for the above reason | 13.2, working |
| OpenFHE | absent | installed |
| GPU visibility | native | works through WSL2 |

So WSL is where the toolchain actually works.

**A Windows-native build is not claimed to work and is not tested.** The source
stays portable — no POSIX-only header outside a guarded block, and CMake keeps
an MSVC branch for warning flags — but claiming an untested platform is exactly
what this repository must not do.

### The Rust split

`cargo` 1.94 was originally installed only on the Windows host; it was later
found to also be present in WSL (see the erratum in
[ADR 0004](DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md)). FabControl's
Rust crate is a standalone differential oracle — it checks the C++ state
machine's transition table against an independent re-implementation and links
into nothing — so it builds and runs in whichever environment has `cargo`,
Windows or WSL, with no C ABI boundary involved.

---

## GPU requirements, when GPU code exists

There is **no CUDA code in the repository yet**, so there are no GPU results to
report. When WaferVision lands:

| | |
|---|---|
| Minimum compute capability | 7.0 (Volta) |
| Development target | **sm_75** — the RTX 2060 above |
| Minimum CUDA toolkit | 11.8 |
| Development toolkit | 13.2 |
| VRAM | 6 GiB is the budget every kernel is sized against |

The 6 GiB VRAM limit is a genuine design constraint, not a footnote. It bounds
the largest wafer image that can be held device-resident and is the reason
WaferVision will support tiled processing rather than assuming an image fits.

### What CI can and cannot verify

GitHub-hosted runners have **no NVIDIA GPU**. CI therefore:

* **compiles** the CUDA sources for sm_75 and links them, which catches syntax,
  API and architecture-compatibility breakage; and
* **does not run them**, and says so explicitly in its own output.

Every GPU execution result in [`BENCHMARKS.md`](BENCHMARKS.md) comes from the
documented local hardware and is labelled with it. A benchmark that cannot run
on available hardware is marked **pending**, never estimated.

### CUDA 13.2 and sm_75

Worth recording because it constrains what can be used. CUDA 13.x still
supports sm_75 compilation, but Turing lacks hardware features that later
architectures have, and anything written must not assume them:

| Feature | sm_75 |
|---|---|
| Independent thread scheduling | yes (sm_70+) |
| Cooperative groups | yes |
| Tensor cores (FP16) | yes, but only FP16/INT8 — no BF16 or TF32 |
| Async copy (`cp.async`) | **no** — sm_80+ |
| Distributed shared memory / clusters | **no** — sm_90+ |
| Thread-block clusters | **no** — sm_90+ |

The rule for this repository is that a CUDA feature unsupported on the target is
not force-compiled and is not claimed to work. It is either guarded by an
architecture check with a working fallback, or it is not used.

---

## Platform support summary

| Platform | Status |
|---|---|
| WSL Ubuntu 24.04, g++ 13 | ✅ reference; everything builds, tests pass with `-Werror` in Release and Debug, benchmarks recorded here |
| WSL Ubuntu 24.04, clang | ✅ builds and tests pass with `-Werror` (`scripts/ci_local.sh`) |
| Ubuntu 24.04 native, g++ 13 | ⬜ configured in CI, **not yet executed** — the repository has no remote yet |
| Ubuntu 24.04 bare container, g++ 13 | ⬜ configured in CI, **not yet executed** |
| Linux + CUDA 11.8–13.2, sm_70+ | ⬜ will be verified locally when CUDA code exists |
| macOS | ⬜ expected to work for the CPU build; untested, so not claimed |
| Windows native (MSVC) | ❌ untested; no usable MSVC/CUDA combination on this host |
| Windows native (clang) | ❌ untested |
