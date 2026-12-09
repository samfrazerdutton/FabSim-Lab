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
"${CT}" -p build --quiet "${FILES[@]}"
echo "clang-tidy found no issues"
