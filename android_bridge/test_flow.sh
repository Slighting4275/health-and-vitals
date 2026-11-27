#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

echo "==> ADB devices"
adb devices -l

echo "==> BridgeService foreground status"
adb shell "dumpsys activity services org.healthvitals.bridge | grep -E 'ServiceRecord|isForeground|types=|foregroundId'" || true

echo "==> Recent HealthBridge crashes (dropbox)"
adb shell "dumpsys dropbox --print data_app_crash" 2>/dev/null \
    | grep -E "Timestamp:|Process:|Caused by:" \
    | grep -B 1 -A 1 "org.healthvitals.bridge" \
    | tail -n 12 || echo "None"

echo "==> Cold-stop USB bridge smoke test"
adb logcat -c
adb shell am force-stop org.healthvitals.bridge
adb forward --remove-all
PYTHONPATH="$ROOT_DIR/python-desktop" python3 -c "
import urllib.request
from health_vitals.google_health_sync import ensure_health_connect_bridge
ok, url = ensure_health_connect_bridge()
print('ensure_health_connect_bridge:', ok, url)
assert ok and url == 'http://127.0.0.1:8989', f'Unexpected bridge result: {(ok, url)}'
with urllib.request.urlopen(url + '/', timeout=3) as r:
    print('GET /:', r.read().decode())
with urllib.request.urlopen(url + '/glucose', timeout=3) as r:
    print('GET /glucose:', r.read().decode()[:200])
"
adb logcat -d | grep -iE "FATAL EXCEPTION|ForegroundServiceStartNotAllowed" && exit 1 || echo "Zero crashes in logcat"
