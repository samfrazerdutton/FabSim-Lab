"""Tests for the run-management REST routes.

Validation tests (bad config name, unknown config, bad override path) need
no build at all -- they fail before ever touching build/bin/fabtwin_sim.
The happy-path test (starting and completing a real run) is skipped when
that binary is not built, the same convention FabPredict's own tests use
for not needing the C++ build -- see projects/fabpredict/README.md.
"""

from __future__ import annotations

import shutil
import time
import unittest

from app.main import app
from app.runs import FABTWIN_SIM, RUNS_DIR
from fastapi.testclient import TestClient


class RunValidationTests(unittest.TestCase):
    def setUp(self) -> None:
        self.client = TestClient(app)

    def test_list_configs_returns_real_shipped_configs(self) -> None:
        response = self.client.get("/api/configs")
        self.assertEqual(response.status_code, 200)
        names = {c["name"] for c in response.json()}
        self.assertIn("smoke.json", names)
        self.assertIn("two_chamber_etch.json", names)

    def test_path_traversal_config_name_rejected(self) -> None:
        response = self.client.post("/api/runs", json={"config": "../../../etc/passwd"})
        self.assertEqual(response.status_code, 400)

    def test_unknown_config_rejected(self) -> None:
        response = self.client.post("/api/runs", json={"config": "nonexistent.json"})
        self.assertEqual(response.status_code, 400)

    def test_malformed_override_path_rejected(self) -> None:
        response = self.client.post(
            "/api/runs", json={"config": "smoke.json", "overrides": {"bad; rm -rf": "1"}}
        )
        self.assertEqual(response.status_code, 400)

    def test_unknown_run_id_returns_404(self) -> None:
        response = self.client.get("/api/runs/does-not-exist")
        self.assertEqual(response.status_code, 404)

    def test_health_reports_whether_fabtwin_sim_is_built(self) -> None:
        response = self.client.get("/api/health")
        self.assertEqual(response.status_code, 200)
        self.assertEqual(response.json()["fabtwin_sim_built"], FABTWIN_SIM.exists())


@unittest.skipUnless(FABTWIN_SIM.exists(), "build/bin/fabtwin_sim not built; run scripts/build.sh")
class RealRunTests(unittest.TestCase):
    def setUp(self) -> None:
        self.client = TestClient(app)
        self._created_run_dirs: list[str] = []

    def tearDown(self) -> None:
        for run_id in self._created_run_dirs:
            shutil.rmtree(RUNS_DIR / run_id, ignore_errors=True)

    def test_starting_a_run_completes_and_reports_a_real_summary(self) -> None:
        start = self.client.post("/api/runs", json={"config": "smoke.json", "overrides": {}})
        self.assertEqual(start.status_code, 200)
        run_id = start.json()["run_id"]
        self._created_run_dirs.append(run_id)

        deadline = time.monotonic() + 15.0
        status = start.json()
        while status["state"] == "running" and time.monotonic() < deadline:
            time.sleep(0.1)
            status = self.client.get(f"/api/runs/{run_id}").json()

        self.assertEqual(status["state"], "completed")
        self.assertEqual(status["exit_code"], 0)
        # smoke.json's own lot size (checked, not assumed) determines this.
        self.assertGreater(status["summary"]["wafers_completed"], 0)

        listed = self.client.get("/api/runs").json()
        self.assertIn(run_id, [r["run_id"] for r in listed])


if __name__ == "__main__":
    unittest.main()
