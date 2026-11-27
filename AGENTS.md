# Health & Vitals Workspace

Active source lives in three directories:
- `health-vitals-desktop/` — the desktop app in C++20 and Qt 6. Release builds use Fil-C (`fil++`) and the Fil-C Qt at `/opt/qt6-filc/qt6` (built by `~/src/qt6-filc`). A host-Qt build (`build-host/`) is for fast iteration only.
- `python-desktop/` — the earlier PySide6 client (`pytest -q`, `ruff check`). Kept working; same database.
- `android_bridge/` — Android Health Connect bridge APK, package `org.healthvitals.bridge` (`android_bridge/build_apk.sh`; live USB check: `android_bridge/test_flow.sh`).

Ignore `apk/`, `apktool_out/`, `apktool_smali/`, `extracted_lib/`, `desktop/`, and `decoded_*` unless explicitly doing APK reverse-engineering.

- **Checks:** run `./scripts/check.sh` before committing. It builds and tests the C++ app with both the host Qt and Fil-C.
- **Visual check:** `health-vitals --database COPY.db --screenshot DIR [--theme light|dark] [--size WxH]` renders every page to PNG. Use a copy of the database, never the live one.
- **UI rules:** colours, spacing and type sizes come only from `src/ui/theme.*`; widgets pick a style with `Theme::setRole`. Status is always glyph + text, never colour alone. `tests/test_theme.cpp` enforces 4.5:1 contrast.
- **Classification:** `src/core/vitals.*` is the only place that decides a status (AHA blood pressure, ADA glucose).
- **Fil-C:** never store a pointer in an integer and turn it back into a pointer later; keep real pointers (tags via pointer arithmetic). No inline assembly.
- **Code review standards:** see `python-desktop/CODING_STANDARDS.md` (Qt thread and subprocess rules apply to both clients).
