"""Composite health score and severity. Both are explicitly heuristic, and
say so in the schema's own field description -- not a validated
remaining-useful-life estimate, just a single number a dashboard can show.
"""

from __future__ import annotations

from fabpredict.detectors import Finding

# Heavier detectors get more weight on the assumption that a finding from a
# more discriminating model is more likely to be a real excursion rather
# than noise -- a judgement call, documented as one rather than hidden in an
# unexplained constant.
_DETECTOR_WEIGHT = {
    "static_threshold": 10.0,
    "rolling_zscore": 15.0,
    "ewma_drift": 15.0,
    "isolation_forest": 20.0,
    "multivariate_residual": 20.0,
}
_MAX_RATIO_CONTRIBUTION = 3.0  # caps how much one single finding can cost


def severity_for(finding: Finding) -> str:
    """How far past its own threshold a finding's score sits determines
    severity -- a finding barely past the line is not the same event as one
    at triple it, even from the same detector."""
    ratio = finding.score / finding.threshold if finding.threshold > 0 else 1.0
    if ratio >= 2.0:
        return "critical"
    if ratio >= 1.3:
        return "warning"
    return "info"


def composite_health_score(active_findings: list[Finding]) -> float:
    """100 minus a weighted penalty per currently-active finding, floored at
    0. `active_findings` is whatever findings the caller considers "still in
    effect" at the time being scored -- evaluate.py uses the most recent
    finding per (detector, sensor) that has not yet been superseded."""
    if not active_findings:
        return 100.0
    penalty = 0.0
    for f in active_findings:
        ratio = f.score / f.threshold if f.threshold > 0 else 1.0
        weight = _DETECTOR_WEIGHT.get(f.detector, 10.0)
        penalty += weight * min(ratio, _MAX_RATIO_CONTRIBUTION)
    return max(0.0, 100.0 - penalty)
