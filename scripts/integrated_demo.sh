#!/usr/bin/env bash
# Phase 6: the single command that runs the whole unified pipeline.
#
#   scripts/integrated_demo.sh [config]
#
# One process (fabsim_unified_demo) simulates two facilities -- each a full
# FabTwin ClusterTool lot with WaferVision inspecting every wafer -- plus one
# FabControl-driven qualification chamber, all on one shared event bus,
# writing one combined NDJSON log and one combined manifest.
#
# Everything after that is this script composing already-independent,
# already-tested pieces against that one log:
#   - FabPredict (Python) scores each facility separately -- it matches
#     findings to ground truth by equipment_id alone, so it is run against a
#     per-facility VIEW of the one log (scripts/split_integrated_log.py),
#     never the combined file directly. See that script's own docstring.
#   - FabCrypt aggregates both facilities' real defect statistics straight
#     from the one combined log (fabcrypt_demo --combined-log), since it
#     keys on facility_id, which is not ambiguous even when equipment_ids
#     collide across facilities.
#
# Output goes to runs/integrated/ (gitignored).
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "${REPO_ROOT}"

BUILD_DIR="${FABSIM_BUILD_DIR:-build}"
CONFIG="${1:-projects/fabtwin/config/faults_demo.json}"
OUT_DIR="runs/integrated"

for bin in fabsim_unified_demo fabcrypt_demo; do
    if [ ! -x "${BUILD_DIR}/bin/${bin}" ]; then
        echo "integrated_demo.sh: ${BUILD_DIR}/bin/${bin} not found. Run scripts/build.sh first." >&2
        exit 2
    fi
done

rm -rf "${OUT_DIR}"
mkdir -p "${OUT_DIR}"

echo "================================================================"
echo " 1. FabTwin + WaferVision + FabControl, one process, one log"
echo "    config: ${CONFIG}"
echo "================================================================"
"${BUILD_DIR}/bin/fabsim_unified_demo" --config "${CONFIG}" \
    --out "${OUT_DIR}/events.ndjson" --manifest "${OUT_DIR}/manifest.json" \
    --log-level warn

FACILITIES=$(python3 -c "
import json
m = json.load(open('${OUT_DIR}/manifest.json'))
print(' '.join(f['facility_id'] for f in m['facilities']))
")

echo
echo "================================================================"
echo " 2. FabPredict: one evaluate() per facility, never the combined log"
echo "================================================================"
for facility_id in ${FACILITIES}; do
    echo "--- ${facility_id} ---"
    python3 scripts/split_integrated_log.py "${OUT_DIR}/events.ndjson" "${OUT_DIR}/manifest.json" \
        "${facility_id}" "${OUT_DIR}/${facility_id}.ndjson" "${OUT_DIR}/${facility_id}.manifest.json"
    PYTHONPATH=projects/fabpredict/src python3 -m fabpredict evaluate \
        --log "${OUT_DIR}/${facility_id}.ndjson" --manifest "${OUT_DIR}/${facility_id}.manifest.json" \
        --facility-id "${facility_id}" --out "${OUT_DIR}/${facility_id}.alerts.ndjson"
    echo
done

echo "================================================================"
echo " 3. FabCrypt: encrypted aggregation straight from the one combined log"
echo "================================================================"
mkdir -p "${OUT_DIR}/fabcrypt"
"${BUILD_DIR}/bin/fabcrypt_demo" --combined-log "${OUT_DIR}/events.ndjson" --out "${OUT_DIR}/fabcrypt"

echo
echo "================================================================"
echo " 4. Validating every event this run produced against the shipped schemas"
echo "================================================================"
ALERT_LOGS=""
for facility_id in ${FACILITIES}; do
    ALERT_LOGS="${ALERT_LOGS} ${OUT_DIR}/${facility_id}.alerts.ndjson"
done
python3 tests/test_schema_conformance.py "${OUT_DIR}/events.ndjson" "${OUT_DIR}/fabcrypt/events.ndjson" ${ALERT_LOGS}

echo
echo "Logs, manifests and alerts are in ${OUT_DIR}/. Gitignored: this run is"
echo "reproducible from its config, so the output does not need to be committed."
