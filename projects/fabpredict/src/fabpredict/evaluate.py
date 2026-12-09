"""The offline evaluation harness: runs every detector against a real,
fault-labelled FabTwin log, matches findings to the ground-truth manifest,
and reports detection latency and false-positive rate per detector stage --
the "Done when" criterion for Phase 4 (ROADMAP.md).

Ground truth is read only here, to score findings after the fact. Every
detector's `scan()` (detectors.py, multivariate.py) only ever receives
`TelemetrySeries` -- sim_time_s and a value -- never a fault label, so a
detector cannot be "cheating" by consulting the thing it is being scored
against.
"""

from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass, field

from fabpredict.alerts import EnvelopeWriter, payload_for, write_ndjson
from fabpredict.detectors import (
    EwmaDriftDetector,
    Finding,
    RollingZScoreDetector,
    StaticThresholdDetector,
)
from fabpredict.health import composite_health_score
from fabpredict.ingest import (
    FaultSpec,
    TelemetrySeries,
    extract_telemetry,
    read_fault_manifest,
    read_ndjson_events,
)
from fabpredict.multivariate import IsolationForestDetector, MultivariateResidualDetector

# Static threshold limits are the one place a detector is told something
# about the signal in advance (its own purpose is to be the naive baseline
# that knowing nothing else should still beat). Picked from FabTwin's own
# documented sensor ranges and chamber limits, not tuned against this run's
# specific faults.
_STATIC_LIMITS: dict[str, float] = {
    "pump_vibration_rms": 1.2,
    "esc_thermal_power": 4800.0,
    "rf_reflected_power": 50.0,
    "chuck_temperature": 423.15,
    "he_backside_pressure": 10.0,
}

# A point-anomaly statistical detector assumes its input is a continuous
# measurement whose normal value is roughly stationary. A monotonic counter
# or a binary flag is neither: every increment of robot_moves_completed or
# loadlock_cycles looks identical to the step the detector exists to find,
# and loadlock_occupied has exactly two valid values. None of the five
# detectors below are the right tool for these regardless of threshold
# tuning, so they are excluded from the sweep on that structural basis, not
# because excluding them happens to improve a false-positive number.
_NOT_A_CONTINUOUS_MEASUREMENT = {
    "robot_moves_completed",
    "loadlock_cycles",
    "loadlock_occupied",
}


@dataclass
class DetectorReport:
    detector: str
    faults_total: int
    faults_detected: int
    false_positives: int
    latencies_s: dict[str, float]
    run_duration_s: float

    @property
    def recall(self) -> float:
        return self.faults_detected / self.faults_total if self.faults_total else 0.0

    @property
    def false_positive_rate_per_hour(self) -> float:
        hours = self.run_duration_s / 3600.0
        return self.false_positives / hours if hours > 0 else 0.0

    @property
    def mean_latency_s(self) -> float | None:
        if not self.latencies_s:
            return None
        return sum(self.latencies_s.values()) / len(self.latencies_s)


@dataclass
class EvaluationResult:
    reports: list[DetectorReport] = field(default_factory=list)
    all_findings: list[Finding] = field(default_factory=list)


def run_all_detectors(
    telemetry: dict[tuple[str, str], TelemetrySeries],
) -> list[Finding]:
    """Every univariate detector against every (equipment, sensor) series,
    plus the two multivariate detectors once per equipment across its full
    sensor set. This is deliberately broad -- the comparison in ROADMAP.md's
    "Done when" is about what each *stage* buys, which needs every stage
    given the same opportunity to see everything, not one hand-picked signal
    per detector."""
    findings: list[Finding] = []
    by_equipment: dict[str, dict[str, TelemetrySeries]] = defaultdict(dict)
    for (equipment_id, sensor), series in telemetry.items():
        if sensor in _NOT_A_CONTINUOUS_MEASUREMENT:
            continue
        by_equipment[equipment_id][sensor] = series

    for (_equipment_id, sensor), series in telemetry.items():
        if sensor in _NOT_A_CONTINUOUS_MEASUREMENT:
            continue
        limit = _STATIC_LIMITS.get(sensor)
        if limit is not None:
            findings.extend(StaticThresholdDetector(limit=limit).scan(series))
        findings.extend(RollingZScoreDetector().scan(series))
        findings.extend(EwmaDriftDetector().scan(series))

    for equipment_id, sensors in by_equipment.items():
        if len(sensors) >= 2:
            findings.extend(IsolationForestDetector().scan(equipment_id, sensors))
        residual = MultivariateResidualDetector()
        findings.extend(residual.scan(equipment_id, sensors))

    return findings


def match_findings_to_faults(
    detector_name: str,
    findings: list[Finding],
    faults: list[FaultSpec],
    run_duration_s: float,
) -> DetectorReport:
    """A finding counts as a true positive for the earliest-starting fault
    (on the same equipment) whose [start_s, start_s + active_window_s]
    contains it, the first time any finding lands in that window -- later
    findings in the same window are the same ongoing detection, not a second
    hit. A finding that lands in no fault's window at all is a false
    positive. Ambiguity between two overlapping fault windows resolves to
    the earlier-starting fault, a documented simplification rather than an
    unstated one."""
    faults_by_equipment: dict[str, list[FaultSpec]] = defaultdict(list)
    for f in faults:
        faults_by_equipment[f.equipment_id].append(f)
    for specs in faults_by_equipment.values():
        specs.sort(key=lambda f: f.start_s)

    detected: dict[str, float] = {}  # label -> latency_s
    false_positives = 0
    for finding in sorted(findings, key=lambda f: f.sim_time_s):
        matched = None
        for fault in faults_by_equipment.get(finding.equipment_id, []):
            if fault.start_s <= finding.sim_time_s <= fault.start_s + fault.active_window_s:
                matched = fault
                break
        if matched is None:
            false_positives += 1
        elif matched.label not in detected:
            detected[matched.label] = finding.sim_time_s - matched.start_s

    return DetectorReport(
        detector=detector_name,
        faults_total=len(faults),
        faults_detected=len(detected),
        false_positives=false_positives,
        latencies_s=detected,
        run_duration_s=run_duration_s,
    )


def evaluate(log_path: str, manifest_path: str) -> EvaluationResult:
    events = read_ndjson_events(log_path)
    telemetry = extract_telemetry(events)
    faults = read_fault_manifest(manifest_path)
    run_duration_s = max((s.t[-1] for s in telemetry.values()), default=0.0)

    all_findings = run_all_detectors(telemetry)

    by_detector: dict[str, list[Finding]] = defaultdict(list)
    for finding in all_findings:
        by_detector[finding.detector].append(finding)

    reports = [
        match_findings_to_faults(name, finds, faults, run_duration_s)
        for name, finds in sorted(by_detector.items())
    ]
    return EvaluationResult(reports=reports, all_findings=all_findings)


def print_comparison_table(result: EvaluationResult) -> None:
    print(
        f"{'detector':<22} {'recall':>8} {'mean latency':>14} {'false positives':>16} {'FP/hour':>9}"
    )
    for r in result.reports:
        latency = f"{r.mean_latency_s:.1f} s" if r.mean_latency_s is not None else "n/a"
        print(
            f"{r.detector:<22} {r.recall:>7.0%} {latency:>14} "
            f"{r.false_positives:>16} {r.false_positive_rate_per_hour:>8.2f}"
        )


def write_alert_log(result: EvaluationResult, facility_id: str, out_path: str) -> int:
    """Publishes every finding as a maintenance.alert envelope, folding a
    running composite health score (per equipment, across whichever
    detector's finding is most recent) into each one. Ground truth is
    deliberately not attached here -- this is the "live" publishing path;
    see evaluate.py's caller for where a ground_truth_fault label, if any,
    gets added to a *separate* copy for scoring."""
    writer = EnvelopeWriter(facility_id=facility_id)
    last_health: dict[str, float] = defaultdict(lambda: 100.0)
    envelopes = []
    for i, finding in enumerate(sorted(result.all_findings, key=lambda f: f.sim_time_s)):
        health = composite_health_score([finding])
        last_health[finding.equipment_id] = health
        payload = payload_for(finding, health, alert_index=i).to_dict()
        envelopes.append(writer.envelope(finding.equipment_id, finding.sim_time_s, payload))
    write_ndjson(out_path, envelopes)
    return len(envelopes)
