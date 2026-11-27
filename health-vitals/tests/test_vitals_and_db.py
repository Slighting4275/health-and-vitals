"""Tests for deepened vitals summary/edit policy, atomic DB sync, and BLE adapter contracts."""

from datetime import datetime, timezone
from pathlib import Path

from health_vitals.ble_coordinator import BlueZBleakAdapter
from health_vitals.database import DatabaseManager
from health_vitals.models import Reading
from health_vitals.vitals import is_manual_reading, summarize_readings


def test_vitals_summarize_readings_and_manual_policy():
    now = datetime(2026, 11, 27, 8, 0, tzinfo=timezone.utc)
    r_normal = Reading(
        id=1, profile_id=1, timestamp=now, reading_type="blood_pressure", val1=118.0, val2=76.0, unit="mmHg"
    )
    r_high = Reading(
        id=2,
        profile_id=1,
        timestamp=now,
        reading_type="blood_pressure",
        val1=142.0,
        val2=92.0,
        unit="mmHg",
        device_source="Omron BP7350",
    )

    summary = summarize_readings("blood_pressure", [r_normal, r_high])
    assert summary.avg_text == "130/84 mmHg"
    assert summary.min_text == "118/76 mmHg"
    assert summary.max_text == "142/92 mmHg"
    assert summary.in_range_text == "50% Normal"

    assert is_manual_reading(r_normal) is True
    assert is_manual_reading(r_high) is False


def test_database_upsert_device_and_record_synced_readings(tmp_path: Path):
    db = DatabaseManager(db_path=tmp_path / "atomic.db")
    pid = db.list_profiles()[0]["id"]

    dev_id_1 = db.upsert_device(
        profile_id=pid,
        name="Omron BP7350",
        model="BP7350",
        mac_address="00:5F:BF:00:00:01",
        category="Blood Pressure Monitor",
    )
    dev_id_2 = db.upsert_device(
        profile_id=pid,
        name="Omron BP7350 Updated",
        model="BP7350 (7 Series)",
        mac_address="00:5f:bf:00:00:01",
        category="Blood Pressure Monitor",
    )
    assert dev_id_1 == dev_id_2

    ts = datetime(2026, 11, 27, 8, 30, tzinfo=timezone.utc)
    reading = Reading(
        id=None, profile_id=pid, timestamp=ts, reading_type="blood_pressure", val1=120.0, val2=80.0, unit="mmHg"
    )
    fresh_first = db.record_synced_readings(pid, dev_id_1, [reading, reading])
    assert len(fresh_first) == 1
    fresh_second = db.record_synced_readings(pid, dev_id_1, [reading])
    assert fresh_second == []
    dev = db.get_device(dev_id_1)
    assert dev is not None and dev["last_synced"]
    db.close()


def test_bluez_adapter_pair_and_trust_returns_bool(monkeypatch):
    monkeypatch.setattr("health_vitals.ble_coordinator.pair_and_trust_device", lambda _mac: (False, "failed"))
    adapter = BlueZBleakAdapter()
    assert adapter.pair_and_trust("00:11:22:33:44:55") is False


def test_vitals_tags_bmi_and_edit_policy():
    from health_vitals.vitals import apply_reading_edit, compute_bmi, tags_for_vital

    for vital in ("blood_pressure", "glucose", "oxygen", "weight", "heart_rate", "temperature", "activity"):
        assert len(tags_for_vital(vital)) > 0

    assert compute_bmi(75.0, 178.0) == 23.7
    assert compute_bmi(75.0, 0.0) is None

    now = datetime(2026, 11, 27, 9, 0, tzinfo=timezone.utc)
    manual_bp = Reading(
        id=1, profile_id=1, timestamp=now, reading_type="blood_pressure", val1=120.0, val2=80.0, map_value=93.0
    )
    apply_reading_edit(manual_bp, val1=125.0, val2=82.0, val3=70.0, tag=" Morning ", note=" Seated ")
    assert (manual_bp.val1, manual_bp.val2, manual_bp.val3) == (125.0, 82.0, 70.0)
    assert manual_bp.map_value is None
    assert manual_bp.tag == "Morning"
    assert manual_bp.note == "Seated"

    meter_bp = Reading(
        id=2,
        profile_id=1,
        timestamp=now,
        reading_type="blood_pressure",
        val1=130.0,
        val2=85.0,
        map_value=100.0,
        device_source="Omron BP7350",
    )
    apply_reading_edit(meter_bp, val1=999.0, tag="Evening", note="Checked")
    assert meter_bp.val1 == 130.0
    assert meter_bp.map_value == 100.0
    assert meter_bp.tag == "Evening"


def test_ble_devices_scan_parser_and_medical_sort():
    from health_vitals.ble_devices import build_discovered_devices, parse_bluetoothctl_scan

    scan_out = (
        "[NEW] Device 11:22:33:44:55:66 Living Room Speaker\n"
        "[NEW] Device 00:5F:BF:00:00:01 BLESmart_00000153005FBF000001\n"
    )
    devices_out = "Device 00:5F:BF:00:00:01 BLESmart_00000153005FBF000001\n"
    raw = parse_bluetoothctl_scan(scan_out, devices_out)
    results = build_discovered_devices(raw, inspect_info=lambda _mac: {})
    assert results[0]["name"] == "Omron 7 Series (BP7350)"
    assert results[0]["is_medical"] is True
    assert results[1]["name"] == "Living Room Speaker"


def test_google_fit_http_transport_seam_token_and_409_recovery(tmp_path: Path):
    import json

    from health_vitals.google_health_sync import GoogleHealthClient, GoogleHealthConfig

    class OfflineBridge:
        def ensure_endpoint(self, timeout: float = 0.5) -> tuple[bool, str]:
            return False, ""

        def post_blood_pressure(self, endpoint: str, reading: Reading) -> tuple[bool, str]:
            raise AssertionError("bridge offline")

    class FakeHttp:
        def __init__(self):
            self.calls: list[tuple[str, str]] = []

        def request(self, url: str, *, method="GET", headers=None, data=None, timeout=12.0):
            self.calls.append((method, url))
            if "oauth2.googleapis.com/token" in url:
                return 200, json.dumps({"access_token": "tok-1", "refresh_token": "ref-1", "expires_in": 3600})
            if "userinfo" in url:
                return 200, json.dumps({"email": "user@example.com"})
            if url.endswith("/dataSources") and method == "POST":
                return 409, json.dumps({"error": "exists"})
            if "dataSources?dataTypeName=" in url:
                return 200, json.dumps({"dataSource": [{"dataStreamId": "raw:bp:1", "dataStreamName": "Health & Vitals Desktop Blood Pressure"}]})
            if "/datasets/" in url and method == "PATCH":
                return 200, json.dumps({})
            return 404, "not found"

    cfg = GoogleHealthConfig(config_path=tmp_path / "gh.json")
    cfg.client_id = "cid"
    cfg.client_secret = "csec"
    http = FakeHttp()
    client = GoogleHealthClient(cfg, bridge_transport=OfflineBridge(), http_transport=http)

    ok, _msg = client.exchange_code_for_tokens("code-123")
    assert ok is True
    assert cfg.user_email == "user@example.com"

    reading = Reading(
        id=1,
        profile_id=1,
        timestamp=datetime(2026, 11, 27, 9, 0, tzinfo=timezone.utc),
        reading_type="blood_pressure",
        val1=120.0,
        val2=80.0,
        val3=72.0,
        unit="mmHg",
    )
    ok_sync, msg_sync = client.sync_blood_pressure(reading)
    assert ok_sync is True
    assert "Google Fit" in msg_sync


def test_ble_sync_session_pure_async_via_link_adapter():
    import asyncio
    import struct

    from health_vitals.ble_session import BP_MEASUREMENT_UUID, BleSyncRequest, BleSyncSession

    # Real Bluetooth SIG 0x2A35 packet: flags=0x04 (mmHg + pulse), sys=122, dia=78, map=93, pulse=68
    bp_packet = bytearray(struct.pack("<BHHHH", 0x04, 122, 78, 93, 68))

    class FakeClient:
        is_connected = True

        async def write_gatt_char(self, _uuid: str, _data: bytes, response: bool = True):
            return None

        async def start_notify(self, char_uuid: str, handler):
            if char_uuid == BP_MEASUREMENT_UUID:
                handler(None, bp_packet)

        async def stop_notify(self, _uuid: str):
            return None

    class FakeLink:
        def release_autoconnect(self, _mac: str) -> None:
            return None

        def is_bonded(self, _mac: str) -> bool:
            return True

        def pair_display_yes_no(self, _mac: str) -> tuple[bool, str]:
            return True, "paired"

        def settle_secs(self) -> float:
            return 0.0

        async def await_advertisement(self, mac: str):
            return mac

        async def sleep_or_cancel(self, _seconds: float) -> None:
            return None

        async def open_client(self, _target):
            return FakeClient()

        async def disconnect_quiet(self, _client) -> None:
            return None

    session = BleSyncSession(FakeLink())
    outcome = asyncio.run(
        session.run(
            BleSyncRequest(
                mac="00:5F:BF:00:00:01",
                profile_id=1,
                device_name="Omron BP7350",
                listen_slice_secs=0.0,
            )
        )
    )
    assert outcome.error is None
    assert len(outcome.readings) == 1
    assert outcome.readings[0].val1 == 122.0
    assert outcome.readings[0].val2 == 78.0
    assert outcome.readings[0].val3 == 68.0
