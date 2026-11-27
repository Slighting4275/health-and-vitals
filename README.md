# Health & Vitals

Personal biometrics desktop application for Linux (`PySide6`) with Bluetooth LE meter sync (Omron BP7350, Ascensia Contour Next GEN, and standard GATT monitors) and a companion Android Health Connect USB/LAN bridge (**Health & Vitals Bridge**).

## Structure

- **Health & Vitals Desktop** — Linux desktop client (`PySide6`, SQLite, BLE sync, Google Health Connect / Google Fit sync).
- **Health & Vitals Android Bridge** (`android_bridge/`) — Android foreground-service bridge APK that writes readings directly into Android Health Connect over USB ADB or LAN (`:8989`).
- `scripts/check.sh` — Runs `ruff check`, `pytest`, and `android_bridge/build_apk.sh`.

## Development & Verification

```bash
# Run lint, desktop unit/GUI tests, and build the Android bridge APK
./scripts/check.sh

# Install the bridge APK on a USB-connected Android device and run the cold-stop smoke test
adb install -r android_bridge/HealthBridge.apk
./android_bridge/test_flow.sh
```

## License

MIT — see [LICENSE](LICENSE).
