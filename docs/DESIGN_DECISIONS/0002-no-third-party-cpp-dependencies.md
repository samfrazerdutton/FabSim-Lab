# 0002 — The C++ core carries no third-party dependencies

* Status: accepted
* Date: 2026-12-08

## Context

The natural dependency list for this platform would be nlohmann/json or
RapidJSON for serialization, GoogleTest or Catch2 for tests, OpenCV for
WaferVision image handling, and spdlog for logging.

Two facts about the target environment decide against it:

1. `sudo` requires a password on the development machine, so `apt install` is
   not available to an automated build. There is no OpenCV, no GoogleTest and
   no spdlog installed, and no way to install them system-wide.
2. A reviewer cloning this repository should be able to run the documented
   quick start with a C++20 compiler and CMake and nothing else. Every
   dependency is one more step at which that fails on their machine rather
   than ours.

`FetchContent` would solve (1) at the cost of requiring network access at
configure time, and of pulling code into a repository whose whole point is
that a reviewer can audit what it does.

## Decision

The C++ core implements what it needs:

| Need | Implementation | Scale |
|---|---|---|
| JSON value, parser, serializer | `shared/src/json.cpp` | ~450 lines, 17 test cases |
| Test harness | `shared/include/fabsim/test_harness.hpp` | ~230 lines, header-only |
| Structured logging | `shared/src/logging.cpp` | ~180 lines |
| Deterministic RNG and distributions | `shared/include/fabsim/rng.hpp` | ~140 lines, 16 test cases |
| Config loading with dotted paths | `shared/src/config.cpp` | ~250 lines, 17 test cases |
| Image I/O and every image operator | `projects/wafervision/` | see that project README |

The only external libraries permitted anywhere in C++ are:

* **CUDA**, optional and feature-detected (`FABSIM_ENABLE_CUDA`).
* **OpenMP**, optional and feature-detected.
* **OpenFHE** and **GPU-Resident-Library**, only behind the FabCrypt backend
  interface, only when present, never required to build the rest of the
  repository.

Python and the dashboard are a separate matter: those ecosystems have a working
package manager and a lockfile, so ordinary pinned dependencies are fine there.

## Consequences

* The JSON implementation is not the fastest available. It is not on any hot
  path — telemetry is serialized at sensor sample rates, not per pixel. If that
  changes, the hot path gets a purpose-built writer, not a dependency.
* Writing a JSON parser means owning its bugs. Mitigated by treating malformed
  input as a first-class test concern: the suite covers 15 malformed inputs, a
  nesting-depth bomb, non-finite number rejection, surrogate-pair decoding and
  byte-offset error reporting.
* Not having OpenCV turned out to help WaferVision rather than hurt it. The
  project requirement was *genuine* custom CUDA kernels compared against
  *genuine* CPU implementations, and a project with OpenCV on hand is under
  constant temptation to call a library and call that acceleration.
* The cost is real and should be stated: roughly 1,100 lines of
  infrastructure that a dependency would have provided. The judgement is that
  a reviewer can read all of it, and cannot read nlohmann/json.

## Revisit if

A component needs numerics whose correct implementation is genuinely
research-grade — an FFT, a LAPACK routine, a validated CKKS bootstrap.
Reimplementing those is not frugality, it is risk. That is precisely why
FabCrypt links a real CKKS library instead of hand-rolling one.
