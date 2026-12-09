#!/usr/bin/env bash
# Runs every test binary and prints a per-suite and total case count.
#
# Usage: scripts/run_tests.sh [build-dir]
# Default build dir is ./build. Logs are silenced so the summary is readable;
# run ctest --output-on-failure for diagnostics.
set -u
BUILD_DIR="${1:-build}"
BIN="${BUILD_DIR}/bin"
if [ ! -d "${BIN}" ]; then
  echo "run_tests.sh: no such directory: ${BIN}" >&2
  echo "Configure and build first, e.g. scripts/build.sh" >&2
  exit 2
fi

export FABSIM_LOG_LEVEL=off
total_cases=0
total_failed=0
total_assertions=0
suites=0
status=0

for binary in "${BIN}"/test_*; do
  [ -x "${binary}" ] || continue
  suites=$((suites + 1))
  line="$("${binary}" 2>&1 | tail -1)"
  rc=$?
  printf '%s\n' "${line}"
  cases=$(printf '%s' "${line}" | sed -n 's/.* \([0-9]\+\) case(s).*/\1/p')
  failed=$(printf '%s' "${line}" | sed -n 's/.*case(s), \([0-9]\+\) failed.*/\1/p')
  asserts=$(printf '%s' "${line}" | sed -n 's/.*failed, \([0-9]\+\) assertion.*/\1/p')
  total_cases=$((total_cases + ${cases:-0}))
  total_failed=$((total_failed + ${failed:-0}))
  total_assertions=$((total_assertions + ${asserts:-0}))
  [ "${rc}" -eq 0 ] || status=1
done

echo "---"
echo "suites: ${suites} | cases: ${total_cases} | failed cases: ${total_failed} | assertion failures: ${total_assertions}"
exit "${status}"
