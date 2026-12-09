from __future__ import annotations

import unittest

import _pathfix  # noqa: F401
from fabpredict.detectors import Finding, SignalEvidence
from fabpredict.health import composite_health_score, severity_for


def _finding(detector: str, score: float, threshold: float) -> Finding:
    return Finding(
        detector=detector,
        equipment_id="ETCH-01",
        sensor="x",
        sim_time_s=1.0,
        score=score,
        threshold=threshold,
        signals=(SignalEvidence(name="x", value=score),),
    )


class SeverityForTest(unittest.TestCase):
    def test_at_the_threshold_is_info(self) -> None:
        self.assertEqual(severity_for(_finding("rolling_zscore", 4.0, 4.0)), "info")

    def test_well_past_threshold_is_warning(self) -> None:
        self.assertEqual(severity_for(_finding("rolling_zscore", 6.0, 4.0)), "warning")

    def test_double_threshold_is_critical(self) -> None:
        self.assertEqual(severity_for(_finding("rolling_zscore", 8.0, 4.0)), "critical")


class CompositeHealthScoreTest(unittest.TestCase):
    def test_no_findings_is_perfect_health(self) -> None:
        self.assertEqual(composite_health_score([]), 100.0)

    def test_a_marginal_finding_costs_less_than_a_severe_one(self) -> None:
        marginal = composite_health_score([_finding("static_threshold", 1.0, 1.0)])
        severe = composite_health_score([_finding("static_threshold", 3.0, 1.0)])
        self.assertLess(severe, marginal)
        self.assertLess(marginal, 100.0)

    def test_score_never_goes_below_zero(self) -> None:
        many_severe = [_finding("isolation_forest", 100.0, 1.0) for _ in range(20)]
        self.assertEqual(composite_health_score(many_severe), 0.0)


if __name__ == "__main__":
    unittest.main()
