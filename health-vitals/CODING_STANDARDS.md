# Health & Vitals Desktop Coding Standards

Review-time judgement rules not covered by `ruff`, `flake8`, or `pylint`.

## Qt Thread Lifecycle
- Child views inside `MainWindow`'s `QStackedWidget` do not receive `closeEvent`. Expose `stop_background_work()` on any view that owns `QThread` workers and call it from `MainWindow.closeEvent()`.
- Guard every `QThread` worker start with `if worker is not None and worker.isRunning(): return` before overwriting the attribute.
- Provide `cancel()` (calling `requestInterruption()`) on custom `QThread` workers so shutdown joins them cooperatively.

## UI Thread Isolation
- Run ADB, subprocess, and network I/O inside a `QThread` worker; keep the Qt UI thread non-blocking.
- Distinguish in-progress status text (e.g., `"Checking..."`) from completed offline status text so the UI never appears stuck after a failed probe.

## Subprocess & Shared-Resource Hygiene
- Check `returncode` after `subprocess.run(..., check=False)` before acting on side effects (e.g., probing a forwarded port or polling after starting a service).
- Serialize shared host resources (such as `adb forward` on port `8989`) with a module-level `threading.Lock` so concurrent UI refresh and auto-sync workers cannot collide.
