# Next session

State of the repository at the end of the last working session. This file is
the handover: it records what is true, what was actually verified, what is
broken, and what to do next.

---

## 1. Current phase

**Phase 5 (FabCrypt) complete.** Phase 6 (unified integration) is next. See
[`ROADMAP.md`](ROADMAP.md).

## 2. Current commit

Run `git log --oneline -6` to confirm. At the time of writing:

```
<pending>  Phase 5: FabCrypt cross-facility CKKS aggregation (OpenFHE CPU backend)
507b574    Phase 4: FabPredict staged detectors (static threshold through isolation forest and multivariate residual)
ac74eb4    Phase 3: WaferVision inspection pipeline (CPU path) + envelope producer field
fdfc17e    Phase 2: FabControl equipment controller -- state machine, interlocks, differential oracle
b0d8c3c    Documentation, CI, and verification tooling
33cf0c6    Phase 1: FabTwin digital twin -- coupled physics, closed-loop control, cluster tool
```

Working tree clean, nothing pushed to a remote yet (see §10).

## 3. Completed functionality

### Shared foundation, FabTwin, FabControl, WaferVision, FabPredict — working

Unchanged in substance this phase except for one shared-foundation addition
(`fabsim::sha256`, below). See previous handovers (`git log -p` on this
file) for their detail.

### Shared foundation — new this phase

* `fabsim::sha256` / `sha256_hex` (`shared/include/fabsim/sha256.hpp`,
  `shared/src/sha256.cpp`): from-scratch FIPS 180-4 SHA-256, verified
  against the FIPS test vectors and independently against Python's
  `hashlib.sha256` (caught a hand-typed-literal bug this way: two expected
  test vectors were each missing one trailing hex character). Used for
  `encrypted_analytics_request`'s `ciphertext.digest_sha256` field.
* `schema_version` stays 1.1.0 (no further bump needed — `producer` was
  this repository's one deliberate exception to "minor bump = optional
  fields only," from Phase 3; FabCrypt's schema is new, not a change to an
  existing one).
* `fabsim::EncryptedAnalyticsRequestPayload` + `to_json()` in
  `shared/include/fabsim/events.hpp` / `shared/src/events.cpp`, matching
  `shared/schemas/v1/encrypted_analytics_request.schema.json` exactly,
  including the `is_sha256_hex()` validation helper.

### FabCrypt — working

* Genuine CKKS via real OpenFHE 1.5.1 (`OpenfheBackend`, `"openfhe_cpu"`),
  never plaintext arithmetic substituted and relabelled. A second,
  explicitly-fake `ReferenceBackend` (`"reference_cpu"`) exists only to
  test aggregation/validation logic in isolation from real CKKS noise —
  never used by `fabcrypt_demo`.
* Three roles: `Facility` (encrypts, builds a request), `Aggregator` (sums
  ciphertexts, structurally never receives a secret key), `Evaluator` (the
  only caller of `decrypt()` in the codebase).
* **Critical environment finding, confirmed by running it**: this
  machine's OpenFHE build is silently GPU-shadow-accelerated unless
  `OPENFHE_GPU=0` is set before the crypto context is created — found by
  reading (read-only) GPU-Resident-Library's own
  `bench/bench_aggregation_openfhe_cpu_baseline.cpp`.
  `OpenfheBackend`'s constructor sets this itself, unconditionally, every
  construction. See
  [ADR 0006](docs/DESIGN_DECISIONS/0006-openfhe-cpu-backend-for-fabcrypt.md).
* GPU-Resident-Library was **read, never modified** — its own primitives
  are kernel-level (NTT, keyswitching, raw CKKS ops), one layer below a
  usable encrypt/add/decrypt API; wiring them in as a second backend is
  deferred, the same honest-gap treatment WaferVision's CUDA kernels got.
* Two real environment constraints hit and documented, not assumed in
  advance: OpenFHE's `HEStd_128_classic` security level refuses ring
  dimension 8192 at multiplicative depth 1 (needs 16384) — confirmed by
  running at 8192 first and reading the rejection; and CKKS's batch size
  must be 0 or a power of two, handled internally
  (`next_pow2_batch_size`) so callers still only ever see `slot_count`
  values.
* `fabcrypt_demo`: reads two real `wafervision_demo`-produced
  `defect.statistics` logs, encrypts, aggregates, reveals, and compares
  against the true plaintext sum. Real measured error — see §4. Not
  estimated, and not bit-exact reproducible (OpenFHE's keypair generation
  has its own internal randomness, unlike this project's seeded
  `fabsim::Rng` — the decrypted *values* reproduce exactly, the error
  *magnitude* does not; see `docs/BENCHMARKS.md`).
* `docs/THREAT_MODEL.md`: precise, checkable claims (not just prose) about
  what stays public, why the SHA-256 digest is integrity-only and not
  authentication, and what an honest-but-curious aggregator versus a
  malicious contributor versus a compromised evaluator can each still do.
  `test_threat_model.cpp` checks every claim directly, including a test
  that demonstrates a substituted ciphertext gets its own valid-looking
  digest.
* 4 test suites (`projects/fabcrypt/tests/`), 23 test cases, all passing.
* **Not done:** a GPU-Resident-Library-backed `CkksBackend`; no consumer
  yet for `analytics.encrypted_request` outside FabCrypt itself (not the
  dashboard, not FabControl). See
  [`projects/fabcrypt/README.md`](projects/fabcrypt/README.md).

### Tooling — working

* `CMakeLists.txt` (root): `find_package(OpenFHE CONFIG QUIET)` detects
  OpenFHE the same way CUDA/OpenMP are detected — optional, reported in the
  configure summary, and the build stays green without it.
* `projects/fabcrypt/CMakeLists.txt`: guards on `FABSIM_HAVE_OPENFHE`;
  `openfhe_backend.cpp` gets a per-file relaxed warning set (old-style-cast,
  sign-conversion, conversion, shadow, unused-parameter, unknown-pragmas,
  pedantic, overloaded-virtual, non-virtual-dtor, missing-field-initializers,
  double-promotion) because those come from OpenFHE's own headers, not this
  project's code, and would otherwise fail this project's `-Werror` policy
  on someone else's warnings; `BUILD_RPATH`/`INSTALL_RPATH` so the demo and
  tests find `libOPENFHE*.so` without `LD_LIBRARY_PATH`.
* `scripts/ci_local.sh`: new `FABSIM_CI_JOBS` override (defaults to every
  core, unchanged) — see §11 for why this phase needed it.

## 4. Tests executed, and their actual results

`scripts/run_tests.sh` (C++): **327 cases across 22 suites, 0 failures**
(up from 292/17 before this phase — `test_shared_sha256` plus four new
`test_fabcrypt_*` suites). Confirmed by direct execution, not estimated.

`scripts/ci_local.sh` with `FABSIM_CI_JOBS=4` (see §11): **15 passed, 0
failed, 0 skipped** — cpp-release/debug/clang builds and ctest under
`-Werror`, schemas, determinism, clang-format, clang-tidy, docs, ruff,
mypy, FabPredict unit tests, the Rust cross-language oracle, and the demo
smoke test. All genuinely PASS, not skipped.

The real end-to-end path:

```bash
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
    --set facility_id=FAB-A --out runs/fabcrypt_facility_a.ndjson
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
    --set facility_id=FAB-B --set run.seed=7 --out runs/fabcrypt_facility_b.ndjson
build/bin/fabcrypt_demo --facility-log runs/fabcrypt_facility_a.ndjson \
    --facility-log runs/fabcrypt_facility_b.ndjson --out runs/fabcrypt
```

```
backend ............. openfhe_cpu (ring=8192, scaling_bits=45, depth=0)
metric                   true sum    decrypted    abs error
defects_per_wafer        4.160000     4.160000    2.123e-13
pass_rate                0.560000     0.560000    1.318e-12
review_rate              0.720000     0.720000    1.725e-13
reject_rate              0.720000     0.720000    2.879e-13
worst absolute error across all metrics: 1.318e-12
```

`--weighted` (multiplicative depth 1, ring dimension 16384): worst absolute
error measured 3.726e-11 on one run, 3.823e-11 on a second run — same order
of magnitude, different exact digits, confirming the backend's error is
genuinely not bit-exact reproducible (see §3).

`python3 tests/test_schema_conformance.py runs/fabcrypt/events.ndjson runs/fabcrypt_w/events.ndjson`
validated the 4 real `analytics.encrypted_request` events (41 checks)
against the shipped schema, zero failures. The full
`python3 tests/test_schema_conformance.py` (drives `fabtwin_sim` with fault
injection) separately validated 1289 events (2610 checks), zero failures —
confirming this phase did not regress anything upstream.

## 5. Outstanding failures

**None.** Every test and check listed above passes.

## 6. Real bugs found this phase, and how each was found

Listed because each is a genuine example of "investigate every failure"
rather than tuning around it:

* **SHA-256 test vector literals wrong by one hex character.** Two
  hand-typed expected digests in `test_sha256.cpp` were each 63 hex
  characters instead of 64. Found by comparing against Python's
  `hashlib.sha256` as an independent oracle after getting confused twice
  trying to manually recount hex digits — the right fix was to stop
  trusting manual recounting, not try a third time.
* **`lbcrypto::Ciphertext<DCRTPoly>` vs `fabcrypt::Ciphertext` name
  collision.** Under `using namespace lbcrypto;`, the file's own
  `fabcrypt::Ciphertext` class (not a template) shadowed OpenFHE's
  `Ciphertext<T>` template alias in exactly two spots that needed the
  template form. Fixed by explicit qualification there, not by removing
  the `using namespace` convenience everywhere else.
* **OpenFHE's own headers triggering this project's `-Werror`.** Discovered
  only once a *full*, non-fast-failing build+ctest pass actually happened
  (see §11) — `-Wunknown-pragmas` (OpenMP pragmas when not using
  `-fopenmp` for that translation unit), `-Wpedantic` (`__int128`),
  `-Woverloaded-virtual`, `-Wnon-virtual-dtor`, `-Wmissing-field-initializers`,
  `-Wdouble-promotion` (clang) all fire inside OpenFHE's own headers,
  reached only through `openfhe_backend.cpp`. Fixed the same way the
  existing old-style-cast/sign-conversion/etc. suppressions were: a
  per-file `COMPILE_OPTIONS` override in `projects/fabcrypt/CMakeLists.txt`,
  never a blanket relaxation of this project's own warning policy.
* **OpenFHE's own HEStd_128_classic security floor.** Ring dimension 8192
  is refused at multiplicative depth 1
  (`ParamsGenCKKSRNSInternal(): ... does not comply with HE standards
  recommendation (16384)`), and CKKS's batch size must be 0 or a power of
  two (refused a 3-metric packing at batch size 3). Both found by running
  the code and reading OpenFHE's own rejection message, not assumed from
  documentation; both now handled (ring dimension 16384 for depth ≥ 1;
  `next_pow2_batch_size` internally).
* **`total_weight` in `fabcrypt_demo`'s `main.cpp`: a genuinely dead
  variable, and an incomplete removal of it.** Originally computed but
  never read — removed as dead code per this project's standards. The
  *first* removal pass missed one of its three usages (a
  `total_weight += w;` inside the aggregation loop), which only
  `cpp-release`/`cpp-debug`/`cpp-clang`'s real compiler run caught (a
  "declared identifier not found" compile error) — not caught by casual
  reading, confirming why a real build, not just a read-through, is the
  actual check.
* **`-Wcomment` on this project's own multi-line `//` comments.** A
  trailing `\` at the end of a `//` line is parsed as a line-continuation,
  which GCC/Clang warn about. Fixed by removing the trailing backslashes
  in `fabcrypt_demo`'s usage comment rather than switching to `/* */` (the
  repository's own convention elsewhere is `//`).

## 7. Current limitations

In rough order of how much they would matter to a reviewer:

1. **No GPU-Resident-Library-backed `CkksBackend`.** Surveyed read-only;
   its own primitives are kernel-level, one layer below a usable
   encrypt/add/decrypt API. Deferred — see
   [ADR 0006](docs/DESIGN_DECISIONS/0006-openfhe-cpu-backend-for-fabcrypt.md).
2. **WaferVision has no CUDA kernels.** The CPU path is complete and
   tested.
3. **`ClusterTool` does not yet drive its chambers through FabControl.**
4. **FabPredict has no regime-awareness.**
5. **No consumer for `maintenance.alert` or `analytics.encrypted_request`
   outside their own producers.** Both are built and tested; nothing
   downstream (FabControl, a dashboard) reads either yet.
6. **CI has never executed on GitHub.** Two jobs genuinely cannot run
   locally: `no-dependency-build` (needs the bare container) and
   `secret-scan` (needs the gitleaks Action). A third real question for
   when CI does run: the GitHub Actions runner almost certainly does not
   have OpenFHE installed, so `cpp-release`/`cpp-debug`/`cpp-clang` there
   will simply skip building FabCrypt (the same graceful-degradation path
   as a machine without CUDA or OpenMP) rather than fail — expected, not
   yet observed.
7. **No CUDA code anywhere**, so no GPU results and no GPU benchmarks.
8. **No sanitizer run.** ASan/UBSan/Valgrind have not been used.
9. **FabCrypt's CKKS backend shares one keypair across all simulated
   facilities in one demo process** (models one Evaluator trusted by all
   contributors, not a multiparty/threshold scheme) — stated explicitly in
   `docs/THREAT_MODEL.md`, not a silent gap.
10. **No encrypt/add/decrypt timing numbers for FabCrypt**, only measured
    approximation error. A CPU-versus-GPU timing comparison needs the
    GPU-Resident-Library backend from (1) first.
11. The physical models are uncalibrated and the rate law is
    phenomenological. Documented thoroughly; still worth restating.
12. WaferVision's classifier and FabPredict's detectors are both
    classical/statistical with no learned component.

## 8. Next concrete tasks

In order. Phase 6 is unified integration.

1. **Push to GitHub and let CI run.** `gh` is not installed on this
   machine — see §10 for the exact steps.
2. **Decide on `ClusterTool` ↔ FabControl wiring, WaferVision CUDA kernels,
   FabPredict regime-awareness, and a GPU-Resident-Library FabCrypt
   backend.** Four real, scoped, deferred items, not ambiguous gaps — but
   pick an order rather than letting all four sit indefinitely.
3. **Phase 6 — unified integration.** One process, one event bus, one run:
   FabTwin simulates, FabControl coordinates, WaferVision inspects,
   FabPredict analyses, FabCrypt aggregates across simulated facilities.
   Multiple facilities and multiple chambers. A single command that
   executes the whole pipeline and writes one readable log.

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
command or a standalone `.sh` file, confirmed again this phase.

From inside WSL (or on any Linux machine), from the repository root:

```bash
# C++ build and test
scripts/build.sh
scripts/run_tests.sh
FABSIM_CI_JOBS=4 scripts/ci_local.sh   # see §11 for why the override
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

# FabCrypt
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
    --set facility_id=FAB-A --out runs/fabcrypt_facility_a.ndjson
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
    --set facility_id=FAB-B --set run.seed=7 --out runs/fabcrypt_facility_b.ndjson
build/bin/fabcrypt_demo --facility-log runs/fabcrypt_facility_a.ndjson \
    --facility-log runs/fabcrypt_facility_b.ndjson --out runs/fabcrypt
build/bin/fabcrypt_demo --facility-log runs/fabcrypt_facility_a.ndjson \
    --facility-log runs/fabcrypt_facility_b.ndjson --out runs/fabcrypt_w --weighted

# checks
python3 tests/test_schema_conformance.py                        # runs fabtwin_sim, validates every event
python3 tests/test_schema_conformance.py runs/fabcrypt/events.ndjson runs/fabcrypt_w/events.ndjson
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
#    never executed locally (no-dependency-build, secret-scan). FabCrypt's
#    build is expected to be SKIPPED there (no OpenFHE on the runner), not
#    failed -- same graceful-degradation path as CUDA/OpenMP.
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
| **OpenFHE is installed under `/usr/local` in WSL** | FabCrypt's CPU backend (Phase 5) builds against it directly |
| **This OpenFHE build is silently GPU-shadow-accelerated unless `OPENFHE_GPU=0`** is set before the crypto context is created (found by reading GPU-Resident-Library's own CPU-baseline benchmark) | `OpenfheBackend`'s constructor sets this unconditionally, every construction |
| **OpenFHE's `HEStd_128_classic` default refuses ring dimension 8192 at multiplicative depth ≥ 1** (needs 16384); its CKKS batch size must be 0 or a power of two | handled in `OpenfheBackend`/callers; see ADR 0006 and `docs/BENCHMARKS.md` |
| **OpenFHE's own headers trigger several of this project's `-Werror` flags** (`-Wunknown-pragmas`, `-Wpedantic`, `-Woverloaded-virtual`, `-Wnon-virtual-dtor`, `-Wmissing-field-initializers`, `-Wdouble-promotion`) | suppressed only for `openfhe_backend.cpp` via a per-file `COMPILE_OPTIONS` override, never project-wide |
| **This WSL2 VM is capped at 11GB RAM** (`.wslconfig`: `memory=11GB`) and a full `-j "$(nproc)"` (16) build+ctest pass of all three `-Werror` variants **ran out of memory** once FabCrypt's OpenFHE-backed targets actually built and ran to completion (every earlier phase's pass had failed fast on a compile error before reaching this load) | `scripts/ci_local.sh` now reads an optional `FABSIM_CI_JOBS` override; `FABSIM_CI_JOBS=4` ran all three variants + ctest cleanly here. Confirmed by direct reproduction: the unconstrained `-j16` run reliably got killed by the system for low memory; `-j4` did not |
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
`FABSIM_CI_JOBS=4 scripts/ci_local.sh` first and trust its output over this
document.
