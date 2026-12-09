#!/usr/bin/env python3
"""Compare two FabSim-Lab run manifests side by side.

    scripts/compare_runs.py runs/healthy.manifest.json runs/faults.manifest.json

Prints the summary metrics of each run next to each other, so the effect of an
injected fault schedule on yield and throughput is visible without reading the
event logs. Only reports numbers the runs actually recorded; nothing here is
estimated or interpolated.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path
from typing import Any

METRICS: list[tuple[str, str, str]] = [
    # (key in summary, label, format)
    ("sim_time_s", "simulated time", "%.1f s"),
    ("wafers_completed", "wafers completed", "%d"),
    ("wafers_within_spec", "wafers within spec", "%d"),
    ("wafers_aborted", "wafers aborted", "%d"),
    ("throughput_wafers_per_hour", "throughput", "%.2f wph"),
    ("robot_moves", "robot moves", "%d"),
    ("robot_utilization", "robot utilization", "%.1f%%"),
    ("events_published", "events published", "%d"),
]


def load(path: str) -> dict[str, Any]:
    try:
        with Path(path).open(encoding="utf-8") as handle:
            return json.load(handle)
    except FileNotFoundError:
        sys.exit(f"compare_runs.py: no such manifest: {path}")
    except json.JSONDecodeError as exc:
        sys.exit(f"compare_runs.py: {path} is not valid JSON: {exc}")


def fmt(value: Any, spec: str) -> str:
    if value is None:
        return "-"
    if spec.endswith("%%"):
        return spec % (100.0 * float(value))
    if spec.endswith("d"):
        return spec % int(value)
    return spec % float(value)


def main(argv: list[str]) -> int:
    if len(argv) != 3:
        sys.exit(__doc__)

    left_path, right_path = argv[1], argv[2]
    left, right = load(left_path), load(right_path)
    left_name = Path(left_path).stem.replace(".manifest", "")
    right_name = Path(right_path).stem.replace(".manifest", "")

    for manifest, path in ((left, left_path), (right, right_path)):
        if "summary" not in manifest:
            sys.exit(f"compare_runs.py: {path} has no 'summary' section")

    left_summary = left["summary"]
    right_summary = right["summary"]

    # Wide enough for the longest formatted value, not just the column name.
    width = max(12, max(len(name) for name in (left_name, right_name)) + 2)
    print(f"  {'metric':<24}{left_name:>{width}}{right_name:>{width}}")
    print("  " + "-" * (24 + 2 * width))
    for key, label, spec in METRICS:
        print(
            f"  {label:<24}"
            f"{fmt(left_summary.get(key), spec):>{width}}"
            f"{fmt(right_summary.get(key), spec):>{width}}"
        )

    # Chamber utilization is a per-equipment map, printed separately.
    chambers = sorted(
        set(left_summary.get("chamber_utilization", {}))
        | set(right_summary.get("chamber_utilization", {}))
    )
    for chamber in chambers:
        left_value = left_summary.get("chamber_utilization", {}).get(chamber)
        right_value = right_summary.get("chamber_utilization", {}).get(chamber)
        print(
            f"  {chamber + ' utilization':<24}"
            f"{fmt(left_value, '%.1f%%'):>{width}}"
            f"{fmt(right_value, '%.1f%%'):>{width}}"
        )

    # Ground truth lives in the manifest, never in the telemetry stream.
    for name, summary in ((left_name, left_summary), (right_name, right_summary)):
        faults = summary.get("fault_manifest") or []
        if not faults:
            continue
        print()
        print(f"  {name}: {len(faults)} injected fault(s), ground truth")
        for fault in faults:
            print(
                "    {label:<28} {kind:<26} {equipment:<10} from {start:>7.1f} s".format(
                    label=fault.get("label", "?"),
                    kind=fault.get("kind", "?"),
                    equipment=fault.get("equipment_id", "?"),
                    start=float(fault.get("start_s", 0.0)),
                )
            )
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
