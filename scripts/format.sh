#!/usr/bin/env bash
# Format, or check the formatting of, the C++ sources.
#
#   scripts/format.sh           rewrite files in place
#   scripts/format.sh --check   report unformatted files and exit non-zero
#
# Uses the pinned clang-format from PyPI so the same binary runs here and in
# CI. Install it with:  python3 -m pip install clang-format==19.1.7
set -euo pipefail

CHECK=0
[ "${1:-}" = "--check" ] && CHECK=1

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "${REPO_ROOT}"

# Prefer the pinned PyPI binary; fall back to whatever is on PATH and say so.
CF=""
if PINNED="$(python3 -c 'import clang_format,os,sys;d=os.path.dirname(clang_format.__file__);
import glob
for c in (os.path.join(d,"data","bin","clang-format"), os.path.join(d,"data","bin","clang-format.exe")):
    if os.path.exists(c):
        print(c); sys.exit(0)
sys.exit(1)' 2>/dev/null)"; then
  CF="${PINNED}"
elif command -v clang-format >/dev/null 2>&1; then
  CF="$(command -v clang-format)"
  echo "warning: using clang-format from PATH, not the pinned 19.1.7." >&2
  echo "         Output may differ. Install the pinned one with:" >&2
  echo "           python3 -m pip install clang-format==19.1.7" >&2
else
  echo "format.sh: no clang-format found." >&2
  echo "  python3 -m pip install clang-format==19.1.7" >&2
  exit 2
fi

echo "using $("${CF}" --version)"

mapfile -t FILES < <(git ls-files '*.cpp' '*.hpp' '*.cu' '*.cuh')
if [ "${#FILES[@]}" -eq 0 ]; then
  echo "no C++ sources tracked yet"
  exit 0
fi

if [ "${CHECK}" -eq 1 ]; then
  status=0
  for f in "${FILES[@]}"; do
    if ! "${CF}" --style=file --output-replacements-xml "$f" | grep -q "<replacement "; then
      continue
    fi
    echo "needs formatting: $f"
    status=1
  done
  if [ "${status}" -eq 0 ]; then
    echo "all ${#FILES[@]} file(s) are correctly formatted"
  else
    echo
    echo "run scripts/format.sh to fix" >&2
  fi
  exit "${status}"
fi

"${CF}" --style=file -i "${FILES[@]}"
echo "formatted ${#FILES[@]} file(s)"
