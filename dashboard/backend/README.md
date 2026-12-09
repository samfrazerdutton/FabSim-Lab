# FabSim-Lab dashboard backend

FastAPI backend serving real data: a REST API over real C++ simulator
subprocesses and real benchmark measurements, plus a WebSocket that tails
one run's NDJSON log live as `fabtwin_sim` writes it. No mock data, no
canned responses — every endpoint either returns something read from a
real file or subprocess, or returns a real error.

## Quick start

```bash
python3 -m pip install fastapi==0.135.1 uvicorn==0.41.0
cd dashboard/backend
python3 -m uvicorn app.main:app --reload --port 8000
```

Needs `build/bin/fabtwin_sim` built (`scripts/build.sh`) for anything that
actually starts a run; `GET /api/health` reports whether it's there.

## API

| Method | Path | Does |
|---|---|---|
| GET | `/api/health` | real liveness check, including whether `fabtwin_sim` is built |
| GET | `/api/configs` | lists the real `projects/fabtwin/config/*.json` files |
| POST | `/api/runs` | starts a real `fabtwin_sim` subprocess (`{"config": "...", "overrides": {"run.seed": "7"}}`) |
| GET | `/api/runs` | lists runs this backend process has started, with their real manifest summary once finished |
| GET | `/api/runs/{run_id}` | one run's status |
| WS | `/api/runs/{run_id}/stream` | tails that run's real NDJSON file live, one JSON message per event, a final `{"_fabsim_stream": "done", ...}` when it finishes |
| GET | `/api/benchmarks` | real measured history (`benchmarks/history.jsonl`) plus regression flags |
| POST | `/api/benchmarks/record` | runs `scripts/record_benchmark.py` for real (~5-10s: the full C++ test suite plus one FabTwin run under `/usr/bin/time -v`) |

`config` names and override paths are validated (a real security
consideration, not just input hygiene): `config` must be a bare filename
matching an existing file in `projects/fabtwin/config/`, rejecting any
path-traversal attempt; override keys must match
`^[A-Za-z0-9_.]+$`. Neither ever reaches a shell — every subprocess call
passes an argv list, never `shell=True` — but the validation still rejects
a malformed request with a clear 400 rather than a confusing failure
further down.

## Code layout

```
app/
  main.py          FastAPI app: every route above
  runs.py           RunManager -- starts/tracks real fabtwin_sim subprocesses
  benchmarks.py      reads benchmarks/history.jsonl, imports scripts/record_benchmark.py's
                     own regressions() function so the CLI and the API can never disagree
tests/
  test_runs.py       validation tests (no build needed) + one real-run test (skipped if
                     fabtwin_sim isn't built, the same convention projects/fabpredict uses)
  test_benchmarks.py  regression math tested against synthetic history (no subprocess needed)
                      + one real-recording test (skipped the same way)
```

## Tests

```bash
PYTHONPATH=. python3 -m unittest discover -s tests -p "test_*.py"
```

16 test cases: regression-detection math (stable/slower/lower-throughput/
higher-memory/noise/insufficient-history), REST input validation (path
traversal, unknown config, malformed override, unknown run id), and two
tests that actually start a real `fabtwin_sim` run and a real benchmark
measurement — both skipped with a clear reason when the C++ build isn't
present, never silently passed.
