"""Reads what FabPredict needs out of FabTwin's own output: NDJSON telemetry
and the ground-truth fault manifest.

Ground truth is read here only for *evaluation* (measuring latency and
false-positive rate offline), never passed to a detector. A detector's
`scan()` only ever sees `TelemetrySeries` -- sim_time_s and a value, nothing
else -- which is what keeps the latency/false-positive numbers in
evaluate.py honest rather than circular.
"""

from __future__ import annotations

import json
from dataclasses import dataclass
from pathlib import Path

import numpy as np


@dataclass(frozen=True)
class TelemetrySeries:
    """One sensor, on one piece of equipment, over the whole run."""

    equipment_id: str
    sensor: str
    unit: str
    t: np.ndarray  # sim_time_s, ascending
    x: np.ndarray  # value, same length as t


@dataclass(frozen=True)
class FaultSpec:
    """One entry from a run manifest's fault_manifest -- ground truth only,
    read by evaluate.py and never by a detector."""

    label: str
    kind: str
    equipment_id: str
    start_s: float
    # How long after start_s the fault is considered "active" for latency
    # matching. ramp_s if present; a fixed fallback otherwise (a step or
    # recurring fault has no natural end in the manifest, and the fallback
    # only bounds how late a detection can still count as "this fault",
    # not whether the fault is physically still happening).
    active_window_s: float


def read_ndjson_events(path: str | Path) -> list[dict]:
    """Every envelope in an NDJSON log, in file order. Malformed lines are
    a hard error -- a silently-skipped line would make the sequence-gap and
    latency numbers downstream wrong without saying why."""
    events = []
    with Path(path).open(encoding="utf-8") as f:
        for line_no, line in enumerate(f, start=1):
            line = line.strip()
            if not line:
                continue
            try:
                events.append(json.loads(line))
            except json.JSONDecodeError as exc:
                raise ValueError(f"{path}:{line_no}: not valid JSON: {exc}") from exc
    return events


def extract_telemetry(events: list[dict]) -> dict[tuple[str, str], TelemetrySeries]:
    """Every (equipment_id, sensor) series found in equipment.telemetry events.

    Only equipment.telemetry is read -- a detector operates on sensor
    readings, not on wafer lifecycle or state-change events, so those are
    not even parsed here.
    """
    buckets: dict[tuple[str, str], list[tuple[float, float, str]]] = {}
    for e in events:
        if e.get("event_type") != "equipment.telemetry":
            continue
        equipment_id = e.get("equipment_id", "")
        sim_time_s = float(e["sim_time_s"])
        sensors = e.get("payload", {}).get("sensors", {})
        for name, reading in sensors.items():
            key = (equipment_id, name)
            buckets.setdefault(key, []).append(
                (sim_time_s, float(reading["value"]), reading.get("unit", ""))
            )

    series: dict[tuple[str, str], TelemetrySeries] = {}
    for (equipment_id, sensor), rows in buckets.items():
        rows.sort(key=lambda r: r[0])
        t = np.array([r[0] for r in rows], dtype=np.float64)
        x = np.array([r[1] for r in rows], dtype=np.float64)
        unit = rows[0][2]
        series[(equipment_id, sensor)] = TelemetrySeries(equipment_id, sensor, unit, t, x)
    return series


def read_fault_manifest(manifest_path: str | Path) -> list[FaultSpec]:
    """The ground-truth fault schedule from a run manifest. Default
    active window for a profile with no natural end (step, recurring) is
    300s -- long enough that a genuinely slow detector is not penalized for
    a fault still plainly in progress, short enough that an alert near the
    end of a 1600s run is not credited to a fault from minute one."""
    manifest = json.loads(Path(manifest_path).read_text(encoding="utf-8"))
    raw = manifest.get("summary", {}).get("fault_manifest", [])
    specs = []
    for f in raw:
        ramp_s = f.get("ramp_s")
        active_window_s = float(ramp_s) if ramp_s is not None else 300.0
        specs.append(
            FaultSpec(
                label=f["label"],
                kind=f["kind"],
                equipment_id=f["equipment_id"],
                start_s=float(f["start_s"]),
                active_window_s=active_window_s,
            )
        )
    return specs
