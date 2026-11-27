# Health & Vitals

A personal health tracker for Linux. It records blood pressure, blood glucose and other vitals, pulls readings from Bluetooth meters (Omron BP7350 and similar, Ascensia Contour Next GEN, standard Bluetooth health devices), and can send blood pressure to Android Health Connect through a companion phone app.

## What is here

| Folder | What it is |
|---|---|
| `health-vitals-desktop/` | The desktop app, in C++ and Qt 6. Release builds are compiled with [Fil-C](https://fil-c.org), a memory-safe C/C++ compiler, against a Qt that is also built with Fil-C (see the `qt6-filc` repository). |
| `python-desktop/` | The earlier Python (PySide6) version of the desktop app. It reads the same database. |
| `android_bridge/` | **Health & Vitals Bridge**, an Android foreground service that writes readings into Health Connect over USB (adb) or Wi-Fi (port 8989). |
| `scripts/check.sh` | The gate: Python lint and tests, C++ build and tests with the host Qt and with Fil-C, and the Android build. |

## Using the desktop app

- **Dashboard:** a tile for each vital you track, with a 14-day trend line, the change against the 14 days before, and how often you were in the target range. A *Needs attention* panel lists out-of-range readings, glucose readings without a meal tag, due reminders and meters that have not synced for a week.
- **History:** every reading. Press Enter or double-click for details, right-click for more, Delete to remove (with undo).
- **Trends:** a chart over 7 days to all time, with the target range shaded.
- **Devices:** pair and sync meters. Supported meters are picked up automatically while the app is open.
- **Keyboard:** Ctrl+1 to Ctrl+7 switch pages, Ctrl+N logs a measurement.

Blood pressure categories follow the AHA/ACC guideline. Glucose targets follow the ADA targets for adults with diabetes: 80–130 mg/dL before a meal and under 180 mg/dL after one. A glucose reading without a meal tag is judged against the after-meal target and says so.

## Data

The database lives at `~/.local/share/health-vitals/health_vitals.db` and sync settings at `~/.config/health-vitals/`. On first start, data from the older `health-vitals` folders is copied over; the originals are not removed.

## Building

```bash
# Everything the gate checks (needs the Fil-C Qt from the qt6-filc repository)
./scripts/check.sh

# Fil-C release build of the desktop app
cmake -S health-vitals-desktop -B health-vitals-desktop/build-filc -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$HOME/src/qt6-filc/scripts/filc-toolchain.cmake \
  -DCMAKE_PREFIX_PATH=/opt/qt6-filc/qt6 -DQT_HOST_PATH=/usr \
  -DCMAKE_BUILD_TYPE=Release -DHV_REQUIRE_FILC=ON
cmake --build health-vitals-desktop/build-filc
./health-vitals-desktop/build-filc/health-vitals
```

The Android bridge's package is `org.healthvitals.bridge`. Phones that had the older bridge installed get it as a new app; grant it Health Connect access once.

```bash
adb install -r android_bridge/HealthBridge.apk
./android_bridge/test_flow.sh
```

## License

MIT, see [LICENSE](LICENSE).
