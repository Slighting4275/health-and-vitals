#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

echo "==> Ruff lint (health-vitals)"
(cd "$ROOT_DIR/health-vitals" && ruff check health_vitals tests)

echo "==> Pytest (health-vitals)"
(cd "$ROOT_DIR/health-vitals" && pytest -q)

echo "==> Build Android HealthBridge APK"
"$ROOT_DIR/android_bridge/build_apk.sh"
