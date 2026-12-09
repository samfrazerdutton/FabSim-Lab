# Contributing

## Getting set up

```bash
scripts/build.sh                 # CPU-only Release, needs only a C++20 compiler and CMake 3.22+
scripts/run_tests.sh             # 17 suites, 292 cases
scripts/demo.sh                  # the demonstration
scripts/ci_local.sh              # everything CI runs, locally
```

Optional, for the checks CI also runs:

```bash
python3 -m pip install clang-format==19.1.7 jsonschema==4.23.0
```

The reference environment is WSL Ubuntu 24.04
([ADR 0001](docs/DESIGN_DECISIONS/0001-wsl-is-the-reference-build-environment.md)).
See [`docs/HARDWARE_REQUIREMENTS.md`](docs/HARDWARE_REQUIREMENTS.md) for what is
needed and what is optional.

Run `scripts/ci_local.sh` before opening a pull request. It mirrors the CI
workflow and reports a check whose tool is missing as **SKIP with the reason**,
never as a silent pass.

---

## The rules that matter

Most of this repository's conventions are ordinary. These five are not
negotiable, because the whole project is an argument that engineering claims
should be verifiable.

### 1. Never claim something works without having run it

No "should work", no "builds on X" for an X nobody tried, no benchmark number
that is not reproduced by a committed harness. If a thing is untested, the
documentation says so.

Concretely: `docs/HARDWARE_REQUIREMENTS.md` lists Windows-native as untested
rather than probably-fine, and `docs/BENCHMARKS.md` lists eight benchmarks as
**pending** rather than filling them with plausible numbers.

### 2. Never fabricate a test or benchmark result

A test that does not execute is not passing. A benchmark that cannot run on
available hardware is marked pending and left empty.

`scripts/check_docs.py` enforces part of this automatically: any "N cases"
claim in any document is checked against what the test binaries actually
report.

### 3. Faults perturb model parameters, never signals

If you add a fault to FabTwin, it changes a physical parameter and the physics
carries it downstream. Writing a ramp directly into a telemetry value makes any
downstream detection result meaningless — the detector would be finding the
ramp the injector wrote.

Correspondingly: **ground-truth labels never enter the telemetry stream.** They
go to the run manifest. Two tests enforce this by scanning the published
stream.

### 4. Tests assert relations, not remembered output

Prefer a test that checks a model against the relation it claims to implement
over one that checks it against a number someone once observed.

```cpp
// Good: the throughput equation is the thing being claimed.
CHECK_REL(p_ss, q / s_eff, 1e-9);

// Bad: this passes until someone changes a coefficient, then says nothing
// useful about whether the change was correct.
CHECK_NEAR(v.pressure_pa(), 2.6703481, 1e-6);
```

A relation test that fails tells you the physics is wrong. A golden-value test
that fails tells you a number moved.

### 5. Record the bugs

When something real is found, write it down — in the commit message, in the
project README, and as a regression test. The five defects in
[`projects/fabtwin/README.md`](projects/fabtwin/README.md#bugs-this-caught) are
the most instructive part of that file. A repository that only shows the
finished state teaches nothing about how it got there.

---

## Dependencies

**The C++ core takes no third-party dependencies.** This is
[ADR 0002](docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md) and
it has a real cost, which the ADR states. The only exceptions are CUDA and
OpenMP (both optional and feature-detected) and OpenFHE /
GPU-Resident-Library behind FabCrypt's backend interface.

Adding a C++ dependency requires an ADR that supersedes 0002 for that case.
The bar the ADR has to clear: the numerics are genuinely research-grade — an
FFT, a LAPACK routine, a validated CKKS bootstrap — such that reimplementing
them is risk rather than frugality.

Python and the dashboard are different: those ecosystems have working package
managers, so pinned dependencies with a lockfile are fine there.

---

## Code style

C++ formatting is `clang-format` with the committed `.clang-format`, pinned to
**19.1.7** from PyPI so the same binary runs locally and in CI. An unpinned
formatter turns CI into a version lottery.

```bash
scripts/format.sh            # rewrite in place
scripts/format.sh --check    # what CI runs
```

Beyond formatting:

* **C++20.** 4-space indent, 100 columns.
* **Warnings are errors in CI**: `-Wall -Wextra -Wpedantic -Wshadow
  -Wconversion -Wsign-conversion -Wold-style-cast -Wdouble-promotion`, and the
  tree is warning-free under all of them with gcc and clang. Do not suppress a
  warning; fix the code. If a suppression is genuinely right, comment why at
  the suppression site.
* **No compiler extensions.** `CMAKE_CXX_EXTENSIONS` is `OFF`, and clang with
  `-Werror` rejects GNU extensions. Use `__VA_OPT__`, not `,##__VA_ARGS__` —
  that specific one has already cost a fix.
* **Throw on invalid input rather than returning a default.** Silently reading
  0.0 out of a missing sensor value is the class of bug this platform must not
  have. Error messages name the offending field or path.
* **Comments explain why, not what.** Every physical model documents its
  governing equation, its assumptions, and the range those assumptions hold in.
  Every simplification is labelled as one.

Python: `ruff` for lint and format, `mypy` for types, type annotations on
anything non-trivial.

---

## Changing a schema

The schemas under `shared/schemas/v1/` are the cross-project contract, so
changing one is a deliberate act.

1. Read the versioning rules in
   [`shared/schemas/v1/README.md`](shared/schemas/v1/README.md).
2. **Adding an optional field** is a minor bump. Consumers written against an
   earlier minor of the same major must keep working.
3. **Any breaking change** is a major bump and lands in a new directory
   (`v2/`). `v1` stays on disk and keeps being validated.
4. Update the C++ implementation in `shared/src/events.cpp` **and** the Python
   implementation to match.
5. Run `python3 tests/test_schema_conformance.py`. It runs the real simulator
   and validates every event it emits, cross-checked by two independent
   validators that must agree.
6. If you add a constraint keyword the bundled validator does not implement,
   the conformance test **fails** rather than silently not enforcing it. Either
   implement the keyword in `tests/jsonschema_mini.py` or use a keyword that is
   already supported.

---

## Commits

* One logical change per commit.
* The message says **what changed and why**, and states what was verified with
  actual numbers. The Phase 0 and Phase 1 commits are the model: they list the
  bugs found, the measurements taken, and the exact test results.
* Never commit a build directory, a run log, a dataset over a megabyte, or
  anything resembling a credential. `.gitignore` covers the usual cases;
  `gitleaks` runs in CI.
* Never force-push over existing history.
* Leave the working tree clean.

---

## Adding a project

The four empty project directories are scaffolded. To start one:

1. Write its `CMakeLists.txt`. The root build adds a project directory **only
   if it has one**, so until then the build does not claim it exists.
2. Write its `README.md`, with a scope statement that says what it does not do.
3. Build it against the existing schemas. If a new event type is needed, that
   is a schema change — see above.
4. Give it tests from the start, in its own `tests/` directory, registered with
   CTest.
5. Update the [README status table](README.md#honest-status). `check_docs.py`
   fails if the table says "not started" while the source directory has
   content, so this is not optional.

---

## Writing an ADR

A decision worth recording is one a future reader would otherwise reverse by
accident. Copy the shape of the existing three: context with the measurements
that forced the decision, the decision, what was rejected and why, the
consequences **including the costs**, and what would make us revisit it.

Number it sequentially, put it in `docs/DESIGN_DECISIONS/`, and add it to that
directory's `README.md` — `check_docs.py` fails if an ADR is not indexed, on the
grounds that a decision record nobody can find is not one.

---

## Security

Never commit credentials, keys or tokens. Do not add anything that could
control real manufacturing equipment or bypass a real industrial safety system
— see [`SECURITY.md`](SECURITY.md). FabControl is an educational simulator and
stays one.
