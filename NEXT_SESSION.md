# Next session

State of the repository at the end of the last working session. This file is
the handover: it records what is true, what was actually verified, what is
broken, and what to do next.

---

## 1. Current phase

**Phase 2 complete.** Phase 3 (WaferVision) is next. See
[`ROADMAP.md`](ROADMAP.md).

## 2. Current commit

Run `git log --oneline -4` to confirm. At the time of writing:

```
<pending>  Phase 2: FabControl equipment controller -- state machine, interlocks, differential oracle
b0d8c3c    Documentation, CI, and verification tooling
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

### FabControl — working

* Nine-state deterministic state machine (`Offline · Initializing · Idle ·
  Ready · Processing · Paused · Fault · Recovery · EmergencyStop`) over an
  18-value `Trigger` enum (10 commands, 8 equipment-originated conditions).
  Every `switch` has no `default` label; totality is enforced by
  `-Werror=switch`, not by convention.
* A seven-bit `Interlock` mask evaluated inside the transition guard, so no
  application command can bypass one.
* `EquipmentController`: narrow command surface (`submit` / `submit_start`),
  `load_wafer` / `unload_wafer` for physical wafer presence (independent of
  recipe state — see the bug below), periodic `equipment.telemetry`
  publishing alongside `equipment.state_change`, driving a real
  `fabtwin::Chamber` end to end (demonstrated in `fabcontrol_demo`).
* A hand-written Rust crate (`projects/fabcontrol/rust/`,
  `#![forbid(unsafe_code)]`) re-deriving the same transition relation
  independently, as a differential oracle only — it links into nothing. See
  [ADR 0004](docs/DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md).
* **Not done:** `ClusterTool` (FabTwin's multi-chamber scheduler) still calls
  `Chamber::start_recipe` and friends directly rather than through a
  controller. FabControl drives a chamber for real, but not yet *the*
  chambers `fabtwin_sim` schedules. Carried forward, not claimed done.

### Tooling — working

* `scripts/build.sh`, `run_tests.sh`, `demo.sh`, `format.sh`, `tidy.sh`,
  `ci_local.sh`, `compare_runs.py`, `check_docs.py`.
* `tests/test_schema_conformance.py` with a bundled JSON Schema validator, so
  it runs on a bare Python.
* `tests/test_cross_language_transitions.py`: dumps the complete transition
  enumeration from both the C++ and Rust FabControl implementations and fails
  on any disagreement. Skips with a stated reason if either side is
  unavailable, rather than passing silently.
* `.github/workflows/ci.yml` with ten jobs (added `cross-language` this
  phase).

## 4. Tests executed, and their actual results

`scripts/run_tests.sh`, g++ 13.3.0 Release, WSL Ubuntu 24.04:

```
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
---
suites: 13 | cases: 257 | failed cases: 0 | assertion failures: 0
```

`tests/test_cross_language_transitions.py` (needs `cargo` on PATH — see §10):

```
cross-language differential test: C++ vs Rust FabControl state machine
compared 41472 C++ entries against 41472 Rust entries
OK: the C++ and Rust transition relations agree on all 41472 enumerated cases
```

Verified this is a real check, not a vacuous one: flipping one `accepted`
field in a dumped file by hand and re-running the comparison correctly
reports exactly one mismatch.

`scripts/ci_local.sh` — every CI job that can run on this machine:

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
  PASS  ruff check
  PASS  ruff format
  PASS  mypy
  PASS  cross-language (C++ vs Rust transition table)
  PASS  demo smoke configuration runs
```

Schema conformance validated **1289 real emitted events** against the shipped
schemas (unchanged from Phase 1 — FabControl's events were checked separately,
see below), cross-checked by the bundled validator and `jsonschema` 4.23.0,
which agreed.

FabControl/FabTwin integration, checked directly against the demo's emitted
NDJSON log: `equipment.state_change` and `equipment.telemetry` events from the
controller interleave correctly by `sim_time_s` with the chamber's own events,
share the same `facility_id`/`equipment_id` scheme, validate against the
shipped schemas, and use the same envelope (`schema_version`, monotonic
per-producer `sequence`, `timestamp_utc`).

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

(FabTwin's own demo; unchanged this phase. FabControl has its own demo,
`build/bin/fabcontrol_demo`, exercising initialize → ready → load wafer →
start → process to completion → unload → re-promote → parameter change →
emergency stop → clear, and asserting at least one command was genuinely
refused rather than only exercising the happy path.)

## 5. Outstanding failures

**None.** Every test and check listed above passes.

## 6. Two real bugs found and fixed this phase

Recorded because they are the useful part of the history, same as Phase 1's
bug list in [`projects/fabtwin/README.md`](projects/fabtwin/README.md). Both
now have regression tests.

* **`wafer_present` was circular.** It was derived from the chamber's own
  recipe state (`!chamber.current_wafer_id().empty()`), which only becomes
  true *after* a recipe starts — but starting a recipe requires the
  `WaferPresent` interlock to already be satisfied. No input could ever
  satisfy it. Fixed by adding `ControllerKnowledge` (controller-side facts the
  chamber cannot know about itself) and `EquipmentController::load_wafer` /
  `unload_wafer`, modeling the physical transfer-robot action independently
  of whatever the recipe is doing.
* **The pressure interlock was a band, not a ceiling.** `InterlockConfig` had
  `min_start_pressure_pa=0.05, max_start_pressure_pa=8.0` as a band around the
  recipe's *operating* pressure — but a chamber at base pressure, waiting to
  receive a wafer, sits around `1e-4 Pa`, below that floor. A start could
  never be admitted at the moment it should be. Fixed by re-deriving it as a
  ceiling (`max_start_pressure_pa=8.0`: is the chamber under vacuum at all)
  with `min_start_pressure_pa=1e-6` kept only as a dead-gauge sanity check.

A third issue surfaced while fixing the above rather than being a separate
pre-existing bug: the Initializing state used one timer both as a settling
check and as a ceiling on the entire state, so a pump-down that legitimately
takes longer than the settling time (up to several hundred seconds, per
FabTwin's own `test_chamber.cpp` bound) failed initialization before
pump-down even finished. Split into a settling timer (`initialization_s`,
resets if the chamber leaves base pressure) and a separate total watchdog
(`max_initialization_wait_s`, default 900s).

Also fixed while triaging clang-tidy (§7): two instances of
`(fwrite(...) == n) && (fclose(f) == 0)` that leaked a file descriptor on a
short write via `&&` short-circuiting past `fclose()` — one in
`dump_transitions.cpp`, one pre-existing and identical in FabTwin's own
`main.cpp`. Both fixed by calling `fclose()` unconditionally.

## 7. clang-tidy: triaged, not suppressed

The previous session recorded findings against this code; this session fixed
the checker itself first (`scripts/tidy.sh` and the CI `static-analysis` job
both returned success regardless of clang-tidy's actual findings, because
clang-tidy itself exits 0 even when it reports warnings — so nothing had
actually been enforced). With that fixed, running it for real against all 16
translation units found:

* **Two genuine defects**, fixed in code: the `fclose` leak above (two
  places), and six `bugprone-branch-clone` occurrences in
  `state_machine.cpp` where two distinct triggers produced byte-identical
  outcomes written as separate case blocks — merged, with every existing
  explanatory comment preserved. (A seventh occurrence in `controller.cpp`
  was deliberately left unmerged: one of its branches carries a distinguishing
  comment the others do not.)
* **One dead store**, fixed in code: `shared/src/json.cpp`'s number parser
  reassigned `is_double = true` on a path where nothing downstream reads it
  before the function unconditionally falls through to the double parse.
  Traced the full control flow to confirm it is provably dead, then removed
  it.
* **One finding checked and confirmed not a bug**: `cppcoreguidelines-init-variables`
  flagged `s_pump` in `models.cpp`'s bisection lambda; the enclosing
  if/else-if/else is exhaustive and every path assigns it before it is read.
* **~24 categories disabled**, each with a specific, file-and-line
  justification written into `.clang-tidy` rather than a blanket suppression
  — e.g. `cppcoreguidelines-avoid-const-or-ref-data-members` genuinely flags
  two non-owning reference members that must be references
  (`fabtwin::Chamber&` in `EquipmentController`, a JSON parser's
  `const std::string&`), not a real ownership problem.

## 8. Current limitations

In rough order of how much they would matter to a reviewer:

1. **Three of five applications do not exist.** WaferVision, FabPredict and
   FabCrypt are empty scaffolding.
2. **`ClusterTool` does not yet drive its chambers through FabControl.**
   `EquipmentController` works and is demonstrated end to end against a real
   chamber, but FabTwin's own scheduler still calls `Chamber::start_recipe`
   directly. See §3.
3. **CI has never executed on GitHub.** The workflow is written, its YAML
   parses, and every job whose checks can run locally has been run and
   passes via `scripts/ci_local.sh` — including clang-tidy, ruff, mypy and
   the new cross-language job, none of which were actually being exercised
   as of the last handover despite being configured. Two jobs genuinely
   cannot run here: `no-dependency-build` (needs the bare container) and
   `secret-scan` (needs the gitleaks Action). Expect the first push to find
   something in those two.
4. **No CUDA code anywhere**, so no GPU results and no GPU benchmarks. The
   `cuda-compile` CI job detects this and skips rather than pretending.
5. **No sanitizer run.** ASan/UBSan/Valgrind have not been used. Memory safety
   currently rests on construction and review.
6. **No Python package yet** — no `pyproject.toml`, no lockfile. Needed before
   FabPredict.
7. **No `fabsim_schema` Python module.** The conformance test reads the schemas
   directly; a Python producer/consumer representation is still needed.
8. The physical models are uncalibrated and the rate law is phenomenological.
   Documented thoroughly; still worth restating.
9. The cluster-tool scheduler is a simple priority rule, not an optimizing
   dispatcher.

## 9. Next concrete tasks

In order. Phase 3 is WaferVision.

1. **Push to GitHub and let CI run.** `gh` is not installed on this machine —
   see §11 for the exact steps. Expect the two never-exercised jobs (§8.3) to
   need fixing.
2. **Add `pyproject.toml`** with ruff and mypy configuration matching what CI
   invokes, plus a lockfile.
3. **Decide on wiring `ClusterTool` through FabControl.** Either do it now
   (one `EquipmentController` per chamber, scheduler issues commands instead
   of calling the chamber directly) or explicitly defer it to a later phase
   in the roadmap — but do not leave it ambiguous.
4. **Phase 3 — WaferVision.** CPU path first and fully tested; CUDA kernels
   only after the CPU path is correct, and each kernel validated against it
   before any timing is taken. Do not claim CUDA acceleration until a kernel
   actually executes successfully on the RTX 2060 Max-Q (sm_75).

## 10. Exact build and test commands

Reference environment is WSL Ubuntu 24.04 with the tree on the Windows
filesystem, so from a Windows shell everything is prefixed:

```bash
wsl -d Ubuntu -- bash -lc 'cd /mnt/c/Users/samca/FabSim-Lab && <command>'
```

**Use `-lc` (a login shell), not `-c`.** `cargo` is installed via rustup into
`~/.cargo/bin`, which only ends up on `PATH` through `.profile`/`.bashrc`, which
only a login shell sources. A plain `bash -c` sees the Windows-side `cargo` via
WSL interop path translation instead (wrong OS, wrong target) and the
cross-language test will report `cargo` as unavailable. `scripts/ci_local.sh`
now sources `~/.cargo/env` directly for this reason and does not depend on
how it is invoked; ad hoc one-off commands still do.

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

# the demonstrations
scripts/demo.sh                             # FabTwin: healthy, then faulted, compared
scripts/demo.sh smoke                        # fastest full path
build/bin/fabcontrol_demo                   # FabControl: full equipment lifecycle
python3 scripts/compare_runs.py runs/healthy.manifest.json runs/faults.manifest.json

# run the simulator directly
build/bin/fabtwin_sim --help
build/bin/fabtwin_sim --config projects/fabtwin/config/two_chamber_etch.json \
                      --out runs/x.ndjson --manifest runs/x.manifest.json

# checks
python3 tests/test_schema_conformance.py    # runs the simulator and validates every event
python3 tests/test_cross_language_transitions.py  # needs cargo; see the note above
python3 scripts/check_docs.py
scripts/format.sh --check                   # needs clang-format==19.1.7 from pip
scripts/tidy.sh                             # needs clang-tidy==19.1.0 from pip

# optional tooling
python3 -m pip install clang-format==19.1.7 clang-tidy==19.1.0 jsonschema==4.23.0 \
                       ruff==0.8.4 mypy==1.14.0
```

## 11. Publishing to GitHub

`gh` is **not installed** on this machine, so the repository has no remote and
nothing has been pushed.

```bash
# 1. Create a PUBLIC repository named FabSim-Lab on github.com, empty,
#    with no README, .gitignore or licence (this repository has all three).

# 2. Add the remote and push.
cd /c/Users/samca/FabSim-Lab
git remote add origin https://github.com/samfrazerdutton/FabSim-Lab.git
git push -u origin main

# 3. Watch the first CI run. Expect failures in the two jobs that have never
#    executed locally (no-dependency-build, secret-scan -- see §8.3).
```

Or install `gh` and use it:

```bash
winget install --id GitHub.cli
gh auth login
gh repo create FabSim-Lab --public --source=. --remote=origin --push
```

Nothing in the repository contains a credential, key or token. `gitleaks` is
configured in CI to keep it that way.

## 12. Environment findings worth keeping

Things that cost time to discover and would cost it again.

| Finding | Consequence |
|---|---|
| Windows host has **no usable C++ toolchain**: no `cl.exe` on PATH, only VS 2019, which CUDA 13.x does not support as a host compiler | WSL Ubuntu 24.04 is the reference build environment ([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)) |
| `sudo` in WSL **requires a password** | `apt install` is unavailable to automation. No OpenCV, no GoogleTest. This forced [ADR 0002](docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md); clang-tidy, clang-format, ruff and mypy are all installed via `pip` instead, which needs no `sudo` and turned out well. |
| **`cargo` is in WSL after all**, contrary to the previous handover — but only reachable through a **login shell** (`bash -lc`, not `bash -c`); a plain non-login invocation sees only the Windows-side `cargo` through WSL interop, which cannot build a WSL-native binary | ADR 0004's original "toolchains do not meet" premise no longer holds (see its erratum); the differential-oracle architecture it chose anyway still stands on its own merits. `scripts/ci_local.sh` now sources `~/.cargo/env` directly so this stops mattering for that script specifically |
| **A harness-specific quirk, not a WSL or bash bug**: passing a `;`-separated multi-statement string as one quoted argument to `wsl -d Ubuntu -- bash -lc '...'` causes `$?` and ordinary variables referenced *after* the first `;` to read back as empty/zero, even when the preceding command genuinely failed or set them. Plain Git-Bash and a single command with no `;` (optionally with `&&`) both work correctly | Never trust an embedded `; echo $?` inside one `wsl -lc` string. Use a single command, or a standalone `.sh` file, and read the calling tool's own exit-code tracking instead |
| `nvcc` 13.2 is at `/usr/local/cuda-13.2` in WSL and **on PATH**; `nvidia-smi` works through WSL2 | CUDA development is possible, in WSL, targeting sm_75 |
| OpenFHE is installed under `/usr/local` in WSL | FabCrypt's CPU backend has a host to build against |
| `jsonschema` 4.23 **is** present in WSL system Python; `sklearn` is **not** | the conformance test cross-checks two validators here; FabPredict will implement its detectors in numpy |
| clang with `-Werror` rejects an unused file-scope `constexpr` that gcc's default warnings do not (`-Wunused-const-variable`) | `cpp-clang` in `ci_local.sh` is not redundant with the gcc build; it caught a real unused declaration in `test_state_machine.cpp` this phase |
| clang with `-Werror` rejects `,##__VA_ARGS__` (`-Wgnu-zero-variadic-macro-arguments`) | use C++20 `__VA_OPT__`. Found by `ci_local.sh` before CI ever ran. |
| GPU clocks **cannot be locked under WSL2** | any future GPU benchmark must use interleaved paired comparison and report spread ([BENCHMARKS](docs/BENCHMARKS.md)) |
| `clang-tidy` 19.1.0 **crashed once** (SIGSEGV, exit 139, inside `ExceptionSpecAnalyzer::analyze`, recursing until the stack overflowed) on an otherwise-clean tree, then passed cleanly on an immediate re-run with no changes | flaky, not a real finding and not reproducible on demand — likely 9p-filesystem I/O flakiness reading the Windows-mounted tree from WSL. If `scripts/tidy.sh` fails with a segfault rather than a reported finding, re-run it once before investigating further |

---

## A note on how to read this file

If any statement here disagrees with the code, **the code is right and this
file is stale.** Automated checks exist to limit how far it can drift:
`scripts/check_docs.py` verifies that documented test counts match what the
binaries report, that the README status table matches which project directories
have source, and that no internal link dangles. Run `scripts/ci_local.sh` first
and trust its output over this document.
