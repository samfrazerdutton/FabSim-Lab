#!/usr/bin/env bash
# Configure and build FabSim-Lab.
#
#   scripts/build.sh                      CPU-only Release build in ./build
#   scripts/build.sh --cuda               also build the CUDA paths
#   scripts/build.sh --debug              Debug build in ./build-debug
#   scripts/build.sh --build-dir /tmp/fsl build somewhere else (faster off /mnt/c)
#   scripts/build.sh --werror             treat warnings as errors (what CI does)
#
# The default configuration needs only a C++20 compiler and CMake 3.22+.
# CUDA and OpenMP are both detected rather than assumed: if nvcc is absent the
# build still succeeds and nothing claims GPU results.
set -euo pipefail

BUILD_TYPE=Release
BUILD_DIR=""
CUDA=OFF
WERROR=OFF
JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"

usage() {
    sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//'
}

while [ $# -gt 0 ]; do
    case "$1" in
        --cuda) CUDA=ON; shift ;;
        --debug) BUILD_TYPE=Debug; shift ;;
        --werror) WERROR=ON; shift ;;
        --build-dir) BUILD_DIR="$2"; shift 2 ;;
        --jobs|-j) JOBS="$2"; shift 2 ;;
        --help|-h) usage; exit 0 ;;
        *) echo "build.sh: unknown argument '$1'" >&2; usage; exit 2 ;;
    esac
done

if [ -z "${BUILD_DIR}" ]; then
    if [ "${BUILD_TYPE}" = "Debug" ]; then BUILD_DIR=build-debug; else BUILD_DIR=build; fi
fi

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "${REPO_ROOT}"

echo "==> configuring ${BUILD_DIR} (${BUILD_TYPE}, CUDA=${CUDA}, WERROR=${WERROR})"
cmake -S . -B "${BUILD_DIR}" \
      -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
      -DFABSIM_ENABLE_CUDA="${CUDA}" \
      -DFABSIM_WERROR="${WERROR}"

echo "==> building with ${JOBS} jobs"
cmake --build "${BUILD_DIR}" -j "${JOBS}"

echo
echo "built into ${BUILD_DIR}/bin:"
ls -1 "${BUILD_DIR}/bin" | sed 's/^/  /'
echo
echo "next:  scripts/run_tests.sh ${BUILD_DIR}"
echo "       scripts/demo.sh"
