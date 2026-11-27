"""Unit tests for Bluetooth BLE utilities and device helpers."""

import math
from datetime import datetime, timezone

import pytest
from hypothesis import given
from hypothesis import strategies as st

from health_vitals.bluetooth_sync import (
    BP_MEASUREMENT_UUID,
    CURRENT_TIME_UUID,
    GLUCOSE_CONTEXT_UUID,
    GLUCOSE_MEASUREMENT_UUID,
    GLUCOSE_RACP_REPORT_ALL,
    GLUCOSE_RACP_UUID,
    MAC_PATTERN,
    OMRON_RECORD_UUID,
    BleScannerWorker,
    BleSyncWorker,
    auto_sync_device,
    bluetooth_pair_succeeded,
    current_time_payload,
    generate_simulated_reading,
    is_contour_meter,
    is_omron_monitor,
    known_hardware_for,
    parse_blood_pressure_measurement,
    parse_glucose_measurement,
    resolve_contour_model,
    resolve_omron_model,
)


def test_mac_pattern_validation():
    """Verify standard MAC address validation logic."""
    valid_macs = [
        "00:11:22:33:44:55",
        "AA:BB:CC:DD:EE:FF",
        "a1:b2:c3:d4:e5:f6",
        "01:23:45:67:89:AB",
        "00:5F:BF:00:00:01",
    ]
    for mac in valid_macs:
        assert bool(MAC_PATTERN.match(mac)) is True

    invalid_macs = [
        "00:11:22:33:44",          # Too short
        "00:11:22:33:44:55:66",    # Too long
        "GG:11:22:33:44:55",       # Non-hex
        "00-11-22-33-44-55",       # Dashes instead of colons
        "rm -rf /",                # Injection attempt
        "; ls -la;",               # Subprocess injection
        "",                        # Empty
    ]
    for mac in invalid_macs:
        assert bool(MAC_PATTERN.match(mac)) is False


def test_resolve_omron_model():
    """Verify Omron BP7350 and other BLEsmart identifiers resolve to friendly medical models."""
    # Omron BP7350 advertising code (00000153)
    res_7350 = resolve_omron_model("BLEsmart_00000153005FBF000001", "00:5F:BF:00:00:01")
    assert res_7350 is not None
    assert res_7350[0] == "Omron 7 Series (BP7350)"
    assert res_7350[1] == "BP7350"

    # Direct model name string
    res_direct = resolve_omron_model("Omron BP7350")
    assert res_direct is not None
    assert res_direct[0] == "Omron 7 Series (BP7350)"

    # Omron OUI match
    res_oui = resolve_omron_model("Unknown Name", "00:5F:BF:00:00:01")
    assert res_oui is not None
    assert res_oui[0] == "Omron 7 Series (BP7350)"

    # Non-omron device
    res_other = resolve_omron_model("Beurer PO60", "02:00:00:00:00:03")
    assert res_other is None


def test_bluetooth_pair_success_requires_a_real_bond():
    """A zero exit code is not success when bluetoothctl reports a pairing failure."""
    failure = "Attempting to pair with 02:00:00:00:00:02\nFailed to pair: org.bluez.Error.AuthenticationFailed"
    assert bluetooth_pair_succeeded(failure, "", 0) is False
    assert bluetooth_pair_succeeded("Pairing successful", "", 0) is True
    assert bluetooth_pair_succeeded("Device already paired", "", 1) is True
    assert bluetooth_pair_succeeded("Attempting to pair", "", 0, "Paired: yes\nBonded: yes") is True
    assert bluetooth_pair_succeeded("", "", 0) is True


def test_resolve_contour_next_gen():
    """Verify Contour Next GEN advertising names resolve to catalog 7383 / 7902H."""
    res = resolve_contour_model("Contour Next GEN")
    assert res == ("Ascensia Contour Next GEN", "7383 / 7902H")

    res_catalog = resolve_contour_model("Contour 7383")
    assert res_catalog is not None
    assert res_catalog[1] == "7383 / 7902H"

    assert resolve_contour_model("Omron BP7350") is None


def test_known_contour_hardware_identity():
    """The Contour Next GEN catalog entry returns its factory specification block."""
    identity = known_hardware_for("Ascensia Contour Next GEN", "7383 / 7902H")
    assert identity["serial_number"] == ""
    assert identity["model"] == "7383 / 7902H"
    assert identity["category"] == "Blood Glucose Meter"
    assert identity["hardware_details"] == (
        "Device: Ascensia Contour Next GEN Blood Glucose Meter\n"
        "Model / Catalog Number: 7383 / 7902H\n"
        "Measurement Units: mg/dL (factory locked for US distribution)\n"
        "Wireless Connectivity: Bluetooth Low Energy (FCC ID: VN5-NG)\n"
        "Manufacturer Support: Ascensia Diabetes Care at 1-800-348-8100"
    )
    assert known_hardware_for("Omron BP7350", "BP7350") == {}


def test_device_kind_inference():
    """Verify BleScannerWorker infers medical category correctly from device name."""
    worker = BleScannerWorker()
    test_cases = [
        ("BLEsmart_00000153005FBF60E837", "Blood Pressure Monitor"),
        ("Omron BP7350", "Blood Pressure Monitor"),
        ("Omron HEM-7361T", "Blood Pressure Monitor"),
        ("A&D UA-651BLE", "Blood Pressure Monitor"),
        ("Beurer PO60 Pulse Oximeter", "Pulse Oximeter"),
        ("Accu-Chek Instant Glucometer", "Blood Glucose Meter"),
        ("Contour Plus ONE Meter", "Blood Glucose Meter"),
        ("Withings Body Smart Scale", "Smart Weight Scale"),
        ("A&D UC-352BLE Weight", "Smart Weight Scale"),
        ("Fora IR20 Thermometer", "Thermometer"),
        ("Polar H10 Heart Strap", "Fitness & Heart Tracker"),
        ("Garmin Forerunner", "Fitness & Heart Tracker"),
        ("Unknown Wireless Dongle", "Generic Bluetooth Device"),
    ]
    for name, expected_kind in test_cases:
        inferred = worker._infer_device_kind(name)
        assert inferred == expected_kind, f"Failed for {name}: got '{inferred}', expected '{expected_kind}'"


def test_simulated_reading_generation():
    """Verify synthetic reading generators produce valid Readings with realistic data ranges."""
    test_devices = [
        ("Omron 7 Series (BP7350)", "blood_pressure"),
        ("Omron BP7350", "blood_pressure"),
        ("BLEsmart_00000153005FBF60E837", "blood_pressure"),
        ("Omron HEM-7361T", "blood_pressure"),
        ("Accu-Chek Instant", "glucose"),
        ("Beurer PO60 Oximeter", "oxygen"),
        ("A&D UC-352 Weight Scale", "weight"),
        ("Fora IR20 Thermometer", "temperature"),
        ("Generic Monitor", "blood_pressure"),
    ]

    for dev_name, expected_type in test_devices:
        reading = generate_simulated_reading(dev_name, profile_id=1)
        assert reading is not None
        assert reading.reading_type == expected_type
        assert reading.profile_id == 1
        assert reading.val1 > 0
        assert reading.timestamp is not None
        assert reading.device_source == dev_name

        if expected_type == "blood_pressure":
            assert reading.val2 is not None
            assert 116 <= reading.val1 <= 134 or reading.val1 == 120.0
            assert reading.unit == "mmHg"
        elif expected_type == "glucose":
            assert 88 <= reading.val1 <= 120
            assert reading.unit == "mg/dL"
        elif expected_type == "oxygen":
            assert 96 <= reading.val1 <= 99
            assert reading.unit == "%"
        elif expected_type == "weight":
            assert 74.0 <= reading.val1 <= 78.0
            assert reading.val2 is not None  # BMI
            assert reading.unit == "kg"
        elif expected_type == "temperature":
            assert 36.4 <= reading.val1 <= 37.1
            assert reading.unit == "°C"


def test_parse_omron_bp7350_packet():
    """Verify decoding authentic Omron BP7350 GATT characteristic 0x2A35 packet."""
    # Sample raw indication hex packet matching Omron BP7350 GATT format
    raw_packet = bytes.fromhex("1e770055006000ea070a0b1029075400010000")
    result = parse_blood_pressure_measurement(raw_packet)

    assert result["systolic"] == 119.0
    assert result["diastolic"] == 85.0
    assert result["pulse"] == 84.0
    assert result["user_id"] == 1
    assert result["unit"] == "mmHg"
    assert result["timestamp"].year == 2026
    assert result["timestamp"].month == 10
    assert result["timestamp"].day == 11
    assert result["timestamp"].hour == 16
    assert result["timestamp"].minute == 41
    assert result["timestamp"].second == 7
    assert result["map"] == 96.0
    assert result["irregular_pulse"] is False

    flagged = bytes.fromhex("107700550060000400")
    irregular = parse_blood_pressure_measurement(flagged)
    assert irregular["systolic"] == 119.0
    assert irregular["diastolic"] == 85.0
    assert irregular["map"] == 96.0
    assert irregular["pulse"] is None
    assert irregular["irregular_pulse"] is True


def test_ble_sync_worker_init():
    """Verify BleSyncWorker properties, configuration, and cancellation."""
    worker = BleSyncWorker(
        mac="00:5F:BF:00:00:01",
        profile_id=1,
        device_name="Omron BP7350",
        timeout_secs=10.0,
    )
    assert worker.mac == "00:5F:BF:00:00:01"
    assert worker.profile_id == 1
    assert worker.device_name == "Omron BP7350"
    assert worker.timeout_secs == 10.0
    assert worker._is_cancelled is False

    worker.cancel()
    assert worker._is_cancelled is True
    assert worker.quiet is False

    quiet = BleSyncWorker(mac="02:00:00:00:00:02", profile_id=1, device_name="Contour Next GEN", quiet=True)
    assert quiet.quiet is True


def test_is_contour_meter():
    """Contour detection stays separate from the Omron monitor."""
    assert is_contour_meter("Ascensia Contour Next GEN", "7383 / 7902H") is True
    assert is_contour_meter("Omron BP7350", "BP7350") is False


def test_glucose_sfloat_converts_kg_per_l_to_mg_dl():
    """149 * 10^-5 kg/L is the Contour reading 149.0 mg/dL. Exponent -5 is nibble 0xB."""
    raw = (0xB << 12) | 149
    packet = bytes(
        [
            0x02,
            0x00,
            0x00,
            0xEA,
            0x07,
            10,
            11,
            20,
            0,
            56,
            raw & 0xFF,
            (raw >> 8) & 0xFF,
            0x11,
        ]
    )
    parsed = parse_glucose_measurement(packet)
    assert parsed["glucose"] == 149.0
    assert parsed["unit"] == "mg/dL"
    assert parsed["sample_type"] == "Capillary Whole Blood"
    assert parsed["sample_location"] == "Finger"


def test_reserved_sfloat_is_not_stored_as_a_number():
    """IEEE 11073 NaN (0x07FF) and NRes (0x0800) are not blood-pressure or glucose values."""
    with pytest.raises(ValueError):
        parse_blood_pressure_measurement(bytes([0x00, 0xFF, 0x07, 0x00, 0x00, 0x00, 0x00]))
    packet = bytes([0x02, 0x01, 0x00, 0xEA, 0x07, 10, 11, 8, 0, 0, 0x00, 0x08])
    with pytest.raises(ValueError):
        parse_glucose_measurement(packet)


@given(st.binary(min_size=0, max_size=64))
def test_fuzz_parse_blood_pressure_measurement(payload: bytes):
    """Fuzz parse_blood_pressure_measurement with arbitrary byte sequences."""
    if len(payload) < 7:
        with pytest.raises(ValueError):
            parse_blood_pressure_measurement(payload)
        return
    try:
        res = parse_blood_pressure_measurement(payload)
    except ValueError:
        return
    assert isinstance(res, dict)
    assert math.isfinite(res["systolic"])
    assert math.isfinite(res["diastolic"])
    assert res["unit"] in ("mmHg", "kPa")


@given(st.binary(min_size=0, max_size=64))
def test_fuzz_parse_glucose_measurement(payload: bytes):
    """Fuzz the glucose parser. Short packets and reserved SFLOAT values raise ValueError."""
    if len(payload) < 10:
        with pytest.raises(ValueError):
            parse_glucose_measurement(payload)
        return
    try:
        res = parse_glucose_measurement(payload)
    except ValueError:
        return
    assert math.isfinite(res["glucose"])
    assert res["unit"] == "mg/dL"


OMRON_MAC = "00:5F:BF:00:00:01"
CONTOUR_MAC = "02:00:00:00:00:02"
OMRON_PACKET = bytes.fromhex("1e770055006000ea070a0b1029075400010000")


class _SeenAddress:
    def __init__(self, address: str):
        self.address = address


def _install_ble_fakes(monkeypatch, addresses: list[str], feed_bp: bool = False):
    """Replace the Bluetooth stack so a sync test cannot pair or open a live radio."""
    calls = {"pair": 0, "clients": 0, "notify": [], "write": [], "agent": 0, "discover": 0}

    class FakeClient:
        def __init__(self, address, timeout=None, **_kwargs):
            calls["clients"] += 1

        async def __aenter__(self):
            return self

        async def __aexit__(self, _exc_type, _exc, _tb):
            return False

        @property
        def is_connected(self):
            return True

        async def connect(self):
            return True

        async def disconnect(self):
            return True

        async def pair(self, *_args, **_kwargs):
            calls["pair"] += 1

        async def start_notify(self, uuid, handler):
            calls["notify"].append(uuid)
            if feed_bp and uuid == BP_MEASUREMENT_UUID:
                handler(None, bytearray(OMRON_PACKET))

        async def stop_notify(self, _uuid):
            return None

        async def write_gatt_char(self, uuid, data, response=True):
            calls["write"].append((uuid, bytes(data)))

    class FakeScanner:
        def __init__(self, detection_callback=None, **_kwargs):
            self.detection_callback = detection_callback

        async def start(self):
            calls["discover"] += 1
            if self.detection_callback:
                for addr in addresses:
                    self.detection_callback(_SeenAddress(addr), None)

        async def stop(self):
            pass

        @staticmethod
        async def discover(timeout=2.5):
            calls["discover"] += 1
            return [_SeenAddress(address) for address in addresses]

        @staticmethod
        async def find_device_by_address(address, timeout=8.0):
            calls["discover"] += 1
            wanted = (address or "").upper()
            for item in addresses:
                if item.upper() == wanted:
                    return _SeenAddress(item)
            return None

    def agent(_mac, timeout_secs=30.0):
        calls["agent"] += 1
        return False, "pairing agent must not run"

    monkeypatch.setattr("bleak.BleakClient", FakeClient)
    monkeypatch.setattr("bleak.BleakScanner", FakeScanner)
    monkeypatch.setattr("health_vitals.bluetooth_sync.pair_with_display_yes_no", agent)
    monkeypatch.setattr("health_vitals.bluetooth_sync.ADVERTISE_SETTLE_SECS", 0)
    monkeypatch.setattr("health_vitals.bluetooth_sync.release_bluetooth_autoconnect", lambda _mac: None)
    return calls


def _run_worker(worker: BleSyncWorker):
    saved: list = []
    errors: list = []
    worker.sync_success.connect(saved.append)
    worker.sync_error.connect(errors.append)
    worker.run()
    return saved, errors


def test_current_time_payload_uses_the_local_clock():
    """The monitor clock is the computer's local time, with Monday as day 1."""
    moment = datetime(2026, 10, 12, 1, 40, 7, tzinfo=timezone.utc)
    payload = current_time_payload(moment)
    assert payload[:7] == bytes([0xEA, 0x07, 10, 12, 1, 40, 7])
    assert payload[7] == moment.weekday() + 1
    assert payload[8:] == bytes([0, 1])


def test_auto_sync_selects_omron_and_contour():
    """The quiet scan includes both saved meters and skips hardware with no address."""
    assert is_omron_monitor("Omron BP7350", "BP7350 (7 Series)") is True
    assert is_omron_monitor("BLESmart_00000153005FBF60E837", "") is True
    assert is_omron_monitor("Ascensia Contour Next GEN", "7383 / 7902H") is False
    omron = {"name": "Omron BP7350", "model": "BP7350 (7 Series)", "mac_address": OMRON_MAC}
    contour = {"name": "Ascensia Contour Next GEN", "model": "7383 / 7902H", "mac_address": CONTOUR_MAC}
    assert auto_sync_device(omron) is True
    assert auto_sync_device(contour) is True
    assert auto_sync_device({"name": "Omron BP7350", "model": "BP7350", "mac_address": ""}) is False
    assert auto_sync_device({"name": "Kitchen scale", "model": "UC-352", "mac_address": "11:22:33:44:55:66"}) is False


def test_bonded_omron_quiet_sync_reads_without_pairing(monkeypatch):
    """Auto-sync connects to an advertising bonded Omron and does not call pair()."""
    calls = _install_ble_fakes(monkeypatch, [OMRON_MAC], feed_bp=True)
    monkeypatch.setattr("health_vitals.bluetooth_sync.device_is_bonded", lambda _mac: True)
    worker = BleSyncWorker(
        mac=OMRON_MAC,
        profile_id=1,
        device_name="Omron BP7350",
        device_model="BP7350 (7 Series)",
        device_category="Blood Pressure Monitor",
        quiet=True,
        listen_slice_secs=0,
    )
    saved, errors = _run_worker(worker)
    assert calls["pair"] == 0
    assert calls["agent"] == 0
    assert calls["discover"] == 1
    assert BP_MEASUREMENT_UUID in calls["notify"]
    assert OMRON_RECORD_UUID in calls["notify"]
    assert GLUCOSE_RACP_UUID in calls["notify"]
    assert (GLUCOSE_RACP_UUID, GLUCOSE_RACP_REPORT_ALL) in calls["write"]
    assert any(uuid == CURRENT_TIME_UUID and len(data) == 10 for uuid, data in calls["write"])
    assert errors == []
    assert len(saved) == 1
    reading = saved[0][0]
    assert reading.val1 == 119.0
    assert reading.val2 == 85.0
    assert reading.val3 == 84.0
    assert reading.map_value == 96.0
    assert reading.irregular_pulse is False


def test_omron_manual_sync_does_not_pair(monkeypatch):
    """Manual Sync reuses the radio link and does not start a pairing agent."""
    calls = _install_ble_fakes(monkeypatch, [], feed_bp=True)
    monkeypatch.setattr("health_vitals.bluetooth_sync.device_is_bonded", lambda _mac: False)
    worker = BleSyncWorker(
        mac=OMRON_MAC,
        profile_id=1,
        device_name="Omron BP7350",
        device_model="BP7350 (7 Series)",
        quiet=False,
        listen_slice_secs=0,
    )
    saved, errors = _run_worker(worker)
    assert calls["discover"] == 0
    assert calls["pair"] == 0
    assert calls["agent"] == 0
    assert calls["clients"] == 1
    assert errors == []
    assert saved[0][0].val1 == 119.0


def test_quiet_omron_stays_disconnected_when_it_is_not_advertising(monkeypatch):
    """A sleeping monitor is left alone. The scan does not connect or pair."""
    calls = _install_ble_fakes(monkeypatch, ["AA:BB:CC:DD:EE:FF"])
    monkeypatch.setattr("health_vitals.bluetooth_sync.device_is_bonded", lambda _mac: True)
    worker = BleSyncWorker(
        mac=OMRON_MAC,
        profile_id=1,
        device_name="Omron BP7350",
        device_model="BP7350 (7 Series)",
        quiet=True,
        listen_slice_secs=0,
    )
    saved, errors = _run_worker(worker)
    assert calls["discover"] == 1
    assert calls["clients"] == 0
    assert calls["pair"] == 0
    assert calls["agent"] == 0
    assert saved == []
    assert errors == []


def test_bonded_contour_quiet_sync_still_writes_racp_without_pairing(monkeypatch):
    """The Contour auto-sync still reports stored records and does not pair again."""
    calls = _install_ble_fakes(monkeypatch, [CONTOUR_MAC])
    monkeypatch.setattr("health_vitals.bluetooth_sync.device_is_bonded", lambda _mac: True)
    worker = BleSyncWorker(
        mac=CONTOUR_MAC,
        profile_id=1,
        device_name="Ascensia Contour Next GEN",
        device_model="7383 / 7902H",
        device_category="Blood Glucose Meter",
        quiet=True,
        listen_slice_secs=0,
    )
    saved, errors = _run_worker(worker)
    assert calls["pair"] == 0
    assert calls["agent"] == 0
    assert calls["notify"] == [GLUCOSE_MEASUREMENT_UUID, GLUCOSE_CONTEXT_UUID, GLUCOSE_RACP_UUID]
    assert calls["write"] == [(GLUCOSE_RACP_UUID, GLUCOSE_RACP_REPORT_ALL)]
    assert saved == []
    assert errors == []


def test_quiet_unbonded_contour_does_not_pair(monkeypatch):
    """An unbonded Contour on the timer returns before any pairing attempt."""
    calls = _install_ble_fakes(monkeypatch, [CONTOUR_MAC])
    monkeypatch.setattr("health_vitals.bluetooth_sync.device_is_bonded", lambda _mac: False)
    worker = BleSyncWorker(
        mac=CONTOUR_MAC,
        profile_id=1,
        device_name="Ascensia Contour Next GEN",
        device_model="7383 / 7902H",
        device_category="Blood Glucose Meter",
        quiet=True,
        listen_slice_secs=0,
    )
    saved, errors = _run_worker(worker)
    assert calls["discover"] == 0
    assert calls["clients"] == 0
    assert calls["pair"] == 0
    assert calls["agent"] == 0
    assert saved == []
    assert errors == []


def test_auto_sync_visits_omron_then_contour(tmp_path):
    """One timer pass checks the Omron and the Contour, and skips other devices."""
    from health_vitals.ble_coordinator import BleDeviceCoordinator
    from health_vitals.database import DatabaseManager

    db = DatabaseManager(db_path=tmp_path / "devices.db")
    profile_id = db.list_profiles()[0]["id"]
    db.add_device(profile_id, "Omron BP7350", "BP7350 (7 Series)", OMRON_MAC, "Blood Pressure Monitor")
    db.add_device(profile_id, "Ascensia Contour Next GEN", "7383 / 7902H", CONTOUR_MAC, "Blood Glucose Meter")
    db.add_device(profile_id, "Kitchen scale", "UC-352", "11:22:33:44:55:66", "Smart Weight Scale")

    started: list[tuple[str, bool]] = []

    class FakeSignal:
        def __init__(self):
            self._cbs = []

        def connect(self, cb):
            self._cbs.append(cb)

        def emit(self, *args):
            for cb in list(self._cbs):
                cb(*args)

    class FakeSyncWorker:
        def __init__(self, mac: str, quiet: bool):
            self.mac = mac
            self.quiet = quiet
            self.sync_started = FakeSignal()
            self.sync_success = FakeSignal()
            self.sync_error = FakeSignal()
            self.finished = FakeSignal()

        def isRunning(self):  # pylint: disable=invalid-name
            return False

        def start(self):
            started.append((self.mac, self.quiet))
            self.finished.emit()

    class FakeTransport:
        def __init__(self):
            self.powered = True

        def is_powered(self):
            return self.powered

        def power_on(self):
            self.powered = True
            return True

        def pair_and_trust(self, _mac: str):
            return True

        def unpair(self, _mac: str):
            return True

        def create_scanner(self, _scan_duration: int):
            raise AssertionError("scanner not expected")

        def create_sync_worker(self, dev: dict, _profile_id: int, quiet: bool):
            return FakeSyncWorker(dev["mac_address"], quiet)

    transport = FakeTransport()
    coordinator = BleDeviceCoordinator(db, profile_id, transport=transport, start_timers=False)
    coordinator.run_auto_sync_pass()
    assert started == [(OMRON_MAC, True), (CONTOUR_MAC, True)]

    started.clear()
    coordinator.run_auto_sync_pass()
    assert started == [(CONTOUR_MAC, True), (OMRON_MAC, True)]

    class Running:
        def isRunning(self):  # pylint: disable=invalid-name
            return True

    coordinator.sync_worker = Running()
    started.clear()
    coordinator.run_auto_sync_pass()
    assert started == []

    coordinator.sync_worker = None
    transport.powered = False
    coordinator.run_auto_sync_pass()
    assert started == []
    coordinator.shutdown()
    db.close()
