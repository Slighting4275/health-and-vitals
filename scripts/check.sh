#!/usr/bin/env bash
# Repository gate: Python client, C++ client (host Qt and Fil-C), Android bridge.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
JOBS="${JOBS:-5}"
FILC_PREFIX="${HV_FILC_PREFIX:-/opt/qt6-filc}"
FILC_TOOLCHAIN="${HV_FILC_TOOLCHAIN:-$HOME/src/qt6-filc/scripts/filc-toolchain.cmake}"

echo "==> Ruff lint (python-desktop)"
(cd "$ROOT_DIR/python-desktop" && ruff check health_vitals tests)

echo "==> Pytest (python-desktop)"
(cd "$ROOT_DIR/python-desktop" && pytest -q)

echo "==> C++ client: build and test with the host Qt"
cmake -S "$ROOT_DIR/health-vitals-desktop" -B "$ROOT_DIR/health-vitals-desktop/build-host" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug >/dev/null
nice -n 19 cmake --build "$ROOT_DIR/health-vitals-desktop/build-host" -j "$JOBS"
ctest --test-dir "$ROOT_DIR/health-vitals-desktop/build-host" --output-on-failure

echo "==> C++ client: build and test with Fil-C (memory-safe) against the Fil-C Qt"
if [[ ! -d "$FILC_PREFIX/qt6" || ! -f "$FILC_TOOLCHAIN" ]]; then
    echo "Fil-C Qt not found at $FILC_PREFIX/qt6 (or toolchain $FILC_TOOLCHAIN)." >&2
    echo "Build it with the qt6-filc repository first; this gate requires it." >&2
    exit 1
fi
cmake -S "$ROOT_DIR/health-vitals-desktop" -B "$ROOT_DIR/health-vitals-desktop/build-filc" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$FILC_TOOLCHAIN" -DCMAKE_PREFIX_PATH="$FILC_PREFIX/qt6" -DQT_HOST_PATH=/usr \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="-g" -DHV_REQUIRE_FILC=ON >/dev/null
nice -n 19 cmake --build "$ROOT_DIR/health-vitals-desktop/build-filc" -j "$JOBS"
QT_QPA_PLATFORM=offscreen ctest --test-dir "$ROOT_DIR/health-vitals-desktop/build-filc" --output-on-failure

echo "==> Build Android Health & Vitals Bridge APK"
"$ROOT_DIR/android_bridge/build_apk.sh"
