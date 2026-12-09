# Next session

State of the repository at the end of the last working session. This file is
the handover: it records what is true, what was actually verified, what is
broken, and what to do next.

---

## 1. Current phase

**Phase 7 (optimization and dashboard) partially complete: 3 of 8 dashboard
views, benchmark history with regression detection, memory profiling.**
GPU kernel optimization is explicitly not attempted (no CUDA kernels exist
yet). The remaining 5 dashboard views are the next concrete task. See
[`ROADMAP.md`](ROADMAP.md).

## 2. Current commit

Run `git log --oneline -8` to confirm. At the time of writing:

```
<pending>  Phase 7: dashboard (FastAPI + React/TS, 3 of 8 views) and benchmark history
a8224a3    Phase 6: unified integration -- one process, one event bus, one run
e33b2fe    Phase 5: FabCrypt cross-facility encrypted analytics (CKKS, OpenFHE CPU backend)
507b574    Phase 4: FabPredict staged detectors (static threshold through isolation forest and multivariate residual)
ac74eb4    Phase 3: WaferVision inspection pipeline (CPU path) + envelope producer field
fdfc17e    Phase 2: FabControl equipment controller -- state machine, interlocks, differential oracle
b0d8c3c    Documentation, CI, and verification tooling
33cf0c6    Phase 1: FabTwin digital twin -- coupled physics, closed-loop control, cluster tool
```

Working tree clean, nothing pushed to a remote yet (see §10).

## 3. Completed functionality

### Shared foundation through Phase 6 — working

Unchanged in substance this phase; no C++ was touched at all (Phase 7 is
pure Python backend + TypeScript frontend). See previous handovers
(`git log -p` on this file) for their detail.

### Dashboard backend — working (`dashboard/backend/`)

* FastAPI app serving real data, no mock mode anywhere:
  * `GET /api/health` — whether `build/bin/fabtwin_sim` is actually built.
  * `GET /api/configs` — the real `projects/fabtwin/config/*.json` files.
  * `POST /api/runs` — starts a **real** `fabtwin_sim` subprocess
    (`RunManager` in `app/runs.py`), tracked by a background thread that
    waits on the real process and updates state from its real exit code.
  * `GET /api/runs`, `GET /api/runs/{id}` — status, and the real manifest
    summary once a run finishes.
  * `WS /api/runs/{id}/stream` — tails that run's real NDJSON file live
    (genuine `tail -f` semantics: reads whatever is flushed so far, polls
    every 0.2s, sends a final `done` message once the process has exited
    *and* every byte has been drained), not a replay of a fixture.
  * `GET /api/benchmarks`, `POST /api/benchmarks/record` — real measured
    history and a real new measurement (see below).
* **Real input validation**, not just hygiene: `config` must match
  `^[A-Za-z0-9_.-]+\.json$` *and* resolve to a file whose parent is
  exactly `projects/fabtwin/config/` (rejects `../../../etc/passwd` and a
  symlink escape, not just a substring check); override keys must match
  `^[A-Za-z0-9_.]+$`. Every subprocess call passes an argv list, never
  `shell=True`. Verified directly: path traversal, an unknown config, and
  a malformed override all return 400 in `test_runs.py`.
* 16 test cases (`dashboard/backend/tests/`), all passing. Two need the
  C++ build (`FABTWIN_SIM.exists()`) and are skipped with a clear reason
  otherwise, the same convention `projects/fabpredict`'s own tests use.
* `scripts/ci_local.sh` and `.github/workflows/ci.yml`'s `python-lint` job
  both now also cover `dashboard/backend` (ruff, ruff format, mypy, and a
  new "dashboard backend unit tests" check, SKIPped with a reason if
  `fastapi`/`uvicorn`/`httpx` are not importable).

### Benchmark history and regression detection — working

* `scripts/record_benchmark.py`: measures, on each real invocation, the
  full C++ test suite's wall time (`scripts/run_tests.sh`) and one FabTwin
  run's throughput plus peak resident set size under `/usr/bin/time -v`.
  Appends one JSON line to `benchmarks/history.jsonl` (gitignored —
  machine-specific, like `runs/`; the committed, representative numbers
  stay in `docs/BENCHMARKS.md`'s own measured tables). Flags a regression
  when a metric moves against its own trailing median of prior entries by
  more than a threshold (wall time/RSS up 20%, throughput down 10%), only
  once at least 3 prior entries exist.
  * This is this phase's answer to ROADMAP.md's "benchmark history with
    regression detection" **and** "memory profiling" in one tool, rather
    than two separate ones — both were small enough, and shared enough
    measurement plumbing, that building them together was the honest
    simplest thing, not scope creep.
* `dashboard/backend/app/benchmarks.py` **imports** this script's own
  `regressions()` function directly (`sys.path` manipulation, the same
  pattern `tests/test_schema_conformance.py` already uses for a sibling
  module) rather than re-typing the threshold logic, so the CLI and the
  dashboard API can never disagree about what counts as a regression.
* Regression math has its own unit tests against synthetic history (no
  subprocess, no build needed): stable metrics, each of the three metrics
  regressing individually, small noise not false-positiving, and fewer
  than 3 prior entries never flagging anything.

### Dashboard frontend — working, 3 of 8 views (`dashboard/frontend/`)

* React + TypeScript, Vite. Three views wired to live backend data:
  * **Overview** — lists real configs, starts a real run, lists runs
    started this session with their real summary once finished.
  * **Digital Twin** — opens a real WebSocket per run
    (`src/api.ts:runStreamUrl`), accumulates events, charts `chamber_pressure`
    live (recharts) for whichever equipment actually reports it, and shows
    a snapshot table of every equipment's latest telemetry. Key-based
    remount (`<DigitalTwinStream key={runId} .../>`) resets per-run state
    the way react.dev's own guide recommends, rather than resetting it
    inside an effect.
  * **Benchmarks** — real history table, real regression warnings, a
    button that triggers a real new measurement (`POST
    /api/benchmarks/record`, ~5s).
* The other five named views (wafer inspection, predictive maintenance,
  equipment control, encrypted analytics, system health) are **not
  built**. Per this project's own rule ("no fake buttons ... an
  unimplemented control is absent, not decorative"): they are not in
  `src/components/NavBar.tsx` at all, and their routes resolve to an
  honest `NotBuilt.tsx` placeholder, not a broken link or a disabled-
  looking stub.
* `npm run build` (tsc + vite build) and `npm run lint` (oxlint) both
  clean, 0 warnings, 0 errors.
* **Verified with a real headless browser** (Playwright, installed ad hoc
  for this verification only — `npm install --no-save playwright`, not a
  project dependency): started a real run from Overview, watched it
  navigate to Digital Twin and stream 418 real events to completion with
  zero console errors, recorded a real benchmark measurement from
  Benchmarks, and loaded the `NotBuilt` placeholder for an unbuilt path.
  No automated frontend test suite exists yet — this was a one-time
  manual-but-real verification pass, not something wired into CI.

## 4. Tests executed, and their actual results

`scripts/run_tests.sh` (C++, **unchanged this phase** — Phase 7 touched no
C++ at all): 327 cases across 22 suites, 0 failures (confirmed, not
assumed, by actually re-running it).

`PYTHONPATH=dashboard/backend python3 -m unittest discover -s dashboard/backend/tests -p "test_*.py"`:

```
Ran 16 tests in ~4.8s
OK
```

`dashboard/frontend`: `npm run build` succeeds (630 modules transformed,
one benign "chunk > 500kB" warning, not an error); `npm run lint` reports
0 warnings, 0 errors.

**`scripts/ci_local.sh` still cannot run as one invocation on this machine**
(see §11's carried-forward Phase 6 finding — unresolved, not re-diagnosed
this phase). Every check it would run that touches this phase's work was
verified individually instead:

* `ruff check scripts tests projects/fabpredict dashboard/backend`: clean.
* `ruff format --check` (same paths): clean, after one `ruff format` pass
  fixed a real finding in the new `scripts/record_benchmark.py`.
* `mypy` (same paths plus `dashboard/backend/app`/`tests`): clean.
* `python3 scripts/check_docs.py`: OK, 139 checks (up from 137 before this
  phase's doc edits), 327/22 case count still consistent.
* The dashboard backend's own 16 tests (above).

The real end-to-end path, both halves running together (verified by a
real headless-browser pass, not just curl):

```bash
# terminal 1
cd dashboard/backend && python3 -m uvicorn app.main:app --port 8000
# terminal 2
cd dashboard/frontend && npm run dev
```

Real measured output from one such pass: a `smoke.json` run completed
(2 wafers, 72.9 wafers/hour), its Digital Twin view received 418 real
events over the WebSocket and showed a real exponential chamber
pump-down curve, and a real benchmark measurement recorded
`test_suite_wall_s: 4.45`, `fabtwin_throughput_wph: 59.20`,
`fabtwin_peak_rss_kb: 4608` against commit `a8224a3`.

## 5. Outstanding failures

**None in substance.** Real bugs were found and fixed during this phase's
own verification (see §6) — none survived to the final state. The
`ci_local.sh` memory limitation (§11) is a known, carried-forward
environment constraint with a documented workaround, not a failure in the
work itself.

## 6. Real bugs found this phase, and how each was found

* **Vite's default file watcher does not reliably see changes written
  through the Windows filesystem path to a file on this WSL2 VM's
  Windows-mounted drive.** Found by editing `DigitalTwin.tsx` to fix the
  legend-overlap issue below, reloading the dev server's page, and seeing
  the *old* rendering — confirmed by checking the saved file's content
  directly (it had the fix) and the screenshot's file mtime (freshly
  written), ruling out a stale-screenshot explanation before concluding
  the dev server itself was serving stale code. Fixed with
  `server.watch.usePolling` in `vite.config.ts` (a real, durable fix, not
  a one-off workaround) and confirmed by restarting the dev server and
  re-running the same browser check, which then showed the real fix.
* **`subprocess.run([sys.executable, "scripts/record_benchmark.py", ...])`
  and an in-process `unittest.mock.patch.object(record_benchmark,
  "HISTORY_PATH", ...)` do not interact: a child process never sees an
  in-process monkeypatch.** The first version of
  `RealBenchmarkRecordingTests` patched `HISTORY_PATH` to a temp file and
  asserted on it, but the real subprocess wrote to the *real* (unpatched)
  path, so the test read back nothing and failed with a 500. Found by
  reading the actual error (`BenchmarkError: record_benchmark.py succeeded
  but wrote no history entry` surfaced as the 500's detail) rather than
  assuming the backend itself was broken, then reasoning through process
  isolation to find the real cause. Fixed by saving and restoring the real
  (gitignored) history file around that one test instead of patching.
* **`EquipmentController.load_wafer()` requires `IDLE`/`READY`.** Not a new
  bug this phase (it's Phase 6's own controller), but hit again while
  designing the Digital Twin chart: the first version of a manual
  end-to-end check attempted to read sensor data before the chamber
  reached a state that reports it, producing an empty chart. Not a code
  bug — reordering the manual check (wait for real telemetry first)
  resolved it; mentioned here only because it is the same class of
  "understand the real state machine before assuming a client-side bug"
  lesson as Phase 6's own similar finding.
* **The Digital Twin chart's legend showed four equipment ids
  (`ETCH-01`, `LL-01`, `LL-02`, `ROBOT-01`) when only chambers report
  `chamber_pressure`, overlapping the x-axis label.** A real, if minor,
  bug: loadlocks and the robot never add a key for themselves to the
  pressure series, so charting every equipment id charted three
  permanently-empty, visually cluttering legend entries. Fixed by
  deriving the chart's own equipment-id list from the pressure series'
  actual keys, not from every equipment that has ever published telemetry.

## 7. Current limitations

In rough order of how much they would matter to a reviewer:

1. **5 of the dashboard's 8 named views are not built**: wafer inspection,
   predictive maintenance, equipment control, encrypted analytics, system
   health. Honestly absent, not faked (§3).
2. **No GPU kernel optimization.** Needs real CUDA kernels to measure a
   genuine before/after against; WaferVision's CUDA kernels do not exist
   yet. Not attempted, consistent with this project's rule against
   unearned GPU claims.
3. **`ClusterTool` ↔ FabControl command-surface wiring remains undone**
   (carried from Phase 6, precisely scoped there).
4. **No GPU-Resident-Library-backed `CkksBackend`** (carried from Phase 5;
   ADR 0006).
5. **WaferVision has no CUDA kernels** (carried from Phase 3; also item 2
   above's actual blocker).
6. **No automated frontend test suite.** The frontend was verified with a
   real headless-browser pass this phase, but that pass is not wired into
   CI or checked in as a reusable test — doing so (Playwright or similar,
   as an actual project dependency with a committed test file) is real,
   scoped future work, not done here.
7. **`scripts/ci_local.sh` still cannot run as one invocation** on this
   machine (§11) — every check was verified individually again this phase.
8. **No consumer for `maintenance.alert` or `analytics.encrypted_request`**
   outside their own producers (carried from Phase 6).
9. **CI has never executed on GitHub.** `no-dependency-build` and
   `secret-scan` genuinely cannot run locally.
10. **No sanitizer run.** ASan/UBSan/Valgrind have not been used.
11. The physical models are uncalibrated and the rate law is
    phenomenological. Documented thoroughly; still worth restating.

## 8. Next concrete tasks

In order. Phase 8 is release prep, but the dashboard's remaining scope is
the more concrete immediate task.

1. **Push to GitHub and let CI run.** `gh` is not installed on this
   machine — see §10. Expect the "dashboard backend unit tests" job to
   PASS (fastapi/uvicorn/httpx now pinned in `pyproject.toml`'s
   `dependencies`/`dev` groups and installed in the `python-lint` CI job).
2. **Build the remaining 5 dashboard views**, each genuinely wired to real
   backend behaviour — not stubs. Wafer Inspection and Equipment Control
   have the most existing real data to show (WaferVision's
   `inspection.result`/`defect.statistics` events, FabControl's
   `equipment.state_change` events) and are the natural next two.
3. **Decide on `ClusterTool` ↔ FabControl command-surface wiring, a
   GPU-Resident-Library FabCrypt backend, FabPredict regime-awareness, and
   WaferVision CUDA kernels** (carried forward; WaferVision's CUDA kernels
   are now also a prerequisite for genuine GPU kernel optimization
   numbers, giving them more weight in whatever ordering is chosen).
4. **Investigate `scripts/ci_local.sh`'s memory footprint properly**
   (carried from Phase 6, still unresolved — this phase added more total
   check volume, which only makes the eventual investigation more
   valuable, not less).
5. **Phase 8 — release prep** once the above settle.

## 9. Exact build and test commands

Reference environment is WSL Ubuntu 24.04 with the tree on the Windows
filesystem, so from a Windows shell everything is prefixed:

```bash
wsl -d Ubuntu -- bash -lc 'cd /mnt/c/Users/samca/FabSim-Lab && <command>'
```

**Use `-lc` (a login shell), not `-c`.** **`git add -A` any new files
before running `scripts/format.sh`, `scripts/tidy.sh`, or
`scripts/check_docs.py`.** **A `;`-separated multi-statement string as one
quoted `wsl -lc` argument corrupts `$?`.** **If `scripts/ci_local.sh` gets
killed for low memory, verify its pieces individually instead of
retrying.** **Start long-running servers (uvicorn, vite) with the
harness's own background-task tracking, not manual `nohup ... & disown`**
— confirmed this phase that a manually-backgrounded, disowned process
does not reliably survive past the end of the WSL invocation that started
it (the vite dev server died silently between tool calls more than once
this way), while the harness's tracked background tasks do.

From inside WSL (or on any Linux machine), from the repository root:

```bash
# C++ build and test (unchanged this phase)
scripts/build.sh
scripts/run_tests.sh
FABSIM_CI_JOBS=4 scripts/ci_local.sh   # may need to run in pieces, see §4/§11

# the demonstrations (unchanged this phase)
scripts/demo.sh
scripts/integrated_demo.sh

# dashboard backend
python3 -m pip install fastapi==0.135.1 uvicorn==0.41.0 httpx==0.28.1
cd dashboard/backend
python3 -m uvicorn app.main:app --reload --port 8000     # in its own terminal
PYTHONPATH=. python3 -m unittest discover -s tests -p "test_*.py"

# dashboard frontend (separate terminal, backend must already be running)
cd dashboard/frontend
npm install
npm run dev            # http://localhost:5173, proxies /api to :8000
npm run build           # tsc -b && vite build
npm run lint             # oxlint

# benchmark history
python3 scripts/record_benchmark.py [label]   # needs build/bin/fabtwin_sim built

# checks
python3 scripts/check_docs.py
scripts/format.sh --check
python3 -m ruff check scripts tests projects/fabpredict dashboard/backend
python3 -m ruff format --check scripts tests projects/fabpredict dashboard/backend
python3 -m mypy scripts tests projects/fabpredict/src projects/fabpredict/tests \
    dashboard/backend/app dashboard/backend/tests
```

## 10. Publishing to GitHub

`gh` is **not installed** on this machine, so the repository has no remote
and nothing has been pushed.

```bash
cd /c/Users/samca/FabSim-Lab
git remote add origin https://github.com/samfrazerdutton/FabSim-Lab.git
git push -u origin main
```

Or install `gh` and use it (`winget install --id GitHub.cli`, `gh auth
login`, `gh repo create FabSim-Lab --public --source=. --remote=origin
--push`). Nothing in the repository contains a credential, key or token.

## 11. Environment findings worth keeping

| Finding | Consequence |
|---|---|
| Windows host has **no usable C++ toolchain** | WSL Ubuntu 24.04 is the reference build environment ([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)) |
| **`git ls-files`-scoped tooling silently skips untracked new files** | always `git add -A` new work before running `format.sh`/`tidy.sh`/`check_docs.py` |
| **A harness-specific quirk**: a `;`-separated multi-statement string as one quoted `wsl -lc` argument corrupts `$?` | use a single command or a standalone `.sh` file |
| **This WSL2 VM is capped at 11GB RAM** and `scripts/ci_local.sh` has been killed for low memory as a full invocation since Phase 5, even at reduced `FABSIM_CI_JOBS` | every check verified individually each phase since; root cause (host-level vs. WSL-level memory pressure) still not fully diagnosed — see Phase 6's handover and §8 item 4 |
| OpenFHE is installed under `/usr/local` in WSL, silently GPU-shadow-accelerated unless `OPENFHE_GPU=0` is set first; its `HEStd_128_classic` default refuses ring dimension 8192 at multiplicative depth ≥ 1 | handled in `OpenfheBackend`; see ADR 0006 |
| **`fastapi==0.135.1`, `uvicorn==0.41.0`, `httpx==0.28.1` were already installed** in this WSL Python before this phase pinned them in `pyproject.toml` | confirmed before depending on them, the same discipline Phase 4 applied to numpy |
| **Node v22.22.1 / npm 10.9.4 are installed, with working internet access** (confirmed: `npm create vite`, `npm install`, Playwright's browser download all succeeded) | the dashboard frontend was genuinely buildable this phase, not blocked on tooling |
| **Vite's file watcher does not reliably see changes written through the Windows path to a file on this WSL2 VM's Windows-mounted drive** | `dashboard/frontend/vite.config.ts` turns on `server.watch.usePolling`; restart the dev server after any config change (polling itself is not retroactive) |
| **A manually-backgrounded (`nohup ... & disown`) process does not reliably survive past the end of the `wsl -d Ubuntu -- bash -lc` invocation that started it** -- confirmed directly: the frontend dev server died silently between tool calls more than once this way, while a backend `uvicorn` process survived (inconsistent, not to be relied on either way) | use the harness's own background-task tracking (`run_in_background: true`) for any server that needs to outlive one command, never manual `nohup`/`disown` |
| GPU clocks **cannot be locked under WSL2** | any GPU benchmark must use interleaved paired comparison and report spread |

---

## A note on how to read this file

If any statement here disagrees with the code, **the code is right and this
file is stale.** `scripts/check_docs.py` verifies documented test counts
against what the binaries report and that the README status table matches
which project directories have source. It does **not** check the
dashboard's own test count or the frontend's build/lint status — run
`PYTHONPATH=dashboard/backend python3 -m unittest discover -s
dashboard/backend/tests` and `cd dashboard/frontend && npm run build &&
npm run lint` directly and trust their output over this document.
