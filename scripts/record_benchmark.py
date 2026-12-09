#!/usr/bin/env python3
"""Record one real benchmark measurement and report any regression.

Measures, on this invocation, not estimated or carried over from a prior run:

  - the full C++ test suite's wall-clock time (scripts/run_tests.sh)
  - FabTwin's healthy-config throughput (wafers/hour) and the peak resident
    set size of that run, via `/usr/bin/time -v`

Appends one JSON line to benchmarks/history.jsonl (gitignored -- this is
measured local history, not a committed fixture) and prints any metric that
regressed against the trailing median of prior entries. Needs at least 3
prior entries before it will flag anything, so the first few runs on a new
machine establish a baseline rather than complaining about having no history.

    python3 scripts/record_benchmark.py [label]

The dashboard backend's POST /api/benchmarks/record calls this exact script
rather than reimplementing the measurement, so the CLI and the API can never
disagree about what a "benchmark" is.
"""

from __future__ import annotations

import json
import re
import statistics
import subprocess
import sys
import tempfile
import time
from datetime import UTC, datetime
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
HISTORY_PATH = REPO_ROOT / "benchmarks" / "history.jsonl"
HEALTHY_CONFIG = REPO_ROOT / "projects" / "fabtwin" / "config" / "two_chamber_etch.json"

# A metric regresses if it moves against this direction by more than the
# threshold, relative to the trailing median. Wall time and memory regress by
# going UP; throughput regresses by going DOWN.
REGRESSION_RULES = {
    "test_suite_wall_s": ("higher_is_worse", 0.20),
    "fabtwin_throughput_wph": ("lower_is_worse", 0.10),
    "fabtwin_peak_rss_kb": ("higher_is_worse", 0.20),
}


def git_commit() -> str:
    try:
        return subprocess.run(
            ["git", "rev-parse", "--short", "HEAD"],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
            check=True,
        ).stdout.strip()
    except (subprocess.CalledProcessError, OSError):
        return "unknown"


def measure_test_suite_wall_s() -> float:
    start = time.monotonic()
    result = subprocess.run(
        ["bash", "scripts/run_tests.sh"], cwd=REPO_ROOT, capture_output=True, text=True, check=False
    )
    elapsed = time.monotonic() - start
    if result.returncode != 0:
        raise RuntimeError(
            f"scripts/run_tests.sh exited {result.returncode}:\n{result.stdout[-2000:]}"
        )
    return elapsed


def measure_fabtwin_throughput_and_rss(tmp_dir: Path) -> tuple[float, float]:
    sim = REPO_ROOT / "build" / "bin" / "fabtwin_sim"
    if not sim.exists():
        raise RuntimeError(f"{sim} not found; run scripts/build.sh first")
    manifest_path = tmp_dir / "bench_run.manifest.json"
    out_path = tmp_dir / "bench_run.ndjson"
    result = subprocess.run(
        [
            "/usr/bin/time",
            "-v",
            str(sim),
            "--config",
            str(HEALTHY_CONFIG),
            "--out",
            str(out_path),
            "--manifest",
            str(manifest_path),
            "--log-level",
            "error",
        ],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        raise RuntimeError(f"fabtwin_sim exited {result.returncode}:\n{result.stderr[-2000:]}")

    rss_match = re.search(r"Maximum resident set size \(kbytes\):\s*(\d+)", result.stderr)
    if rss_match is None:
        raise RuntimeError(
            f"could not parse peak RSS from /usr/bin/time -v output:\n{result.stderr}"
        )
    peak_rss_kb = float(rss_match.group(1))

    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    throughput = manifest["summary"]["throughput_wafers_per_hour"]
    return float(throughput), peak_rss_kb


def regressions(entry: dict, history: list[dict]) -> list[dict]:
    if len(history) < 3:
        return []
    found = []
    for metric, (direction, threshold) in REGRESSION_RULES.items():
        prior_values = [h[metric] for h in history if metric in h]
        if len(prior_values) < 3:
            continue
        baseline = statistics.median(prior_values)
        latest = entry[metric]
        if baseline == 0:
            continue
        pct_change = (latest - baseline) / baseline
        is_regression = (direction == "higher_is_worse" and pct_change > threshold) or (
            direction == "lower_is_worse" and pct_change < -threshold
        )
        if is_regression:
            found.append(
                {
                    "metric": metric,
                    "latest": latest,
                    "baseline_median": baseline,
                    "pct_change": pct_change,
                }
            )
    return found


def main(argv: list[str]) -> int:
    label = argv[1] if len(argv) > 1 else "manual"

    history: list[dict] = []
    if HISTORY_PATH.exists():
        for line in HISTORY_PATH.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if line:
                history.append(json.loads(line))

    print("Measuring test suite wall time...")
    test_suite_wall_s = measure_test_suite_wall_s()

    with tempfile.TemporaryDirectory(prefix="fabsim-bench-") as tmp:
        print("Measuring FabTwin throughput and peak memory...")
        throughput, peak_rss_kb = measure_fabtwin_throughput_and_rss(Path(tmp))

    entry = {
        "timestamp": datetime.now(UTC).isoformat(),
        "label": label,
        "git_commit": git_commit(),
        "test_suite_wall_s": round(test_suite_wall_s, 3),
        "fabtwin_throughput_wph": round(throughput, 3),
        "fabtwin_peak_rss_kb": peak_rss_kb,
    }

    found = regressions(entry, history)

    HISTORY_PATH.parent.mkdir(parents=True, exist_ok=True)
    with HISTORY_PATH.open("a", encoding="utf-8") as f:
        f.write(json.dumps(entry) + "\n")

    print(f"\nrecorded: {json.dumps(entry, indent=2)}")
    if found:
        print(
            f"\n{len(found)} regression(s) against the trailing median of {len(history)} prior run(s):"
        )
        for r in found:
            print(
                f"  {r['metric']}: {r['latest']:.3f} vs baseline {r['baseline_median']:.3f} "
                f"({r['pct_change']:+.1%})"
            )
    elif len(history) < 3:
        print(f"\n(need at least 3 prior entries to check for regressions; have {len(history)})")
    else:
        print("\nno regressions")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
