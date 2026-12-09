#!/usr/bin/env python3
"""Split fabsim_unified_demo's one combined log/manifest back into per-facility
views, so FabPredict -- which matches findings to ground truth by
equipment_id alone, not (facility_id, equipment_id) -- never sees more than
one facility's events in one evaluate() call. See projects/integration and
scripts/integrated_demo.sh for why this split exists rather than teaching
FabPredict a new key: every simulated facility in this demo happens to reuse
the same equipment_id convention (ETCH-01, ETCH-02, ...), and cross-facility
matching would be a real correctness bug, not a cosmetic one.

    python3 scripts/split_integrated_log.py <combined.ndjson> <combined.manifest.json> \
        <facility_id> <out_log.ndjson> <out_manifest.json>

Writes `out_log.ndjson` (every event whose envelope facility_id matches) and
`out_manifest.json` (that facility's own {"summary": ...}, matching the shape
fabtwin_sim's own manifest uses, which fabpredict.ingest.read_fault_manifest
expects) -- a pure, lossless filter, not a transformation.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path


def main(argv: list[str]) -> int:
    if len(argv) != 6:
        print(__doc__, file=sys.stderr)
        return 2
    _, combined_log, combined_manifest, facility_id, out_log, out_manifest = argv

    written = 0
    with (
        Path(combined_log).open(encoding="utf-8") as src,
        Path(out_log).open("w", encoding="utf-8") as dst,
    ):
        for line in src:
            stripped = line.strip()
            if not stripped:
                continue
            event = json.loads(stripped)
            if event.get("facility_id") == facility_id:
                dst.write(line if line.endswith("\n") else line + "\n")
                written += 1
    if written == 0:
        print(
            f"split_integrated_log: no events found for facility_id={facility_id!r}",
            file=sys.stderr,
        )
        return 1

    manifest = json.loads(Path(combined_manifest).read_text(encoding="utf-8"))
    facility_summary = None
    for f in manifest.get("facilities", []):
        if f.get("facility_id") == facility_id:
            facility_summary = f.get("summary")
            break
    if facility_summary is None:
        print(
            f"split_integrated_log: no manifest entry for facility_id={facility_id!r}",
            file=sys.stderr,
        )
        return 1
    with Path(out_manifest).open("w", encoding="utf-8") as dst:
        json.dump({"summary": facility_summary}, dst, indent=2)
        dst.write("\n")

    print(
        f"split_integrated_log: {facility_id}: {written} event(s) -> {out_log}, manifest -> {out_manifest}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
