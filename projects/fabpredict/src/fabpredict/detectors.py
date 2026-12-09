"""The three univariate detectors, staged reliable-first: static threshold,
rolling z-score, EWMA drift. Each implements the same interface -- `scan()`
over one `TelemetrySeries` -- so evaluate.py can run all three identically
and the staged comparison is a fair one.

Edge-triggered, not level-triggered: a detector reports a `Finding` only on
the transition from below to above its threshold (and must drop back below a
lower re-arm threshold before it can fire again), matching how an alarm
system behaves and avoiding one sustained excursion being reported as
thousands of findings, one per sample.
"""

from __future__ import annotations

from collections.abc import Callable
from dataclasses import dataclass

import numpy as np

from fabpredict.ingest import TelemetrySeries


@dataclass(frozen=True)
class SignalEvidence:
    name: str
    value: float
    baseline: float | None = None
    deviation_sigma: float | None = None
    contribution: float = 1.0


@dataclass(frozen=True)
class Finding:
    detector: str
    equipment_id: str
    sensor: str
    sim_time_s: float
    score: float
    threshold: float
    signals: tuple[SignalEvidence, ...]


def edge_triggered_findings(
    detector: str,
    series: TelemetrySeries,
    score: np.ndarray,
    fire_threshold: float,
    rearm_threshold: float,
    evidence_at: Callable[[int], tuple[SignalEvidence, ...]],
) -> list[Finding]:
    """Shared alerting logic: walk `score` in time order, fire a Finding on
    each below->above `fire_threshold` crossing, and do not fire again until
    the score has dropped back below `rearm_threshold` (hysteresis, so a
    score oscillating right at the fire line does not flood findings)."""
    findings: list[Finding] = []
    armed = True  # may fire
    for i in range(len(score)):
        s = score[i]
        if armed and s >= fire_threshold:
            findings.append(
                Finding(
                    detector=detector,
                    equipment_id=series.equipment_id,
                    sensor=series.sensor,
                    sim_time_s=float(series.t[i]),
                    score=float(s),
                    threshold=fire_threshold,
                    signals=evidence_at(i),
                )
            )
            armed = False
        elif not armed and s < rearm_threshold:
            armed = True
    return findings


@dataclass
class StaticThresholdDetector:
    """The baseline any later stage must beat: a fixed limit on one signal,
    with no notion of that signal's own normal range."""

    name: str = "static_threshold"
    limit: float = 1.0
    rearm_fraction: float = 0.9  # re-arms once back below limit * this fraction

    def scan(self, series: TelemetrySeries) -> list[Finding]:
        score = np.abs(series.x) / self.limit if self.limit != 0 else np.zeros_like(series.x)

        def evidence(i: int) -> tuple[SignalEvidence, ...]:
            return (SignalEvidence(name=series.sensor, value=float(series.x[i])),)

        return edge_triggered_findings(
            self.name,
            series,
            score,
            fire_threshold=1.0,
            rearm_threshold=self.rearm_fraction,
            evidence_at=evidence,
        )


@dataclass
class RollingZScoreDetector:
    """A trailing window's own mean/stddev as the baseline, so the signal's
    normal operating level does not have to be known in advance -- the
    first real improvement over a static limit."""

    name: str = "rolling_zscore"
    window: int = 60
    sigma_threshold: float = 4.0
    rearm_sigma: float = 2.0
    min_stddev: float = 1e-9  # floor so a perfectly flat baseline cannot divide by ~0

    def scan(self, series: TelemetrySeries) -> list[Finding]:
        n = len(series.x)
        score = np.zeros(n)
        baseline = np.full(n, np.nan)
        for i in range(self.window, n):
            w = series.x[i - self.window : i]
            mean = float(np.mean(w))
            std = max(float(np.std(w)), self.min_stddev)
            score[i] = abs(series.x[i] - mean) / std
            baseline[i] = mean

        def evidence(i: int) -> tuple[SignalEvidence, ...]:
            return (
                SignalEvidence(
                    name=series.sensor,
                    value=float(series.x[i]),
                    baseline=float(baseline[i]),
                    deviation_sigma=float(score[i]),
                ),
            )

        return edge_triggered_findings(
            self.name,
            series,
            score,
            fire_threshold=self.sigma_threshold,
            rearm_threshold=self.rearm_sigma,
            evidence_at=evidence,
        )


@dataclass
class EwmaDriftDetector:
    """An exponentially-weighted moving baseline that itself adapts slowly,
    so a *drift* (the signature of mfc_calibration_drift, heater decay) is
    visible as a growing gap between the fast raw signal and the slow EWMA,
    rather than being absorbed into a rolling window's own mean the way
    RollingZScoreDetector's baseline would eventually absorb it."""

    name: str = "ewma_drift"
    alpha: float = 0.01  # EWMA smoothing: smaller = slower-adapting baseline
    sigma_threshold: float = 4.0
    rearm_sigma: float = 2.0
    residual_window: int = 60  # for estimating the residual's own scale
    min_stddev: float = 1e-9

    def scan(self, series: TelemetrySeries) -> list[Finding]:
        n = len(series.x)
        ewma = np.zeros(n)
        residual = np.zeros(n)
        score = np.zeros(n)
        if n == 0:
            return []
        ewma[0] = series.x[0]
        for i in range(1, n):
            ewma[i] = self.alpha * series.x[i] + (1.0 - self.alpha) * ewma[i - 1]
            residual[i] = series.x[i] - ewma[i]
            lo = max(0, i - self.residual_window)
            std = max(float(np.std(residual[lo : i + 1])), self.min_stddev)
            score[i] = abs(residual[i]) / std

        def evidence(i: int) -> tuple[SignalEvidence, ...]:
            return (
                SignalEvidence(
                    name=series.sensor,
                    value=float(series.x[i]),
                    baseline=float(ewma[i]),
                    deviation_sigma=float(score[i]),
                ),
            )

        return edge_triggered_findings(
            self.name,
            series,
            score,
            fire_threshold=self.sigma_threshold,
            rearm_threshold=self.rearm_sigma,
            evidence_at=evidence,
        )
