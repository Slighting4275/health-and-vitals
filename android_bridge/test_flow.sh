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
adb forward tcp:8989 tcp:8989
adb shell am start-foreground-service -n org.healthvitals.bridge/.BridgeService
for _ in 1 2 3 4 5; do
    if curl -fsS --max-time 2 http://127.0.0.1:8989/ >/dev/null 2>&1; then
        break
    fi
    sleep 0.5
done
echo "GET /: $(curl -fsS --max-time 3 http://127.0.0.1:8989/)"
echo "GET /glucose: $(curl -fsS --max-time 3 http://127.0.0.1:8989/glucose | head -c 200)"
adb logcat -d | grep -iE "FATAL EXCEPTION|ForegroundServiceStartNotAllowed" && exit 1 || echo "Zero crashes in logcat"
