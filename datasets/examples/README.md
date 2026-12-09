# Example datasets

Small, committed outputs so a reviewer can see what FabSim-Lab produces without
building anything.

| File | What it is |
|---|---|
| `smoke_run.ndjson` | 418 events from a 2-wafer run of `projects/fabtwin/config/smoke.json`, seed 20261208 |
| `smoke_run.manifest.json` | the configuration that produced it, the run summary, and the (empty) fault schedule |

## All data here is simulated

Every byte is output from the simulation in this repository. **None of it is
measured from real equipment**, and it must not be presented as if it were. The
physical models behind it are simplified and uncalibrated — see
[`projects/fabtwin/docs/MODELS.md`](../../projects/fabtwin/docs/MODELS.md).

## Reproducing it

Byte-for-byte, except for the wall-clock `timestamp_utc` field:

```bash
build/bin/fabtwin_sim --config projects/fabtwin/config/smoke.json \
                      --out /tmp/check.ndjson --log-level error

python3 - <<'PY'
import json
def strip(path):
    rows = []
    for line in open(path, encoding="utf-8"):
        if line.strip():
            e = json.loads(line); e.pop("timestamp_utc")
            rows.append(json.dumps(e, sort_keys=True))
    return rows
a = strip("datasets/examples/smoke_run.ndjson")
b = strip("/tmp/check.ndjson")
assert a == b, "the run did not reproduce"
print(f"{len(a)} events reproduced exactly")
PY
```

That is the same comparison `scripts/ci_local.sh` and the `determinism` CI job
make, and the reason it works is in
[`projects/fabtwin/README.md#determinism`](../../projects/fabtwin/README.md#determinism).

## Reading it

One JSON object per line, against the schemas in
[`shared/schemas/v1/`](../../shared/schemas/v1/):

```bash
head -1 datasets/examples/smoke_run.ndjson | python3 -m json.tool

# event types and counts
python3 -c "
import collections, json
c = collections.Counter(json.loads(l)['event_type']
                        for l in open('datasets/examples/smoke_run.ndjson'))
print(c)
"

# the wafer lifecycle, in order
grep '\"event_type\":\"wafer.process_event\"' datasets/examples/smoke_run.ndjson \
  | python3 -c "
import json, sys
for line in sys.stdin:
    e = json.loads(line)
    p = e['payload']
    print(f\"{e['sim_time_s']:8.2f}  {p['wafer_id']:<12} {p['stage']}\")
"

# chamber pressure through the run
grep '\"equipment_id\":\"ETCH-01\"' datasets/examples/smoke_run.ndjson \
  | python3 -c "
import json, sys
for line in sys.stdin:
    e = json.loads(line)
    s = e['payload'].get('sensors', {})
    if 'chamber_pressure' in s:
        print(f\"{e['sim_time_s']:8.2f}  {s['chamber_pressure']['value']:12.4f} Pa\")
"
```

## Why only a smoke run is committed

The larger demonstration runs (`two_chamber_etch` at 7875 events / 5.9 MB and
`faults_demo` at 8465 events) are **not** committed. They are exactly
reproducible from their configuration and seed, so committing them would add
megabytes to the repository to store something `scripts/demo.sh` regenerates in
0.2 seconds. `runs/` is gitignored for the same reason.

This 280 KB smoke run is committed because it is small enough not to matter and
it lets a reviewer look at the data format before deciding whether to build
anything.
