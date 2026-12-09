"""Tests for benchmark history and regression detection.

The regression math itself is tested against synthetic history (no
subprocess, no build needed) by pointing record_benchmark.HISTORY_PATH at a
temp file -- the same regressions() function the CLI and the API both call,
so this is the one place either needs to be tested. The live
POST /api/benchmarks/record route (which really runs scripts/run_tests.sh
and fabtwin_sim) is skipped when the C++ build is not present, the same
convention test_runs.py uses.
"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from fastapi.testclient import TestClient

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "scripts"))
from app.main import app
from app.runs import FABTWIN_SIM

import record_benchmark


def make_entry(wall_s: float, throughput: float, rss_kb: float) -> dict:
    return {
        "timestamp": "2026-01-01T00:00:00+00:00",
        "label": "synthetic",
        "git_commit": "deadbeef",
        "test_suite_wall_s": wall_s,
        "fabtwin_throughput_wph": throughput,
        "fabtwin_peak_rss_kb": rss_kb,
    }


class RegressionMathTests(unittest.TestCase):
    def test_no_regression_when_metrics_are_stable(self) -> None:
        history = [make_entry(4.0, 60.0, 4600.0) for _ in range(4)]
        self.assertEqual(record_benchmark.regressions(history[-1], history[:-1]), [])

    def test_slower_test_suite_is_flagged(self) -> None:
        prior = [make_entry(4.0, 60.0, 4600.0) for _ in range(3)]
        latest = make_entry(6.0, 60.0, 4600.0)  # +50%, well past the 20% threshold
        found = record_benchmark.regressions(latest, prior)
        self.assertEqual([r["metric"] for r in found], ["test_suite_wall_s"])

    def test_lower_throughput_is_flagged(self) -> None:
        prior = [make_entry(4.0, 60.0, 4600.0) for _ in range(3)]
        latest = make_entry(4.0, 40.0, 4600.0)  # -33%, past the 10% threshold
        found = record_benchmark.regressions(latest, prior)
        self.assertEqual([r["metric"] for r in found], ["fabtwin_throughput_wph"])

    def test_higher_memory_is_flagged(self) -> None:
        prior = [make_entry(4.0, 60.0, 4600.0) for _ in range(3)]
        latest = make_entry(4.0, 60.0, 9200.0)  # +100%, past the 20% threshold
        found = record_benchmark.regressions(latest, prior)
        self.assertEqual([r["metric"] for r in found], ["fabtwin_peak_rss_kb"])

    def test_small_noise_does_not_false_positive(self) -> None:
        prior = [make_entry(4.0, 60.0, 4600.0) for _ in range(3)]
        latest = make_entry(4.1, 59.0, 4650.0)  # a few percent each way
        self.assertEqual(record_benchmark.regressions(latest, prior), [])

    def test_fewer_than_three_prior_entries_never_flags(self) -> None:
        prior = [make_entry(4.0, 60.0, 4600.0)]
        latest = make_entry(100.0, 1.0, 999999.0)  # wildly worse, but no baseline yet
        self.assertEqual(record_benchmark.regressions(latest, prior), [])


class BenchmarkHistoryApiTests(unittest.TestCase):
    def setUp(self) -> None:
        self.client = TestClient(app)
        self._tmpdir = tempfile.TemporaryDirectory(prefix="fabsim-bench-test-")
        self._patch = patch.object(
            record_benchmark, "HISTORY_PATH", Path(self._tmpdir.name) / "history.jsonl"
        )
        self._patch.start()

    def tearDown(self) -> None:
        self._patch.stop()
        self._tmpdir.cleanup()

    def test_empty_history_reports_no_regressions(self) -> None:
        response = self.client.get("/api/benchmarks")
        self.assertEqual(response.status_code, 200)
        self.assertEqual(response.json(), {"history": [], "regressions": []})

    def test_history_with_a_real_regression_is_reported_through_the_api(self) -> None:
        path = record_benchmark.HISTORY_PATH
        path.parent.mkdir(parents=True, exist_ok=True)
        entries = [make_entry(4.0, 60.0, 4600.0) for _ in range(3)] + [
            make_entry(8.0, 60.0, 4600.0)
        ]
        with path.open("w", encoding="utf-8") as f:
            for e in entries:
                f.write(json.dumps(e) + "\n")

        response = self.client.get("/api/benchmarks")
        self.assertEqual(response.status_code, 200)
        body = response.json()
        self.assertEqual(len(body["history"]), 4)
        self.assertEqual([r["metric"] for r in body["regressions"]], ["test_suite_wall_s"])


@unittest.skipUnless(FABTWIN_SIM.exists(), "build/bin/fabtwin_sim not built; run scripts/build.sh")
class RealBenchmarkRecordingTests(unittest.TestCase):
    """POST /api/benchmarks/record shells out to scripts/record_benchmark.py
    as a real subprocess, so patching record_benchmark.HISTORY_PATH in this
    test process (as the other test classes do) would have no effect on it
    -- a child process does not see an in-process monkeypatch. Instead this
    saves and restores the real (gitignored) history file around the test."""

    def setUp(self) -> None:
        self.client = TestClient(app)
        self._real_path: Path = record_benchmark.HISTORY_PATH
        self._original_content = (
            self._real_path.read_text(encoding="utf-8") if self._real_path.exists() else None
        )

    def tearDown(self) -> None:
        if self._original_content is None:
            self._real_path.unlink(missing_ok=True)
        else:
            self._real_path.write_text(self._original_content, encoding="utf-8")

    def test_record_endpoint_measures_for_real_and_appends_history(self) -> None:
        before = 0 if self._original_content is None else len(self._original_content.splitlines())
        response = self.client.post("/api/benchmarks/record", json={"label": "unit-test"})
        self.assertEqual(response.status_code, 200)
        body = response.json()
        self.assertEqual(len(body["history"]), before + 1)
        entry = body["history"][-1]
        self.assertEqual(entry["label"], "unit-test")
        self.assertGreater(entry["test_suite_wall_s"], 0.0)
        self.assertGreater(entry["fabtwin_throughput_wph"], 0.0)
        self.assertGreater(entry["fabtwin_peak_rss_kb"], 0.0)


if __name__ == "__main__":
    unittest.main()
