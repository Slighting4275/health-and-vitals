"""SQLite database manager for Health & Vitals profiles and health records."""

import csv
import json
import shutil
import sqlite3
from collections.abc import Generator
from contextlib import contextmanager
from datetime import datetime, timedelta, timezone
from pathlib import Path
from typing import Any

from .models import Reading
from .reminders import reminder_is_due


class DatabaseManager:
    def __init__(self, db_path: str | Path | None = None):
        if db_path is None:
            data_dir = Path.home() / ".local" / "share" / "health-vitals"
            data_dir.mkdir(parents=True, exist_ok=True)
            new_db = data_dir / "health_vitals.db"
            # Previous versions stored data under the old app name; copy it once, keep the original.
            legacy_db = Path.home() / ".local" / "share" / "health-vitals" / "health_vitals.db"
            if not new_db.exists() and legacy_db.is_file() and legacy_db.stat().st_size > 0:
                shutil.copy2(legacy_db, new_db)
            self.db_path = str(new_db)
        else:
            self.db_path = str(db_path)

        self._conn = None
        if self.db_path == ":memory:":
            self._conn = sqlite3.connect(":memory:")
            self._conn.row_factory = sqlite3.Row

        self._init_db()

    @contextmanager
    def _get_connection(self) -> Generator[sqlite3.Connection, None, None]:
        if self._conn is not None:
            yield self._conn
        else:
            conn = sqlite3.connect(self.db_path)
            conn.row_factory = sqlite3.Row
            try:
                with conn:
                    yield conn
            finally:
                conn.close()

    def close(self) -> None:
        """Close connection if running in-memory."""
        if self._conn is not None:
            self._conn.close()
            self._conn = None

    def _init_db(self):
        with self._get_connection() as conn:
            conn.execute("""
                CREATE TABLE IF NOT EXISTS profiles (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    name TEXT NOT NULL,
                    gender TEXT DEFAULT 'Not specified',
                    birth_date TEXT,
                    height_cm REAL DEFAULT 175.0,
                    weight_target_kg REAL DEFAULT 70.0,
                    created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
                )
            """)

            conn.execute("""
                CREATE TABLE IF NOT EXISTS readings (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    profile_id INTEGER NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,
                    timestamp TIMESTAMP NOT NULL,
                    reading_type TEXT NOT NULL,
                    val1 REAL NOT NULL,
                    val2 REAL,
                    val3 REAL,
                    unit TEXT NOT NULL,
                    tag TEXT DEFAULT '',
                    note TEXT DEFAULT '',
                    device_source TEXT DEFAULT 'Manual',
                    map_value REAL,
                    irregular_pulse INTEGER,
                    created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
                )
            """)
            columns = {row[1] for row in conn.execute("PRAGMA table_info(readings)")}
            if "map_value" not in columns:
                conn.execute("ALTER TABLE readings ADD COLUMN map_value REAL")
            if "irregular_pulse" not in columns:
                conn.execute("ALTER TABLE readings ADD COLUMN irregular_pulse INTEGER")

            conn.execute("""
                CREATE TABLE IF NOT EXISTS devices (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    profile_id INTEGER NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,
                    name TEXT NOT NULL,
                    model TEXT DEFAULT '',
                    mac_address TEXT DEFAULT '',
                    category TEXT DEFAULT 'Generic Medical Device',
                    connection_type TEXT DEFAULT 'Bluetooth LE',
                    serial_number TEXT DEFAULT '',
                    hardware_details TEXT DEFAULT '',
                    paired_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                    last_synced TIMESTAMP
                )
            """)

            # Migration: ensure serial_number and hardware_details columns exist in legacy databases
            cursor = conn.cursor()
            cursor.execute("PRAGMA table_info(devices)")
            existing_cols = {row["name"] for row in cursor.fetchall()}
            if "serial_number" not in existing_cols:
                conn.execute("ALTER TABLE devices ADD COLUMN serial_number TEXT DEFAULT ''")
            if "hardware_details" not in existing_cols:
                conn.execute("ALTER TABLE devices ADD COLUMN hardware_details TEXT DEFAULT ''")

            conn.execute("""
                CREATE TABLE IF NOT EXISTS medications (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    profile_id INTEGER NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,
                    name TEXT NOT NULL,
                    dose TEXT DEFAULT '',
                    category TEXT DEFAULT 'Other',
                    note TEXT DEFAULT '',
                    active INTEGER DEFAULT 1,
                    created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
                )
            """)
            conn.execute("""
                CREATE TABLE IF NOT EXISTS medication_doses (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    medication_id INTEGER NOT NULL REFERENCES medications(id) ON DELETE CASCADE,
                    profile_id INTEGER NOT NULL,
                    taken_at TIMESTAMP NOT NULL,
                    note TEXT DEFAULT ''
                )
            """)
            conn.execute("""
                CREATE TABLE IF NOT EXISTS reminders (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    profile_id INTEGER NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,
                    title TEXT NOT NULL,
                    kind TEXT NOT NULL,
                    subject TEXT DEFAULT '',
                    time_hhmm TEXT NOT NULL,
                    enabled INTEGER DEFAULT 1,
                    last_done TEXT DEFAULT '',
                    last_prompted TEXT DEFAULT '',
                    snooze_until TEXT DEFAULT ''
                )
            """)

            conn.execute("CREATE INDEX IF NOT EXISTS idx_readings_profile_type ON readings(profile_id, reading_type)")
            conn.execute("CREATE INDEX IF NOT EXISTS idx_readings_time ON readings(timestamp)")
            conn.execute("CREATE INDEX IF NOT EXISTS idx_devices_profile ON devices(profile_id)")
            conn.execute("CREATE INDEX IF NOT EXISTS idx_medications_profile ON medications(profile_id)")
            conn.execute("CREATE INDEX IF NOT EXISTS idx_doses_profile ON medication_doses(profile_id, taken_at)")
            conn.execute("CREATE INDEX IF NOT EXISTS idx_reminders_profile ON reminders(profile_id)")

            # Check if default profile exists
            cursor = conn.cursor()
            cursor.execute("SELECT COUNT(*) as cnt FROM profiles")
            if cursor.fetchone()["cnt"] == 0:
                conn.execute(
                    "INSERT INTO profiles (name, gender, birth_date, height_cm) VALUES (?, ?, ?, ?)",
                    ("Primary User", "Male", "1988-06-15", 178.0),
                )

    def list_profiles(self) -> list[dict[str, Any]]:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute("SELECT id, name, gender, birth_date, height_cm, weight_target_kg FROM profiles ORDER BY id")
            return [dict(row) for row in cursor.fetchall()]

    def add_profile(
        self, name: str, gender: str = "Not specified", birth_date: str = "", height_cm: float = 175.0
    ) -> int:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                "INSERT INTO profiles (name, gender, birth_date, height_cm) VALUES (?, ?, ?, ?)",
                (name, gender, birth_date, height_cm),
            )
            return int(cursor.lastrowid or 0)

    def get_profile(self, profile_id: int) -> dict[str, Any] | None:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute("SELECT * FROM profiles WHERE id = ?", (profile_id,))
            row = cursor.fetchone()
            return dict(row) if row else None

    def add_reading(self, reading: Reading) -> int:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                "SELECT id FROM readings WHERE profile_id = ? AND reading_type = ? AND timestamp = ?",
                (reading.profile_id, reading.reading_type, reading.timestamp.isoformat()),
            )
            existing = cursor.fetchone()
            if existing:
                return int(existing["id"])

            cursor.execute(
                """
                INSERT INTO readings (
                    profile_id, timestamp, reading_type, val1, val2, val3, unit, tag, note, device_source,
                    map_value, irregular_pulse
                ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                """,
                (
                    reading.profile_id,
                    reading.timestamp.isoformat(),
                    reading.reading_type,
                    reading.val1,
                    reading.val2,
                    reading.val3,
                    reading.unit,
                    reading.tag,
                    reading.note,
                    reading.device_source,
                    reading.map_value,
                    None if reading.irregular_pulse is None else int(reading.irregular_pulse),
                ),
            )
            return int(cursor.lastrowid or 0)

    def has_reading(self, profile_id: int, reading_type: str, timestamp: datetime) -> bool:
        """True when this profile already stored this type at this exact timestamp."""
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                "SELECT 1 FROM readings WHERE profile_id = ? AND reading_type = ? AND timestamp = ?",
                (profile_id, reading_type, timestamp.isoformat()),
            )
            return cursor.fetchone() is not None

    def delete_reading(self, reading_id: int):
        with self._get_connection() as conn:
            conn.execute("DELETE FROM readings WHERE id = ?", (reading_id,))

    def get_reading(self, reading_id: int) -> Reading | None:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute("SELECT * FROM readings WHERE id = ?", (reading_id,))
            row = cursor.fetchone()
            return self._row_to_reading(row) if row else None

    def update_reading(self, reading: Reading) -> None:
        """Write values onto an existing row. A missing id does not insert a second reading."""
        if reading.id is None:
            return
        with self._get_connection() as conn:
            conn.execute(
                """
                UPDATE readings
                SET val1 = ?, val2 = ?, val3 = ?, unit = ?, tag = ?, note = ?, map_value = ?, irregular_pulse = ?
                WHERE id = ? AND profile_id = ?
                """,
                (
                    reading.val1,
                    reading.val2,
                    reading.val3,
                    reading.unit,
                    reading.tag,
                    reading.note,
                    reading.map_value,
                    None if reading.irregular_pulse is None else int(reading.irregular_pulse),
                    reading.id,
                    reading.profile_id,
                ),
            )

    def get_latest_readings(self, profile_id: int) -> dict[str, Reading]:
        """Returns the most recent reading for each measurement type."""
        result = {}
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                """
                SELECT r.* FROM readings r
                INNER JOIN (
                    SELECT reading_type, MAX(timestamp) as max_time
                    FROM readings
                    WHERE profile_id = ?
                    GROUP BY reading_type
                ) latest ON r.reading_type = latest.reading_type AND r.timestamp = latest.max_time
                WHERE r.profile_id = ?
            """,
                (profile_id, profile_id),
            )
            for row in cursor.fetchall():
                result[row["reading_type"]] = self._row_to_reading(row)
        return result

    def get_readings_by_type(
        self, profile_id: int, reading_type: str, limit: int = 100, days: int | None = None
    ) -> list[Reading]:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            query = "SELECT * FROM readings WHERE profile_id = ? AND reading_type = ?"
            params: list[Any] = [profile_id, reading_type]
            if days:
                cutoff = (datetime.now(timezone.utc).astimezone() - timedelta(days=days)).isoformat()
                query += " AND timestamp >= ?"
                params.append(cutoff)
            query += " ORDER BY timestamp ASC LIMIT ?"
            params.append(limit)
            cursor.execute(query, params)
            return [self._row_to_reading(row) for row in cursor.fetchall()]

    def get_all_readings(self, profile_id: int, filter_type: str | None = None, limit: int = 300) -> list[Reading]:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            if filter_type and filter_type != "all":
                cursor.execute(
                    "SELECT * FROM readings WHERE profile_id = ? AND reading_type = ? ORDER BY timestamp DESC LIMIT ?",
                    (profile_id, filter_type, limit),
                )
            else:
                cursor.execute(
                    "SELECT * FROM readings WHERE profile_id = ? ORDER BY timestamp DESC LIMIT ?", (profile_id, limit)
                )
            return [self._row_to_reading(row) for row in cursor.fetchall()]

    def _row_to_reading(self, row: sqlite3.Row) -> Reading:
        ts = row["timestamp"]
        if isinstance(ts, str):
            ts = datetime.fromisoformat(ts)
        return Reading(
            id=row["id"],
            profile_id=row["profile_id"],
            timestamp=ts,
            reading_type=row["reading_type"],
            val1=row["val1"],
            val2=row["val2"],
            val3=row["val3"],
            unit=row["unit"],
            tag=row["tag"] or "",
            note=row["note"] or "",
            device_source=row["device_source"] or "Manual",
            map_value=row["map_value"],
            irregular_pulse=None if row["irregular_pulse"] is None else bool(row["irregular_pulse"]),
        )

    def export_csv(self, profile_id: int, target_path: str) -> int:
        readings = self.get_all_readings(profile_id, limit=5000)
        with open(target_path, "w", newline="", encoding="utf-8") as f:
            writer = csv.writer(f)
            writer.writerow(
                ["Timestamp", "Type", "Value1", "Value2", "Value3", "Unit", "Tag", "Clinical Status", "Device", "Notes"]
            )
            for r in readings:
                status, _ = r.clinical_status
                writer.writerow(
                    [
                        r.timestamp.strftime("%Y-%m-%d %H:%M:%S"),
                        r.reading_type,
                        r.val1,
                        r.val2 if r.val2 is not None else "",
                        r.val3 if r.val3 is not None else "",
                        r.unit,
                        r.tag,
                        status,
                        r.device_source,
                        r.note,
                    ]
                )
        return len(readings)

    def export_json(self, profile_id: int, target_path: str) -> int:
        readings = self.get_all_readings(profile_id, limit=5000)
        data = [
            {
                "timestamp": r.timestamp.isoformat(),
                "reading_type": r.reading_type,
                "val1": r.val1,
                "val2": r.val2,
                "val3": r.val3,
                "unit": r.unit,
                "tag": r.tag,
                "device_source": r.device_source,
                "note": r.note,
            }
            for r in readings
        ]
        with open(target_path, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=2)
        return len(data)

    def list_devices(self, profile_id: int) -> list[dict[str, Any]]:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute("SELECT * FROM devices WHERE profile_id = ? ORDER BY id ASC", (profile_id,))
            return [dict(row) for row in cursor.fetchall()]

    def add_device(
        self,
        profile_id: int,
        name: str,
        model: str = "",
        mac_address: str = "",
        category: str = "Generic Medical Device",
        connection_type: str = "Bluetooth LE",
        serial_number: str = "",
        hardware_details: str = "",
    ) -> int:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                """
                INSERT INTO devices (
                    profile_id, name, model, mac_address, category, connection_type, serial_number, hardware_details
                )
                VALUES (?, ?, ?, ?, ?, ?, ?, ?)
            """,
                (
                    profile_id,
                    name,
                    model,
                    mac_address,
                    category,
                    connection_type,
                    serial_number,
                    hardware_details,
                ),
            )
            return int(cursor.lastrowid or 0)

    def get_device(self, device_id: int) -> dict[str, Any] | None:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute("SELECT * FROM devices WHERE id = ?", (device_id,))
            row = cursor.fetchone()
            return dict(row) if row else None

    def update_device(
        self,
        device_id: int,
        name: str | None = None,
        model: str | None = None,
        mac_address: str | None = None,
        category: str | None = None,
        connection_type: str | None = None,
        serial_number: str | None = None,
        hardware_details: str | None = None,
    ):
        with self._get_connection() as conn:
            updates = []
            params: list[Any] = []
            if name is not None:
                updates.append("name = ?")
                params.append(name)
            if model is not None:
                updates.append("model = ?")
                params.append(model)
            if mac_address is not None:
                updates.append("mac_address = ?")
                params.append(mac_address)
            if category is not None:
                updates.append("category = ?")
                params.append(category)
            if connection_type is not None:
                updates.append("connection_type = ?")
                params.append(connection_type)
            if serial_number is not None:
                updates.append("serial_number = ?")
                params.append(serial_number)
            if hardware_details is not None:
                updates.append("hardware_details = ?")
                params.append(hardware_details)
            if updates:
                params.append(device_id)
                conn.execute(f"UPDATE devices SET {', '.join(updates)} WHERE id = ?", params)

    def delete_device(self, device_id: int):
        with self._get_connection() as conn:
            conn.execute("DELETE FROM devices WHERE id = ?", (device_id,))

    def update_device_sync(self, device_id: int):
        with self._get_connection() as conn:
            conn.execute("UPDATE devices SET last_synced = CURRENT_TIMESTAMP WHERE id = ?", (device_id,))

    def add_medication(
        self,
        profile_id: int,
        name: str,
        dose: str = "",
        category: str = "Other",
        note: str = "",
    ) -> int:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                """
                INSERT INTO medications (profile_id, name, dose, category, note)
                VALUES (?, ?, ?, ?, ?)
                """,
                (profile_id, name.strip(), dose.strip(), category, note.strip()),
            )
            return int(cursor.lastrowid or 0)

    def list_medications(self, profile_id: int, active_only: bool = True) -> list[dict[str, Any]]:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            if active_only:
                cursor.execute(
                    "SELECT * FROM medications WHERE profile_id = ? AND active = 1 ORDER BY name COLLATE NOCASE",
                    (profile_id,),
                )
            else:
                cursor.execute(
                    "SELECT * FROM medications WHERE profile_id = ? ORDER BY name COLLATE NOCASE",
                    (profile_id,),
                )
            return [dict(row) for row in cursor.fetchall()]

    def delete_medication(self, medication_id: int):
        with self._get_connection() as conn:
            conn.execute("DELETE FROM medication_doses WHERE medication_id = ?", (medication_id,))
            conn.execute("DELETE FROM medications WHERE id = ?", (medication_id,))

    def log_medication_dose(
        self, medication_id: int, profile_id: int, taken_at: datetime, note: str = ""
    ) -> int:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                """
                INSERT INTO medication_doses (medication_id, profile_id, taken_at, note)
                VALUES (?, ?, ?, ?)
                """,
                (medication_id, profile_id, taken_at.isoformat(), note),
            )
            return int(cursor.lastrowid or 0)

    def list_medication_doses(self, profile_id: int, limit: int = 50) -> list[dict[str, Any]]:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                """
                SELECT d.id, d.medication_id, d.profile_id, d.taken_at, d.note,
                       m.name AS medication_name, m.dose AS medication_dose
                FROM medication_doses d
                LEFT JOIN medications m ON m.id = d.medication_id
                WHERE d.profile_id = ?
                ORDER BY d.taken_at DESC
                LIMIT ?
                """,
                (profile_id, limit),
            )
            return [dict(row) for row in cursor.fetchall()]

    def add_reminder(
        self,
        profile_id: int,
        title: str,
        kind: str,
        subject: str,
        time_hhmm: str,
        enabled: bool = True,
    ) -> int:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                """
                INSERT INTO reminders (profile_id, title, kind, subject, time_hhmm, enabled)
                VALUES (?, ?, ?, ?, ?, ?)
                """,
                (profile_id, title.strip(), kind, subject.strip(), time_hhmm, 1 if enabled else 0),
            )
            return int(cursor.lastrowid or 0)

    def list_reminders(self, profile_id: int) -> list[dict[str, Any]]:
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute(
                "SELECT * FROM reminders WHERE profile_id = ? ORDER BY time_hhmm, id",
                (profile_id,),
            )
            rows = []
            for row in cursor.fetchall():
                item = dict(row)
                item["enabled"] = bool(item["enabled"])
                rows.append(item)
            return rows

    def delete_reminder(self, reminder_id: int):
        with self._get_connection() as conn:
            conn.execute("DELETE FROM reminders WHERE id = ?", (reminder_id,))

    def set_reminder_enabled(self, reminder_id: int, enabled: bool):
        with self._get_connection() as conn:
            conn.execute("UPDATE reminders SET enabled = ? WHERE id = ?", (1 if enabled else 0, reminder_id))

    def complete_reminder(self, reminder_id: int, day: str):
        with self._get_connection() as conn:
            conn.execute(
                "UPDATE reminders SET last_done = ?, snooze_until = '' WHERE id = ?",
                (day, reminder_id),
            )

    def snooze_reminder(self, reminder_id: int, until: datetime):
        with self._get_connection() as conn:
            conn.execute(
                "UPDATE reminders SET snooze_until = ? WHERE id = ?",
                (until.isoformat(), reminder_id),
            )

    def mark_reminder_prompted(self, reminder_id: int, when: datetime):
        with self._get_connection() as conn:
            conn.execute(
                "UPDATE reminders SET last_prompted = ? WHERE id = ?",
                (when.isoformat(), reminder_id),
            )

    def record_synced_readings(
        self,
        profile_id: int,
        device_id: int,
        readings: list[Reading],
    ) -> list[Reading]:
        """Insert non-duplicate synced readings and update device last_synced in one transaction."""
        fresh: list[Reading] = []
        now_iso = datetime.now().isoformat()
        with self._get_connection() as conn:
            cursor = conn.cursor()
            for reading in readings:
                ts_iso = reading.timestamp.isoformat()
                cursor.execute(
                    "SELECT id FROM readings WHERE profile_id = ? AND reading_type = ? AND timestamp = ?",
                    (profile_id, reading.reading_type, ts_iso),
                )
                if cursor.fetchone() is not None:
                    continue
                cursor.execute(
                    """
                    INSERT INTO readings (
                        profile_id, timestamp, reading_type, val1, val2, val3, unit, tag, note, device_source,
                        map_value, irregular_pulse
                    ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                    """,
                    (
                        reading.profile_id,
                        ts_iso,
                        reading.reading_type,
                        reading.val1,
                        reading.val2,
                        reading.val3,
                        reading.unit,
                        reading.tag,
                        reading.note,
                        reading.device_source,
                        reading.map_value,
                        None if reading.irregular_pulse is None else int(reading.irregular_pulse),
                    ),
                )
                fresh.append(reading)
            if fresh:
                cursor.execute("UPDATE devices SET last_synced = ? WHERE id = ?", (now_iso, device_id))
        return fresh

    def upsert_device(
        self,
        *,
        profile_id: int,
        name: str,
        model: str,
        mac_address: str,
        category: str,
        connection_type: str = "Bluetooth LE",
        serial_number: str = "",
        hardware_details: str = "",
    ) -> int:
        """Insert or update a device matched by MAC address or serial number in one transaction."""
        mac_clean = mac_address.strip()
        serial_clean = serial_number.strip()
        with self._get_connection() as conn:
            cursor = conn.cursor()
            cursor.execute("SELECT id, mac_address, serial_number FROM devices WHERE profile_id = ?", (profile_id,))
            existing_id: int | None = None
            for row in cursor.fetchall():
                row_mac = (row["mac_address"] or "").strip()
                row_serial = (row["serial_number"] or "").strip()
                if mac_clean and row_mac.upper() == mac_clean.upper():
                    existing_id = int(row["id"])
                    break
                if serial_clean and row_serial == serial_clean:
                    existing_id = int(row["id"])
                    break

            if existing_id is None:
                cursor.execute(
                    """
                    INSERT INTO devices (
                        profile_id, name, model, mac_address, category, connection_type, serial_number, hardware_details
                    )
                    VALUES (?, ?, ?, ?, ?, ?, ?, ?)
                    """,
                    (
                        profile_id,
                        name,
                        model,
                        mac_clean,
                        category,
                        connection_type,
                        serial_clean,
                        hardware_details,
                    ),
                )
                return int(cursor.lastrowid or 0)

            cursor.execute(
                """
                UPDATE devices
                SET name = ?, model = ?, mac_address = COALESCE(?, mac_address),
                    category = ?, connection_type = ?,
                    serial_number = COALESCE(?, serial_number),
                    hardware_details = COALESCE(?, hardware_details)
                WHERE id = ?
                """,
                (
                    name,
                    model,
                    mac_clean or None,
                    category,
                    connection_type,
                    serial_clean or None,
                    hardware_details or None,
                    existing_id,
                ),
            )
            return existing_id

    def due_reminders(self, profile_id: int, now: datetime) -> list[dict[str, Any]]:
        return [row for row in self.list_reminders(profile_id) if reminder_is_due(row, now)]
