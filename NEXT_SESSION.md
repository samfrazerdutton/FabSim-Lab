# Next session

State of the repository at the end of the last working session. This file is
the handover: it records what is true, what was actually verified, what is
broken, and what to do next.

---

## 1. Current phase

**Phase 1 complete.** Phase 2 (FabControl) is next. See
[`ROADMAP.md`](ROADMAP.md).

## 2. Current commit

Run `git log --oneline -3` to confirm. At the time of writing:

```
<pending>  Phase 1 docs, CI, tooling, schema conformance
33cf0c6    Phase 1: FabTwin digital twin -- coupled physics, closed-loop control, cluster tool
7e6d544    Phase 0: repository foundation, versioned event schemas, shared C++ core
```

Working tree clean, nothing pushed to a remote yet (see §9).

## 3. Completed functionality

### Shared foundation — working

* Eight JSON Schema documents under `shared/schemas/v1/`: the envelope plus
  seven payload types, with documented versioning rules.
* `fabsim_shared`: JSON value/parser/serializer (insertion-ordered, round-tripping
  doubles, non-finite rejection), deterministic RNG (xoshiro256++ with
  hand-written distributions and per-label derived streams), typed event
  builders that validate at the emission site, event bus with NDJSON sink and
  replay reader, strict config loader with dotted paths and `--set` overrides,
  structured logging, test harness.

### FabTwin — working

* Six coupled physical models: vacuum (throughput equation, analytic
  integration), thermal (two-node lumped capacitance, bidirectional ESC
  actuator), MFC (lag + slew, delivered-versus-indicated drift), RF (power lag +
  match tune-in), rate (phenomenological power law + Arrhenius + imposed radial
  profile), pump health (correlated vibration / rpm / current).
* Two PI control loops with sign-agnostic anti-windup.
* Twelve-sensor observation layer: noise, bias, quantization, staleness.
* Eight fault kinds, three severity profiles, perturbing **model parameters**
  only; ground-truth labels confined to the run manifest.
* Cluster tool: load locks with pump/vent cycles, serialized vacuum robot,
  concurrent chambers, scheduler, eleven-stage wafer lifecycle.
* `fabtwin_sim` CLI with four runnable configurations.
* Byte-level determinism, asserted by diffing two runs.

### Tooling — working

* `scripts/build.sh`, `run_tests.sh`, `demo.sh`, `format.sh`, `ci_local.sh`,
  `compare_runs.py`, `check_docs.py`.
* `tests/test_schema_conformance.py` with a bundled JSON Schema validator, so
  it runs on a bare Python.
* `.github/workflows/ci.yml` with nine jobs.

## 4. Tests executed, and their actual results

`scripts/run_tests.sh`, g++ 13.3.0 Release, WSL Ubuntu 24.04:

```
[build/bin/test_fabtwin_chamber]     23 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabtwin_controller]  11 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabtwin_determinism]  8 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabtwin_models]      46 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_fabtwin_tool]        24 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_config]       17 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_event_bus]    14 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_events]       16 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_json]         17 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_shared_rng]          16 case(s), 0 failed, 0 assertion failure(s)
---
suites: 10  cases: 192  failed cases: 0  assertion failures: 0
```

`scripts/ci_local.sh` — every CI job that can run on this machine:

```
  PASS  cpp-release build (-Werror) and ctest
  PASS  cpp-debug build (-Werror) and ctest
  PASS  cpp-clang build (-Werror) and ctest
  PASS  schemas-json (every file parses)
  PASS  schema-conformance (real events)
  PASS  determinism (two processes, identical logs)
  PASS  clang-format (pinned 19.1.7)
  PASS  docs (links, required files, declared counts)
  PASS  demo smoke configuration runs
```

Schema conformance validated **1289 real emitted events** against the shipped
schemas, cross-checked by the bundled validator and `jsonschema` 4.23.0, which
agreed. Its negative control was verified: a log with one corrupted
`facility_id` is detected and exits 1.

Demonstration output, seed 20261208:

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

## 5. Outstanding failures

**None.** Every test and check listed above passes.

## 6. Current limitations

In rough order of how much they would matter to a reviewer:

1. **Three of five applications do not exist.** WaferVision, FabPredict and
   FabCrypt are empty scaffolding. FabControl is empty but its interface
   boundary is designed and FabTwin is already structured around it.
2. **CI has never executed on GitHub.** The workflow is written, its YAML
   parses, and every job that can be run locally has been run and passes via
   `scripts/ci_local.sh`. Four jobs have **not** been exercised at all:
   `no-dependency-build` (needs the bare container), `static-analysis`
   (clang-tidy is not installed and `sudo` needs a password), `python-lint`
   (ruff/mypy not installed), `secret-scan` (needs the Action). Expect the
   first push to find something in those four.
3. **No CUDA code anywhere**, so no GPU results and no GPU benchmarks. The
   `cuda-compile` CI job detects this and skips rather than pretending.
4. **No sanitizer run.** ASan/UBSan/Valgrind have not been used. Memory safety
   currently rests on construction and review.
5. **No Python package yet** — no `pyproject.toml`, no lockfile. Needed before
   FabPredict.
6. **No `fabsim_schema` Python module.** The conformance test reads the schemas
   directly; a Python producer/consumer representation is still needed.
7. The physical models are uncalibrated and the rate law is phenomenological.
   Documented thoroughly; still worth restating.
8. The cluster-tool scheduler is a simple priority rule, not an optimizing
   dispatcher.
9. `docs/SYSTEM_DESIGN.md` from the original proposed structure was not
   written; its content went into `docs/ARCHITECTURE.md` instead. Either write
   it or stop referring to the original structure.

## 7. Next concrete tasks

In order. Phase 2 is FabControl
([rationale in ROADMAP](ROADMAP.md#phase-2--fabcontrol--next)).

1. **Push to GitHub and let CI run.** This is first because four CI jobs have
   never executed and will probably need fixing. `gh` is not installed on this
   machine — see §9 for the exact steps.
2. **Fix whatever CI finds.** Most likely candidates: clang-tidy findings on
   the existing code, ruff/mypy findings in `scripts/` and `tests/`, and the
   `no-dependency-build` container job.
3. **Add `pyproject.toml`** with ruff and mypy configuration matching what CI
   invokes, plus a lockfile. Without it the `python-lint` job is configured
   against nothing.
4. **Write `projects/fabcontrol/`:**
   * `include/fabcontrol/state_machine.hpp` — the nine states, the transition
     table, and `TransitionResult { accepted, from, to, reject_reason,
     interlocks_violated }`.
   * `include/fabcontrol/interlocks.hpp` — interlock evaluation **inside** the
     transition guard, so no command path can bypass it.
   * `src/controller.cpp` — command admission, `equipment.state_change`
     publishing, structured logging.
   * `tests/` — every valid transition, every invalid transition, emergency
     stop from each of the nine states, recovery gating, repeated
     initialization, invalid input, concurrent commands.
   * `rust/` — the state machine core behind a C ABI, built with cargo on
     Windows. **Write the C++ version first**; adopt Rust only if the
     justification in the roadmap survives contact with the code, and record a
     reversal if it does not.
5. **Wire FabControl to FabTwin.** Replace `ClusterTool`'s direct calls to
   `Chamber::start_recipe` and friends with commands through the controller, so
   the interface is exercised rather than assumed. Expect this to find
   something — an unexercised interface is a guess.
6. **Then Phase 3 (WaferVision).** CPU path first and fully tested; CUDA only
   after the CPU path is correct, and each kernel validated against it before
   any timing is taken.

## 8. Exact build and test commands

Reference environment is WSL Ubuntu 24.04 with the tree on the Windows
filesystem, so from a Windows shell everything is prefixed:

```bash
wsl -d Ubuntu -- bash -lc 'cd /mnt/c/Users/samca/FabSim-Lab && <command>'
```

From inside WSL (or on any Linux machine), from the repository root:

```bash
# build and test
scripts/build.sh                            # Release, CPU-only
scripts/build.sh --debug                    # Debug into build-debug/
scripts/build.sh --cuda                     # add the CUDA paths (needs nvcc)
scripts/build.sh --werror                   # what CI does
scripts/run_tests.sh                        # per-suite and total case counts
cd build && ctest --output-on-failure       # with diagnostics

# everything CI runs, locally
scripts/ci_local.sh
scripts/ci_local.sh --list

# the demonstration
scripts/demo.sh                             # healthy, then faulted, compared
scripts/demo.sh smoke                        # fastest full path
python3 scripts/compare_runs.py runs/healthy.manifest.json runs/faults.manifest.json

# run the simulator directly
build/bin/fabtwin_sim --help
build/bin/fabtwin_sim --config projects/fabtwin/config/two_chamber_etch.json \
                      --out runs/x.ndjson --manifest runs/x.manifest.json
build/bin/fabtwin_sim --config projects/fabtwin/config/smoke.json --set run.seed=7
build/bin/fabtwin_sim --config projects/fabtwin/config/smoke.json --print-config

# checks
python3 tests/test_schema_conformance.py    # runs the simulator and validates every event
python3 scripts/check_docs.py
scripts/format.sh --check                   # needs clang-format==19.1.7 from pip

# optional tooling
python3 -m pip install clang-format==19.1.7 jsonschema==4.23.0
```

## 9. Publishing to GitHub

`gh` is **not installed** on this machine, so the repository has no remote and
nothing has been pushed. Two commits exist locally on `main`.

```bash
# 1. Create a PUBLIC repository named FabSim-Lab on github.com, empty,
#    with no README, .gitignore or licence (this repository has all three).

# 2. Add the remote and push.
cd /c/Users/samca/FabSim-Lab
git remote add origin https://github.com/samfrazerdutton/FabSim-Lab.git
git push -u origin main

# 3. Watch the first CI run. Expect failures in the four jobs that have never
#    executed locally (see §6.2).
```

Or install `gh` and use it:

```bash
winget install --id GitHub.cli
gh auth login
gh repo create FabSim-Lab --public --source=. --remote=origin --push
```

Nothing in the repository contains a credential, key or token. `gitleaks` is
configured in CI to keep it that way.

## 10. Environment findings worth keeping

Things that cost time to discover and would cost it again.

| Finding | Consequence |
|---|---|
| Windows host has **no usable C++ toolchain**: no `cl.exe` on PATH, only VS 2019, which CUDA 13.x does not support as a host compiler | WSL Ubuntu 24.04 is the reference build environment ([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)) |
| `sudo` in WSL **requires a password** | `apt install` is unavailable to automation. No OpenCV, no GoogleTest, no clang-tidy, no ruff. This forced [ADR 0002](docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md) and turned out well. |
| `cargo` is on **Windows only**, not in WSL | FabControl's Rust crate builds on Windows and in CI, not in the WSL reference environment |
| `nvcc` 13.2 is at `/usr/local/cuda-13.2` in WSL and **on PATH**; `nvidia-smi` works through WSL2 | CUDA development is possible, in WSL, targeting sm_75 |
| OpenFHE is installed under `/usr/local` in WSL | FabCrypt's CPU backend has a host to build against |
| `jsonschema` 4.23 **is** present in WSL system Python; `sklearn` is **not** | the conformance test cross-checks two validators here; FabPredict will implement its detectors in numpy |
| `clang-format` 19.1.7 installs cleanly from PyPI | formatting is pinned and verifiable without `apt` |
| clang with `-Werror` rejects `,##__VA_ARGS__` (`-Wgnu-zero-variadic-macro-arguments`) | use C++20 `__VA_OPT__`. Found by `ci_local.sh` before CI ever ran. |
| The agent shell halves `\\` in heredocs and breaks on unbalanced `'` | source files with escapes were written through the file-write tool, not shell heredocs |
| GPU clocks **cannot be locked under WSL2** | any future GPU benchmark must use interleaved paired comparison and report spread ([BENCHMARKS](docs/BENCHMARKS.md)) |

---

## A note on how to read this file

If any statement here disagrees with the code, **the code is right and this
file is stale.** Three automated checks exist to limit how far it can drift:
`scripts/check_docs.py` verifies that documented test counts match what the
binaries report, that the README status table matches which project directories
have source, and that no internal link dangles. Run `scripts/ci_local.sh` first
and trust its output over this document.
