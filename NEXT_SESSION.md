# Next session

State of the repository at the end of the last working session. This file is
the handover: it records what is true, what was actually verified, what is
broken, and what to do next.

---

## 0. Publication status — 2026-12-10 (verified, dated)

**FabSim-Lab is now published on GitHub.** Everything below was independently
verified (`git ls-remote`, the GitHub REST API, and a real CI run watched to
completion), not assumed from a prior report.

* **Remote**: `git@github.com:samfrazerdutton/FabSim-Lab.git` (origin). The
  repository existed but was completely empty (zero refs) before this
  publication — confirmed by `git ls-remote` returning nothing and `git
  fetch origin` fetching nothing, so publishing it was a pure "new branch"
  push with no history to reconcile, no divergence, and no risk of
  overwriting anything.
* **Published branch**: `main`.
* **Original release commit**: `ee12cf8e04f12246b8190d046c753aef011bb22e`
  (Phase 8: release prep). Published, unmodified, still exactly what `git
  tag -n1 v0.2.0` and `git rev-parse v0.2.0^{commit}` report.
* **Published tag**: `v0.2.0` (annotated tag object
  `142bb44c0b2502b44d21ef80a8bf8e0694e7e3ca`, pointing at the commit above).
  **Never moved, never force-pushed, never rewritten.**
* **First CI run** (triggered by the initial push): workflow `CI`, run id
  `48440997777`, commit `ee12cf8e04f12246b8190d046c753aef011bb22e`,
  **conclusion: failure** — 10/12 jobs passed; 2 failed:
  * **`clang-tidy and clang-format`** — the `clang-tidy` step specifically
    (`clang-format` passes locally with the identical pinned 19.1.7).
    **Exact cause, confirmed by direct local reproduction** (not guessed):
    `scripts/tidy.sh`'s full-sweep file discovery (`git ls-files
    'projects/*/src/*.cpp'`) unconditionally includes FabCrypt's sources,
    but FabCrypt's own `CMakeLists.txt` gracefully skips itself when its
    optional dependency (OpenFHE) is absent — which a GitHub-hosted
    `ubuntu-latest` runner's build never has. FabCrypt's files therefore
    have zero entries in `build/compile_commands.json` there, and
    clang-tidy, given no real compile flags, reports a hard `file not
    found` error for FabCrypt's own headers — which `tidy.sh`'s own
    (correct) output-parsing logic reports as a finding. Reproduced exactly
    by simulating a no-OpenFHE compile database locally.
  * **`Secret scan`** — **classification: unresolved by raw-log inspection,
    but strong direct evidence of a false failure, not a real secret.**
    GitHub's job-log download API returned `403 Must have admin rights to
    Repository` for this session (no `gh`, no token available), so the
    *exact* line GitHub's own log printed was never read. Instead: the
    identical `gitleaks` binary version the action itself defaults to
    (`8.24.3`, confirmed by reading `gitleaks-action@v2`'s own compiled
    `dist/index.js`) was run directly against this repository's full
    10-commit history, both before and after the fix — **"no leaks
    found," zero findings, both times.** Reading that same compiled
    source also found the actual failure mechanism: the action calls `GET
    /users/{username}` to decide whether a `GITLEAKS_LICENSE` is required
    (Organization accounts) or not (User accounts), and its `.catch()`
    handler leaves that requirement flag at its default `true` if the call
    fails for *any* reason, rather than resolving it to `false`. `curl
    https://api.github.com/users/samfrazerdutton` confirms the account
    type is `"User"`, so no license was ever actually required. The job's
    real observed duration (~10s, per the task that reported this) is
    consistent with this fast API-check-then-exit path, not a real
    multi-second history scan. No genuine credential, revoked credential,
    test fixture, or placeholder was found anywhere in history.
* **Repair commit**: `b8dc8c55dbf8612fc629926099d80b40f20170fe` ("CI
  repair: fix two real failures from v0.2.0's first GitHub Actions run"),
  pushed normally (fast-forward, `ee12cf8..b8dc8c5`) to `main` *after*
  `v0.2.0` was tagged and published — the tag itself was never touched,
  moved, or re-pointed. Two targeted changes only, no application code:
  * `.github/workflows/ci.yml`: the `secret-scan` job now runs the real
    `gitleaks` CLI directly (pinned `8.24.3`, same version, same
    full-history scan, same pass/fail exit-code semantics) instead of
    `gitleaks/gitleaks-action@v2`, removing the proprietary wrapper's
    broken licensing-check path without reducing scanning coverage at
    all.
  * `scripts/tidy.sh`: the full-sweep file list is now filtered against
    `build/compile_commands.json`, skipping (with a clear, printed reason)
    only files the *configured* build does not actually compile — the
    same detected-not-assumed discipline CUDA and OpenMP already get
    elsewhere in this build. A normal run with OpenFHE present still
    checks all 28 translation units with zero change in behavior,
    confirmed by direct comparison before/after.
* **Second CI run** (triggered by the repair push): workflow `CI`, run id
  `48456993551`, commit `b8dc8c55dbf8612fc629926099d80b40f20170fe`,
  **conclusion: success — 12/12 jobs passing**, confirmed by polling the
  run to a `completed` status and reading its real per-job breakdown, not
  assumed from the push succeeding.
* **GitHub release for `v0.2.0`**: **not created.** Confirmed no release
  exists yet (`GET /repos/.../releases/tags/v0.2.0` → `404`). No
  authenticated tool capable of creating one is available this session:
  `gh` is not installed (confirmed again), no `GITHUB_TOKEN`/PAT is present
  in the environment, and the working SSH key only authenticates Git
  protocol operations (clone/fetch/push), not the GitHub REST/GraphQL API
  that release creation needs. Complete release notes (overview,
  implemented functionality, integration achievements, verified testing,
  known limitations, build instructions — derived from `CHANGELOG.md`'s own
  `[0.2.0]` entry, not rewritten or embellished) are ready for manual
  publication at **Releases → Draft a new release → tag `v0.2.0`** on
  GitHub; ask for them again if the file used to stage them is no longer
  present.
* **Node.js 20 deprecation warnings** noted in the original CI run: recorded
  here as seen, not investigated further and not acted on — no specific
  actionable detail (which exact actions, which replacement version) was
  available without raw log access, and the task scope was the two actual
  job failures, not a workflow modernization pass. A real next step if
  anyone picks this up: check which `actions/*` steps in `ci.yml` still
  specify a Node 20 runtime and whether a newer major version is a safe,
  tested bump.
* **`CHANGELOG.md`'s `[0.2.0]` entry was deliberately left unchanged** — it
  is the historical record of what was true *at the tag*, and the two CI
  findings above happened *after* tagging. They are recorded here instead,
  per the same discipline this project already applies everywhere else:
  the code (and now the publication history) is the source of truth, not
  a retroactively tidied narrative.

**Outstanding after this work**: none known. Working tree is clean,
`v0.2.0` points at its original commit, `main` is green on GitHub, no
release page exists yet (manual step, notes ready above).

---

## 1. Current phase

**Phase 8 (release prep) complete for this milestone: tagged `v0.2.0`.**
This is **not** a 1.0 / feature-complete release — see §7 for the real,
substantial gaps, stated so rather than left implicit. The next phase is
continuing the items in §8, not a new roadmap phase: all eight roadmap
phases have now been attempted, several only partially, and what remains
is finishing them, not starting new ones.

## 2. Current commit

Run `git log --oneline -9` and `git tag` to confirm. At the time of
writing:

```
<pending>  Phase 8: release prep -- clean-clone audit, CHANGELOG.md, v0.2.0
36ae3c8    Phase 7: dashboard (FastAPI + React/TS, 3 of 8 views) and benchmark history
a8224a3    Phase 6: unified integration -- one process, one event bus, one run
e33b2fe    Phase 5: FabCrypt cross-facility encrypted analytics (CKKS, OpenFHE CPU backend)
507b574    Phase 4: FabPredict staged detectors (static threshold through isolation forest and multivariate residual)
ac74eb4    Phase 3: WaferVision inspection pipeline (CPU path) + envelope producer field
fdfc17e    Phase 2: FabControl equipment controller -- state machine, interlocks, differential oracle
b0d8c3c    Documentation, CI, and verification tooling
33cf0c6    Phase 1: FabTwin digital twin -- coupled physics, closed-loop control, cluster tool
```

Tag `v0.2.0` points at the Phase 8 commit (annotated: `git show v0.2.0`).
Working tree clean, nothing pushed to a remote yet (see §10) — the tag is
local only until it is.

## 3. Completed functionality

### Everything through Phase 7 — unchanged in substance

No application code changed this phase. See previous handovers
(`git log -p` on this file) for the full detail of what each phase built.

### Phase 8 — release audit, done for real

* **Audited every documented command from a fresh `git clone`**, not the
  working tree it was developed in — the actual Phase 8 instruction
  (`ROADMAP.md`: "Audit every documented command by running it from a
  clean clone"), done literally rather than approximated: `git clone`
  into `/tmp/fabsim-clean-clone`, then `scripts/build.sh`,
  `scripts/run_tests.sh` (327/327), `scripts/demo.sh smoke`,
  `scripts/integrated_demo.sh`, `python3 scripts/check_docs.py`,
  `python3 tests/test_cross_language_transitions.py` (41,472/41,472 C++/Rust
  agreement), the dashboard backend's test suite (16/16), and
  `dashboard/frontend`'s `npm install && npm run build && npm run lint` —
  every one genuinely passed with no hidden dependency on leftover state
  (stray build artifacts, uncommitted scaffolding) from the original
  working tree. The clone was deleted after the audit.
* **`CHANGELOG.md`** (new, now in `scripts/check_docs.py`'s
  `REQUIRED_DOCS`): a `[0.2.0]` entry distinguishing what is genuinely
  implemented from what is explicitly not, by project, plus a "how this
  was verified" section naming the exact clean-clone audit above rather
  than asserting "it works" unsupported.
* **Version bumped 0.1.0 → 0.2.0** (`pyproject.toml`, `CMakeLists.txt`'s
  `project(... VERSION ...)`) — confirmed the new version actually
  reaches the configure-summary message (`FabSim-Lab 0.2.0 configuration`)
  after reconfiguring, not just edited in the source.
* **Tagged `v0.2.0`** (annotated, local only — see §10 for why it is not
  pushed anywhere yet).

## 4. Tests executed, and their actual results

Everything in §3's audit bullet, all passing, from the clean clone *and*
re-confirmed in the working tree after the version bump
(`scripts/run_tests.sh`: 327/327; `python3 scripts/check_docs.py`: OK, 144
checks, up from 137 — `CHANGELOG.md` added a new required-doc check plus
its own internal links; `scripts/format.sh --check`: all 78 files
correctly formatted).

No new C++, Python, or TypeScript application code was written this
phase, so no new test cases exist to report beyond the counts already
established in the Phase 7 handover (327 C++ cases / 22 suites; FabPredict
7 suites / 44 methods; dashboard backend 16 cases).

## 5. Outstanding failures

**None.** Every command audited in §3 passed, from a clean clone.

## 6. Real findings from this phase

* **Nothing hidden by working-tree state.** The clean-clone audit is only
  meaningful if it can fail, and the discipline worth recording for next
  time is: run `scripts/build.sh` immediately after `git clone`, before
  touching anything else, as the very first command — that is exactly
  what catches a documented command that secretly depended on a
  `build/` directory, a `node_modules/`, or a generated file the original
  working tree happened to still have lying around. Nothing was actually
  found broken this time, which is itself the useful result: every
  previous phase's own verification discipline (build, run, inspect real
  output) already caught what a clean-clone audit exists to catch, rather
  than this phase surfacing something new.

## 7. Current limitations

Unchanged from the Phase 7 handover — this phase touched documentation and
version metadata only, not the gaps themselves. In rough order of how much
they would matter to a reviewer (see `CHANGELOG.md`'s `[0.2.0]` entry for
the same list in release-note form):

1. **5 of the dashboard's 8 named views are not built.**
2. **No GPU kernel optimization** — no CUDA kernels exist yet to optimize.
3. **`ClusterTool` ↔ FabControl command-surface wiring remains undone**
   (precisely scoped in the Phase 6 handover).
4. **No GPU-Resident-Library-backed `CkksBackend`** (ADR 0006).
5. **WaferVision has no CUDA kernels.**
6. **No automated frontend test suite** for the dashboard.
7. **`scripts/ci_local.sh` still cannot run as one invocation** on this
   machine (11GB WSL2 VM; root cause not fully diagnosed — see the Phase
   6/7 handovers' own entries on this).
8. **No consumer for `maintenance.alert` or `analytics.encrypted_request`**
   outside their own producers.
9. **CI has never executed on GitHub.**
10. **No sanitizer run.**
11. The physical models are uncalibrated and the rate law is
    phenomenological.

## 8. Next concrete tasks

In order. There is no "Phase 9" — these are the real remaining items from
Phases 3, 5, 6 and 7, now that all eight roadmap phases have been
attempted at least once.

1. **Push to GitHub, push the `v0.2.0` tag, and let CI run.** `gh` is not
   installed on this machine — see §10.
2. **Build the remaining 5 dashboard views.** Wafer Inspection and
   Equipment Control have the most existing real backend data to show
   (WaferVision's `inspection.result`/`defect.statistics`, FabControl's
   `equipment.state_change`) and are the natural next two (carried from
   the Phase 7 handover, still the right next step).
3. **WaferVision's CUDA kernels** — both because WaferVision's own status
   has said "CPU done, CUDA pending" since Phase 3, and because they are
   now also the explicit prerequisite for genuine GPU kernel optimization
   numbers (Phase 7's other unmet scope item).
4. **Decide on `ClusterTool` ↔ FabControl command-surface wiring and a
   GPU-Resident-Library FabCrypt backend** (both precisely scoped already;
   see the Phase 6 and Phase 5 handovers respectively).
5. **Investigate `scripts/ci_local.sh`'s memory footprint properly**
   rather than continuing to verify its checks individually every phase.

## 9. Exact build and test commands

Reference environment is WSL Ubuntu 24.04 with the tree on the Windows
filesystem, so from a Windows shell everything is prefixed:

```bash
wsl -d Ubuntu -- bash -lc 'cd /mnt/c/Users/samca/FabSim-Lab && <command>'
```

**Use `-lc` (a login shell), not `-c`.** **`git add -A` any new files
before running `scripts/format.sh`, `scripts/tidy.sh`, or
`scripts/check_docs.py`.** **A `;`-separated multi-statement string as one
quoted `wsl -lc` argument corrupts `$?`.** **Start long-running servers
with the harness's own background-task tracking, never manual `nohup ...
& disown`** (confirmed unreliable in Phase 7). **If
`scripts/ci_local.sh` gets killed for low memory, verify its pieces
individually** rather than retrying the same invocation.

The clean-clone audit this phase ran (reproduce it before any future
release tag):

```bash
rm -rf /tmp/fabsim-clean-clone
git clone /mnt/c/Users/samca/FabSim-Lab /tmp/fabsim-clean-clone
cd /tmp/fabsim-clean-clone
bash scripts/build.sh
bash scripts/run_tests.sh
bash scripts/demo.sh smoke
bash scripts/integrated_demo.sh projects/fabtwin/config/smoke.json
python3 scripts/check_docs.py
python3 tests/test_cross_language_transitions.py
PYTHONPATH=dashboard/backend python3 -m unittest discover -s dashboard/backend/tests -p "test_*.py"
cd dashboard/frontend && npm install && npm run build && npm run lint
cd /mnt/c/Users/samca/FabSim-Lab && rm -rf /tmp/fabsim-clean-clone  # clean up afterward
```

## 10. Publishing to GitHub

`gh` is **not installed** on this machine, so the repository has no remote,
nothing has been pushed, and the `v0.2.0` tag exists only locally.

```bash
cd /c/Users/samca/FabSim-Lab
git remote add origin https://github.com/samfrazerdutton/FabSim-Lab.git
git push -u origin main
git push origin v0.2.0
# then, on GitHub: Releases -> Draft a new release -> choose tag v0.2.0 ->
# paste CHANGELOG.md's [0.2.0] section as the release body
```

Or install `gh` and use it (`winget install --id GitHub.cli`, `gh auth
login`, `gh repo create FabSim-Lab --public --source=. --remote=origin
--push`, then `gh release create v0.2.0 --notes-file <(sed -n '/## \[0.2.0\]/,/## \[0.1.0\]/p' CHANGELOG.md)`
or simply paste the section by hand). Nothing in the repository contains a
credential, key or token.

## 11. Environment findings worth keeping

Carried forward from the Phase 7 handover, unchanged this phase (no new
environment surprises surfaced during a release audit that, by design,
only re-ran commands already verified before):

| Finding | Consequence |
|---|---|
| Windows host has **no usable C++ toolchain** | WSL Ubuntu 24.04 is the reference build environment ([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)) |
| **`git ls-files`-scoped tooling silently skips untracked new files** | always `git add -A` new work before running `format.sh`/`tidy.sh`/`check_docs.py` |
| **This WSL2 VM is capped at 11GB RAM** and `scripts/ci_local.sh` has been killed for low memory as a full invocation since Phase 5 | every check verified individually each phase since; root cause still not fully diagnosed |
| OpenFHE is silently GPU-shadow-accelerated unless `OPENFHE_GPU=0` is set first; its `HEStd_128_classic` default refuses ring dimension 8192 at multiplicative depth ≥ 1 | handled in `OpenfheBackend`; see ADR 0006 |
| **Node v22.22.1 / npm 10.9.4 are installed, with working internet access** | the dashboard frontend builds cleanly, including in a fresh clone (confirmed this phase) |
| **Vite's file watcher does not reliably see changes written through the Windows path to a file on this WSL2 VM's Windows-mounted drive** | `dashboard/frontend/vite.config.ts` uses polling; restart the dev server after any config change |
| **A manually-backgrounded (`nohup ... & disown`) process does not reliably survive past the end of the `wsl -d Ubuntu -- bash -lc` invocation that started it** | use the harness's own background-task tracking for any server that needs to outlive one command |
| GPU clocks **cannot be locked under WSL2** | any GPU benchmark must use interleaved paired comparison and report spread |

---

## A note on how to read this file

If any statement here disagrees with the code, **the code is right and this
file is stale.** `scripts/check_docs.py` verifies documented test counts
against what the binaries report, that the README status table matches
which project directories have source, and (now) that `CHANGELOG.md`
exists. It does **not** independently re-verify a clean-clone audit's
result — rerun §9's exact commands before trusting that this tag's claims
still hold on a later commit.
