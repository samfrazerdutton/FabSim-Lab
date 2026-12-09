"""Builds maintenance.alert payloads matching
shared/schemas/v1/maintenance_alert.schema.json, and a minimal envelope
writer -- the Python-side equivalent of fabsim::Publisher, scoped to exactly
what FabPredict needs rather than a general-purpose shared module (there is
no `fabsim_schema` Python package yet; see NEXT_SESSION.md).

`ground_truth_fault` exists on the schema specifically for labelled
evaluation runs and is never set by `Inspector`-equivalent live code in this
package -- only `evaluate.py`'s own scoring step attaches it, after the
fact, to its own copy of a finding already written, exactly mirroring the
restriction the schema's own field description states.
"""

from __future__ import annotations

import hashlib
import json
from dataclasses import dataclass, field
from datetime import UTC, datetime
from pathlib import Path

from fabpredict.detectors import Finding
from fabpredict.health import severity_for

SCHEMA_VERSION = "1.1.0"


@dataclass(frozen=True)
class MaintenanceAlertPayload:
    alert_id: str
    severity: str
    detector: str
    signals: tuple[dict, ...]
    explanation: str
    health_score: float
    score: float | None = None
    threshold: float | None = None
    recommendation: str | None = None
    detection_latency_s: float | None = None
    ground_truth_fault: str | None = None

    def to_dict(self) -> dict:
        if self.severity not in ("info", "warning", "critical"):
            raise ValueError(f"invalid severity {self.severity!r}")
        if not 0.0 <= self.health_score <= 100.0:
            raise ValueError(f"health_score {self.health_score} out of 0..100")
        if not self.signals:
            raise ValueError("maintenance alert needs at least one signal")
        d: dict = {
            "alert_id": self.alert_id,
            "severity": self.severity,
            "detector": self.detector,
            "signals": list(self.signals),
            "explanation": self.explanation,
            "health_score": self.health_score,
        }
        if self.score is not None:
            d["score"] = self.score
        if self.threshold is not None:
            d["threshold"] = self.threshold
        if self.recommendation is not None:
            d["recommendation"] = self.recommendation
        if self.detection_latency_s is not None:
            d["detection_latency_s"] = self.detection_latency_s
        if self.ground_truth_fault is not None:
            d["ground_truth_fault"] = self.ground_truth_fault
        return d


def explanation_for(finding: Finding) -> str:
    """A short, human-readable reason generated from the signal evidence --
    the schema requires this be derived from `signals`, not a canned string
    unrelated to what actually tripped the detector."""
    primary = finding.signals[0]
    if primary.deviation_sigma is not None:
        return (
            f"{finding.detector} on {finding.equipment_id}/{primary.name}: "
            f"{primary.deviation_sigma:.1f} sigma from baseline "
            f"(value {primary.value:.3g}, baseline {primary.baseline:.3g})"
        )
    return (
        f"{finding.detector} on {finding.equipment_id}/{primary.name}: "
        f"value {primary.value:.3g} crossed the configured limit"
    )


def payload_for(finding: Finding, health_score: float, alert_index: int) -> MaintenanceAlertPayload:
    return MaintenanceAlertPayload(
        alert_id=f"{finding.detector}-{finding.equipment_id}-{alert_index}",
        severity=severity_for(finding),
        detector=finding.detector,
        signals=tuple(
            {
                k: v
                for k, v in {
                    "name": s.name,
                    "value": s.value,
                    "baseline": s.baseline,
                    "deviation_sigma": s.deviation_sigma,
                    "contribution": s.contribution,
                }.items()
                if v is not None
            }
            for s in finding.signals
        ),
        explanation=explanation_for(finding),
        health_score=health_score,
        score=finding.score,
        threshold=finding.threshold,
    )


@dataclass
class EnvelopeWriter:
    """Stamps the envelope fields a producer should not manage by hand, the
    same fields fabsim::Publisher stamps on the C++ side: schema_version,
    producer, a monotonic per-producer sequence, a derived event_id,
    timestamp_utc. event_id's derivation does not need to bit-match the C++
    formula (each producer owns its own id space; the schema only
    constrains the *shape*), so a plain hash of (seed, producer, sequence)
    is used here rather than reimplementing fabsim's specific hash."""

    facility_id: str
    producer: str = "fabpredict"
    run_seed: int = 20261208
    sequence: int = field(default=0, init=False)

    def _event_id(self) -> str:
        digest = hashlib.sha256(f"{self.run_seed}:{self.producer}:{self.sequence}".encode())
        return digest.hexdigest()[:32]

    def envelope(self, equipment_id: str, sim_time_s: float, payload: dict) -> dict:
        env = {
            "schema_version": SCHEMA_VERSION,
            "event_type": "maintenance.alert",
            "event_id": self._event_id(),
            "timestamp_utc": datetime.now(UTC).strftime("%Y-%m-%dT%H:%M:%S.%f") + "Z",
            "sim_time_s": sim_time_s,
            "facility_id": self.facility_id,
            "sequence": self.sequence,
            "producer": self.producer,
            "payload": payload,
        }
        if equipment_id:
            env["equipment_id"] = equipment_id
        self.sequence += 1
        return env


def write_ndjson(path: str | Path, envelopes: list[dict]) -> None:
    with Path(path).open("w", encoding="utf-8") as f:
        for env in envelopes:
            f.write(json.dumps(env, separators=(",", ":")))
            f.write("\n")
