# Next session

State of the repository at the end of the last working session. This file is
the handover: it records what is true, what was actually verified, what is
broken, and what to do next.

---

## 1. Current phase

**Phase 3 (WaferVision) complete for the CPU path.** CUDA kernels are not
written. Phase 4 (FabPredict) is next. See [`ROADMAP.md`](ROADMAP.md).

## 2. Current commit

Run `git log --oneline -5` to confirm. At the time of writing:

```
<pending>  Phase 3: WaferVision inspection pipeline (CPU path) + envelope producer field
fdfc17e    Phase 2: FabControl equipment controller -- state machine, interlocks, differential oracle
b0d8c3c    Documentation, CI, and verification tooling
33cf0c6    Phase 1: FabTwin digital twin -- coupled physics, closed-loop control, cluster tool
7e6d544    Phase 0: repository foundation, versioned event schemas, shared C++ core
```

Working tree clean, nothing pushed to a remote yet (see §11).

## 3. Completed functionality

### Shared foundation — working

* Eight JSON Schema documents under `shared/schemas/v1/`: the envelope plus
  seven payload types, with documented versioning rules.
* `fabsim_shared`: JSON value/parser/serializer, deterministic RNG
  (xoshiro256++ with hand-written distributions and per-label derived
  streams), typed event builders that validate at the emission site
  (including two new ones this phase, `InspectionResultPayload` and
  `DefectStatisticsPayload`), event bus with NDJSON sink and replay reader,
  strict config loader, structured logging, test harness.
* **Envelope schema bumped to 1.1.0 this phase**: added a required
  `producer` field (e.g. `"fabtwin"`, `"fabcontrol"`, `"wafervision"`). See
  §6 for why — it closes a real gap exposed by a second producer sharing a
  bus with FabTwin for the first time.

### FabTwin — working

* Six coupled physical models, two PI control loops, twelve-sensor
  observation layer, eight fault kinds, cluster tool (load locks, serialized
  robot, concurrent chambers, scheduler, eleven-stage wafer lifecycle),
  `fabtwin_sim` CLI, byte-level determinism. Unchanged in substance this
  phase (only the producer-field schema bump touches it).

### FabControl — working

* Nine-state deterministic state machine, seven-bit interlock mask evaluated
  inside the transition guard, `EquipmentController` driving a real
  `fabtwin::Chamber` end to end, a Rust differential oracle (41472/41472
  cases agree). Unchanged in substance this phase except for one fix: its
  `Publisher`'s producer name was `"fabcontrol." + equipment_id`
  (e.g. `"fabcontrol.ETCH-01"`), which does not match the new schema
  pattern for `producer` (lowercase, no dots). Translated to
  `"fabcontrol_etch_01"` via a small sanitizer — see §6.

### WaferVision — working (CPU path; CUDA not written)

* Pipeline: Otsu segmentation + connected components → deviation threshold →
  morphological open → connected-component labelling (two-pass union-find,
  8-connectivity) → feature extraction (area, bbox, centroid, second-moment
  elongation) → rule-based classification (scratch / particle /
  surface_irregularity / missing_region / unclassified) → radial defect map
  (equal-area zones, identical formula to
  `fabtwin::RateModel::zone_normalized_radius`) → statistics → `pass` /
  `review` / `reject` disposition.
* `Generator`: synthetic wafer images driven by FabTwin's real
  `ProcessOutcome::zone_thickness_nm` — defects placed with probability
  proportional to a zone's deviation from the mean, plus an unconditional
  defect in the worst zone whenever a recipe finished `within_spec: false`.
  Ground truth (`GroundTruthDefect`) is returned for testing only and never
  published, the same separation FabTwin's `FaultInjector` keeps.
* `Inspector`: ties the generator and pipeline to the event bus, publishing
  `inspection.result` per wafer and `defect.statistics` per flushed window.
* `wafervision_demo`: runs a **real FabTwin lot through a real
  `ClusterTool`**, inspecting every wafer as it reaches `inspection_queued`
  through `set_inspection_hook` — not a standalone image fed in by hand.
  `wafervision_core` itself has no dependency on `fabtwin_core`; only the
  demo links both, doing the `fabtwin::Wafer` → plain-data adaptation itself.
* 4 test suites (20, 6, 6 and 3 cases respectively): per-stage analytic tests
  (a rendered disk of known radius, a blob of known elongation, two disjoint
  components of known area), a false-positive control (zero defects across
  15 seeds on a defect-free wafer), a true-positive control, and generator/
  inspector integration tests.
* **Not done:** CUDA kernels. Every current result carries
  `backend: "cpu_scalar"`. See
  [`projects/wafervision/README.md`](projects/wafervision/README.md#cuda-status).

### Tooling — working

* `scripts/build.sh`, `run_tests.sh`, `demo.sh`, `format.sh`, `tidy.sh`,
  `ci_local.sh`, `compare_runs.py`, `check_docs.py`.
* `tests/test_schema_conformance.py`, now also runnable against
  `wafervision_demo`'s combined FabTwin+WaferVision log
  (`python3 tests/test_schema_conformance.py runs/wafervision_demo.ndjson`).
* `tests/test_cross_language_transitions.py` (FabControl's C++/Rust oracle).
* `.github/workflows/ci.yml`, ten jobs, unchanged this phase.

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
[build/bin/test_wafervision_generator]      6 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_wafervision_image]          6 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_wafervision_inspector]      3 case(s), 0 failed, 0 assertion failure(s)
[build/bin/test_wafervision_pipeline]      20 case(s), 0 failed, 0 assertion failure(s)
---
suites: 17 | cases: 292 | failed cases: 0 | assertion failures: 0
```

`scripts/ci_local.sh` — every CI job that can run on this machine, all PASS
(cpp-release/debug/clang with `-Werror`, schemas, schema-conformance,
determinism, clang-format, clang-tidy against all 21 translation units
including the 5 new WaferVision ones, docs, ruff, mypy, the cross-language
oracle, the demo smoke configuration).

`wafervision_demo` against a real lot, seed 20261208:

```
WaferVision inspecting FabTwin lot LOT-A2
  facility / tool ..... FAB-A / TOOL-A
  wafers completed ..... 4
  wafers inspected ..... 4
  simulated time ....... 249.05 s
  events published ..... 1294 (FabTwin + WaferVision on one bus)
```

`python3 tests/test_schema_conformance.py runs/wafervision_demo.ndjson`
validated all 1294 of those events (2620 checks) against the shipped
schemas, with both producers' `sequence` counters verified independently
contiguous via the new `producer` field — the actual check this phase's
schema change exists to make possible (see §6).

The default invocation (`python3 tests/test_schema_conformance.py`, which
runs `fabtwin_sim` with fault injection) still passes: 1289 events, 2610
checks, zero fault-label leakage. The committed
[`datasets/examples/smoke_run.ndjson`](datasets/examples/smoke_run.ndjson)
was regenerated (its byte-reproducibility claim would otherwise be false
now that every event carries `producer`) and re-validated: 418 events, 868
checks.

## 5. Outstanding failures

**None.** Every test and check listed above passes.

## 6. Bugs found and fixed this phase

### The envelope had no way to externally verify its own "per producer" claim

`sequence` has always been documented as "monotonic per producer, not per
facility", but the envelope carried no field saying *which* producer emitted
an event — `Publisher` tracked it internally (for deriving `event_id`) but
never wrote it to the wire. This was invisible as long as FabTwin was the
only real producer in any one log. The moment `wafervision_demo` put
FabTwin's and WaferVision's events on the same bus, `test_schema_conformance.py`'s
sequence check — which had hardcoded `producer = "fabtwin"` for lack of
anything better — started reporting every WaferVision event as a dropped-
event gap, because it was silently treating two independent sequence
counters as one.

Fixed properly, not patched around: added `producer` as a **required**
envelope field (schema bumped 1.0.0 → 1.1.0; see the exception noted in
[`shared/schemas/v1/README.md`](shared/schemas/v1/README.md#versioning-rules) —
normally a minor bump adds only optional fields, but every current producer
was updated in the same change, so nothing that exists today breaks).
`Publisher::publish` now stamps it; the conformance checker now keys its
per-producer sequence tracking on `(facility_id, producer)` instead of a
hardcoded name. This surfaced a second, smaller bug: FabControl's own
producer name (`"fabcontrol." + equipment_id`, e.g. `"fabcontrol.ETCH-01"`)
doesn't match the new pattern (lowercase, no dots) — fixed with a small
sanitizer (`producer_name_for`) that lowercases and underscores it, since
each `EquipmentController` genuinely needs its own unique producer name
(each owns an independent sequence counter).

Everything that constructs a raw envelope by hand rather than through
`Publisher` needed updating too: `shared/tests/test_events.cpp`'s
`make_envelope()`, a hand-written JSON literal in
`shared/tests/test_event_bus.cpp`, and `test_schema_conformance.py`'s own
negative-case baseline fixture. All fixed; two new `must_reject` cases added
(uppercase producer, empty producer).

### Three real bugs in WaferVision, found by its own tests

* **`Image`'s constructor sized its pixel buffer before validating.** The
  member-initializer list computed `width * height` and passed it straight
  to the `vector` constructor; the "must be positive" check ran in the body,
  *after* that allocation already happened. A negative height cast to
  `size_t` became an enormous allocation request instead of a clean
  rejection. Fixed by validating first, sizing the buffer second.
* **A generator early-return coupled two unrelated claims.** `generate_from_process`
  returned early when `process_defect_pressure <= 0`, which also skipped the
  *unconditional* "a recipe that finished out of spec always leaves a
  defect in its worst zone" guarantee — a claim that has nothing to do with
  the probabilistic per-zone placement `process_defect_pressure` gates.
  Fixed by separating the two: the probability check now gates only its own
  loop body via `continue`, not the whole function.
* **`segment_wafer` redefined "inside the wafer" as a geometric disk**
  derived from the equivalent-area radius, rather than using the pixels
  actually thresholded and labelled. The two differ by the disk's own
  rasterization error, which leaked a thin ring of true background pixels
  into every downstream mean/deviation/threshold computation. Caught by a
  zero-noise test expecting an exact background level and an exact
  flagged-pixel count on a hand-built disk, both off by a boundary ring.
  Fixed by making the mask the actual labelled pixel set.

A fourth issue found by inspection rather than a failing test: a uniform
(no-contrast) input produced no real Otsu split, so `segment_wafer` silently
treated the whole frame as "the wafer." Fixed to throw when no real bimodal
split exists, rather than returning a wrong answer with the same confidence
as a right one.

## 7. clang-tidy: triaged, not suppressed

Running against all 21 translation units (16 from before, 5 new in
`projects/wafervision/src/`) found three genuine findings in the new code,
all fixed in code rather than suppressed:

* `generator.cpp`: a `double`-typed loop counter
  (`for (double wofs = -width; wofs <= width; wofs += 1.0)`,
  `cert-flp30-c` / `clang-analyzer-security.FloatLoopCounter`). Converted to
  an integer loop computing the float offset inside, which also fixed a
  latent imprecision (the original 4 non-integer offsets `{-1.5,-0.5,0.5,1.5}`
  depended on exact floating-point accumulation over a tiny fixed range).
* `image.cpp` and `pipeline.cpp`: two `readability-isolate-declaration`
  findings (`long width = 0, height = 0, maxval = 0;` and
  `double weight_below = 0.0, sum_below = 0.0;`). Split onto separate lines
  in both places rather than disabling the check — the existing codebase
  does use multi-declaration lines in header struct definitions (never
  scanned by `tidy.sh`, which only covers `src/*.cpp`), but these were the
  first occurrences in a scanned translation unit, and splitting them cost
  nothing.
* `image.cpp`: `clang-analyzer-unix.Stream` flagged the pixel-data `fread()`
  as possibly reading from a stream left in an indeterminate state by an
  earlier unchecked `fseek()` (used to "put back" an over-read header
  delimiter). `fseek()` clearing EOF is standard-guaranteed, so the specific
  UB the analyzer worried about cannot occur — but the `fseek()`'s own
  return value, and the final required-whitespace-byte `fgetc()`, really
  were unchecked. Both are now checked explicitly and treated as a
  truncated-file error, which is what a failure there actually means.

**A tooling gotcha that cost real time, worth remembering**: both
`scripts/format.sh` and `scripts/tidy.sh` scope their file list via
`git ls-files`, so a newly-created file that has not yet been `git add`-ed
is invisible to both — not an error, not a skip, just silently absent from
the scan. Running `scripts/format.sh` (which reported "all N files correctly
formatted") on a tree with untracked new source files is not evidence those
files are formatted; it is evidence the N *tracked* files are. This bit
FabControl's new files in the previous phase and WaferVision's in this one,
identically both times. The fix is always the same: `git add -A` the new
work *before* running either script, not after.

## 8. Current limitations

In rough order of how much they would matter to a reviewer:

1. **Two of five applications do not exist.** FabPredict and FabCrypt are
   empty scaffolding.
2. **WaferVision has no CUDA kernels.** The CPU path is complete and tested;
   every result is `backend: "cpu_scalar"`. See
   [`projects/wafervision/README.md`](projects/wafervision/README.md#cuda-status).
3. **`ClusterTool` does not yet drive its chambers through FabControl.**
   `EquipmentController` works and is demonstrated end to end against a real
   chamber, but FabTwin's own scheduler still calls `Chamber::start_recipe`
   directly.
4. **`radial_density`'s physical units rest on a placeholder constant.**
   `Inspector::flush_statistics` has no real wafer diameter behind its
   synthetic canvas size, so the number is internally consistent but not an
   absolute defect density. See
   [`projects/wafervision/README.md`](projects/wafervision/README.md#statistics-and-units).
5. **CI has never executed on GitHub.** Every job whose checks can run
   locally passes via `scripts/ci_local.sh`. Two genuinely cannot run here:
   `no-dependency-build` (needs the bare container) and `secret-scan`
   (needs the gitleaks Action).
6. **No CUDA code anywhere**, so no GPU results and no GPU benchmarks.
7. **No sanitizer run.** ASan/UBSan/Valgrind have not been used.
8. **No Python package yet** — no `pyproject.toml`, no lockfile. Needed
   before FabPredict.
9. **No `fabsim_schema` Python module.** The conformance test reads the
   schemas directly.
10. The physical models are uncalibrated and the rate law is
    phenomenological. Documented thoroughly; still worth restating.
11. WaferVision's classifier is rule-based on three features with no learned
    component, and makes no claim to generalize beyond the four synthetic
    defect shapes its own generator draws.

## 9. Next concrete tasks

In order. Phase 4 is FabPredict.

1. **Push to GitHub and let CI run.** `gh` is not installed on this machine —
   see §11 for the exact steps.
2. **Add `pyproject.toml`** with ruff and mypy configuration matching what
   CI invokes, plus a lockfile.
3. **Decide on `ClusterTool` ↔ FabControl wiring and WaferVision CUDA
   kernels.** Both are real, scoped, deferred items (§8.2-3), not ambiguous
   gaps — but pick an order rather than letting both sit indefinitely.
4. **Phase 4 — FabPredict.** Staged from reliable to complex: static
   threshold, rolling z-score, EWMA drift, then isolation forest and a
   multivariate residual model, each scored on detection latency and
   false-positive rate against FabTwin's ground-truth fault manifest.
   Needs `pyproject.toml` (task 2) first.

## 10. Exact build and test commands

Reference environment is WSL Ubuntu 24.04 with the tree on the Windows
filesystem, so from a Windows shell everything is prefixed:

```bash
wsl -d Ubuntu -- bash -lc 'cd /mnt/c/Users/samca/FabSim-Lab && <command>'
```

**Use `-lc` (a login shell), not `-c`.** `cargo` only ends up on `PATH`
through a login shell sourcing `.profile`/`.bashrc`. `scripts/ci_local.sh`
sources `~/.cargo/env` directly and does not depend on this; ad hoc one-off
commands still do.

**`git add -A` any new files before running `scripts/format.sh` or
`scripts/tidy.sh`** — see §7's tooling gotcha. Both silently skip untracked
files.

From inside WSL (or on any Linux machine), from the repository root:

```bash
# build and test
scripts/build.sh                            # Release, CPU-only
scripts/build.sh --debug                    # Debug into build-debug/
scripts/build.sh --werror                   # what CI does
scripts/run_tests.sh                        # per-suite and total case counts
cd build && ctest --output-on-failure       # with diagnostics

# everything CI runs, locally
scripts/ci_local.sh
scripts/ci_local.sh --list

# the demonstrations
scripts/demo.sh                             # FabTwin: healthy, then faulted, compared
build/bin/fabcontrol_demo                   # FabControl: full equipment lifecycle
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
                           --out runs/wafervision_demo.ndjson
                                             # WaferVision: a real FabTwin lot, inspected

# checks
python3 tests/test_schema_conformance.py    # runs fabtwin_sim and validates every event
python3 tests/test_schema_conformance.py runs/wafervision_demo.ndjson  # or validate a given log
python3 tests/test_cross_language_transitions.py  # needs cargo; see the note above
python3 scripts/check_docs.py
scripts/format.sh --check                   # needs clang-format==19.1.7 from pip
scripts/tidy.sh                             # needs clang-tidy==19.1.0 from pip

# optional tooling
python3 -m pip install clang-format==19.1.7 clang-tidy==19.1.0 jsonschema==4.23.0 \
                       ruff==0.8.4 mypy==1.14.0
```

## 11. Publishing to GitHub

`gh` is **not installed** on this machine, so the repository has no remote
and nothing has been pushed.

```bash
# 1. Create a PUBLIC repository named FabSim-Lab on github.com, empty,
#    with no README, .gitignore or licence (this repository has all three).

# 2. Add the remote and push.
cd /c/Users/samca/FabSim-Lab
git remote add origin https://github.com/samfrazerdutton/FabSim-Lab.git
git push -u origin main

# 3. Watch the first CI run. Expect failures in the two jobs that have never
#    executed locally (no-dependency-build, secret-scan -- see §8.5).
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
| Windows host has **no usable C++ toolchain** | WSL Ubuntu 24.04 is the reference build environment ([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)) |
| `sudo` in WSL **requires a password** | forced [ADR 0002](docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md); clang-tidy, clang-format, ruff and mypy all installed via `pip` instead |
| **`cargo` is in WSL, but only through a login shell** (`bash -lc`, not `bash -c`) | see §10; `scripts/ci_local.sh` sources `~/.cargo/env` directly so this stops mattering for that script |
| **`git ls-files`-scoped tooling (`format.sh`, `tidy.sh`) silently skips untracked new files** | always `git add -A` new work before running either — see §7 |
| **A harness-specific quirk**: a `;`-separated multi-statement string as one quoted `wsl -lc` argument corrupts `$?` and variables referenced after the first `;` | never trust an embedded `; echo $?`; use a single command or a standalone `.sh` file, and the calling tool's own exit-code tracking |
| `nvcc` 13.2 is at `/usr/local/cuda-13.2` in WSL and **on PATH** | CUDA development is possible, in WSL, targeting sm_75 |
| OpenFHE is installed under `/usr/local` in WSL | FabCrypt's CPU backend has a host to build against |
| `jsonschema` 4.23 **is** present in WSL system Python; `sklearn` is **not** | the conformance test cross-checks two validators; FabPredict will use numpy |
| `clang-tidy` 19.1.0 **crashed once** (SIGSEGV inside `ExceptionSpecAnalyzer`), then passed cleanly on an immediate re-run with no changes | flaky, likely 9p-filesystem I/O reading the Windows-mounted tree from WSL; re-run once before investigating a segfault |
| GPU clocks **cannot be locked under WSL2** | any GPU benchmark must use interleaved paired comparison and report spread ([BENCHMARKS](docs/BENCHMARKS.md)) |

---

## A note on how to read this file

If any statement here disagrees with the code, **the code is right and this
file is stale.** Automated checks exist to limit how far it can drift:
`scripts/check_docs.py` verifies that documented test counts match what the
binaries report, that the README status table matches which project directories
have source, and that no internal link dangles. Run `scripts/ci_local.sh` first
and trust its output over this document.
