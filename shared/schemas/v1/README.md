# FabSim-Lab Event Schemas, version 1

These JSON Schema documents are the **single source of truth** for every message
that crosses a project boundary in FabSim-Lab. The C++ implementation
(`shared/telemetry/include/fabsim/events.hpp`) and the Python implementation
(`shared/telemetry/python/fabsim_schema/`) are hand-written to match them, and a
conformance test (`tests/test_schema_conformance.py`) validates real emitted
events against these files so the three cannot silently drift.

## Versioning rules

* `schema_version` is semantic: `MAJOR.MINOR.PATCH`.
* A **patch** bump is documentation or constraint tightening that no valid
  producer notices.
* A **minor** bump adds optional fields. Consumers written against an earlier
  minor version of the same major must keep working.
  (1.1.0 is the one deliberate exception: it added `producer` as *required*,
  not optional, because every current producer in this repository was
  updated in the same change to set it -- nothing that exists today breaks.
  A schema with no external consumers yet can afford this once; it is not a
  precedent for doing it again.)
* A **major** bump is a breaking change and lands in a new directory
  (`shared/schemas/v2/`). `v1` stays on disk and keeps being validated.
* Consumers must reject an envelope whose `schema_version` major does not match
  one they implement, rather than guessing.

## Envelope

Every message is an *envelope* with a typed `payload`. Common fields
(`facility_id`, `equipment_id`, `timestamp_utc`, `sequence`) live on the
envelope so a consumer can route, order and filter a stream without
understanding the payload type.

Timestamps are RFC 3339 / ISO 8601 UTC with microsecond precision and a literal
`Z` suffix, e.g. `2026-12-08T17:33:00.123456Z`. Simulated time is reported
separately as `sim_time_s` (seconds since the start of the simulation run) so
that accelerated or replayed runs stay interpretable.

## Files

| File | `event_type` | Producer | Consumers |
|---|---|---|---|
| `envelope.schema.json` | — | all | all |
| `equipment_telemetry.schema.json` | `equipment.telemetry` | FabTwin | FabPredict, dashboard |
| `equipment_state_change.schema.json` | `equipment.state_change` | FabControl | FabTwin, FabPredict, dashboard |
| `wafer_process_event.schema.json` | `wafer.process_event` | FabTwin | WaferVision, dashboard |
| `inspection_result.schema.json` | `inspection.result` | WaferVision | FabTwin, FabPredict, dashboard |
| `defect_statistics.schema.json` | `defect.statistics` | WaferVision | FabCrypt, dashboard |
| `maintenance_alert.schema.json` | `maintenance.alert` | FabPredict | FabControl, dashboard |
| `encrypted_analytics_request.schema.json` | `analytics.encrypted_request` | FabCrypt (`Facility`) | FabCrypt (`Aggregator`) |
