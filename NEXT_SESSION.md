# Next session

State of the repository at the end of the last working session. This file is
the handover: it records what is true, what was actually verified, what is
broken, and what to do next.

---

## 1. Current phase

**Phase 6 (unified integration) complete.** Phase 7 (optimization and
dashboard) is next. See [`ROADMAP.md`](ROADMAP.md).

## 2. Current commit

Run `git log --oneline -7` to confirm. At the time of writing:

```
<pending>  Phase 6: unified integration -- one process, one event bus, one run
e33b2fe    Phase 5: FabCrypt cross-facility encrypted analytics (CKKS, OpenFHE CPU backend)
507b574    Phase 4: FabPredict staged detectors (static threshold through isolation forest and multivariate residual)
ac74eb4    Phase 3: WaferVision inspection pipeline (CPU path) + envelope producer field
fdfc17e    Phase 2: FabControl equipment controller -- state machine, interlocks, differential oracle
b0d8c3c    Documentation, CI, and verification tooling
33cf0c6    Phase 1: FabTwin digital twin -- coupled physics, closed-loop control, cluster tool
```

Working tree clean, nothing pushed to a remote yet (see §10).

## 3. Completed functionality

### Shared foundation, FabTwin, FabControl, WaferVision, FabPredict, FabCrypt — working

Unchanged in substance this phase except for one small, additive extension
to `fabcrypt_demo` (below). See previous handovers (`git log -p` on this
file) for their detail.

### Unified integration — working

* **`projects/integration/`**: no new library, one demonstration binary
  (`fabsim_unified_demo`), the same pattern `wafervision_demo` and
  `fabcontrol_demo` already use for their own narrower integrations, just
  composing more at once: `fabtwin_core` + `wafervision_core` +
  `fabcontrol_core`.
* Runs **two simulated facilities** (`FAB-A`, `FAB-B`, same base config,
  different `facility_id`/`run.seed`/`lot.id` via `fabsim::Config::apply_override`),
  each a full **multi-chamber** FabTwin `ClusterTool` lot with WaferVision
  inspecting every wafer through the real `InspectionHook` seam — plus one
  real, trimmed **FabControl** scenario (a genuine interlocked refusal, a
  genuine accepted initialization, a genuine completed recipe) against its
  own qualification chamber — all publishing onto **one shared `EventBus`**,
  writing **one combined NDJSON log** and **one combined JSON manifest**.
* **`scripts/integrated_demo.sh`**: the single command. Runs
  `fabsim_unified_demo`, then FabPredict (per facility — see the
  correctness note below), then FabCrypt (straight from the combined log),
  then validates every event this run produced against the shipped
  schemas.
* **`scripts/split_integrated_log.py`** (new Python, the only new Python
  this phase): filters the one combined log and manifest back into a
  per-facility view. Exists because FabPredict's ground-truth matching
  keys on `equipment_id` alone, not `(facility_id, equipment_id)` — and
  this demo's two facilities reuse the same chamber-naming convention
  (`ETCH-01`, `ETCH-02`, ...), so scoring the combined log as one run would
  be a real cross-facility correctness bug, not a cosmetic one. A pure,
  lossless filter, not a transformation.
* **`fabcrypt_demo --combined-log <file>`** (new, additive; `--facility-log`
  still works exactly as before — verified, not assumed): scans one file
  once for every distinct `facility_id`'s last `defect.statistics` event,
  the multi-facility counterpart of the existing `--facility-log` path. No
  ambiguity risk the way FabPredict has, because FabCrypt keys on
  `facility_id`, which the combined log never leaves unclear.
* Real measured output, two facilities, the `faults_demo.json` fault
  schedule (lot size overridden to 6 wafers per facility for a fast
  combined run — see §4):

  ```
  FAB-A  wafers completed=6 inspected=6 sim_time=369.2s
  FAB-B  wafers completed=6 inspected=6 sim_time=369.2s
  FabControl qualification scenario: accepted=2 refused=1 completed=true
  total events published ..... 3933
  ```

* **A real, scoped decision, investigated directly rather than assumed:
  `ClusterTool`'s own scheduler is NOT rewired through FabControl's command
  surface.** Read `tool.cpp` and `controller.cpp` directly to find out
  what this would actually require: `ClusterTool` issues exactly two kinds
  of chamber "commands" — `request_pumpdown()` once at `initialize()`, and
  `start_recipe()` once per wafer — which map cleanly onto FabControl's
  `CmdInitialize` and `submit_start()`. But `EquipmentController` has **no
  concept of a robot or loadlock at all**, and never calls `request_vent()`
  or `release_wafer()` — confirmed by grepping `controller.cpp`, not
  assumed from the header doc, which (in `docs/ARCHITECTURE.md`'s
  pre-existing "Integration seams" table) had been overclaiming that it
  did. Venting and physical wafer transfer are `ClusterTool`'s own
  transport choreography, a layer FabControl's model was never built to
  cover. Rewiring the two command moments that DO map (pumpdown-initiate,
  per-wafer start) through one real `EquipmentController` per chamber,
  while leaving transport alone, is a real, bounded, legitimate next step
  — but it touches a well-tested, deterministic scheduler (`test_fabtwin_tool`,
  `test_fabtwin_determinism`) for a result this phase's "FabControl
  coordinates" did not need to claim. "FabControl coordinates" is satisfied
  here by FabControl **genuinely running**, genuinely refusing and
  accepting real commands, and genuinely publishing into the one shared
  log — a demonstrated fact, not a claim. Fixed the pre-existing
  `docs/ARCHITECTURE.md` overclaim about `request_vent`/`release_wafer`
  while here.
* **Not done:** the `ClusterTool` ↔ FabControl command-surface wiring
  above (still open, still worth doing, now precisely scoped rather than
  vaguely deferred); a GPU-Resident-Library FabCrypt backend; WaferVision's
  CUDA kernels; FabPredict regime-awareness; a consumer for
  `maintenance.alert` or `analytics.encrypted_request` outside their own
  producers. See [ROADMAP.md](ROADMAP.md#phase-6--unified-integration-).

### Tooling — working

* `CMakeLists.txt` (root): `integration` added to the
  `FABSIM_CXX_PROJECTS` detection loop, between `fabcontrol` and `fabcrypt`
  (order-independent; it depends on neither CUDA, OpenMP nor OpenFHE, so it
  always builds).
* `scripts/ci_local.sh`: new `FABSIM_CI_JOBS` override (see §11, carried
  from Phase 5, now load-bearing for a second reason — see below); new
  "integrated pipeline (Phase 6)" check (`scripts/integrated_demo.sh
  projects/fabtwin/config/smoke.json`), skipped with a reason if
  `fabsim_unified_demo` or `fabcrypt_demo` was not built.

## 4. Tests executed, and their actual results

`scripts/run_tests.sh` (C++, unchanged this phase — `integration` adds no
test binary, the same choice `wafervision_demo`/`fabcontrol_demo`/
`fabcrypt_demo` already made): **327 cases across 22 suites, 0 failures**.

**`scripts/ci_local.sh` could not be run as one invocation this phase** —
see §11's new entry: even `FABSIM_CI_JOBS=4` (which cleanly ran the full
suite for Phase 5) was killed for low memory twice in a row once
`integration`'s own compile and the "integrated pipeline" check's real
multi-facility run were added to the load. Every check it would have run
was verified individually instead, in smaller pieces that each completed
cleanly:

* `cmake -S . -B build-ci-release -DFABSIM_WERROR=ON` + `cmake --build -j 2`
  + `ctest`: **22/22 passed**.
* The same for `build-ci-debug`: **22/22 passed**.
* The same for `build-ci-clang` (`CXX=clang++`): **22/22 passed**.
* `scripts/tidy.sh projects/integration/src/main.cpp`: clean, 0 issues.
* `scripts/tidy.sh projects/fabcrypt/src/main.cpp` (the `--combined-log`
  addition): clean, 0 issues. (`openfhe_backend.cpp` and the rest of
  FabCrypt were not re-checked — unchanged since Phase 5's own clean tidy
  pass.)
* `scripts/format.sh --check`: all 78 tracked files correctly formatted
  (after one `scripts/format.sh` pass fixed the two new/changed `.cpp`
  files clang-format itself flagged).
* `python3 scripts/check_docs.py`: **OK**, 133 checks, 327/22 case count
  confirmed consistent across every doc.
* `python3 -m ruff check` / `ruff format --check` / `mypy`: clean, after
  fixing 5 real `ruff` findings in the new `split_integrated_log.py`
  (`PTH123`/`SIM115`: bare `open()` instead of `pathlib.Path.open()`) —
  genuine findings, not false positives, fixed by switching to `Path`
  throughout.
* `python3 tests/test_cross_language_transitions.py`: **OK**, 41472/41472
  C++/Rust transition-table entries agree (unrelated to this phase's
  changes; confirms no regression).
* `bash scripts/demo.sh smoke`: **OK** (unrelated; confirms no regression).
* `bash scripts/integrated_demo.sh projects/fabtwin/config/smoke.json`:
  **OK**, exit 0, every event validated (see below).

The real end-to-end path, the fault-injected config:

```bash
scripts/integrated_demo.sh projects/fabtwin/config/faults_demo.json
```

```
1. fabsim_unified_demo: FAB-A and FAB-B, 6 wafers each, completed and
   inspected; FabControl qualification scenario accepted=2 refused=1
   completed=true; 3933 events total.
2. FabPredict, per facility (split_integrated_log.py first):
   FAB-A: 256 findings across 5 detectors. FAB-B: 234 findings across 4.
3. FabCrypt, straight from the one combined log (--combined-log):
   worst absolute error 1.652e-12 to 2.176e-12 across two separate runs
   (confirms, again, that CKKS error magnitude is not bit-exact
   reproducible -- see docs/BENCHMARKS.md's existing note from Phase 5).
4. python3 tests/test_schema_conformance.py <combined log> <fabcrypt log>
   <both alert logs>: validated 4425 event(s), 0 failures.
```

Separately confirmed: zero fault-ground-truth-label leakage into the
combined event stream, checked directly (every label from both facilities'
`fault_manifest` entries searched against every line of the combined log;
0 matches) — the same discipline `test_schema_conformance.py`'s own
leak-check applies when it generates its own run, done manually here
because this run's manifest has a different (nested, per-facility) shape
than the one that checker's automatic leak-check expects.

## 5. Outstanding failures

**None in substance.** Two bugs were found and fixed during this phase's
own verification (see §6) — neither survived to the final state.

## 6. Real bugs found this phase, and how each was found

* **`EquipmentController::load_wafer()` requires `IDLE` or `READY`; calling
  it before `CmdInitialize` throws `std::logic_error`.** The first attempt
  at the FabControl qualification scenario called `load_wafer()` before
  `submit(CmdInitialize, ...)`, expecting a refused `submit_start()` as the
  "refused command" demo moment — modeled on `fabcontrol_demo`'s own
  scripted scenario, but misread: that demo's refused-start step relies on
  `submit_start()`'s own WaferPresent-interlock refusal (an ordinary,
  auditable `CommandResult`), never on calling `load_wafer()` early.
  Found by actually running it and reading the real exception message
  ("cannot load 'QUAL-WFR-01' into QUAL-01: it is OFFLINE, not IDLE or
  READY"), then reading `controller.cpp`'s `load_wafer()`/`submit_start()`
  bodies directly to understand the real precondition rather than
  guessing from the header doc's prose. Fixed by reordering: initialize →
  reach READY → attempt `submit_start()` without a loaded wafer (refused,
  for real) → `load_wafer()` → `submit_start()` again (accepted).
* **`fabcrypt_demo --combined-log` (and `fabsim_unified_demo --out`) need
  their output directory to already exist.** `NdjsonFileSink` does not
  create missing parent directories (the same finding from Phase 5,
  confirmed again here in a new binary). Fixed in
  `scripts/integrated_demo.sh` with an explicit `mkdir -p` before the
  FabCrypt step, matching the existing `mkdir -p "${OUT_DIR}"` at the top
  for the rest.

## 7. Current limitations

In rough order of how much they would matter to a reviewer:

1. **`ClusterTool` ↔ FabControl command-surface wiring remains undone.**
   Now precisely scoped (see §3): the two command moments that map cleanly
   (pumpdown-initiate, per-wafer start) could be rewired through one real
   `EquipmentController` per chamber without touching transport, which
   FabControl's model does not cover. A real next step, not an ambiguous
   gap.
2. **No GPU-Resident-Library-backed `CkksBackend`.** Surveyed read-only;
   deferred — see
   [ADR 0006](docs/DESIGN_DECISIONS/0006-openfhe-cpu-backend-for-fabcrypt.md).
3. **WaferVision has no CUDA kernels.** The CPU path is complete and
   tested.
4. **FabPredict has no regime-awareness**, and is not facility-aware
   either (by design this phase — see §3's `split_integrated_log.py`
   note): it matches ground truth by `equipment_id` alone, which is only
   safe here because the two simulated facilities are filtered apart
   before FabPredict ever sees them.
5. **No consumer for `maintenance.alert` or `analytics.encrypted_request`
   outside their own producers.**
6. **`scripts/ci_local.sh` cannot currently run as one invocation on this
   machine** — see §11. Every check it performs was verified individually
   this phase (§4), but the convenience of "one command, everything green"
   is temporarily lost until either more memory is available or the script
   is restructured to run its heaviest steps with a smaller footprint.
7. **CI has never executed on GitHub.** `no-dependency-build` and
   `secret-scan` genuinely cannot run locally.
8. **No CUDA code anywhere**, so no GPU results and no GPU benchmarks.
9. **No sanitizer run.** ASan/UBSan/Valgrind have not been used.
10. **The two simulated facilities in `fabsim_unified_demo` are sequential
    within one process, not concurrent.** `ClusterTool::step_once()` exists
    precisely so a future version could interleave them (true
    simultaneous multi-facility simulation); this phase's binary calls
    `run()` (blocking) once per facility instead, which is simpler and
    still satisfies "multiple facilities... one run... one log" but is
    not literally concurrent.
11. The physical models are uncalibrated and the rate law is
    phenomenological. Documented thoroughly; still worth restating.
12. WaferVision's classifier and FabPredict's detectors are both
    classical/statistical with no learned component.

## 8. Next concrete tasks

In order. Phase 7 is optimization and dashboard.

1. **Push to GitHub and let CI run.** `gh` is not installed on this
   machine — see §10 for the exact steps. Expect `fabsim_unified_demo` and
   the "integrated pipeline" CI check to work fine on a runner without
   OpenFHE (FabCrypt simply does not build there, same graceful
   degradation as CUDA/OpenMP; the "integrated pipeline" check itself
   SKIPs if `fabcrypt_demo` was not built).
2. **Decide on `ClusterTool` ↔ FabControl command-surface wiring (now
   precisely scoped, see §3/§7), WaferVision CUDA kernels, FabPredict
   regime-awareness, and a GPU-Resident-Library FabCrypt backend.** Four
   real, scoped, deferred items — pick an order.
3. **Investigate `scripts/ci_local.sh`'s memory footprint properly** (see
   §11) rather than continuing to work around it per-session: either
   confirm it is genuinely a host/agent-environment constraint outside
   this repository's control, or find the actual peak-memory step (most
   likely clang-tidy's AST analysis over OpenFHE's headers, or three
   sequential full `-Werror` rebuild+ctest passes with no memory released
   between them) and restructure `ci_local.sh` to avoid it, rather than
   relying on `FABSIM_CI_JOBS` alone.
4. **Phase 7 — optimization and dashboard.** React + TypeScript frontend,
   FastAPI backend, WebSocket telemetry, benchmark history.

## 9. Exact build and test commands

Reference environment is WSL Ubuntu 24.04 with the tree on the Windows
filesystem, so from a Windows shell everything is prefixed:

```bash
wsl -d Ubuntu -- bash -lc 'cd /mnt/c/Users/samca/FabSim-Lab && <command>'
```

**Use `-lc` (a login shell), not `-c`** — `cargo` only ends up on `PATH`
through a login shell. **`git add -A` any new files before running
`scripts/format.sh`, `scripts/tidy.sh`, or `scripts/check_docs.py`** — all
three silently skip untracked files via `git ls-files` scoping. **A
`;`-separated multi-statement string as one quoted `wsl -lc` argument
corrupts `$?` and variables referenced after the first `;`** — use a single
command or a standalone `.sh` file. **If `scripts/ci_local.sh` (even with
`FABSIM_CI_JOBS=4`) gets killed for low memory, do not keep retrying the
same monolithic invocation** — run its pieces individually instead (exact
commands in §4 above); each one completes cleanly on its own.

From inside WSL (or on any Linux machine), from the repository root:

```bash
# C++ build and test
scripts/build.sh
scripts/run_tests.sh
FABSIM_CI_JOBS=4 scripts/ci_local.sh   # see §11; may need to run in pieces (§4)
scripts/ci_local.sh --list

# the demonstrations
scripts/demo.sh                             # FabTwin
build/bin/fabcontrol_demo                   # FabControl
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
                           --out runs/wafervision_demo.ndjson

# FabPredict
build/bin/fabtwin_sim --config projects/fabtwin/config/faults_demo.json \
    --out runs/faults.ndjson --manifest runs/faults.manifest.json
PYTHONPATH=projects/fabpredict/src python3 -m fabpredict evaluate \
    --log runs/faults.ndjson --manifest runs/faults.manifest.json \
    --out runs/fabpredict_alerts.ndjson

# FabCrypt
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
    --set facility_id=FAB-A --out runs/fabcrypt_facility_a.ndjson
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
    --set facility_id=FAB-B --set run.seed=7 --out runs/fabcrypt_facility_b.ndjson
build/bin/fabcrypt_demo --facility-log runs/fabcrypt_facility_a.ndjson \
    --facility-log runs/fabcrypt_facility_b.ndjson --out runs/fabcrypt

# Unified integration (Phase 6) -- the single command
scripts/integrated_demo.sh                                   # faults_demo.json by default
scripts/integrated_demo.sh projects/fabtwin/config/smoke.json  # fast, no faults

# checks
python3 tests/test_schema_conformance.py                        # runs fabtwin_sim, validates every event
python3 tests/test_schema_conformance.py runs/integrated/events.ndjson runs/integrated/fabcrypt/events.ndjson
python3 tests/test_cross_language_transitions.py                # FabControl's Rust oracle; needs cargo
python3 scripts/check_docs.py
scripts/format.sh --check
scripts/tidy.sh <file>...   # target specific files if the full sweep is too heavy

# optional tooling
python3 -m pip install clang-format==19.1.7 clang-tidy==19.1.0 jsonschema==4.23.0 \
                       ruff==0.8.4 mypy==1.14.0 numpy==2.4.4
```

## 10. Publishing to GitHub

`gh` is **not installed** on this machine, so the repository has no remote
and nothing has been pushed.

```bash
# 1. Create a PUBLIC repository named FabSim-Lab on github.com, empty,
#    with no README, .gitignore or licence (this repository has all three).
cd /c/Users/samca/FabSim-Lab
git remote add origin https://github.com/samfrazerdutton/FabSim-Lab.git
git push -u origin main
# 2. Watch the first CI run. Expect failures only in the two jobs that have
#    never executed locally (no-dependency-build, secret-scan). FabCrypt's
#    build and the "integrated pipeline" check are expected to be SKIPPED
#    there (no OpenFHE on the runner), not failed.
```

Or install `gh` and use it:

```bash
winget install --id GitHub.cli
gh auth login
gh repo create FabSim-Lab --public --source=. --remote=origin --push
```

Nothing in the repository contains a credential, key or token.

## 11. Environment findings worth keeping

| Finding | Consequence |
|---|---|
| Windows host has **no usable C++ toolchain** | WSL Ubuntu 24.04 is the reference build environment ([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)) |
| `sudo` in WSL **requires a password** | forced [ADR 0002](docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md); dev tools installed via `pip` instead |
| **`cargo` is in WSL, but only through a login shell** (`bash -lc`, not `bash -c`) | `scripts/ci_local.sh` sources `~/.cargo/env` directly so this stops mattering for that script |
| **`git ls-files`-scoped tooling silently skips untracked new files** | always `git add -A` new work before running `format.sh`/`tidy.sh`/`check_docs.py` |
| **A harness-specific quirk**: a `;`-separated multi-statement string as one quoted `wsl -lc` argument corrupts `$?` and variables referenced after the first `;` | never trust an embedded `; echo $?`; use a single command or a standalone `.sh` file |
| `nvcc` 13.2 is at `/usr/local/cuda-13.2` in WSL and **on PATH** | CUDA development is possible, in WSL, targeting sm_75 |
| **OpenFHE is installed under `/usr/local` in WSL**, and this build is silently GPU-shadow-accelerated unless `OPENFHE_GPU=0` is set first | `OpenfheBackend`'s constructor sets this unconditionally (Phase 5) |
| **OpenFHE's `HEStd_128_classic` default refuses ring dimension 8192 at multiplicative depth ≥ 1**; its CKKS batch size must be 0 or a power of two | handled in `OpenfheBackend`/callers; see ADR 0006 |
| **This WSL2 VM is capped at 11GB RAM** (`.wslconfig`: `memory=11GB`) | established in Phase 5 |
| **`scripts/ci_local.sh` got killed for low memory even at `FABSIM_CI_JOBS=4` and `=2`, with WSL's own `free -h` showing 9-10GB available immediately after each kill** — new this phase, and notably different from Phase 5's finding: the previous fix (reduce build parallelism) was not sufficient this time once `integration`'s own compile and a real multi-facility "integrated pipeline" run were added to the suite's total weight. That WSL shows ample free memory immediately after the kill suggests the limiting resource is NOT the WSL VM's own 11GB budget but something at the host/agent-environment level this session cannot directly introspect | every check `ci_local.sh` would run was instead verified individually, in smaller pieces, each of which completed cleanly (exact commands in §4) -- a real, reproducible workaround, even though the root cause is not fully diagnosed. Next session: try `FABSIM_CI_JOBS=1`, or splitting `ci_local.sh` itself into independently-invokable stages, before assuming the constraint is unfixable |
| EquipmentController **never calls `request_vent()` or `release_wafer()`** (confirmed by reading `controller.cpp` directly this phase) | `docs/ARCHITECTURE.md`'s "Integration seams" table previously overclaimed otherwise; fixed this phase. Relevant to anyone considering the `ClusterTool` ↔ FabControl wiring in §8 |
| GPU clocks **cannot be locked under WSL2** | any GPU benchmark must use interleaved paired comparison and report spread |

---

## A note on how to read this file

If any statement here disagrees with the code, **the code is right and this
file is stale.** `scripts/check_docs.py` verifies documented test counts
against what the binaries report and that the README status table matches
which project directories have source. It does **not** currently check
anything about `projects/fabpredict`'s own Python test count (that count
lives outside `scripts/run_tests.sh`'s C++-suite tally by design — see
`projects/fabpredict/README.md`'s own test table instead). Run
`scripts/run_tests.sh` and `python3 scripts/check_docs.py` first, and if
`scripts/ci_local.sh` cannot run as one invocation, verify its pieces
individually (§4) rather than skipping verification — and trust that over
this document either way.
