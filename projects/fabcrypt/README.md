# FabCrypt — Privacy-Preserving Cross-Facility Analytics

Several simulated facilities each encrypt their own `defect.statistics`
under CKKS; a central aggregator sums the ciphertexts with no decryption at
any point in between; an evaluator — the only caller of `decrypt()` in this
codebase — reveals just the final aggregate. Real OpenFHE 1.5.1, never
plaintext arithmetic substituted and relabelled.

---

## Quick start

```bash
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
    --set facility_id=FAB-A --out runs/fabcrypt_facility_a.ndjson
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
    --set facility_id=FAB-B --set run.seed=7 --out runs/fabcrypt_facility_b.ndjson
build/bin/fabcrypt_demo --facility-log runs/fabcrypt_facility_a.ndjson \
    --facility-log runs/fabcrypt_facility_b.ndjson --out runs/fabcrypt
```

Real measured output:

```
FabCrypt: 2 facilities, request AGG-0001
  backend ............. openfhe_cpu (ring=8192, scaling_bits=45, depth=0)
  weighted ............ no

  metric                   true sum    decrypted    abs error
  defects_per_wafer        4.160000     4.160000    2.123e-13
  pass_rate                0.560000     0.560000    1.318e-12
  review_rate              0.720000     0.720000    1.725e-13
  reject_rate              0.720000     0.720000    2.879e-13

  worst absolute error across all metrics: 1.318e-12
  event log ........... runs/fabcrypt/events.ndjson (2 events)
```

`--weighted` aggregates by each facility's `wafers_inspected` instead of an
unweighted sum (needs multiplicative depth 1, so the backend raises its ring
dimension to 16384 — see "A real constraint, hit and documented" below).
Measured worst-case error with it on: `3.726e-11`.

Validate the published requests against the shipped schema:

```bash
python3 tests/test_schema_conformance.py runs/fabcrypt/events.ndjson
```

## The actors

| Role | Type | What it can do |
|---|---|---|
| Facility | `fabcrypt::Facility` | Encrypts its own metric vector, builds an `encrypted_analytics_request`. Holds no key but its own backend's. |
| Aggregator | `fabcrypt::Aggregator` | Sums ciphertexts for one `request_id`. Structurally cannot decrypt — it never receives a secret key. |
| Evaluator | `fabcrypt::Evaluator` | The only role that calls `decrypt()`. |

See [`docs/THREAT_MODEL.md`](docs/THREAT_MODEL.md) for exactly what this
buys and does not — what stays public by construction, why the SHA-256
digest is integrity-only and not authentication, and what a malicious
facility or a compromised evaluator could still do.

## Backends

| Backend | `name()` | What it is |
|---|---|---|
| `OpenfheBackend` | `openfhe_cpu` | Real OpenFHE 1.5.1 CKKS. `OPENFHE_GPU=0` is forced in the constructor, every time — this machine's OpenFHE build is silently GPU-shadow-accelerated otherwise (found by reading GPU-Resident-Library's own CPU-baseline benchmark; see [ADR 0006](../../docs/DESIGN_DECISIONS/0006-openfhe-cpu-backend-for-fabcrypt.md)). |
| `ReferenceBackend` | `reference_cpu` | Explicitly fake: its "ciphertext" bytes **are** the plaintext, verifiably (`test_backend.cpp`'s `reference_backend_is_explicitly_not_encryption`). Exists only to test `Aggregator`/`Facility` validation logic in isolation from real CKKS noise — never used by `fabcrypt_demo`. |

Both implement the same `CkksBackend` interface
(`include/fabcrypt/backend.hpp`), so `Facility`/`Aggregator`/`Evaluator`
never need to know which one they are holding — only `scheme.backend` in
the published payload says so, and it is set from the real backend's own
`name()`, not asserted separately.

## A real constraint, hit and documented

OpenFHE's default `HEStd_128_classic` security level enforces a ring
dimension floor that rises with multiplicative depth: 8192 is accepted at
depth 0, but refused at depth 1 —

```
ParamsGenCKKSRNSInternal(): The specified ring dimension (8192) does not
comply with HE standards recommendation (16384).
```

— confirmed by actually running at 8192 first and reading the rejection,
not assumed from documentation. `fabcrypt_demo --weighted` and the weighted
test case both use ring dimension 16384 for exactly this reason.

Separately, CKKS's batch size must be 0 (full packing) or a power of two;
a metric count like 3 is neither. `OpenfheBackend` rounds the batch size up
to the next power of two internally (`next_pow2_batch_size`) — callers
still only ever see `slot_count` values; the rounding is purely an internal
encoding detail.

## Code layout

```
include/fabcrypt/
  backend.hpp            CkksBackend interface, opaque Ciphertext handle, SchemeParams
  openfhe_backend.hpp     real OpenFHE 1.5.1 CKKS backend ("openfhe_cpu")
  reference_backend.hpp   explicitly fake plaintext-passthrough backend ("reference_cpu")
  facility.hpp            Facility::build_request()
  aggregator.hpp          Aggregator::aggregate() -- never decrypts
  evaluator.hpp           Evaluator::reveal() -- the only decrypt() caller
src/                      implementations (openfhe_backend.cpp is the only file
                           built with OpenFHE's own, more permissive warning set --
                           see projects/fabcrypt/CMakeLists.txt)
src/main.cpp               fabcrypt_demo
tests/                      4 suites (test_backend, test_facility, test_aggregator, test_threat_model)
docs/THREAT_MODEL.md        what this does and does not protect, checked by test_threat_model.cpp
```

## Tests

```bash
scripts/build.sh
FABSIM_LOG_LEVEL=off build/bin/test_fabcrypt_backend
FABSIM_LOG_LEVEL=off build/bin/test_fabcrypt_facility
FABSIM_LOG_LEVEL=off build/bin/test_fabcrypt_aggregator
FABSIM_LOG_LEVEL=off build/bin/test_fabcrypt_threat_model
```

| Suite | Cases | What it covers |
|---|---|---|
| `test_backend` | 10 | OpenFHE encrypt/decrypt round-trip within CKKS tolerance, homomorphic addition and plaintext multiplication against the true result, multiplication refused at depth 0, serialize/deserialize round-trip, a ciphertext from a different instance or from `ReferenceBackend` refused, serialized bytes do not contain the raw plaintext double, `ReferenceBackend`'s own exactness and its deliberate non-encryption |
| `test_facility` | 4 | the written ciphertext file matches its own digest, the built payload is schema-valid, a values/metric_names length mismatch is rejected, an optional weight is carried through |
| `test_aggregator` | 6 | three-facility reference-backend sum, two-facility CKKS sum within tolerance, weighted aggregation against a weighted true sum, request_id/metric_names mismatches rejected, an empty request list rejected |
| `test_threat_model` | 3 | checkable claims from `docs/THREAT_MODEL.md`: public metadata readable without any key, the digest catches accidental corruption, a substituted ciphertext gets its own valid-looking digest (the authentication gap, demonstrated rather than merely asserted) |

The real end-to-end path (two genuine `wafervision_demo` runs, encrypted,
aggregated, revealed, and compared against the true plaintext sum) is the
Quick Start above, not a unit test — it needs the C++ binaries built, the
same reason `wafervision_demo` and `fabcontrol_demo` are standalone
executables rather than something `scripts/run_tests.sh` runs.

## Known limitations

* **No GPU-Resident-Library backend.** Surveyed (read-only) and found to be
  kernel-level primitives one level below a usable encrypt/add/decrypt API —
  wiring them in means building that missing context layer, which is real
  scope on its own and is deferred rather than attempted here. See
  [ADR 0006](../../docs/DESIGN_DECISIONS/0006-openfhe-cpu-backend-for-fabcrypt.md).
* **One shared keypair per demo process.** `Facility` instances share a
  backend (and therefore a keypair) rather than each holding its own key
  with a joint/multiparty decryption step — this models one Evaluator
  trusted by all contributing facilities, not a threshold scheme. See
  "Key custody" in `docs/THREAT_MODEL.md`.
* **No authentication of ciphertext contents.** `digest_sha256` is
  integrity-only; a party able to overwrite `ciphertext.path` can
  substitute a different, equally valid-looking encrypted request. Stated
  precisely, and demonstrated by a test, in `docs/THREAT_MODEL.md`.
* **No consumer yet.** FabCrypt publishes real `analytics.encrypted_request`
  events; nothing downstream (a dashboard, FabControl) reads them yet.
