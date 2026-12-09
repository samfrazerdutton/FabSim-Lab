#!/usr/bin/env bash
# Run the checks that .github/workflows/ci.yml runs, locally.
#
#   scripts/ci_local.sh            run every check that can run here
#   scripts/ci_local.sh --list     list the checks and what each needs
#
# This exists because CI has to be verifiable before it has ever executed on a
# runner. Each check below mirrors a CI job; a check whose tool is missing is
# reported as SKIP with the reason, never silently passed.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "${REPO_ROOT}"

# Build parallelism for the three C++ build-and-test passes below. Defaults
# to every core, same as before FabCrypt existed. Override with
# FABSIM_CI_JOBS=N on a memory-constrained machine: a WSL2 VM capped at 11GB
# RAM (a real `.wslconfig` on the reference machine) was observed to run out
# of memory at -j "$(nproc)" (16) once a full build+ctest pass started
# actually linking and running FabCrypt's OpenFHE-backed targets, rather
# than failing fast on a compile error as every earlier phase's pass did.
BUILD_JOBS="${FABSIM_CI_JOBS:-$(getconf _NPROCESSORS_ONLN)}"

# rustup puts cargo on PATH via shell rc files sourced by login shells only;
# a plain non-login `bash script.sh` invocation (common from automation)
# never sees it otherwise. Source it directly so the cross-language check
# below does not depend on how this script happens to be invoked.
if [ -f "${HOME}/.cargo/env" ]; then
    # shellcheck disable=SC1091
    . "${HOME}/.cargo/env"
fi

PASS=0
FAIL=0
SKIP=0
RESULTS=()

green() { printf '\033[32m%s\033[0m' "$1"; }
red()   { printf '\033[31m%s\033[0m' "$1"; }
amber() { printf '\033[33m%s\033[0m' "$1"; }

report() {
    local status="$1" name="$2" detail="${3:-}"
    case "${status}" in
        PASS) PASS=$((PASS + 1)); printf '  %s  %s\n' "$(green PASS)" "${name}" ;;
        FAIL) FAIL=$((FAIL + 1)); printf '  %s  %s  %s\n' "$(red FAIL)" "${name}" "${detail}" ;;
        SKIP) SKIP=$((SKIP + 1)); printf '  %s  %s  (%s)\n' "$(amber SKIP)" "${name}" "${detail}" ;;
    esac
    RESULTS+=("${status} ${name} ${detail}")
}

run_check() {
    local name="$1"; shift
    if "$@" > /tmp/fabsim_ci_check.log 2>&1; then
        report PASS "${name}"
    else
        report FAIL "${name}" "see output below"
        echo "    ----- output -----"
        sed 's/^/    /' /tmp/fabsim_ci_check.log | tail -30
        echo "    ------------------"
    fi
}

if [ "${1:-}" = "--list" ]; then
    sed -n '/^# Checks mirrored from CI/,/^# End of list/p' "$0" | sed 's/^# \{0,1\}//'
    exit 0
fi

# Checks mirrored from CI
#   cpp-release          configure + build Release with -Werror, then ctest
#   cpp-debug            the same in Debug
#   cpp-clang            the same with clang, if clang++ is present
#   schemas-json         every schema file parses as JSON
#   schema-conformance   validate real emitted events against the schemas
#   determinism          two separate processes must produce identical logs
#   clang-format         formatting check with the pinned formatter
#   clang-tidy           static analysis with the pinned linter
#   docs                 internal links, required documents, declared counts
#   ruff / mypy          Python lint, format and types
#   fabpredict           unit tests for FabPredict's detectors (needs numpy)
#   dashboard-backend    unit tests for the dashboard's FastAPI backend
#                        (needs fastapi, uvicorn, httpx)
#   cross-language       FabControl: C++ vs Rust transition-table oracle
#   demo                 the documented demonstration actually runs
#   integrated           Phase 6: fabsim_unified_demo + FabPredict + FabCrypt,
#                        one combined log, start to finish (needs OpenFHE)
# End of list

echo "FabSim-Lab local CI  (mirrors .github/workflows/ci.yml)"
echo "repo: ${REPO_ROOT}"
echo

# --- C++ builds and tests --------------------------------------------------
echo "C++ build and test"
for cfg in Release Debug; do
    dir="build-ci-$(echo "${cfg}" | tr '[:upper:]' '[:lower:]')"
    if cmake -S . -B "${dir}" -DCMAKE_BUILD_TYPE="${cfg}" -DFABSIM_WERROR=ON \
             -DFABSIM_ENABLE_CUDA=OFF > /tmp/fabsim_ci_cfg.log 2>&1 \
       && cmake --build "${dir}" -j "${BUILD_JOBS}" >> /tmp/fabsim_ci_cfg.log 2>&1; then
        if (cd "${dir}" && ctest --output-on-failure > /tmp/fabsim_ci_test.log 2>&1); then
            report PASS "cpp-${cfg,,} build (-Werror) and ctest"
        else
            report FAIL "cpp-${cfg,,} ctest" ""
            tail -30 /tmp/fabsim_ci_test.log | sed 's/^/    /'
        fi
    else
        report FAIL "cpp-${cfg,,} build (-Werror)" ""
        grep -E "error|Error" /tmp/fabsim_ci_cfg.log | head -20 | sed 's/^/    /'
    fi
    rm -rf "${dir}"
done

if command -v clang++ > /dev/null 2>&1; then
    if CXX=clang++ cmake -S . -B build-ci-clang -DCMAKE_BUILD_TYPE=Release \
            -DFABSIM_WERROR=ON > /tmp/fabsim_ci_clang.log 2>&1 \
       && cmake --build build-ci-clang -j "${BUILD_JOBS}" \
            >> /tmp/fabsim_ci_clang.log 2>&1 \
       && (cd build-ci-clang && ctest > /dev/null 2>&1); then
        report PASS "cpp-clang build (-Werror) and ctest"
    else
        report FAIL "cpp-clang build (-Werror)" ""
        grep -E "error" /tmp/fabsim_ci_clang.log | head -20 | sed 's/^/    /'
    fi
    rm -rf build-ci-clang
else
    report SKIP "cpp-clang" "clang++ not installed"
fi

# Everything below needs a build to exist.
if [ ! -x build/bin/fabtwin_sim ]; then
    echo
    echo "building ./build for the remaining checks"
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release > /dev/null 2>&1
    cmake --build build -j "${BUILD_JOBS}" > /dev/null 2>&1
fi

# --- schemas ---------------------------------------------------------------
echo
echo "schemas"
if command -v python3 > /dev/null 2>&1; then
    run_check "schemas-json (every file parses)" python3 -c "
import glob, json, sys
for path in sorted(glob.glob('shared/schemas/v1/*.json')):
    json.load(open(path, encoding='utf-8'))
print(len(glob.glob('shared/schemas/v1/*.json')), 'schemas parsed')
"
    run_check "schema-conformance (real events)" python3 tests/test_schema_conformance.py
else
    report SKIP "schemas-json" "python3 not installed"
    report SKIP "schema-conformance" "python3 not installed"
fi

# --- determinism across processes -----------------------------------------
echo
echo "reproducibility"
if command -v python3 > /dev/null 2>&1; then
    mkdir -p runs
    ./build/bin/fabtwin_sim --config projects/fabtwin/config/smoke.json \
        --out runs/ci_a.ndjson --log-level error > /dev/null 2>&1
    ./build/bin/fabtwin_sim --config projects/fabtwin/config/smoke.json \
        --out runs/ci_b.ndjson --log-level error > /dev/null 2>&1
    run_check "determinism (two processes, identical logs)" python3 -c "
import json, sys
def strip(path):
    rows = []
    for line in open(path, encoding='utf-8'):
        line = line.strip()
        if not line:
            continue
        event = json.loads(line)
        event.pop('timestamp_utc', None)
        rows.append(json.dumps(event, sort_keys=True))
    return rows
a, b = strip('runs/ci_a.ndjson'), strip('runs/ci_b.ndjson')
assert a, 'the run produced no events'
assert len(a) == len(b), f'event counts differ: {len(a)} vs {len(b)}'
for i, (x, y) in enumerate(zip(a, b)):
    assert x == y, f'diverge at event {i}'
print(f'{len(a)} events identical across two processes')
"
    rm -f runs/ci_a.ndjson runs/ci_b.ndjson
else
    report SKIP "determinism" "python3 not installed"
fi

# --- formatting ------------------------------------------------------------
echo
echo "formatting and documentation"
if python3 -c "import clang_format" > /dev/null 2>&1 || command -v clang-format > /dev/null 2>&1; then
    run_check "clang-format (pinned 19.1.7)" bash scripts/format.sh --check
else
    report SKIP "clang-format" "install with: python3 -m pip install clang-format==19.1.7"
fi

if python3 -c "import clang_tidy" > /dev/null 2>&1 || command -v clang-tidy > /dev/null 2>&1; then
    run_check "clang-tidy (pinned 19.1.0)" bash scripts/tidy.sh
else
    report SKIP "clang-tidy" "install with: python3 -m pip install clang-tidy==19.1.0"
fi

if command -v python3 > /dev/null 2>&1; then
    run_check "docs (links, required files, declared counts)" python3 scripts/check_docs.py
else
    report SKIP "docs" "python3 not installed"
fi

if python3 -m ruff --version > /dev/null 2>&1; then
    run_check "ruff check" python3 -m ruff check scripts tests projects/fabpredict dashboard/backend
    run_check "ruff format" python3 -m ruff format --check scripts tests projects/fabpredict \
        dashboard/backend
else
    report SKIP "ruff" "install with: python3 -m pip install ruff==0.8.4"
fi

if python3 -m mypy --version > /dev/null 2>&1; then
    run_check "mypy" python3 -m mypy scripts tests projects/fabpredict/src projects/fabpredict/tests \
        dashboard/backend/app dashboard/backend/tests
else
    report SKIP "mypy" "install with: python3 -m pip install mypy==1.14.0"
fi

if python3 -c "import numpy" > /dev/null 2>&1; then
    run_check "fabpredict unit tests" env PYTHONPATH="projects/fabpredict/src" \
        python3 -m unittest discover -s projects/fabpredict/tests -p "test_*.py"
else
    report SKIP "fabpredict unit tests" "install with: python3 -m pip install numpy==2.4.4"
fi

if python3 -c "import fastapi, httpx" > /dev/null 2>&1; then
    run_check "dashboard backend unit tests" env PYTHONPATH="dashboard/backend" \
        python3 -m unittest discover -s dashboard/backend/tests -p "test_*.py"
else
    report SKIP "dashboard backend unit tests" \
        "install with: python3 -m pip install fastapi==0.135.1 uvicorn==0.41.0 httpx==0.28.1"
fi

# --- FabControl's differential oracle --------------------------------------
echo
echo "cross-language differential test"
if command -v cargo > /dev/null 2>&1; then
    run_check "cross-language (C++ vs Rust transition table)" \
        python3 tests/test_cross_language_transitions.py
else
    report SKIP "cross-language" "cargo not on PATH; install rustup"
fi

# --- the documented demonstration -----------------------------------------
echo
echo "demonstration"
run_check "demo smoke configuration runs" bash scripts/demo.sh smoke
if [ -x build/bin/fabsim_unified_demo ] && [ -x build/bin/fabcrypt_demo ]; then
    run_check "integrated pipeline (Phase 6)" bash scripts/integrated_demo.sh \
        projects/fabtwin/config/smoke.json
else
    report SKIP "integrated pipeline (Phase 6)" \
        "fabsim_unified_demo or fabcrypt_demo not built (needs OpenFHE for the latter)"
fi

# --- summary ---------------------------------------------------------------
echo
echo "================================================================"
printf ' %s  %s  %s\n' "$(green "${PASS} passed")" "$(red "${FAIL} failed")" \
       "$(amber "${SKIP} skipped")"
echo "================================================================"
if [ "${SKIP}" -gt 0 ]; then
    echo
    echo "Skipped checks are reported, not assumed to pass. CI installs the"
    echo "tools they need, so they run there."
fi
[ "${FAIL}" -eq 0 ] || exit 1
