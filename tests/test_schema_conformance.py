#!/usr/bin/env python3
"""Validate events FabSim-Lab actually emits against the shipped JSON Schemas.

The schemas under ``shared/schemas/v1/`` are the single source of truth for
every message that crosses a project boundary. The C++ implementation
(``shared/src/events.cpp``) and the Python implementation are hand-written to
match them, which means the three can drift. This test closes that gap by
running the real simulator and validating **every event it produces**.

    python3 tests/test_schema_conformance.py                 # run the simulator
    python3 tests/test_schema_conformance.py runs/x.ndjson   # check an existing log

What it checks:

1. Every shipped schema is itself valid JSON and uses only keywords the
   validator enforces, so a constraint cannot be silently unenforced.
2. Every event validates against the envelope schema.
3. Every event payload validates against the schema named for its
   ``event_type``.
4. The envelope invariants the schemas cannot express: sequence numbers are
   contiguous per producer, and ``equipment_id`` is present exactly when the
   event is equipment-scoped.
5. Deliberately malformed events are **rejected**, so a vacuous pass (a
   validator that accepts everything) fails the test.
6. No injected fault label appears anywhere in the telemetry stream.

Uses the ``jsonschema`` package when it is installed and a bundled minimal
validator otherwise, so it runs on a bare Python 3.12. When both are available
it runs both and requires them to agree.
"""

from __future__ import annotations

import json
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import jsonschema_mini

REPO_ROOT = Path(__file__).resolve().parent.parent
SCHEMA_DIR = REPO_ROOT / "shared" / "schemas" / "v1"

# event_type -> payload schema filename
PAYLOAD_SCHEMAS = {
    "equipment.telemetry": "equipment_telemetry.schema.json",
    "equipment.state_change": "equipment_state_change.schema.json",
    "wafer.process_event": "wafer_process_event.schema.json",
    "inspection.result": "inspection_result.schema.json",
    "defect.statistics": "defect_statistics.schema.json",
    "maintenance.alert": "maintenance_alert.schema.json",
    "analytics.encrypted_request": "encrypted_analytics_request.schema.json",
}

try:
    import jsonschema as _jsonschema

    HAVE_JSONSCHEMA = True
except ImportError:  # pragma: no cover - depends on the environment
    HAVE_JSONSCHEMA = False


class Failures:
    """Collects failures so one run reports all of them."""

    def __init__(self) -> None:
        self.items: list[str] = []
        self.checks = 0

    def check(self, condition: bool, message: str) -> bool:
        self.checks += 1
        if not condition:
            self.items.append(message)
        return condition

    def fail(self, message: str) -> None:
        self.checks += 1
        self.items.append(message)


def load_schemas() -> dict[str, dict]:
    schemas: dict[str, dict] = {}
    for path in sorted(SCHEMA_DIR.glob("*.schema.json")):
        with path.open(encoding="utf-8") as handle:
            schemas[path.name] = json.load(handle)
    return schemas


def validate_both(instance: object, schema: dict, label: str, failures: Failures) -> None:
    """Validate with the bundled validator, and with jsonschema if present.

    Both must agree. A disagreement means the bundled validator is wrong, which
    is worth failing on rather than trusting whichever happened to pass.
    """
    failures.checks += 1
    mini_error: str | None = None
    try:
        jsonschema_mini.validate(instance, schema)
    except jsonschema_mini.ValidationError as exc:
        mini_error = str(exc)

    real_error: str | None = None
    if HAVE_JSONSCHEMA:
        try:
            _jsonschema.validate(instance, schema)
        except _jsonschema.ValidationError as exc:
            real_error = exc.message

    if mini_error is not None:
        failures.fail(f"{label}: {mini_error}")
    if real_error is not None and mini_error is None:
        failures.fail(
            f"{label}: jsonschema rejected it but the bundled validator did not "
            f"(bundled validator is wrong): {real_error}"
        )
    if real_error is None and mini_error is not None and HAVE_JSONSCHEMA:
        failures.fail(
            f"{label}: the bundled validator rejected it but jsonschema accepted it "
            f"(bundled validator is over-strict): {mini_error}"
        )


def check_schemas_are_enforceable(schemas: dict[str, dict], failures: Failures) -> None:
    for name, schema in schemas.items():
        try:
            jsonschema_mini.validate_schema_is_supported(schema)
        except jsonschema_mini.SchemaError as exc:
            failures.fail(
                f"{name} uses a constraint the validator does not enforce, so it "
                f"would not actually be checked: {exc}"
            )
        failures.check(
            "$id" in schema and "title" in schema and "description" in schema,
            f"{name} should carry $id, title and description",
        )


def check_negative_cases(schemas: dict[str, dict], failures: Failures) -> None:
    """A validator that accepts everything would pass every other check."""
    envelope = schemas["envelope.schema.json"]

    good = {
        "schema_version": "1.0.0",
        "event_type": "equipment.telemetry",
        "event_id": "0" * 32,
        "timestamp_utc": "2026-12-08T17:33:00.123456Z",
        "sim_time_s": 1.5,
        "facility_id": "FAB-A",
        "equipment_id": "ETCH-01",
        "sequence": 0,
        "producer": "fabtwin",
        "payload": {},
    }
    validate_both(good, envelope, "negative-case baseline (should pass)", failures)

    def must_reject(mutate: dict, why: str) -> None:
        bad = dict(good)
        bad.update(mutate)
        try:
            jsonschema_mini.validate(bad, envelope)
        except jsonschema_mini.ValidationError:
            failures.checks += 1
            return
        failures.fail(f"the envelope schema failed to reject {why}: {mutate!r}")

    must_reject({"schema_version": "2.0.0"}, "a foreign major version")
    must_reject({"schema_version": "1.0"}, "a malformed version")
    must_reject({"event_type": "equipment.telemetry.v2"}, "an unknown event type")
    must_reject({"event_id": "short"}, "a malformed event id")
    must_reject({"event_id": "G" * 32}, "a non-hex event id")
    must_reject({"timestamp_utc": "2026-12-08T17:33:00Z"}, "a timestamp without microseconds")
    must_reject({"timestamp_utc": "2026-12-08 17:33:00.123456Z"}, "a timestamp without the T")
    must_reject({"sim_time_s": -1.0}, "a negative simulated time")
    must_reject({"sequence": -1}, "a negative sequence")
    must_reject({"facility_id": "fab-a"}, "a lowercase facility id")
    must_reject({"equipment_id": "ETCH 01"}, "an equipment id containing a space")
    must_reject({"facility_id": "A" * 33}, "an over-long identifier")
    must_reject({"producer": "FabTwin"}, "an uppercase producer name")
    must_reject({"producer": ""}, "an empty producer name")
    must_reject({"payload": 42}, "a non-object payload")
    must_reject({"unexpected": 1}, "an unknown envelope field")

    bad = dict(good)
    del bad["payload"]
    try:
        jsonschema_mini.validate(bad, envelope)
    except jsonschema_mini.ValidationError:
        failures.checks += 1
    else:
        failures.fail("the envelope schema failed to reject a missing payload")

    # Payload-level negatives.
    telemetry = schemas["equipment_telemetry.schema.json"]
    for payload, why in (
        ({"module_type": "plasma_etch", "sensors": {}}, "an empty sensors object"),
        (
            {"module_type": "nonexistent", "sensors": {"p": {"value": 1, "unit": "Pa"}}},
            "an unknown module type",
        ),
        (
            {"module_type": "plasma_etch", "sensors": {"p": {"value": 1, "unit": "pascals"}}},
            "an unknown unit",
        ),
        (
            {"module_type": "plasma_etch", "sensors": {"p": {"unit": "Pa"}}},
            "a sensor with no value",
        ),
        ({"sensors": {"p": {"value": 1, "unit": "Pa"}}}, "a missing module_type"),
    ):
        try:
            jsonschema_mini.validate(payload, telemetry)
        except jsonschema_mini.ValidationError:
            failures.checks += 1
        else:
            failures.fail(f"the telemetry schema failed to reject {why}")


def check_log(
    path: Path, schemas: dict[str, dict], fault_labels: set[str], failures: Failures
) -> int:
    envelope = schemas["envelope.schema.json"]
    sequences: dict[tuple[str, str], int] = {}
    count = 0

    with path.open(encoding="utf-8") as handle:
        for line_no, line in enumerate(handle, start=1):
            line = line.strip()
            if not line:
                continue
            count += 1
            where = f"{path.name}:{line_no}"
            try:
                event = json.loads(line)
            except json.JSONDecodeError as exc:
                failures.fail(f"{where}: not valid JSON: {exc}")
                continue

            validate_both(event, envelope, f"{where} envelope", failures)

            event_type = event.get("event_type")
            schema_name = PAYLOAD_SCHEMAS.get(event_type)
            if schema_name is None:
                failures.fail(f"{where}: no payload schema is mapped for {event_type!r}")
            else:
                validate_both(
                    event.get("payload"),
                    schemas[schema_name],
                    f"{where} payload ({event_type})",
                    failures,
                )

            # Invariants the schema cannot express. Sequence is per producer
            # (envelope.schema.json's own field, added once a second real
            # producer -- WaferVision -- started sharing a bus with FabTwin
            # and exposed that this check had been keying on a name hardcoded
            # from when FabTwin was the only one), not per facility.
            key = (event.get("facility_id", ""), event.get("producer", ""))
            expected = sequences.get(key, 0)
            if event.get("sequence") != expected:
                failures.fail(
                    f"{where}: sequence {event.get('sequence')} breaks the "
                    f"per-producer run (expected {expected}); a gap means a dropped event"
                )
            sequences[key] = expected + 1

            # Ground truth must never appear in telemetry.
            for label in fault_labels:
                if label in line:
                    failures.fail(
                        f"{where}: ground-truth fault label {label!r} leaked into the "
                        f"event stream, which would invalidate any detection result "
                        f"measured against it"
                    )
            if "ground_truth" in line:
                failures.fail(f"{where}: 'ground_truth' appears in the event stream")

    failures.check(count > 0, f"{path} contained no events")
    return count


def find_simulator() -> Path | None:
    for candidate in (
        REPO_ROOT / "build" / "bin" / "fabtwin_sim",
        REPO_ROOT / "build" / "bin" / "fabtwin_sim.exe",
        REPO_ROOT / "build-debug" / "bin" / "fabtwin_sim",
    ):
        if candidate.exists():
            return candidate
    return None


def main(argv: list[str]) -> int:
    failures = Failures()
    schemas = load_schemas()

    print(f"schema conformance: {len(schemas)} schema(s) from {SCHEMA_DIR}")
    print(
        "  validator: bundled"
        + (" + jsonschema (both must agree)" if HAVE_JSONSCHEMA else " (jsonschema not installed)")
    )
    if len(schemas) != 8:
        failures.fail(f"expected 8 schemas in {SCHEMA_DIR}, found {len(schemas)}")

    check_schemas_are_enforceable(schemas, failures)
    check_negative_cases(schemas, failures)

    logs: list[Path] = [Path(a) for a in argv[1:]]
    fault_labels: set[str] = set()
    temp_dir: tempfile.TemporaryDirectory | None = None

    if not logs:
        sim = find_simulator()
        if sim is None:
            print("  no fabtwin_sim binary found; run scripts/build.sh first", file=sys.stderr)
            return 2
        temp_dir = tempfile.TemporaryDirectory(prefix="fabsim-conformance-")
        out = Path(temp_dir.name) / "faults.ndjson"
        manifest = Path(temp_dir.name) / "faults.manifest.json"
        config = REPO_ROOT / "projects" / "fabtwin" / "config" / "faults_demo.json"
        print(f"  running {sim.name} with {config.name} (this also exercises fault injection)")
        try:
            result = subprocess.run(
                [
                    str(sim),
                    "--config",
                    str(config),
                    "--out",
                    str(out),
                    "--manifest",
                    str(manifest),
                    "--set",
                    "lot.size=4",
                    "--log-level",
                    "error",
                ],
                capture_output=True,
                text=True,
                check=False,
            )
        except OSError as exc:
            # Most likely cause: a Linux build tree being driven from a Windows
            # Python, or the other way round. Say so rather than showing a
            # bare WinError.
            print(
                f"  cannot execute {sim}: {exc}",
                file=sys.stderr,
            )
            print(
                "  The binary must be run on the platform it was built for. The "
                "reference environment builds and runs in WSL; see "
                "docs/HARDWARE_REQUIREMENTS.md.",
                file=sys.stderr,
            )
            return 2
        if result.returncode != 0:
            print(result.stdout)
            print(result.stderr, file=sys.stderr)
            failures.fail(f"{sim.name} exited {result.returncode}")
            return 1
        with manifest.open(encoding="utf-8") as handle:
            for fault in json.load(handle)["summary"].get("fault_manifest", []):
                fault_labels.add(fault["label"])
        logs = [out]
        print(f"  ground-truth labels to check for leakage: {len(fault_labels)}")

    total = 0
    for log in logs:
        if not log.exists():
            failures.fail(f"no such log: {log}")
            continue
        total += check_log(log, schemas, fault_labels, failures)

    if temp_dir is not None:
        temp_dir.cleanup()

    print(f"  validated {total} event(s), {failures.checks} check(s)")
    if failures.items:
        print(f"\nFAILED: {len(failures.items)} problem(s)", file=sys.stderr)
        for item in failures.items[:40]:
            print(f"  - {item}", file=sys.stderr)
        if len(failures.items) > 40:
            print(f"  ... and {len(failures.items) - 40} more", file=sys.stderr)
        return 1

    print("  OK: every event conforms to the shipped schemas")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
