# Health & Vitals Health Workspace

Active source lives in two directories:
- `health-vitals/` — Linux PySide6 desktop client (`pytest -q`, `ruff check`).
- `android_bridge/` — Android Health Connect bridge APK (`android_bridge/build_apk.sh`; live USB check: `android_bridge/test_flow.sh`).

Ignore `apk/`, `apktool_out/`, `apktool_smali/`, `extracted_lib/`, `desktop/`, and `decoded_*` unless explicitly doing APK reverse-engineering.

- **Checks:** run `./scripts/check.sh` before committing.
- **Code review standards:** see `health-vitals/CODING_STANDARDS.md`.
