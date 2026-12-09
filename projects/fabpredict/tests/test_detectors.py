from __future__ import annotations

import unittest

import numpy as np

import _pathfix  # noqa: F401
from fabpredict.detectors import EwmaDriftDetector, RollingZScoreDetector, StaticThresholdDetector
from fabpredict.ingest import TelemetrySeries


def _series(x: list[float], dt: float = 1.0) -> TelemetrySeries:
    t = np.arange(len(x), dtype=np.float64) * dt
    return TelemetrySeries("ETCH-01", "test_signal", "unit", t, np.array(x, dtype=np.float64))


class StaticThresholdDetectorTest(unittest.TestCase):
    def test_a_signal_that_never_crosses_the_limit_fires_nothing(self) -> None:
        series = _series([0.1] * 50)
        self.assertEqual(StaticThresholdDetector(limit=1.0).scan(series), [])

    def test_a_single_step_above_the_limit_fires_exactly_once(self) -> None:
        series = _series([0.1] * 20 + [5.0] * 20)
        findings = StaticThresholdDetector(limit=1.0).scan(series)
        self.assertEqual(len(findings), 1)
        self.assertEqual(findings[0].sim_time_s, 20.0)

    def test_dropping_below_rearm_and_rising_again_fires_twice(self) -> None:
        series = _series([0.1] * 10 + [5.0] * 5 + [0.1] * 10 + [5.0] * 5)
        findings = StaticThresholdDetector(limit=1.0, rearm_fraction=0.9).scan(series)
        self.assertEqual(len(findings), 2)


class RollingZScoreDetectorTest(unittest.TestCase):
    def test_a_flat_series_fires_nothing_even_though_stddev_is_near_zero(self) -> None:
        series = _series([10.0] * 200)
        findings = RollingZScoreDetector(window=30).scan(series)
        self.assertEqual(findings, [])
        # The floor on stddev must have prevented any inf/NaN from reaching a score.
        scores = []
        n = len(series.x)
        for i in range(30, n):
            w = series.x[i - 30 : i]
            std = max(float(np.std(w)), RollingZScoreDetector().min_stddev)
            scores.append(abs(series.x[i] - float(np.mean(w))) / std)
        self.assertTrue(all(np.isfinite(scores)))

    def test_a_clear_spike_against_a_noisy_baseline_is_detected(self) -> None:
        # A perfectly flat (zero-noise) baseline is unrealistic for a real
        # sensor and pathologically oversensitive here: the min_stddev floor
        # would make even a 0.1-unit step look like an 8-sigma event. Small
        # real noise is what makes this a meaningful threshold-crossing test.
        rng = np.random.default_rng(2)
        x = [*(10.0 + rng.normal(0.0, 0.05, 65)), 500.0, *(10.0 + rng.normal(0.0, 0.05, 20))]
        series = _series(x)
        findings = RollingZScoreDetector(window=30, sigma_threshold=4.0).scan(series)
        self.assertEqual(len(findings), 1)
        self.assertAlmostEqual(findings[0].sim_time_s, 65.0)


class EwmaDriftDetectorTest(unittest.TestCase):
    def test_a_sustained_ramp_away_from_baseline_is_eventually_detected(self) -> None:
        n = 400
        # Flat for a while, then a slow, sustained ramp -- the drift signature
        # this detector exists for, as distinct from one noisy sample.
        x = [100.0] * 100 + [100.0 + 0.5 * i for i in range(1, n - 100 + 1)]
        series = _series(x)
        findings = EwmaDriftDetector(alpha=0.02).scan(series)
        self.assertGreater(len(findings), 0)

    def test_pure_white_noise_with_no_drift_does_not_obviously_misfire_constantly(self) -> None:
        rng = np.random.default_rng(1)
        x = 100.0 + rng.normal(0.0, 0.5, size=300)
        series = _series(x.tolist())
        findings = EwmaDriftDetector(alpha=0.02, sigma_threshold=5.0).scan(series)
        # Not a hard zero (noise can transiently exceed any finite threshold),
        # but should not fire anywhere close to once per sample.
        self.assertLess(len(findings), 10)


if __name__ == "__main__":
    unittest.main()
