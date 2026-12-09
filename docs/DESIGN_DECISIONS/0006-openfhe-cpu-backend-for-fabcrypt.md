# 0006 — FabCrypt's genuine CKKS backend is OpenFHE (CPU), not a direct GPU-Resident-Library integration

* Status: accepted
* Date: 2026-12-09

## Context

ROADMAP.md's Phase 5 scope requires genuine CKKS homomorphic operations —
never plaintext arithmetic substituted and relabelled — and names
[GPU-Resident-Library](https://github.com/samfrazerdutton/GPU-Resident-Library)
as the integration target, with an explicit constraint: it is a different
project by the same author, and may be **inspected but not modified**
without separate authorization.

Reading (read-only) GPU-Resident-Library's own headers (`ckks_ops.h`,
`keyswitch.h`, `ntt.h`, ...) and its CPU-baseline benchmark
(`bench/bench_aggregation_openfhe_cpu_baseline.cpp`) showed two things:

1. Its own primitives are device-resident kernels one level below a usable
   encrypt/add/decrypt API — building blocks meant to be driven by a context
   like OpenFHE's, not a drop-in replacement for one. Wiring FabCrypt
   directly against them would mean building that missing context layer
   first, inside a project this phase is not authorized to modify.
2. Its own CPU-baseline benchmark depends on OpenFHE directly, and does so
   only after calling `setenv("OPENFHE_GPU", "0", 1)` with the comment
   "force genuinely CPU-only" — meaning the OpenFHE build installed on this
   machine is silently GPU-shadow-accelerated by an external dependency
   unless that variable is set before the crypto context is created. A
   backend that claimed `"openfhe_cpu"` in the published schema without
   setting this itself could be quietly running on the GPU — exactly the
   kind of unlabelled claim this project's engineering standard forbids
   (see the governing instructions: "do not claim CUDA acceleration until
   actual CUDA kernels execute successfully," applied here to its CKKS
   analogue).

## Decision

Build `OpenfheBackend` directly against OpenFHE 1.5.1
(`CryptoContextCKKSRNS`), installed under `/usr/local` in the reference WSL
environment, behind FabCrypt's own `CkksBackend` interface
(`projects/fabcrypt/include/fabcrypt/backend.hpp`). `OpenfheBackend`'s
constructor calls `setenv("OPENFHE_GPU", "0", 1)` unconditionally, every
construction, so the `"openfhe_cpu"` label in `scheme.backend` is true
regardless of what the calling process's environment already has set — the
same finding GPU-Resident-Library's own benchmark surfaced, applied here
rather than merely noted.

A second, explicitly-fake `ReferenceBackend` (plaintext passthrough, name
`"reference_cpu"`) exists purely to test `Aggregator`'s and `Facility`'s
validation logic in isolation from real CKKS noise —
`test_backend.cpp`'s `reference_backend_is_explicitly_not_encryption` test
asserts its "ciphertext" bytes literally contain the plaintext, so it can
never be mistaken for the real thing.

A GPU-Resident-Library-backed `CkksBackend` implementation is left for a
later phase, consistent with how WaferVision's CUDA kernels were deferred
after the CPU path was proven correct (ROADMAP.md) — building the context
layer GPU-Resident-Library's primitives need, without modifying that
project, is real scope on its own.

## What was rejected

| Option | Why not |
|---|---|
| Driving GPU-Resident-Library's primitives directly | They are kernel-level building blocks (NTT, keyswitching, raw CKKS ops), not an encrypt/add/decrypt API; using them would require writing the missing context/parameter-generation layer inside a project this phase cannot modify. |
| Trusting the ambient OpenFHE GPU setting | Confirmed, by reading GPU-Resident-Library's own benchmark, that this exact OpenFHE build silently shadow-accelerates onto the GPU unless `OPENFHE_GPU=0` is set first — trusting the caller's environment would risk a false `"openfhe_cpu"` claim. |
| Substituting plaintext arithmetic behind a CKKS-shaped interface | Explicitly forbidden by the governing project instructions; `ReferenceBackend` exists for this reason but is never used by `fabcrypt_demo` and is labelled `"reference_cpu"`, never `"openfhe_cpu"`, so the two can never be confused in a published event. |

## Consequences

* FabCrypt's CKKS numbers (measured ~1e-12 to ~1e-11 absolute error, see
  `README.md` §5 and `projects/fabcrypt/README.md`) are OpenFHE's own noise
  characteristics, not GPU-Resident-Library's (different secret
  distribution, different internal optimizations) — a different, but
  equally genuine, CKKS implementation.
* `multiply_plain` (needed for weighted aggregation) requires
  multiplicative depth 1, which OpenFHE's default `HEStd_128_classic`
  security level requires ring dimension 16384 for rather than the depth-0
  minimum of 8192 — confirmed directly by running at 8192 first and reading
  the rejection (`ParamsGenCKKSRNSInternal(): ... does not comply with HE
  standards recommendation (16384)`), not assumed from documentation.
* A metric count that is not itself a power of two (FabCrypt's demo uses
  four metrics, which is one, but the aggregator's own tests use three)
  needs OpenFHE's CKKS batch size rounded up to the next power of two
  internally (`next_pow2_batch_size` in `openfhe_backend.cpp`) — OpenFHE
  refuses a batch size that is not 0 or a power of two.

## Revisit if

Authorization to modify GPU-Resident-Library is obtained, or a reason
emerges to measure FabCrypt against GPU-Resident-Library's own GPU-resident
noise and performance characteristics rather than OpenFHE's CPU ones — at
which point a second `CkksBackend` implementation is the natural extension
point, not a rewrite of this one.
