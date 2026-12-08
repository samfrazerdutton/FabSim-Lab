# 0003 — Newline-delimited JSON is the inter-project transport

* Status: accepted
* Date: 2026-12-08

## Context

Five applications have to exchange telemetry, state changes, inspection results
and alerts. The obvious industrial answers are a message broker (MQTT, Kafka,
ZeroMQ) or a binary schema (Protobuf, FlatBuffers, Cap'n Proto).

The constraints that dominate here:

* A reviewer must be able to clone the repository and run the end-to-end demo
  without starting a service or provisioning a broker.
* The same byte stream has to serve four roles: live transport, durable run
  log, replay input, and the history source the dashboard reads.
* A reviewer must be able to *read* the data. "Trust me, the protobuf contains
  plausible etch telemetry" is not a demonstration.

## Decision

One JSON object per line, UTF-8, LF-terminated — NDJSON. The envelope and its
payloads are specified by JSON Schema under `shared/schemas/v1/`, which is the
source of truth for the C++ and the Python implementations both, with a
conformance test validating events the code actually emits.

In-process fan-out (`fabsim::EventBus`) delivers the same `Envelope` objects to
subscribers without serializing, so the integrated demo runs in one process
with no transport overhead. The file sink runs alongside it, so the run is
fully recorded at the same time.

## Consequences

* `head`, `grep`, `wc -l`, `jq` and `python -m json.tool` all work on a run
  log. Diffing two runs is `diff`, which is what makes the determinism
  guarantee testable rather than aspirational.
* A truncated log loses at most its last line, and `NdjsonFileReader` reports
  the failing line number instead of silently stopping short.
* JSON is larger and slower than a binary encoding. The simulation is not
  serialization-bound; where that is measured it is recorded in
  `docs/BENCHMARKS.md` rather than asserted here.
* Cross-process and cross-machine transport is not provided. The dashboard
  backend reads the log file and the live in-process bus, and needs no broker
  for either. If genuine multi-host operation became a requirement, the
  `EventSink` interface is the seam a broker plugs into — no schema change.
* Subscriber callbacks run on the publishing thread under the bus lock. That
  keeps ordering trivially correct and avoids a queueing layer, at the cost of
  a rule consumers must respect: a callback must be short and must not publish
  back into the same bus. The rule is documented at the declaration and the
  bus counts (rather than hides) a subscriber that throws.

## Revisit if

Telemetry rates rise far enough that serialization shows up in a profile, or a
genuine multi-process deployment is needed. Both are served by adding a sink,
not by changing the schema.
