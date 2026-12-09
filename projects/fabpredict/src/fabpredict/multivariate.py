"""The two multivariate detectors: isolation forest (general-purpose, many
signals at once) and a correlated-residual model (purpose-built for the
pump-health signals FabTwin's own `PumpHealthModel` correlates: vibration,
rotor speed and motor current all move together in a healthy pump, and
`pump_bearing_wear` perturbs that correlation before any one signal alone
looks abnormal).

Both share a shape: fit on a baseline window assumed healthy (the start of
the run, before any fault's `start_s`), then score the rest of the stream
and alert edge-triggered on the fitted model's own anomaly score -- the same
alerting discipline as the univariate detectors in detectors.py, so the
staged comparison is measuring the detection stage, not a different alerting
rule.
"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

from fabpredict.detectors import Finding, SignalEvidence, edge_triggered_findings
from fabpredict.ingest import TelemetrySeries
from fabpredict.isolation_forest import IsolationForest


def _align(series_by_name: dict[str, TelemetrySeries]) -> tuple[np.ndarray, dict[str, np.ndarray]]:
    """Every series here comes from the same equipment.telemetry stream, so
    they already share one sample clock; this just asserts that and returns
    the shared time axis plus each series' values."""
    names = sorted(series_by_name)
    t0 = series_by_name[names[0]].t
    n = len(t0)
    for name in names:
        s = series_by_name[name]
        if len(s.t) != n or not np.allclose(s.t, t0):
            raise ValueError(
                f"multivariate detector: '{name}' is not sampled on the same clock as "
                f"'{names[0]}' ({len(s.t)} vs {n} samples)"
            )
    return t0, {name: series_by_name[name].x for name in names}


@dataclass
class IsolationForestDetector:
    name: str = "isolation_forest"
    n_trees: int = 100
    subsample_size: int = 256
    baseline_fraction: float = 0.2
    score_threshold: float = 0.62
    rearm_score: float = 0.55
    seed: int = 20261208

    def scan(self, equipment_id: str, series_by_name: dict[str, TelemetrySeries]) -> list[Finding]:
        t, columns = _align(series_by_name)
        names = sorted(columns)
        x = np.column_stack([columns[name] for name in names])
        n = x.shape[0]
        baseline_n = max(int(n * self.baseline_fraction), 2)
        if baseline_n >= n:
            return []  # not enough run to both fit a baseline and score anything

        forest = IsolationForest(
            n_trees=self.n_trees, subsample_size=self.subsample_size, seed=self.seed
        ).fit(x[:baseline_n])
        score = np.zeros(n)
        score[baseline_n:] = forest.score(x[baseline_n:])

        def evidence(i: int) -> tuple[SignalEvidence, ...]:
            return tuple(
                SignalEvidence(name=names[j], value=float(x[i, j])) for j in range(len(names))
            )

        series_for_alerting = TelemetrySeries(equipment_id, "+".join(names), "", t, score)
        return edge_triggered_findings(
            self.name,
            series_for_alerting,
            score,
            fire_threshold=self.score_threshold,
            rearm_threshold=self.rearm_score,
            evidence_at=evidence,
        )


@dataclass
class MultivariateResidualDetector:
    """Fits target ~= a + sum(b_i * predictor_i) by ordinary least squares
    over the baseline window, then flags when the *residual* (actual minus
    predicted) deviates from the baseline residual's own spread -- catching
    a signal that has moved out of step with its usual correlates, which is
    exactly what a worn bearing does to vibration-vs-rpm-vs-current before
    vibration alone crosses any fixed or rolling threshold."""

    name: str = "multivariate_residual"
    target: str = "pump_vibration_rms"
    predictors: tuple[str, ...] = ("pump_rotor_speed", "pump_motor_current")
    baseline_fraction: float = 0.2
    sigma_threshold: float = 4.0
    rearm_sigma: float = 2.0
    min_stddev: float = 1e-9

    def scan(self, equipment_id: str, series_by_name: dict[str, TelemetrySeries]) -> list[Finding]:
        needed = {self.target, *self.predictors}
        missing = needed - set(series_by_name)
        if missing:
            return []  # this equipment does not carry the signals this detector needs
        t, columns = _align({k: series_by_name[k] for k in needed})
        y = columns[self.target]
        predictors = np.column_stack([columns[p] for p in self.predictors])
        n = len(y)
        baseline_n = max(int(n * self.baseline_fraction), len(self.predictors) + 2)
        if baseline_n >= n:
            return []

        design = np.column_stack([np.ones(baseline_n), predictors[:baseline_n]])
        coeffs, _, _, _ = np.linalg.lstsq(design, y[:baseline_n], rcond=None)

        full_design = np.column_stack([np.ones(n), predictors])
        predicted = full_design @ coeffs
        residual = y - predicted
        baseline_std = max(float(np.std(residual[:baseline_n])), self.min_stddev)
        score = np.zeros(n)
        score[baseline_n:] = np.abs(residual[baseline_n:]) / baseline_std

        def evidence(i: int) -> tuple[SignalEvidence, ...]:
            sig = [
                SignalEvidence(
                    name=self.target,
                    value=float(y[i]),
                    baseline=float(predicted[i]),
                    deviation_sigma=float(score[i]),
                )
            ]
            sig.extend(SignalEvidence(name=p, value=float(columns[p][i])) for p in self.predictors)
            return tuple(sig)

        series_for_alerting = TelemetrySeries(equipment_id, self.target, "", t, score)
        return edge_triggered_findings(
            self.name,
            series_for_alerting,
            score,
            fire_threshold=self.sigma_threshold,
            rearm_threshold=self.rearm_sigma,
            evidence_at=evidence,
        )
