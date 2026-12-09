# Next session

State of the repository at the end of the last working session. This file is
the handover: it records what is true, what was actually verified, what is
broken, and what to do next.

---

## 1. Current phase

**Phase 4 (FabPredict) complete.** Phase 5 (FabCrypt) is next. See
[`ROADMAP.md`](ROADMAP.md).

## 2. Current commit

Run `git log --oneline -6` to confirm. At the time of writing:

```
<pending>  Phase 4: FabPredict staged detectors (static threshold through isolation forest and multivariate residual)
ac74eb4    Phase 3: WaferVision inspection pipeline (CPU path) + envelope producer field
fdfc17e    Phase 2: FabControl equipment controller -- state machine, interlocks, differential oracle
b0d8c3c    Documentation, CI, and verification tooling
33cf0c6    Phase 1: FabTwin digital twin -- coupled physics, closed-loop control, cluster tool
7e6d544    Phase 0: repository foundation, versioned event schemas, shared C++ core
```

Working tree clean, nothing pushed to a remote yet (see §10).

## 3. Completed functionality

### Shared foundation, FabTwin, FabControl, WaferVision — working

Unchanged in substance this phase. No C++ was touched; this phase is pure
Python. See previous handovers (`git log -p` on this file) for their detail.

### FabPredict — working

* Five detectors, staged reliable to complex: `static_threshold`,
  `rolling_zscore`, `ewma_drift`, `isolation_forest` (implemented from
  scratch in numpy, not scikit-learn — see
  [ADR 0005](docs/DESIGN_DECISIONS/0005-isolation-forest-from-scratch.md)),
  `multivariate_residual` (OLS over the correlated pump-health signals).
  All edge-triggered with hysteresis (`fabpredict.detectors.edge_triggered_findings`).
* `evaluate.py`: the offline evaluation harness. Matches findings to
  FabTwin's real fault manifest by (equipment, time-window), computes
  recall, false-positive rate and detection latency per detector. Ground
  truth is read only here; every detector's `scan()` only ever sees a
  `TelemetrySeries` (sim_time_s, value).
* Real measured comparison against a real `fabtwin_sim` fault-injected run
  (7 faults, 1638 s) — see §4. Not estimated.
* `maintenance.alert` events published for real (`alerts.py`:
  `MaintenanceAlertPayload` + a minimal `EnvelopeWriter`), validated against
  the shipped schema.
* `python3 -m fabpredict evaluate --log ... --manifest ... --out ...` CLI.
* No dependency on any C++ code. Reads a plain NDJSON log and a plain JSON
  manifest.
* 7 test suites (stdlib `unittest`), 44 test methods, all against synthetic
  fixtures with known properties — no test depends on the C++ build.
* **Not done:** historical replay beyond reading a static log (no streaming
  mode), and no consumer for `maintenance.alert` on the FabControl side —
  the producer is built and tested, the feedback loop to FabControl is not
  wired. See [`projects/fabpredict/README.md`](projects/fabpredict/README.md).

### Tooling — working

* `pyproject.toml` already existed from an earlier session (this handover's
  own previous version incorrectly claimed it did not — corrected this
  session; always verify a carried-forward claim against the actual
  filesystem before repeating it). Added `numpy==2.4.4` to `dependencies`
  and extended `ruff`/`mypy`'s `src`/`files` to cover
  `projects/fabpredict/{src,tests}`.
* `scripts/ci_local.sh`: new "fabpredict unit tests" check
  (`python3 -m unittest discover`, `PYTHONPATH=projects/fabpredict/src`),
  skipped with a reason if `numpy` is not importable.
* `.github/workflows/ci.yml`'s `python-lint` job now also lints/types
  `projects/fabpredict` and runs its unit test suite.

## 4. Tests executed, and their actual results

`scripts/run_tests.sh` (C++, unchanged this phase): 292 cases across 17
suites, 0 failures — see the previous handover for the full per-suite
listing.

`PYTHONPATH=projects/fabpredict/src python3 -m unittest discover -s projects/fabpredict/tests -p "test_*.py"`:

```
Ran 44 tests in 0.3s
OK
```

`scripts/ci_local.sh` — every CI job that can run on this machine, all PASS
(the thirteen from before, plus the new "fabpredict unit tests" check;
`ruff`/`mypy` now also cover `projects/fabpredict`).

The real end-to-end path, seed 20261208:

```
build/bin/fabtwin_sim --config projects/fabtwin/config/faults_demo.json \
    --out runs/faults.ndjson --manifest runs/faults.manifest.json
PYTHONPATH=projects/fabpredict/src python3 -m fabpredict evaluate \
    --log runs/faults.ndjson --manifest runs/faults.manifest.json \
    --out runs/fabpredict_alerts.ndjson
```

```
detector                 recall   mean latency  false positives   FP/hour
ewma_drift                 71%         42.0 s              190   417.67
isolation_forest           43%        171.6 s               29    63.75
multivariate_residual      14%        405.7 s                0     0.00
rolling_zscore             71%         48.6 s              181   397.89
static_threshold           57%         58.1 s               36    79.14

wrote 953 maintenance.alert event(s) to runs/fabpredict_alerts.ndjson
```

`python3 tests/test_schema_conformance.py runs/fabpredict_alerts.ndjson`
validated all 953 of those events (1938 checks) against the shipped schema,
zero failures.

## 5. Outstanding failures

**None.** Every test and check listed above passes.

## 6. What the measured comparison actually says, and a bug it exposed

Recorded in full in
[`projects/fabpredict/README.md`](projects/fabpredict/README.md#reading-the-comparison-table-honestly).
Two points worth repeating here because they are easy to miss on a glance
at the table:

* **`static_threshold` has a *lower* false-positive rate than
  `rolling_zscore` or `ewma_drift`** — the naive baseline beating the
  "better" stages on this one metric. Not a bug: `static_threshold` only
  watches five hand-picked signals, while the other two sweep every
  continuous sensor on every piece of equipment, including actuator signals
  (`robot_motor_current`, `throttle_valve_position`, `loadlock_pressure`)
  with large, entirely normal duty-cycle swings a point-anomaly detector
  cannot tell from a fault. Broader coverage genuinely costs more false
  positives here; that is a real trade-off the measurement makes visible,
  not a defect in the later stages.
* **A real bug, found and fixed, not tuned around:** the first measurement
  showed over 1000 combined findings from `rolling_zscore`/`ewma_drift`,
  including on `robot_moves_completed` and `loadlock_cycles` (monotonic
  counters) and `loadlock_occupied` (a binary flag). A point-anomaly
  statistical detector cannot meaningfully score a counter or a two-valued
  flag regardless of threshold. Fixed by excluding these three signals from
  the univariate sweep in `evaluate.py`
  (`_NOT_A_CONTINUOUS_MEASUREMENT`) on that structural basis. The
  duty-cycle *continuous* signals discussed above were deliberately **not**
  excluded — they are real measurements a more capable detector could
  learn to handle, a materially different situation from a counter no
  amount of tuning would fix.

## 7. Current limitations

In rough order of how much they would matter to a reviewer:

1. **One of five applications does not exist.** FabCrypt is empty
   scaffolding.
2. **WaferVision has no CUDA kernels.** The CPU path is complete and
   tested.
3. **`ClusterTool` does not yet drive its chambers through FabControl.**
4. **FabPredict has no regime-awareness.** Every detector sees raw
   telemetry with no model of "the equipment is in a scheduled
   transition" versus steady state — the direct cause of §6's duty-cycle
   finding. A real system would likely gate detectors on
   `equipment.state_change` rather than running them blind across every
   sample.
5. **No consumer for `maintenance.alert`.** FabPredict publishes real
   alerts; nothing reads them yet (not FabControl, not a dashboard).
6. **CI has never executed on GitHub.** Two jobs genuinely cannot run
   locally: `no-dependency-build` (needs the bare container) and
   `secret-scan` (needs the gitleaks Action).
7. **No CUDA code anywhere**, so no GPU results and no GPU benchmarks.
8. **No sanitizer run.** ASan/UBSan/Valgrind have not been used.
9. **No `fabsim_schema` Python module.** FabPredict wrote its own minimal
   envelope writer (`fabpredict.alerts.EnvelopeWriter`) scoped to exactly
   what it needs, rather than extracting a shared Python producer module —
   a reasonable scope boundary for this phase, not necessarily the final
   answer if a sixth Python producer ever needs the same thing.
10. The physical models are uncalibrated and the rate law is
    phenomenological. Documented thoroughly; still worth restating.
11. WaferVision's classifier and FabPredict's detectors are both
    classical/statistical with no learned component, and neither claims to
    generalize beyond the specific signatures they were built against.

## 8. Next concrete tasks

In order. Phase 5 is FabCrypt.

1. **Push to GitHub and let CI run.** `gh` is not installed on this
   machine — see §10 for the exact steps.
2. **Decide on `ClusterTool` ↔ FabControl wiring, WaferVision CUDA kernels,
   and FabPredict regime-awareness.** Three real, scoped, deferred items,
   not ambiguous gaps — but pick an order rather than letting all three
   sit indefinitely.
3. **Phase 5 — FabCrypt.** Read, but do **not** modify,
   [GPU-Resident-Library](https://github.com/samfrazerdutton/GPU-Resident-Library)
   without separate authorization — it is a different project by the same
   author, integrated through a documented backend interface, unmodified.
   Genuine CKKS operations; never substitute plaintext arithmetic and claim
   otherwise. OpenFHE CPU is the portable fallback (confirmed installed
   under `/usr/local` in WSL).

## 9. Exact build and test commands

Reference environment is WSL Ubuntu 24.04 with the tree on the Windows
filesystem, so from a Windows shell everything is prefixed:

```bash
wsl -d Ubuntu -- bash -lc 'cd /mnt/c/Users/samca/FabSim-Lab && <command>'
```

**Use `-lc` (a login shell), not `-c`** — `cargo` only ends up on `PATH`
through a login shell. **`git add -A` any new files before running
`scripts/format.sh` or `scripts/tidy.sh`** — both silently skip untracked
files via their `git ls-files` scoping, and `scripts/check_docs.py`'s
markdown-file discovery has the identical gotcha (confirmed again this
phase: a stale test-count claim in a brand-new, not-yet-`git add`-ed
`projects/fabpredict/README.md` was invisible to the checker until staged).

From inside WSL (or on any Linux machine), from the repository root:

```bash
# C++ build and test (unchanged this phase)
scripts/build.sh
scripts/run_tests.sh
scripts/ci_local.sh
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
PYTHONPATH=projects/fabpredict/src python3 -m unittest discover \
    -s projects/fabpredict/tests -p "test_*.py"

# checks
python3 tests/test_schema_conformance.py                        # runs fabtwin_sim, validates every event
python3 tests/test_schema_conformance.py runs/fabpredict_alerts.ndjson  # or validate a given log
python3 tests/test_cross_language_transitions.py                # FabControl's Rust oracle; needs cargo
python3 scripts/check_docs.py
scripts/format.sh --check
scripts/tidy.sh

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
#    never executed locally (no-dependency-build, secret-scan).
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
| **`git ls-files`-scoped tooling silently skips untracked new files** — confirmed a *third* time this phase (`format.sh`/`tidy.sh` previously; `check_docs.py`'s markdown discovery this time) | always `git add -A` new work before running any of these |
| **numpy 2.4.4 is already installed** in this WSL Python | FabPredict needed no new setup; confirmed before adding it as a dependency rather than assumed |
| **A harness-specific quirk**: a `;`-separated multi-statement string as one quoted `wsl -lc` argument corrupts `$?` and variables referenced after the first `;` | never trust an embedded `; echo $?`; use a single command or a standalone `.sh` file |
| `nvcc` 13.2 is at `/usr/local/cuda-13.2` in WSL and **on PATH** | CUDA development is possible, in WSL, targeting sm_75 |
| OpenFHE is installed under `/usr/local` in WSL | FabCrypt's CPU backend (Phase 5, next) has a host to build against |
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
`scripts/ci_local.sh` first and trust its output over this document.
