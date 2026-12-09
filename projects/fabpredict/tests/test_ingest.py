from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

import _pathfix  # noqa: F401
from fabpredict.ingest import extract_telemetry, read_fault_manifest, read_ndjson_events


def _telemetry_event(equipment_id: str, sim_time_s: float, sensors: dict) -> dict:
    return {
        "event_type": "equipment.telemetry",
        "equipment_id": equipment_id,
        "sim_time_s": sim_time_s,
        "payload": {"sensors": {k: {"value": v, "unit": "Pa"} for k, v in sensors.items()}},
    }


class ReadNdjsonEventsTest(unittest.TestCase):
    def test_round_trips_and_skips_blank_lines(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "log.ndjson"
            path.write_text('{"a": 1}\n\n{"a": 2}\n', encoding="utf-8")
            events = read_ndjson_events(path)
        self.assertEqual(events, [{"a": 1}, {"a": 2}])

    def test_malformed_line_is_a_hard_error(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "log.ndjson"
            path.write_text("{not json}\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                read_ndjson_events(path)


class ExtractTelemetryTest(unittest.TestCase):
    def test_only_telemetry_events_are_read_and_grouped_correctly(self) -> None:
        events = [
            _telemetry_event("ETCH-01", 0.0, {"chamber_pressure": 100.0}),
            {"event_type": "wafer.process_event", "sim_time_s": 0.5, "payload": {}},
            _telemetry_event("ETCH-01", 1.0, {"chamber_pressure": 110.0}),
            _telemetry_event("ETCH-02", 0.0, {"chamber_pressure": 50.0}),
        ]
        series = extract_telemetry(events)
        self.assertEqual(
            set(series), {("ETCH-01", "chamber_pressure"), ("ETCH-02", "chamber_pressure")}
        )
        etch01 = series[("ETCH-01", "chamber_pressure")]
        self.assertEqual(list(etch01.t), [0.0, 1.0])
        self.assertEqual(list(etch01.x), [100.0, 110.0])

    def test_out_of_order_events_are_sorted_by_time(self) -> None:
        events = [
            _telemetry_event("ETCH-01", 2.0, {"chamber_pressure": 2.0}),
            _telemetry_event("ETCH-01", 1.0, {"chamber_pressure": 1.0}),
        ]
        series = extract_telemetry(events)[("ETCH-01", "chamber_pressure")]
        self.assertEqual(list(series.t), [1.0, 2.0])
        self.assertEqual(list(series.x), [1.0, 2.0])


class ReadFaultManifestTest(unittest.TestCase):
    def test_ramp_fault_uses_its_own_ramp_as_the_active_window(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "manifest.json"
            path.write_text(
                json.dumps(
                    {
                        "summary": {
                            "fault_manifest": [
                                {
                                    "label": "x",
                                    "kind": "heater_degradation",
                                    "equipment_id": "ETCH-01",
                                    "start_s": 10.0,
                                    "ramp_s": 500.0,
                                }
                            ]
                        }
                    }
                ),
                encoding="utf-8",
            )
            specs = read_fault_manifest(path)
        self.assertEqual(len(specs), 1)
        self.assertEqual(specs[0].start_s, 10.0)
        self.assertEqual(specs[0].active_window_s, 500.0)

    def test_a_step_fault_with_no_ramp_gets_the_default_window(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "manifest.json"
            path.write_text(
                json.dumps(
                    {
                        "summary": {
                            "fault_manifest": [
                                {
                                    "label": "x",
                                    "kind": "robot_slowdown",
                                    "equipment_id": "ROBOT-01",
                                    "start_s": 1000.0,
                                }
                            ]
                        }
                    }
                ),
                encoding="utf-8",
            )
            specs = read_fault_manifest(path)
        self.assertEqual(specs[0].active_window_s, 300.0)


if __name__ == "__main__":
    unittest.main()
