# FabCrypt threat model

"We used homomorphic encryption" is not, by itself, a privacy guarantee.
This document states precisely what this pipeline hides, what it leaves in
the clear, and what it does not attempt to protect against. Every claim
below is checked by `tests/test_threat_model.cpp`, not just asserted here —
if that file and this one ever disagree, the code is right and this file is
stale.

## The actors

* **Facility** (`fabcrypt::Facility`) — encrypts its own `defect.statistics`
  metrics under CKKS and builds an `encrypted_analytics_request` payload.
  Holds no secret key other than its own.
* **Aggregator** (`fabcrypt::Aggregator`) — sums ciphertexts from multiple
  facilities for one `request_id`. Never calls `decrypt()` — not "is
  trusted not to," but structurally cannot: `Aggregator` never receives a
  secret key.
* **Evaluator** (`fabcrypt::Evaluator`) — the only role in this codebase
  that calls `decrypt()`. Holds the secret key for the scheme in use.

In the real deployment this models, Facility and Evaluator are different
organizations (separate fabs), and Aggregator is a third party — a shared
analytics service — that none of the facilities necessarily trust with
their individual numbers, but all agree to trust with the arithmetic.

## What ciphertext encryption actually hides

The per-metric *values* a facility contributes (`defects_per_wafer`,
`pass_rate`, etc., as a packed CKKS plaintext) are hidden from anyone
without the Evaluator's secret key — specifically, from the Aggregator,
from anyone who can read the published NDJSON event log, and from any other
facility contributing to the same aggregate. `Aggregator::aggregate()`
computes the cross-facility sum entirely on ciphertexts; the Evaluator sees
only that final sum, never an individual facility's contribution.

This is genuine CKKS, not a plaintext stand-in labelled as one:
`OpenfheBackend` is real OpenFHE 1.5.1, decrypt-of-encrypt recovers the
original value only to within CKKS's own approximation error (measured, not
asserted to be zero — see `projects/fabcrypt/README.md`), and
`test_backend.cpp`'s
`openfhe_serialized_ciphertext_does_not_contain_the_raw_plaintext_bytes`
confirms the serialized bytes do not contain the plaintext double in the
clear. (`ReferenceBackend` is the deliberate counter-example: its
"ciphertext" bytes *are* the plaintext, verifiably, by design, so it can
never be mistaken for the real backend — see
[ADR 0006](../../../docs/DESIGN_DECISIONS/0006-openfhe-cpu-backend-for-fabcrypt.md).)

## What stays public, by construction

Every field below is required or present in
`encrypted_analytics_request.schema.json` outside the `ciphertext.data` /
`ciphertext.path` bytes, and is readable by anyone who can see the request —
the Aggregator, and anyone with access to the event log:

* **`metric_names`** — which metrics are in the vector, and their order.
  The schema's own description says so explicitly: "the values are
  encrypted; the names are not."
* **`slot_count`** — how many metrics, i.e. the length of the vector.
* **`weight`**, when present — the public multiplier (e.g. a wafer count)
  applied before summing. The schema requires this: the Aggregator must
  know the weight to compute a weighted sum, so it cannot be hidden from
  it. `test_threat_model.cpp`'s `public_metadata_is_readable_without_the_secret_key`
  confirms a request's weight, metric names and slot count are readable
  straight off the JSON payload with no key of any kind.
* **`scheme`** — the CKKS scheme name, backend label, ring dimension,
  scaling bits, and multiplicative depth. These describe the cryptographic
  parameters, not the data.
* **`request_id`** — which aggregate a contribution belongs to, and
  therefore which facilities are contributing to the same computation
  together (though not, from this alone, which facility is which — see
  below).
* **The number of contributing facilities**, and (if routing metadata such
  as `facility_id` on the envelope is visible, which it is in this
  project's NDJSON log) **which facility sent which request** — FabCrypt
  does not hide the *existence* or *origin* of a contribution, only its
  encrypted value.

A system designed to hide any of the above (e.g. the metric set itself, or
which facilities are participating) would need a different construction —
this one does not attempt it, and the schema is explicit that it does not.

## What CKKS, as used here, does NOT provide

* **Sender authentication.** `digest_sha256` is an integrity check — it
  detects *accidental* corruption of a ciphertext in transit or at rest
  (`test_threat_model.cpp`'s
  `the_digest_is_integrity_only_and_detects_accidental_corruption` confirms
  a flipped byte changes the digest) — and nothing more. It does **not**
  stop a party able to write to `ciphertext.path` from substituting an
  entirely different, validly-encrypted ciphertext — encrypting a lie
  instead of real defect data — and publishing a fresh, internally
  consistent digest over it.
  `a_substituted_ciphertext_gets_its_own_valid_looking_digest` demonstrates
  exactly this: two different plaintexts produce two different ciphertexts,
  each with its own self-consistent digest, and nothing in this codebase or
  schema distinguishes "the honest ciphertext" from "a different, equally
  well-formed ciphertext substituted in its place." A real deployment
  needing this property would need a digital signature over the ciphertext
  from a key the Aggregator can verify but not forge — out of scope here.
* **Protection against a malicious (not merely honest-but-curious)
  facility.** Nothing here proves a facility's encrypted value corresponds
  to its real measured defect statistics rather than a fabricated one. CKKS
  protects the *confidentiality* of a value in transit and during
  aggregation; it says nothing about whether that value was *true* when
  encrypted.
* **Protection against a compromised or colluding Evaluator.** The
  Evaluator holds the secret key by design — it is the role that is
  *supposed* to see the final decrypted aggregate. If the Evaluator role is
  compromised, or colludes with the Aggregator to decrypt an individual
  facility's un-aggregated ciphertext (nothing in `CkksBackend` prevents
  calling `decrypt()` on any ciphertext the Evaluator can obtain, only
  `Aggregator` itself is structured never to), per-facility confidentiality
  is lost. This is the "honest-but-curious" threat model's explicit
  boundary: it analyzes what an Aggregator that follows the protocol but
  tries to learn more than it should can see, not what a key-holder who
  actively misuses their role can see.
* **Circuit privacy or side-channel resistance.** No claim is made about
  what an Aggregator could infer from *timing*, *ciphertext size*, *which
  requests arrive together*, or other side channels of running the
  aggregation — only about the arithmetic result itself.
* **Any guarantee once the vector is decrypted.** The Evaluator sees the
  final plaintext aggregate in full; nothing differentially-private or
  otherwise noise-adding is applied to that result. A single facility's
  value can, in principle, sometimes be inferred from an aggregate of very
  few contributors (e.g. two facilities, one with a known value) — this is
  a property of summation aggregates generally, not specific to this
  implementation, and is not mitigated here.

## Key custody

`OpenfheBackend` generates one keypair per instance and keeps the secret
key only in that instance's own `Impl` (never serialized, never logged).
`Facility` instances are constructed with a reference to a shared backend
so that multiple simulated facilities in one demo process share one keypair
— this models **one Evaluator trusted by all contributing facilities**, not
a multi-key or threshold scheme. A deployment needing per-facility keys
with a joint decryption step (so no single party, including the Evaluator,
can decrypt alone) would need OpenFHE's multiparty extension, which this
project does not use.

## Summary

This pipeline gives real confidentiality for the *values* a facility
contributes to a cross-facility sum, against an Aggregator that follows the
protocol honestly but might otherwise have been curious about the
individual numbers. It gives no authentication, no protection against a
dishonest contributor, no protection against a compromised Evaluator, and
no output privacy once the aggregate is revealed. Anyone relying on this
for a stronger guarantee than "the Aggregator cannot read individual
facility values" is relying on something this project does not provide.
