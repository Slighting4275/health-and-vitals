"""Unit tests for Google Health (Google Fit) client, configuration, and workers."""

import json
import subprocess
import urllib.error
from datetime import datetime, timezone
from pathlib import Path

from health_vitals.google_health_sync import (
    DEFAULT_REDIRECT_URI,
    GoogleHealthClient,
    GoogleHealthConfig,
    OAuthCallbackWorker,
    ensure_health_connect_bridge,
    oauth_callback_page,
)
from health_vitals.models import Reading
from health_vitals.ui.dialogs import GoogleHealthConfigDialog


def test_oauth_error_page_escapes_html():
    """The local OAuth page must not treat the provider error string as HTML."""
    page = oauth_callback_page(None, "<script>alert(1)</script>")
    assert "<script>" not in page
    assert "&lt;script&gt;alert(1)&lt;/script&gt;" in page
    assert "Connected" in oauth_callback_page("auth-code", None)


def test_google_health_config_lifecycle(tmp_path: Path):
    """Verify GoogleHealthConfig persistence, defaults, and token clearing."""
    cfg_file = tmp_path / "test_google_health.json"
    cfg = GoogleHealthConfig(config_path=cfg_file)

    assert cfg.is_configured() is False
    assert cfg.is_authenticated() is False
    assert cfg.auto_sync_enabled is True

    # Configure credentials
    cfg.client_id = "test-client-id.apps.googleusercontent.com"
    cfg.client_secret = "test-secret-123"
    cfg.access_token = "mock-access-token"
    cfg.refresh_token = "mock-refresh-token"
    cfg.user_email = "tester@example.com"
    cfg.save()

    assert cfg_file.exists()
    assert cfg.is_configured() is True
    assert cfg.is_authenticated() is True

    # Reload from disk
    cfg2 = GoogleHealthConfig(config_path=cfg_file)
    assert cfg2.client_id == "test-client-id.apps.googleusercontent.com"
    assert cfg2.client_secret == "test-secret-123"
    assert cfg2.access_token == "mock-access-token"
    assert cfg2.user_email == "tester@example.com"

    # Clear tokens
    cfg2.clear_tokens()
    assert cfg2.access_token == ""
    assert cfg2.refresh_token == ""
    assert cfg2.is_authenticated() is False
    assert cfg2.is_configured() is True  # client credentials remain intact

    # Test auto_discovery from config directory
    cfg3 = GoogleHealthConfig(config_path=tmp_path / "subdir" / "gh.json")
    mock_secret = tmp_path / "client_secret_test.json"
    mock_secret.write_text(
        json.dumps({
            "installed": {
                "client_id": "auto-found-id",
                "client_secret": "auto-found-secret",
            }
        }),
        encoding="utf-8",
    )
    # Point config_path parent to tmp_path
    cfg3.config_path = tmp_path / "gh.json"
    assert cfg3.auto_discover_credentials() is True
    assert cfg3.client_id == "auto-found-id"
    assert cfg3.client_secret == "auto-found-secret"


def test_google_health_client_auth_url(tmp_path: Path):
    """Verify authorization URL construction with required scopes and params."""
    cfg = GoogleHealthConfig(config_path=tmp_path / "gh.json")
    cfg.client_id = "my-test-client-id"
    cfg.client_secret = "my-secret"

    client = GoogleHealthClient(cfg)
    auth_url = client.get_authorization_url()

    from urllib.parse import unquote

    assert "accounts.google.com/o/oauth2/v2/auth" in auth_url
    assert "client_id=my-test-client-id" in auth_url
    assert f"redirect_uri={DEFAULT_REDIRECT_URI}" in unquote(auth_url)
    assert "fitness.blood_pressure.write" in auth_url
    assert "fitness.heart_rate.write" in auth_url


def test_google_health_sync_reading_validation(tmp_path: Path):
    """Verify client rejects non-blood-pressure readings."""
    cfg = GoogleHealthConfig(config_path=tmp_path / "gh.json")
    client = GoogleHealthClient(cfg)

    now = datetime.now(timezone.utc)
    weight_reading = Reading(
        id=1, profile_id=1, timestamp=now, reading_type="weight", val1=75.0, unit="kg"
    )
    ok, msg = client.sync_blood_pressure(weight_reading)
    assert ok is False
    assert "not a blood pressure measurement" in msg


def test_oauth_callback_worker_lifecycle():
    """Verify OAuthCallbackWorker starts, binds, and stops cleanly."""
    worker = OAuthCallbackWorker(port=8999)
    worker.start()
    worker.stop()
    worker.wait(1000)
    assert worker.isFinished() or not worker.isRunning()


def test_google_health_config_dialog(tmp_path: Path):
    """Verify GoogleHealthConfigDialog instantiates, loads fields, and imports JSON."""
    cfg = GoogleHealthConfig(config_path=tmp_path / "gh.json")
    cfg.client_id = "initial-id"
    cfg.client_secret = "initial-secret"

    dlg = GoogleHealthConfigDialog(cfg)
    assert dlg.client_id_edit.text() == "initial-id"
    assert dlg.client_secret_edit.text() == "initial-secret"

    # Mock importing a credentials JSON file
    cred_file = tmp_path / "credentials.json"
    cred_file.write_text(
        json.dumps({
            "installed": {
                "client_id": "imported-id-12345",
                "client_secret": "imported-secret-67890",
            }
        }),
        encoding="utf-8",
    )

    with open(cred_file, encoding="utf-8") as f:
        data = json.load(f)
    info = data.get("installed")
    dlg.client_id_edit.setText(info["client_id"])
    dlg.client_secret_edit.setText(info["client_secret"])
    dlg._save_and_accept()

    assert cfg.client_id == "imported-id-12345"
    assert cfg.client_secret == "imported-secret-67890"
    dlg.close()


def _json_response(payload: dict):
    """Build a minimal urllib context-manager response returning JSON bytes."""

    class _Resp:
        def __enter__(self):
            return self

        def __exit__(self, *args):
            pass

        def read(self):
            return json.dumps(payload).encode("utf-8")

    return _Resp()


def _make_bp_reading() -> Reading:
    return Reading(
        id=1,
        profile_id=1,
        timestamp=datetime.now(timezone.utc),
        reading_type="blood_pressure",
        val1=120.0,
        val2=80.0,
        val3=72.0,
        unit="mmHg",
    )


def _patch_adb_env(monkeypatch, fake_run, fake_urlopen):
    monkeypatch.setattr("shutil.which", lambda name: "/usr/bin/adb" if name == "adb" else None)
    monkeypatch.setattr("subprocess.run", fake_run)
    monkeypatch.setattr("urllib.request.urlopen", fake_urlopen)
    monkeypatch.setattr("time.sleep", lambda _s: None)


def test_health_connect_bridge_direct_sync(tmp_path: Path, monkeypatch):
    """Verify GoogleHealthClient syncs directly via Health Connect bridge when available."""
    monkeypatch.setattr(
        "health_vitals.google_health_sync.ensure_health_connect_bridge",
        lambda *args, **kwargs: (True, "http://127.0.0.1:8989"),
    )

    cfg = GoogleHealthConfig(config_path=tmp_path / "gh.json")
    client = GoogleHealthClient(cfg)
    assert client.is_ready() is True

    monkeypatch.setattr(
        "urllib.request.urlopen",
        lambda *args, **kwargs: _json_response({
            "success": True,
            "inserted_records": 2,
            "message": "Successfully inserted 2 record(s) into Google Health Connect.",
        }),
    )

    ok, msg = client.sync_blood_pressure(_make_bp_reading())
    assert ok is True
    assert "Health Connect" in msg
    assert cfg.last_synced != ""


def test_ensure_bridge_autostarts_service_over_usb(monkeypatch):
    """When a USB ADB device is attached but BridgeService is stopped, ensure must start it."""
    adb_calls: list[list[str]] = []
    adb_timeouts: list[float] = []
    service_started = {"value": False}

    def fake_run(cmd, *args, **kwargs):
        adb_calls.append(list(cmd))
        adb_timeouts.append(kwargs.get("timeout", 0))
        if cmd[1] == "devices":
            return subprocess.CompletedProcess(
                cmd, 0, stdout="List of devices attached\nTESTDEVICE0001\tdevice\n", stderr=""
            )
        if "start-foreground-service" in cmd:
            service_started["value"] = True
        return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

    def fake_urlopen(req, timeout=None):
        url = req.full_url if hasattr(req, "full_url") else str(req)
        if url.startswith("http://127.0.0.1:") and service_started["value"]:
            return _json_response({"status": "ok"})
        raise urllib.error.URLError("Connection refused")

    _patch_adb_env(monkeypatch, fake_run, fake_urlopen)

    ok, base_url = ensure_health_connect_bridge(lan_ip="", port=8989, timeout=0.2)
    assert ok is True
    assert base_url == "http://127.0.0.1:8989"
    assert any("start-foreground-service" in c and "org.healthvitals.bridge/.BridgeService" in c for c in adb_calls)
    assert any("-s" in c and "TESTDEVICE0001" in c for c in adb_calls if "forward" in c)
    assert adb_timeouts[0] >= 5.0


def test_ensure_bridge_tries_physical_usb_device_when_emulator_listed_first(monkeypatch):
    """If an emulator is listed before the physical USB phone, still connect to the phone."""
    forwarded_serials: list[str] = []
    active_serial = {"value": ""}

    def fake_run(cmd, *args, **kwargs):
        if cmd[1] == "devices":
            return subprocess.CompletedProcess(
                cmd,
                0,
                stdout="List of devices attached\nemulator-5554\tdevice\nTESTDEVICE0001\tdevice\n",
                stderr="",
            )
        if "forward" in cmd:
            serial = cmd[cmd.index("-s") + 1]
            forwarded_serials.append(serial)
            active_serial["value"] = serial
        return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

    def fake_urlopen(req, timeout=None):
        if active_serial["value"] == "TESTDEVICE0001":
            return _json_response({"status": "ok"})
        raise urllib.error.URLError("Connection refused")

    _patch_adb_env(monkeypatch, fake_run, fake_urlopen)

    ok, base_url = ensure_health_connect_bridge(lan_ip="", port=8989, timeout=0.2)
    assert ok is True
    assert base_url == "http://127.0.0.1:8989"
    assert forwarded_serials[0] == "TESTDEVICE0001"


def test_ensure_bridge_skips_device_when_adb_forward_fails(monkeypatch):
    """When adb forward returns non-zero, do not probe stale localhost or start BridgeService."""
    adb_calls: list[list[str]] = []
    http_calls: list[str] = []

    def fake_run(cmd, *args, **kwargs):
        adb_calls.append(list(cmd))
        if cmd[1] == "devices":
            return subprocess.CompletedProcess(
                cmd, 0, stdout="List of devices attached\nTESTDEVICE0001\tdevice\n", stderr=""
            )
        if "forward" in cmd:
            return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="error: cannot bind listener")
        return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

    def fake_urlopen(req, timeout=None):
        http_calls.append(req.full_url if hasattr(req, "full_url") else str(req))
        return _json_response({"status": "ok"})

    _patch_adb_env(monkeypatch, fake_run, fake_urlopen)

    ok, base_url = ensure_health_connect_bridge(lan_ip="", port=8989, timeout=0.2)
    assert ok is False
    assert base_url == ""
    assert http_calls == []
    assert not any("start-foreground-service" in c for c in adb_calls)


def test_ensure_bridge_aborts_polling_when_service_start_fails(monkeypatch):
    """When am start-foreground-service exits non-zero, do not sleep/poll localhost."""
    sleep_calls: list[float] = []

    def fake_run(cmd, *args, **kwargs):
        if cmd[1] == "devices":
            return subprocess.CompletedProcess(
                cmd, 0, stdout="List of devices attached\nTESTDEVICE0001\tdevice\n", stderr=""
            )
        if "start-foreground-service" in cmd:
            return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="Error: Not found")
        return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

    def fake_urlopen(req, timeout=None):
        raise urllib.error.URLError("Connection refused")

    _patch_adb_env(monkeypatch, fake_run, fake_urlopen)
    monkeypatch.setattr("time.sleep", sleep_calls.append)

    ok, base_url = ensure_health_connect_bridge(lan_ip="", port=8989, timeout=0.2)
    assert ok is False
    assert base_url == ""
    assert sleep_calls == []


def test_bridge_sync_network_error_does_not_fall_back_to_unconfigured_oauth(tmp_path: Path, monkeypatch):
    """If USB bridge is detected but /sync fails and OAuth is not authenticated, report bridge error."""
    monkeypatch.setattr(
        "health_vitals.google_health_sync.ensure_health_connect_bridge",
        lambda *args, **kwargs: (True, "http://127.0.0.1:8989"),
    )

    def fail_urlopen(*args, **kwargs):
        raise urllib.error.URLError("bridge connection reset")

    monkeypatch.setattr("urllib.request.urlopen", fail_urlopen)

    client = GoogleHealthClient(GoogleHealthConfig(config_path=tmp_path / "gh.json"))
    ok, msg = client.sync_blood_pressure(_make_bp_reading())
    assert ok is False
    assert "bridge" in msg.lower()
    assert "Authentication token expired" not in msg


def test_bridge_offline_does_not_fall_back_to_unconfigured_oauth(tmp_path: Path, monkeypatch):
    """If bridge probe returns False and OAuth is unconfigured, report bridge unreachable."""
    monkeypatch.setattr(
        "health_vitals.google_health_sync.ensure_health_connect_bridge",
        lambda *args, **kwargs: (False, ""),
    )

    client = GoogleHealthClient(GoogleHealthConfig(config_path=tmp_path / "gh.json"))
    ok, msg = client.sync_blood_pressure(_make_bp_reading())
    assert ok is False
    assert "bridge" in msg.lower()
    assert "Authentication token expired" not in msg


def test_coordinator_sync_resolves_bridge_once_per_batch_via_adapter(tmp_path: Path):
    """GoogleHealthCoordinator resolves the bridge endpoint once per batch using its transport seam."""
    from health_vitals.google_health_sync import GoogleHealthCoordinator

    class InMemoryBridgeAdapter:
        def __init__(self):
            self.endpoint_calls = 0
            self.posted: list[tuple[str, float]] = []

        def ensure_endpoint(self, timeout: float = 0.5) -> tuple[bool, str]:
            self.endpoint_calls += 1
            return True, "http://127.0.0.1:8989"

        def post_blood_pressure(self, endpoint: str, reading: Reading) -> tuple[bool, str]:
            self.posted.append((endpoint, reading.val1))
            return True, "ok"

    adapter = InMemoryBridgeAdapter()
    cfg = GoogleHealthConfig(config_path=tmp_path / "gh.json")
    coord = GoogleHealthCoordinator(config=cfg, bridge_transport=adapter)

    readings = [_make_bp_reading(), _make_bp_reading(), _make_bp_reading()]
    assert coord.sync_readings(readings, auto=False) is True
    assert coord.sync_worker is not None
    coord.sync_worker.wait(2000)
    coord.shutdown()

    assert adapter.endpoint_calls == 1
    assert len(adapter.posted) == 3
    assert cfg.last_synced != ""


def test_reminder_scheduler_transitions_without_ui(tmp_path: Path):
    """ReminderScheduler processes done/snooze/dismiss and logs named medication doses."""
    from health_vitals.database import DatabaseManager
    from health_vitals.reminders import ReminderScheduler

    db = DatabaseManager(db_path=tmp_path / "rem.db")
    pid = db.list_profiles()[0]["id"]
    med_id = db.add_medication(pid, "Lisinopril", "10 mg", "Heart and blood pressure")
    db.add_reminder(pid, "Morning BP med", "medication", "Lisinopril", "08:00")
    scheduler = ReminderScheduler(db)
    now = datetime(2026, 11, 27, 9, 0, tzinfo=timezone.utc)

    count = scheduler.process_due(pid, now, prompt=lambda _r: "done")
    assert count == 1
    assert scheduler.due_reminders(pid, now) == []
    doses = db.list_medication_doses(pid)
    assert len(doses) == 1
    assert doses[0]["medication_id"] == med_id
    db.close()
