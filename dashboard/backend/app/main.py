"""FabSim-Lab dashboard backend.

Serves real data from real C++ simulator runs: a REST API to list configs
and past runs, start a new one, and read benchmark history; a WebSocket to
stream one run's NDJSON log live as fabtwin_sim writes it.

    PYTHONPATH=dashboard/backend uvicorn app.main:app --reload --port 8000
"""

from __future__ import annotations

import asyncio
import contextlib
from typing import Any

from fastapi import FastAPI, HTTPException, WebSocket, WebSocketDisconnect
from fastapi.middleware.cors import CORSMiddleware
from pydantic import BaseModel

from . import benchmarks, runs

app = FastAPI(title="FabSim-Lab dashboard")

# The frontend dev server runs on a different port (Vite default 5173) on
# the same machine; this is a local educational simulator with no real
# users, so a permissive but explicitly-enumerated local origin list is the
# right tradeoff -- not a wildcard against the public internet.
app.add_middleware(
    CORSMiddleware,
    allow_origins=["http://localhost:5173", "http://127.0.0.1:5173"],
    allow_methods=["*"],
    allow_headers=["*"],
)


@app.get("/api/health")
def health() -> dict[str, Any]:
    return {"status": "ok", "fabtwin_sim_built": runs.FABTWIN_SIM.exists()}


@app.get("/api/configs")
def list_configs() -> list[dict[str, Any]]:
    return runs.manager.list_configs()


class StartRunRequest(BaseModel):
    config: str
    overrides: dict[str, str] = {}


@app.post("/api/runs")
def start_run(req: StartRunRequest) -> dict[str, Any]:
    try:
        record = runs.manager.start_run(req.config, req.overrides)
    except runs.RunError as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc
    return record.status_dict()


@app.get("/api/runs")
def list_runs() -> list[dict[str, Any]]:
    return runs.manager.list_runs()


@app.get("/api/runs/{run_id}")
def get_run(run_id: str) -> dict[str, Any]:
    record = runs.manager.get(run_id)
    if record is None:
        raise HTTPException(status_code=404, detail=f"no such run '{run_id}'")
    return record.status_dict()


@app.websocket("/api/runs/{run_id}/stream")
async def stream_run(websocket: WebSocket, run_id: str) -> None:
    record = runs.manager.get(run_id)
    if record is None:
        await websocket.close(code=4404, reason=f"no such run '{run_id}'")
        return
    await websocket.accept()
    with contextlib.suppress(WebSocketDisconnect):
        await _tail_events(websocket, record)


async def _tail_events(websocket: WebSocket, record: runs.RunRecord) -> None:
    """Pushes each real event from the run's own NDJSON file, in the order
    the simulator wrote it, as soon as each line is flushed to disk -- a
    real `tail -f`, not a replay of a pre-recorded fixture."""
    path = record.events_path
    position = 0
    while True:
        file_size = path.stat().st_size if path.exists() else 0
        if path.exists():
            with path.open(encoding="utf-8") as f:
                f.seek(position)
                for line in f:
                    if not line.endswith("\n"):
                        break  # a partial line the writer has not finished flushing
                    stripped = line.strip()
                    if stripped:
                        await websocket.send_text(stripped)
                    position += len(line)
        if record.state != "running" and position >= file_size:
            await websocket.send_json(
                {"_fabsim_stream": "done", "state": record.state, "exit_code": record.exit_code}
            )
            await websocket.close()
            return
        await asyncio.sleep(0.2)


@app.get("/api/benchmarks")
def get_benchmarks() -> dict[str, Any]:
    return benchmarks.history_with_regressions()


class RecordBenchmarkRequest(BaseModel):
    label: str = "dashboard"


@app.post("/api/benchmarks/record")
def record_benchmark_route(req: RecordBenchmarkRequest) -> dict[str, Any]:
    try:
        return benchmarks.record(req.label)
    except benchmarks.BenchmarkError as exc:
        raise HTTPException(status_code=500, detail=str(exc)) from exc
