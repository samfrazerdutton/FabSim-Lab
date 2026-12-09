# FabSim-Lab dashboard

Phase 7's dashboard: a FastAPI backend serving real data from the C++
simulators, and a React + TypeScript frontend. See
[`backend/README.md`](backend/README.md) and
[`frontend/README.md`](frontend/README.md) for each half.

## Quick start

```bash
# terminal 1 -- backend
python3 -m pip install fastapi==0.135.1 uvicorn==0.41.0
cd dashboard/backend && python3 -m uvicorn app.main:app --reload --port 8000

# terminal 2 -- frontend
cd dashboard/frontend && npm install && npm run dev
```

Open `http://localhost:5173`.

## What's real, what isn't

ROADMAP.md's Phase 7 names eight dashboard views. Three are built and
wired to live backend data end to end — Overview, Digital Twin, Benchmarks
— verified by actually running both halves together: starting a real
`fabtwin_sim` subprocess, watching its real NDJSON log stream live over a
WebSocket to completion, and recording a real benchmark measurement (the
full C++ test suite plus a timed, memory-profiled FabTwin run). The other
five are not built, and are not pretending to be: they are not linked from
the nav bar at all, and navigating to one of their paths directly shows an
honest "not built yet" page rather than a broken link or a disabled-looking
fake control. See each README for the detail, and `NEXT_SESSION.md` for
what's left.

GPU kernel optimization (the other half of Phase 7's "optimization and
dashboard" scope) is not attempted here: it needs real CUDA kernels to
measure a genuine before/after against, and WaferVision's CUDA kernels do
not exist yet (see `ROADMAP.md`'s Phase 3 status) — this project's own
rule against claiming GPU acceleration without kernels that actually
execute applies here too. Benchmark history with regression detection and
basic memory profiling (both named in the same Phase 7 scope line) are
real and built — see `scripts/record_benchmark.py` and the Benchmarks
view.
