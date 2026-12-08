# 0001 — WSL Ubuntu is the reference build environment, not Windows

* Status: accepted
* Date: 2026-12-08

## Context

Development happens on a Windows 11 laptop. Measured on that machine during
Phase 0 reconnaissance:

| Toolchain | Windows host | WSL Ubuntu 24.04.4 |
|---|---|---|
| C++ compiler | no `cl.exe` on PATH; only Visual Studio **2019** installed; clang 22 present with no matching MSVC toolchain | g++ 13.3.0 |
| CMake | 4.2.3 | 3.28.3 |
| CUDA `nvcc` | 13.2 present, but CUDA 13.x does not support the VS 2019 host compiler | 13.2 at `/usr/local/cuda-13.2` |
| OpenFHE | absent | installed under `/usr/local` |
| GPU visibility | native | `nvidia-smi` works through WSL2 (driver 595.97, RTX 2060 Max-Q, sm_75) |
| Rust | 1.94.0 | **not installed** |

The existing GPU CKKS project that FabCrypt integrates with
(`GPU-Resident-Library`) is already built and benchmarked under WSL2 on this
same machine, against the OpenFHE installation above.

## Decision

WSL Ubuntu 24.04 is the reference environment for everything C++ and CUDA.
Every build and test command in the documentation is written for it, and every
benchmark in `docs/BENCHMARKS.md` records it as the platform.

The source stays portable: no POSIX-only header outside a guarded block, and
`CMakeLists.txt` keeps an MSVC branch for warning flags. But a Windows-native
build is **not claimed to work** and is not tested, because claiming an
untested platform is exactly what this repository must not do.

Rust (FabControl) is the exception in the other direction: `cargo` is installed
on the Windows host and not in WSL, so the Rust crate is built and tested on
Windows and in CI, and its C ABI boundary is what the C++ side links against.
`docs/HARDWARE_REQUIREMENTS.md` states this split plainly.

## Consequences

* The repository lives on the Windows filesystem and is reached from WSL at
  `/mnt/c/...`. Build I/O across that boundary is slower than a native path; it
  is acceptable at this project size, and `scripts/build.sh` accepts a build
  directory outside the mount for anyone who wants to avoid it.
* CI runs on `ubuntu-latest`, which matches the reference environment far more
  closely than a Windows runner would. GitHub-hosted runners have no NVIDIA
  GPU, so the CUDA paths are compiled in CI only where a GPU-less compile is
  meaningful, and CUDA *execution* tests are marked as requiring local or
  self-hosted hardware.
* CMake 3.22 is the declared minimum, satisfied by both 3.28 and 4.x.

## Revisit if

A Windows-native CUDA toolchain becomes available (Visual Studio 2022 plus a
CUDA release that supports it), at which point a second tested platform is
cheap to add.
