# FabSim-Lab dashboard frontend

React + TypeScript, built with Vite. Talks to the real backend in
[`../backend`](../backend) — no mock data, no fixtures, nothing hardcoded.

## Quick start

Needs the backend running first (see `../backend/README.md`):

```bash
cd dashboard/frontend
npm install
npm run dev
```

Opens on `http://localhost:5173`. The dev server proxies `/api` to
`http://127.0.0.1:8000` (`vite.config.ts`), so the app code never hardcodes
a backend port.

## What's real here

Three of the eight views Phase 7 names in
[`../../ROADMAP.md`](../../ROADMAP.md) are built and wired to live backend
data:

| View | What it does |
|---|---|
| Overview | Lists real `projects/fabtwin/config/*.json` configs, starts a real `fabtwin_sim` run, lists runs this backend process has started |
| Digital Twin | Opens a real WebSocket to one run's live NDJSON stream and charts chamber pressure as the simulator actually writes it |
| Benchmarks | Reads real measured history (`benchmarks/history.jsonl`) and triggers a real new measurement (`scripts/record_benchmark.py`, ~5-10s) |

The other five (Wafer Inspection, Predictive Maintenance, Equipment
Control, Encrypted Analytics, System Health) are **not built**. They are
not in the nav bar (`src/components/NavBar.tsx`) at all — per this
project's own rule ("no fake buttons, no hardcoded success messages, an
unimplemented control is absent, not decorative"), there is nothing
pretending to be a working view. Navigating to one of their paths directly
shows an honest "not built yet" page (`src/pages/NotBuilt.tsx`) rather than
a broken link or a disguised stub.

## Code layout

```
src/
  api.ts              fetch/WebSocket wrappers over the real REST API -- no mock mode
  types.ts            TypeScript types mirroring the backend's real JSON shapes
  components/NavBar.tsx
  pages/
    Overview.tsx       start a run, see past runs
    DigitalTwin.tsx     live telemetry chart + snapshot table, one real WebSocket per run
    Benchmarks.tsx      history table + regression warnings + "record a new measurement"
    NotBuilt.tsx         honest placeholder for the five views above
```

## A real environment finding from building this

Vite's default file watcher (inotify-based) does not reliably see changes
written through the Windows filesystem path to a file on this WSL2 VM's
`/mnt/c/...` (9p/DrvFs) mount -- confirmed directly: an edit saved that way
did not trigger hot-reload until the dev server was restarted.
`vite.config.ts` turns on `server.watch.usePolling` for exactly this
reason; see the comment there.

## Verifying this actually works

No automated frontend test suite exists yet (the backend has one — see
`../backend/README.md`). What's documented here was checked directly, not
assumed: `npm run build` (type-checks and bundles cleanly), `npm run lint`
(zero warnings), and a real headless-browser pass (Playwright, installed
ad hoc, not a project dependency) driving the built app against a running
backend — started a real run, watched its real WebSocket stream 418 real
events to completion, recorded a real benchmark measurement, and loaded a
`NotBuilt` placeholder — with zero browser console errors.
