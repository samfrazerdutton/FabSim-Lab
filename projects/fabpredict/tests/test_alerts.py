from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

import _pathfix  # noqa: F401
from fabpredict.alerts import EnvelopeWriter, MaintenanceAlertPayload, payload_for, write_ndjson
from fabpredict.detectors import Finding, SignalEvidence


def _finding() -> Finding:
    return Finding(
        detector="rolling_zscore",
        equipment_id="ETCH-01",
        sensor="chuck_temperature",
        sim_time_s=42.5,
        score=6.0,
        threshold=4.0,
        signals=(
            SignalEvidence(
                name="chuck_temperature", value=345.0, baseline=338.0, deviation_sigma=6.0
            ),
        ),
    )


class MaintenanceAlertPayloadTest(unittest.TestCase):
    def test_to_dict_carries_every_required_schema_field(self) -> None:
        payload = payload_for(_finding(), health_score=80.0, alert_index=0)
        d = payload.to_dict()
        for key in ("alert_id", "severity", "detector", "signals", "explanation", "health_score"):
            self.assertIn(key, d)
        self.assertIn(d["severity"], ("info", "warning", "critical"))

    def test_invalid_severity_is_rejected(self) -> None:
        bad = MaintenanceAlertPayload(
            alert_id="x",
            severity="urgent",
            detector="rolling_zscore",
            signals=({"name": "x", "value": 1.0},),
            explanation="x",
            health_score=50.0,
        )
        with self.assertRaises(ValueError):
            bad.to_dict()

    def test_health_score_out_of_range_is_rejected(self) -> None:
        bad = MaintenanceAlertPayload(
            alert_id="x",
            severity="info",
            detector="rolling_zscore",
            signals=({"name": "x", "value": 1.0},),
            explanation="x",
            health_score=150.0,
        )
        with self.assertRaises(ValueError):
            bad.to_dict()

    def test_no_signals_is_rejected(self) -> None:
        bad = MaintenanceAlertPayload(
            alert_id="x",
            severity="info",
            detector="rolling_zscore",
            signals=(),
            explanation="x",
            health_score=50.0,
        )
        with self.assertRaises(ValueError):
            bad.to_dict()

    def test_explanation_mentions_the_actual_deviation(self) -> None:
        payload = payload_for(_finding(), health_score=80.0, alert_index=0)
        self.assertIn("6.0 sigma", payload.explanation)


class EnvelopeWriterTest(unittest.TestCase):
    def test_sequence_increments_and_event_id_matches_the_schema_pattern(self) -> None:
        writer = EnvelopeWriter(facility_id="FAB-A", producer="fabpredict", run_seed=1)
        e0 = writer.envelope("ETCH-01", 1.0, {"x": 1})
        e1 = writer.envelope("ETCH-01", 2.0, {"x": 2})
        self.assertEqual(e0["sequence"], 0)
        self.assertEqual(e1["sequence"], 1)
        self.assertNotEqual(e0["event_id"], e1["event_id"])
        for env in (e0, e1):
            self.assertRegex(env["event_id"], r"^[0-9a-f]{32}$")
            self.assertEqual(env["producer"], "fabpredict")
            self.assertEqual(env["event_type"], "maintenance.alert")
            self.assertRegex(env["timestamp_utc"], r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{6}Z$")

    def test_same_seed_and_sequence_gives_the_same_event_id(self) -> None:
        a = EnvelopeWriter(facility_id="FAB-A", run_seed=99).envelope("ETCH-01", 0.0, {})
        b = EnvelopeWriter(facility_id="FAB-A", run_seed=99).envelope("ETCH-01", 0.0, {})
        self.assertEqual(a["event_id"], b["event_id"])

    def test_facility_level_event_omits_equipment_id(self) -> None:
        env = EnvelopeWriter(facility_id="FAB-A").envelope("", 0.0, {})
        self.assertNotIn("equipment_id", env)


class WriteNdjsonTest(unittest.TestCase):
    def test_writes_one_object_per_line(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "out.ndjson"
            write_ndjson(path, [{"a": 1}, {"a": 2}])
            lines = path.read_text(encoding="utf-8").splitlines()
        self.assertEqual(len(lines), 2)
        self.assertEqual([json.loads(line) for line in lines], [{"a": 1}, {"a": 2}])


if __name__ == "__main__":
    unittest.main()
