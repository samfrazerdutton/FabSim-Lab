#!/usr/bin/env bash
# Run clang-tidy over the project sources.
#
#   scripts/tidy.sh              check every tracked C++ source
#   scripts/tidy.sh <file>...     check only these
#
# Uses the pinned clang-tidy from PyPI so the same binary runs here and in CI:
#   python3 -m pip install clang-tidy==19.1.0
#
# Needs a compile database. One is generated into ./build if absent, because
# clang-tidy without the real compile flags checks something other than what
# the compiler builds.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "${REPO_ROOT}"

CT=""
if PINNED="$(python3 -c 'import clang_tidy, os, sys
d = os.path.dirname(clang_tidy.__file__)
for name in ("clang-tidy", "clang-tidy.exe"):
    p = os.path.join(d, "data", "bin", name)
    if os.path.exists(p):
        print(p); sys.exit(0)
sys.exit(1)' 2>/dev/null)"; then
  CT="${PINNED}"
elif command -v clang-tidy > /dev/null 2>&1; then
  CT="$(command -v clang-tidy)"
  echo "warning: using clang-tidy from PATH, not the pinned 19.1.0." >&2
else
  echo "tidy.sh: no clang-tidy found." >&2
  echo "  python3 -m pip install clang-tidy==19.1.0" >&2
  exit 2
fi

if [ ! -f build/compile_commands.json ]; then
  echo "generating build/compile_commands.json"
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON > /dev/null
fi

echo "using $("${CT}" --version | head -2 | tail -1 | sed 's/^ *//')"

if [ "$#" -gt 0 ]; then
  FILES=("$@")
else
  mapfile -t FILES < <(git ls-files 'shared/src/*.cpp' 'projects/*/src/*.cpp')
fi

if [ "${#FILES[@]}" -eq 0 ]; then
  echo "no sources to check"
  exit 0
fi

echo "checking ${#FILES[@]} translation unit(s)"

# clang-tidy exits 0 even when it reports warnings -- it only exits non-zero
# for a genuine tool error (bad flags, a missing header). So the actual
# pass/fail signal is whether its OWN output contains a "warning:" or
# "error:" line, not its exit code. An earlier version of this script printed
# "clang-tidy found no issues" unconditionally after running the tool, which
# meant every finding -- including the ones that led to the fclose() leak fix
# in dump_transitions.cpp -- was silently never surfaced. Capture the output,
# check it, then show it.
set +e
OUTPUT="$("${CT}" -p build --quiet "${FILES[@]}" 2>&1)"
TOOL_RC=$?
set -e

echo "${OUTPUT}"

if [ "${TOOL_RC}" -ne 0 ]; then
  echo "tidy.sh: clang-tidy itself exited ${TOOL_RC} (a tool error, not a lint finding)" >&2
  exit 1
fi

WARNING_COUNT="$(printf '%s\n' "${OUTPUT}" | grep -cE '^[^ ].*: (warning|error): ' || true)"
if [ "${WARNING_COUNT}" -gt 0 ]; then
  echo "tidy.sh: ${WARNING_COUNT} finding(s) -- see above" >&2
  exit 1
fi
echo "clang-tidy found no issues in ${#FILES[@]} translation unit(s)"
