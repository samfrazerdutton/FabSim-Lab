from __future__ import annotations

import unittest

import numpy as np

import _pathfix  # noqa: F401
from fabpredict.ingest import TelemetrySeries
from fabpredict.multivariate import IsolationForestDetector, MultivariateResidualDetector


def _series(equipment_id: str, name: str, x: np.ndarray, dt: float = 1.0) -> TelemetrySeries:
    t = np.arange(len(x), dtype=np.float64) * dt
    return TelemetrySeries(equipment_id, name, "unit", t, x)


class MultivariateResidualDetectorTest(unittest.TestCase):
    def test_a_signal_that_stays_in_step_with_its_correlates_fires_nothing(self) -> None:
        rng = np.random.default_rng(5)
        n = 300
        rotor_speed = 20000.0 + rng.normal(0.0, 50.0, n)
        motor_current = 0.8 + rng.normal(0.0, 0.01, n)
        # Perfectly linear in its predictors, plus tiny noise -- never leaves step.
        vibration = 0.3 + 0.00002 * rotor_speed + 0.05 * motor_current + rng.normal(0.0, 0.01, n)

        series = {
            "pump_vibration_rms": _series("ETCH-01", "pump_vibration_rms", vibration),
            "pump_rotor_speed": _series("ETCH-01", "pump_rotor_speed", rotor_speed),
            "pump_motor_current": _series("ETCH-01", "pump_motor_current", motor_current),
        }
        findings = MultivariateResidualDetector().scan("ETCH-01", series)
        self.assertEqual(findings, [])

    def test_vibration_decoupling_from_its_correlates_is_detected(self) -> None:
        rng = np.random.default_rng(5)
        n = 300
        rotor_speed = 20000.0 + rng.normal(0.0, 50.0, n)
        motor_current = 0.8 + rng.normal(0.0, 0.01, n)
        vibration = 0.3 + 0.00002 * rotor_speed + 0.05 * motor_current + rng.normal(0.0, 0.01, n)
        # After the baseline window, vibration climbs independently of
        # rotor speed and current -- exactly what a worn bearing does.
        vibration[150:] += np.linspace(0.0, 2.0, n - 150)

        series = {
            "pump_vibration_rms": _series("ETCH-01", "pump_vibration_rms", vibration),
            "pump_rotor_speed": _series("ETCH-01", "pump_rotor_speed", rotor_speed),
            "pump_motor_current": _series("ETCH-01", "pump_motor_current", motor_current),
        }
        findings = MultivariateResidualDetector(baseline_fraction=0.3).scan("ETCH-01", series)
        self.assertGreater(len(findings), 0)

    def test_missing_a_required_signal_returns_no_findings_rather_than_raising(self) -> None:
        series = {
            "pump_vibration_rms": _series("ETCH-01", "pump_vibration_rms", np.ones(50)),
        }
        self.assertEqual(MultivariateResidualDetector().scan("ETCH-01", series), [])


class IsolationForestDetectorTest(unittest.TestCase):
    def test_a_late_joint_outlier_across_two_correlated_signals_is_detected(self) -> None:
        rng = np.random.default_rng(9)
        n = 200
        a = rng.normal(0.0, 1.0, n)
        b = rng.normal(0.0, 1.0, n)
        a[180:185] += 30.0
        b[180:185] += 30.0

        series = {
            "sig_a": _series("ETCH-01", "sig_a", a),
            "sig_b": _series("ETCH-01", "sig_b", b),
        }
        findings = IsolationForestDetector(baseline_fraction=0.5).scan("ETCH-01", series)
        self.assertGreater(len(findings), 0)
        self.assertTrue(any(170.0 <= f.sim_time_s <= 190.0 for f in findings))

    def test_mismatched_sample_clocks_are_rejected(self) -> None:
        a = _series("ETCH-01", "sig_a", np.zeros(10), dt=1.0)
        b = _series("ETCH-01", "sig_b", np.zeros(10), dt=2.0)
        with self.assertRaises(ValueError):
            IsolationForestDetector().scan("ETCH-01", {"sig_a": a, "sig_b": b})


if __name__ == "__main__":
    unittest.main()
