"""Unit tests for DatabaseManager CRUD, profiles, devices, and exports."""

import csv
import json
from datetime import datetime, timedelta, timezone
from pathlib import Path

import pytest

from health_vitals.database import DatabaseManager
from health_vitals.models import Reading


@pytest.fixture
def temp_db(tmp_path: Path):
    """Provide an isolated, freshly initialized DatabaseManager instance."""
    db_file = tmp_path / "test_healthvitals.db"
    manager = DatabaseManager(db_path=db_file)
    yield manager
    manager.close()


def test_db_initialization_and_default_profile(temp_db: DatabaseManager):
    """Verify that a newly created DB creates the default profile."""
    profiles = temp_db.list_profiles()
    assert len(profiles) >= 1
    default_prof = profiles[0]
    assert default_prof["name"] == "Primary User"


def test_profile_crud(temp_db: DatabaseManager):
    """Verify adding and retrieving additional profiles."""
    pid = temp_db.add_profile(name="Alice Health", gender="Female", birth_date="1985-04-12", height_cm=168.0)
    assert pid is not None
    assert pid > 0

    prof = temp_db.get_profile(pid)
    assert prof is not None
    assert prof["name"] == "Alice Health"
    assert prof["gender"] == "Female"

    all_profs = temp_db.list_profiles()
    assert any(p["id"] == pid for p in all_profs)


def test_medications_reminders_and_due(temp_db: DatabaseManager):
    """Free Health & Vitals diary tools: a medication dose log and a local reminder."""
    from health_vitals.database import reminder_is_due

    pid = temp_db.list_profiles()[0]["id"]
    med_id = temp_db.add_medication(pid, "Metformin", "500 mg", "Other", "With food")
    assert med_id > 0
    taken = datetime(2026, 10, 11, 8, 5, tzinfo=timezone.utc)
    temp_db.log_medication_dose(med_id, pid, taken)
    doses = temp_db.list_medication_doses(pid)
    assert doses[0]["medication_name"] == "Metformin"
    assert doses[0]["medication_dose"] == "500 mg"

    rem_id = temp_db.add_reminder(pid, "Morning glucose", "measurement", "Blood Glucose", "08:00")
    now = datetime(2026, 10, 11, 9, 0, tzinfo=timezone.utc)
    due = temp_db.due_reminders(pid, now)
    assert [row["id"] for row in due] == [rem_id]

    temp_db.mark_reminder_prompted(rem_id, now)
    assert temp_db.due_reminders(pid, now) == []

    later = datetime(2026, 10, 11, 9, 20, tzinfo=timezone.utc)
    temp_db.snooze_reminder(rem_id, datetime(2026, 10, 11, 9, 15, tzinfo=timezone.utc))
    assert len(temp_db.due_reminders(pid, later)) == 1

    temp_db.complete_reminder(rem_id, now.date().isoformat())
    assert temp_db.due_reminders(pid, later) == []

    early = {"enabled": True, "last_done": "", "snooze_until": "", "last_prompted": "", "time_hhmm": "21:00"}
    assert reminder_is_due(early, datetime(2026, 10, 11, 8, 0, tzinfo=timezone.utc)) is False

    temp_db.delete_medication(med_id)
    assert temp_db.list_medications(pid) == []
    assert temp_db.list_medication_doses(pid) == []


def test_reading_crud(temp_db: DatabaseManager):
    """Verify reading creation, filtering, and deletion."""
    profiles = temp_db.list_profiles()
    pid = profiles[0]["id"]

    now = datetime.now(timezone.utc)
    reading = Reading(
        id=None,
        profile_id=pid,
        timestamp=now,
        reading_type="blood_pressure",
        val1=120.0,
        val2=80.0,
        val3=70.0,
        unit="mmHg",
        tag="Morning",
        note="Manual log",
        device_source="Manual",
    )

    reading_id = temp_db.add_reading(reading)
    assert reading_id is not None
    assert reading_id > 0

    # Test deduplication: adding identical reading returns existing ID
    dup_id = temp_db.add_reading(reading)
    assert dup_id == reading_id
    assert temp_db.has_reading(pid, "blood_pressure", now) is True
    assert temp_db.has_reading(pid, "glucose", now) is False

    # Retrieve all readings
    all_readings = temp_db.get_all_readings(profile_id=pid)
    assert len([r for r in all_readings if r.id == reading_id]) == 1

    # Filter by type
    bp_readings = temp_db.get_readings_by_type(pid, "blood_pressure")
    assert len(bp_readings) >= 1
    added_in_list = [r for r in bp_readings if r.id == reading_id]
    assert len(added_in_list) == 1
    assert added_in_list[0].val1 == 120.0
    assert added_in_list[0].val2 == 80.0

    # Latest readings dict
    latest_dict = temp_db.get_latest_readings(profile_id=pid)
    assert "blood_pressure" in latest_dict
    assert latest_dict["blood_pressure"].id == reading_id

    stored = temp_db.get_reading(reading_id)
    assert stored is not None
    stored.val1 = 121
    stored.note = "edited in place"
    stored.tag = "Evening"
    temp_db.update_reading(stored)
    unchanged = Reading(
        id=None,
        profile_id=pid,
        timestamp=now,
        reading_type="blood_pressure",
        val1=999,
        val2=80,
        val3=70,
        unit="mmHg",
    )
    temp_db.update_reading(unchanged)
    refetched = temp_db.get_reading(reading_id)
    assert refetched is not None
    assert refetched.val1 == 121
    assert refetched.note == "edited in place"
    assert refetched.tag == "Evening"
    assert len([row for row in temp_db.get_all_readings(pid) if row.id == reading_id]) == 1

    flagged = Reading(
        id=None,
        profile_id=pid,
        timestamp=now + timedelta(minutes=5),
        reading_type="blood_pressure",
        val1=150,
        val2=96,
        val3=90,
        unit="mmHg",
        map_value=114,
        irregular_pulse=True,
    )
    flagged_id = temp_db.add_reading(flagged)
    loaded = temp_db.get_reading(flagged_id)
    assert loaded is not None
    assert loaded.map_value == 114
    assert loaded.irregular_pulse is True

    # Delete reading
    temp_db.delete_reading(reading_id)

    # Confirm deletion
    post_del_readings = temp_db.get_readings_by_type(pid, "blood_pressure")
    assert not any(r.id == reading_id for r in post_del_readings)


def test_device_crud(temp_db: DatabaseManager):
    """Verify adding, updating sync, listing, and removing Bluetooth devices."""
    profiles = temp_db.list_profiles()
    pid = profiles[0]["id"]

    dev_id = temp_db.add_device(
        profile_id=pid,
        name="Beurer BM 57",
        model="BM-57",
        mac_address="AA:BB:CC:DD:EE:FF",
        category="Blood Pressure Monitor",
        connection_type="Bluetooth LE",
        serial_number="SN-000001",
        hardware_details="Device: Ascensia Contour Next GEN Blood Glucose Meter",
    )
    assert dev_id is not None
    assert dev_id > 0

    devices = temp_db.list_devices(profile_id=pid)
    found = [d for d in devices if d["id"] == dev_id]
    assert len(found) == 1
    assert found[0]["name"] == "Beurer BM 57"
    assert found[0]["mac_address"] == "AA:BB:CC:DD:EE:FF"
    assert found[0]["serial_number"] == "SN-000001"
    assert "Contour Next GEN" in found[0]["hardware_details"]

    temp_db.update_device(
        dev_id,
        serial_number="SN-000001",
        hardware_details="Measurement Units: mg/dL (factory locked for US distribution)",
    )
    revised = temp_db.get_device(dev_id)
    assert revised is not None
    assert revised["serial_number"] == "SN-000001"
    assert "mg/dL" in revised["hardware_details"]

    # Update sync timestamp
    temp_db.update_device_sync(dev_id)
    updated_devices = temp_db.list_devices(profile_id=pid)
    updated = next(d for d in updated_devices if d["id"] == dev_id)
    assert updated["last_synced"] is not None

    # Delete device
    temp_db.delete_device(dev_id)
    post_delete_devices = temp_db.list_devices(profile_id=pid)
    assert not any(d["id"] == dev_id for d in post_delete_devices)


def test_export_csv_and_json(temp_db: DatabaseManager, tmp_path: Path):
    """Verify CSV and JSON export data integrity."""
    profiles = temp_db.list_profiles()
    pid = profiles[0]["id"]

    temp_db.add_reading(
        Reading(
            id=None,
            profile_id=pid,
            timestamp=datetime.now(timezone.utc),
            reading_type="oxygen",
            val1=99.0,
            val2=68.0,
            unit="%",
            device_source="Manual",
        )
    )

    csv_out = tmp_path / "export.csv"
    count_csv = temp_db.export_csv(pid, str(csv_out))
    assert count_csv > 0
    assert csv_out.exists()

    with open(csv_out, newline="", encoding="utf-8") as f:
        reader = list(csv.DictReader(f))
        assert len(reader) >= 1
        assert "Type" in reader[0]
        assert any(row["Type"] == "oxygen" for row in reader)

    json_out = tmp_path / "export.json"
    count_json = temp_db.export_json(pid, str(json_out))
    assert count_json > 0
    assert json_out.exists()

    with open(json_out, encoding="utf-8") as f:
        data = json.load(f)
        assert isinstance(data, list)
        assert len(data) >= 1
        assert any(r["reading_type"] == "oxygen" for r in data)
