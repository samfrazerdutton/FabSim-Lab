from __future__ import annotations

import unittest

import _pathfix  # noqa: F401
from fabpredict.detectors import Finding, SignalEvidence
from fabpredict.evaluate import match_findings_to_faults
from fabpredict.ingest import FaultSpec


def _finding(equipment_id: str, sim_time_s: float, detector: str = "rolling_zscore") -> Finding:
    return Finding(
        detector=detector,
        equipment_id=equipment_id,
        sensor="x",
        sim_time_s=sim_time_s,
        score=6.0,
        threshold=4.0,
        signals=(SignalEvidence(name="x", value=1.0),),
    )


class MatchFindingsToFaultsTest(unittest.TestCase):
    def test_a_finding_inside_the_fault_window_is_a_true_positive_with_correct_latency(
        self,
    ) -> None:
        fault = FaultSpec(
            label="f1",
            kind="heater_degradation",
            equipment_id="ETCH-01",
            start_s=100.0,
            active_window_s=200.0,
        )
        findings = [_finding("ETCH-01", 150.0)]
        report = match_findings_to_faults(
            "rolling_zscore", findings, [fault], run_duration_s=1000.0
        )
        self.assertEqual(report.faults_detected, 1)
        self.assertEqual(report.false_positives, 0)
        self.assertAlmostEqual(report.latencies_s["f1"], 50.0)

    def test_a_finding_outside_every_fault_window_is_a_false_positive(self) -> None:
        fault = FaultSpec(
            label="f1",
            kind="heater_degradation",
            equipment_id="ETCH-01",
            start_s=100.0,
            active_window_s=50.0,
        )
        findings = [_finding("ETCH-01", 500.0)]
        report = match_findings_to_faults(
            "rolling_zscore", findings, [fault], run_duration_s=1000.0
        )
        self.assertEqual(report.faults_detected, 0)
        self.assertEqual(report.false_positives, 1)

    def test_a_second_finding_in_the_same_window_is_neither_a_new_hit_nor_a_false_positive(
        self,
    ) -> None:
        fault = FaultSpec(
            label="f1",
            kind="heater_degradation",
            equipment_id="ETCH-01",
            start_s=100.0,
            active_window_s=200.0,
        )
        findings = [_finding("ETCH-01", 150.0), _finding("ETCH-01", 160.0)]
        report = match_findings_to_faults(
            "rolling_zscore", findings, [fault], run_duration_s=1000.0
        )
        self.assertEqual(report.faults_detected, 1)
        self.assertEqual(report.false_positives, 0)
        self.assertAlmostEqual(report.latencies_s["f1"], 50.0)  # the earlier of the two

    def test_a_fault_on_a_different_equipment_cannot_be_matched(self) -> None:
        fault = FaultSpec(
            label="f1",
            kind="heater_degradation",
            equipment_id="ETCH-02",
            start_s=100.0,
            active_window_s=200.0,
        )
        findings = [_finding("ETCH-01", 150.0)]
        report = match_findings_to_faults(
            "rolling_zscore", findings, [fault], run_duration_s=1000.0
        )
        self.assertEqual(report.faults_detected, 0)
        self.assertEqual(report.false_positives, 1)

    def test_recall_and_false_positive_rate_are_computed_correctly(self) -> None:
        faults = [
            FaultSpec(
                label="f1", kind="x", equipment_id="ETCH-01", start_s=0.0, active_window_s=50.0
            ),
            FaultSpec(
                label="f2", kind="x", equipment_id="ETCH-01", start_s=1000.0, active_window_s=50.0
            ),
        ]
        findings = [_finding("ETCH-01", 10.0), _finding("ETCH-01", 500.0)]  # one hit, one FP
        report = match_findings_to_faults("rolling_zscore", findings, faults, run_duration_s=3600.0)
        self.assertEqual(report.recall, 0.5)
        self.assertAlmostEqual(report.false_positive_rate_per_hour, 1.0)
        self.assertIsNone(match_findings_to_faults("x", [], [], run_duration_s=0.0).mean_latency_s)


if __name__ == "__main__":
    unittest.main()
