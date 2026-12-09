#!/usr/bin/env bash
# Run the FabSim-Lab demonstration and print what it produced.
#
#   scripts/demo.sh            run both the healthy and the faulted lot
#   scripts/demo.sh healthy    just the healthy reference run
#   scripts/demo.sh faults     just the fault-injection run
#   scripts/demo.sh smoke      the fastest run that still exercises every path
#
# Output goes to runs/ (gitignored). Each run writes an NDJSON event log you
# can read with head/grep/jq, and a JSON manifest holding the configuration
# that produced it, the run summary, and the ground-truth fault schedule.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "${REPO_ROOT}"

BUILD_DIR="${FABSIM_BUILD_DIR:-build}"
SIM="${BUILD_DIR}/bin/fabtwin_sim"
if [ ! -x "${SIM}" ]; then
    echo "demo.sh: ${SIM} not found. Run scripts/build.sh first." >&2
    exit 2
fi

WHICH="${1:-all}"
mkdir -p runs

run_one() {
    name="$1"
    config="$2"
    echo
    echo "================================================================"
    echo " ${name}"
    echo "   config: ${config}"
    echo "================================================================"
    "${SIM}" --config "${config}" \
             --out "runs/${name}.ndjson" \
             --manifest "runs/${name}.manifest.json" \
             --log-level warn
    echo "   first event:"
    head -1 "runs/${name}.ndjson" | cut -c1-160 | sed 's/^/     /'
    echo "   event counts by type:"
    if command -v python3 >/dev/null 2>&1; then
        python3 - "runs/${name}.ndjson" <<'PYEOF'
import collections, json, sys
counts = collections.Counter()
for line in open(sys.argv[1], encoding="utf-8"):
    line = line.strip()
    if line:
        counts[json.loads(line)["event_type"]] += 1
for event_type, n in sorted(counts.items()):
    print("     %-28s %6d" % (event_type, n))
PYEOF
    fi
}

case "${WHICH}" in
    healthy) run_one healthy projects/fabtwin/config/two_chamber_etch.json ;;
    faults)  run_one faults  projects/fabtwin/config/faults_demo.json ;;
    smoke)   run_one smoke   projects/fabtwin/config/smoke.json ;;
    all)
        run_one healthy projects/fabtwin/config/two_chamber_etch.json
        run_one faults  projects/fabtwin/config/faults_demo.json
        echo
        echo "================================================================"
        echo " healthy versus faulted"
        echo "================================================================"
        if command -v python3 >/dev/null 2>&1; then
            python3 scripts/compare_runs.py runs/healthy.manifest.json runs/faults.manifest.json
        fi
        ;;
    *) echo "demo.sh: unknown target '${WHICH}' (expected healthy|faults|smoke|all)" >&2; exit 2 ;;
esac

echo
echo "Logs and manifests are in runs/. They are gitignored: a run is"
echo "reproducible from its config and seed, so the output does not need to be"
echo "committed."
