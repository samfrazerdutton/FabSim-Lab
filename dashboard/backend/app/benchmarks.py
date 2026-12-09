"""Benchmark history endpoints.

GET /api/benchmarks reads real measured history from benchmarks/history.jsonl
and reports real regression flags, computed with the exact same rules
scripts/record_benchmark.py uses (imported, not re-typed, so the CLI and the
API can never disagree about what counts as a regression). POST
/api/benchmarks/record runs that script as a subprocess -- this module never
writes to history.jsonl itself.
"""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[3]
RECORD_SCRIPT = REPO_ROOT / "scripts" / "record_benchmark.py"

sys.path.insert(0, str(REPO_ROOT / "scripts"))
import record_benchmark  # noqa: E402  (sys.path must be set up first)


class BenchmarkError(RuntimeError):
    """A real failure running or reading benchmarks -- mapped to HTTP 500 at
    the route with the real error message, never swallowed."""


def read_history() -> list[dict[str, Any]]:
    if not record_benchmark.HISTORY_PATH.exists():
        return []
    entries = []
    for line in record_benchmark.HISTORY_PATH.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line:
            entries.append(json.loads(line))
    return entries


def history_with_regressions() -> dict[str, Any]:
    history = read_history()
    latest_regressions = []
    if history:
        latest_regressions = record_benchmark.regressions(history[-1], history[:-1])
    return {"history": history, "regressions": latest_regressions}


def record(label: str) -> dict[str, Any]:
    result = subprocess.run(
        [sys.executable, str(RECORD_SCRIPT), label],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        check=False,
        timeout=120,
    )
    if result.returncode != 0:
        raise BenchmarkError(
            f"record_benchmark.py exited {result.returncode}:\n{result.stdout}\n{result.stderr}"
        )
    history = read_history()
    if not history:
        raise BenchmarkError("record_benchmark.py succeeded but wrote no history entry")
    return history_with_regressions()
