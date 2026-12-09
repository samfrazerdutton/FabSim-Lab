"""Run management: start a real FabTwin simulation as a subprocess, track
its status from the real files it writes, and let a caller tail its live
NDJSON output. This module adds no simulation logic of its own -- it is
process management and file reading around `build/bin/fabtwin_sim`, the
same binary `scripts/demo.sh` runs.
"""

from __future__ import annotations

import json
import re
import subprocess
import threading
import time
import uuid
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[3]
CONFIG_DIR = (REPO_ROOT / "projects" / "fabtwin" / "config").resolve()
RUNS_DIR = REPO_ROOT / "runs" / "dashboard"
FABTWIN_SIM = REPO_ROOT / "build" / "bin" / "fabtwin_sim"

# Config names and override paths are used to build a subprocess argv list
# (never a shell command), so there is no injection risk either way -- this
# is still real input validation: a name outside this shape cannot be a
# config this repository ships, and a malformed override path is a caller
# bug worth rejecting rather than silently passing fabtwin_sim's own
# ConfigError through unexplained.
_VALID_CONFIG_NAME = re.compile(r"^[A-Za-z0-9_.-]+\.json$")
_VALID_OVERRIDE_PATH = re.compile(r"^[A-Za-z0-9_.]+$")


class RunError(ValueError):
    """A caller-facing problem with a run request (bad config, bad override,
    binary not built) -- mapped to HTTP 400/404 at the route, never a 500."""


@dataclass
class RunRecord:
    run_id: str
    config: str
    overrides: dict[str, str]
    started_at: str
    state: str = "running"  # running | completed | failed
    exit_code: int | None = None
    process: subprocess.Popen[str] | None = field(default=None, repr=False)

    @property
    def dir(self) -> Path:
        return RUNS_DIR / self.run_id

    @property
    def events_path(self) -> Path:
        return self.dir / "events.ndjson"

    @property
    def manifest_path(self) -> Path:
        return self.dir / "manifest.json"

    def status_dict(self) -> dict[str, Any]:
        d: dict[str, Any] = {
            "run_id": self.run_id,
            "config": self.config,
            "overrides": self.overrides,
            "started_at": self.started_at,
            "state": self.state,
            "exit_code": self.exit_code,
        }
        if self.manifest_path.exists():
            try:
                manifest = json.loads(self.manifest_path.read_text(encoding="utf-8"))
                d["summary"] = manifest.get("summary")
            except (json.JSONDecodeError, OSError):
                pass
        return d


class RunManager:
    """In-memory registry of runs started by this backend process. A
    restarted backend loses the registry (state, exit_code bookkeeping) but
    not the on-disk events/manifest files a finished run already wrote --
    re-discovered by list_runs_on_disk() if ever needed, though the
    in-memory registry is what the routes use today."""

    def __init__(self) -> None:
        self._runs: dict[str, RunRecord] = {}
        self._lock = threading.Lock()
        RUNS_DIR.mkdir(parents=True, exist_ok=True)

    def list_configs(self) -> list[dict[str, Any]]:
        configs = []
        for path in sorted(CONFIG_DIR.glob("*.json")):
            try:
                raw = json.loads(path.read_text(encoding="utf-8"))
            except json.JSONDecodeError:
                continue
            configs.append(
                {
                    "name": path.name,
                    "facility_id": raw.get("facility_id"),
                    "tool_id": raw.get("tool_id"),
                    "lot_size": raw.get("lot", {}).get("size"),
                    "recipe_id": raw.get("lot", {}).get("recipe_id"),
                }
            )
        return configs

    def start_run(self, config_name: str, overrides: dict[str, str]) -> RunRecord:
        if not _VALID_CONFIG_NAME.match(config_name):
            raise RunError(f"invalid config name '{config_name}'")
        config_path = (CONFIG_DIR / config_name).resolve()
        if config_path.parent != CONFIG_DIR or not config_path.is_file():
            raise RunError(f"unknown config '{config_name}'")
        for key in overrides:
            if not _VALID_OVERRIDE_PATH.match(key):
                raise RunError(f"invalid override path '{key}'")
        if not FABTWIN_SIM.exists():
            raise RunError(f"{FABTWIN_SIM} not found; run scripts/build.sh first")

        run_id = time.strftime("%Y%m%dT%H%M%S") + "-" + uuid.uuid4().hex[:8]
        record = RunRecord(
            run_id=run_id,
            config=config_name,
            overrides=dict(overrides),
            started_at=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        )
        record.dir.mkdir(parents=True, exist_ok=True)

        args = [
            str(FABTWIN_SIM),
            "--config",
            str(config_path),
            "--out",
            str(record.events_path),
            "--manifest",
            str(record.manifest_path),
            "--log-level",
            "warn",
        ]
        for key, value in overrides.items():
            args += ["--set", f"{key}={value}"]

        record.process = subprocess.Popen(
            args, cwd=REPO_ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
        )
        with self._lock:
            self._runs[run_id] = record

        def _wait() -> None:
            process = record.process
            assert process is not None
            exit_code = process.wait()
            record.exit_code = exit_code
            record.state = "completed" if exit_code == 0 else "failed"

        threading.Thread(target=_wait, daemon=True).start()
        return record

    def get(self, run_id: str) -> RunRecord | None:
        with self._lock:
            return self._runs.get(run_id)

    def list_runs(self) -> list[dict[str, Any]]:
        with self._lock:
            records = list(self._runs.values())
        return [r.status_dict() for r in sorted(records, key=lambda r: r.run_id, reverse=True)]


manager = RunManager()
