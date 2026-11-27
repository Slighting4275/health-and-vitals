"""Offscreen Qt GUI integration tests for Health & Vitals Desktop."""

import os
import time
from datetime import datetime, timedelta, timezone
from pathlib import Path

import pytest
from PySide6.QtCore import Qt
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication, QLabel, QPushButton, QScrollArea, QScrollBar, QWidget

import health_vitals
from health_vitals.assets_path import assets_dir
from health_vitals.bluetooth_sync import healthvitals_CATALOG
from health_vitals.chart_widget import HealthChartWidget
from health_vitals.database import DatabaseManager
from health_vitals.main_window import MainWindow
from health_vitals.models import VITAL_CONFIGS, Reading
from health_vitals.ui.dashboard_view import VitalCard
from health_vitals.ui.dialogs import AddDeviceDialog, AddProfileDialog, AddReadingDialog, DeviceDetailsDialog
from health_vitals.ui.history_view import HistoryView
from health_vitals.ui.reading_details import ReadingDetailsDialog
from health_vitals.vitals import bp_zone, glucose_band, glucose_columns, mean_arterial_pressure


@pytest.fixture(scope="session", autouse=True)
def qapp():
    """Ensure a single persistent QApplication instance exists."""
    os.environ["QT_QPA_PLATFORM"] = "offscreen"
    app = QApplication.instance()
    if app is None:
        app = QApplication(["pytest", "-platform", "offscreen"])
    yield app


@pytest.fixture
def mock_db(tmp_path: Path):
    """Provide a dedicated DatabaseManager with temporary storage."""
    db_file = tmp_path / "gui_test.db"
    mgr = DatabaseManager(db_path=db_file)
    yield mgr
    mgr.close()


def test_main_window_lifecycle(mock_db):
    """Verify MainWindow initializes cleanly, loads database, and switches tabs."""
    window = MainWindow(db=mock_db)
    window.resize(1024, 700)
    window.show()

    # Verify initial active view is Dashboard (index 0)
    assert window.stack.currentIndex() == 0
    assert window.nav_buttons[0].property("icon_file") == "tab_icon_home_sel.png"
    assert window.nav_buttons[0].icon().isNull() is False
    assert window.nav_buttons[5].property("icon_file") == "icon_bell.png"
    assert window.nav_buttons[6].property("icon_file") == "icon_medication.png"
    assert window.nav_buttons[5].icon().isNull() is False

    # Test tab navigation, including free Reminders and Medications pages
    labels = [btn.text() for btn in window.nav_buttons]
    assert "Reminders" in labels
    assert "Medications" in labels
    for idx in range(len(window.nav_buttons)):
        window._switch_view(idx)
        assert window.stack.currentIndex() == idx

    # Test profile change handling
    window._set_active_profile(1)
    assert window.active_profile_id == 1

    window.close()


def test_health_chart_widget_rendering():
    """Verify HealthChartWidget handles empty and populated data series without errors."""
    chart = HealthChartWidget()
    chart.resize(600, 300)

    # Empty render
    chart.set_data("blood_pressure", [], days=30)
    chart.repaint()

    # Populated series render
    now = datetime.now(timezone.utc)
    readings = [
        Reading(
            id=1, profile_id=1, timestamp=now, reading_type="blood_pressure",
            val1=120, val2=80, val3=70, unit="mmHg"
        ),
        Reading(
            id=2, profile_id=1, timestamp=now, reading_type="blood_pressure",
            val1=128, val2=84, val3=75, unit="mmHg"
        ),
    ]
    chart.set_data("blood_pressure", readings, days=30)
    chart.repaint()
    chart.close()


def test_dialogs_instantiation(mock_db):
    """Verify manual entry dialogs can instantiate, validate, and extract data."""
    # Add Reading Dialog
    read_dlg = AddReadingDialog(profile_id=1, initial_type="blood_pressure")
    read_dlg.sys_spin.setValue(122)
    read_dlg.dia_spin.setValue(82)
    reading = read_dlg.get_reading()
    assert reading.val1 == 122.0
    assert reading.val2 == 82.0
    assert reading.reading_type == "blood_pressure"
    read_dlg.close()

    glucose = AddReadingDialog(profile_id=1, initial_type="glucose")
    assert glucose.tag_combo.findText("Before meal") >= 0
    assert glucose.tag_combo.findText("After meal") >= 0
    glucose.close()

    sleep = AddReadingDialog(profile_id=1, initial_type="sleep")
    sleep.sleep_hours.setValue(6)
    sleep.sleep_minutes.setValue(15)
    sleep_reading = sleep.get_reading()
    assert sleep_reading.reading_type == "sleep"
    assert sleep_reading.val1 == 375
    assert sleep_reading.display_value == "6h 15m"
    sleep.close()

    water = AddReadingDialog(profile_id=1, initial_type="water")
    water.generic_spin.setValue(350)
    water_reading = water.get_reading()
    assert water_reading.display_value == "350 mL"
    water.close()

    # Add Profile Dialog
    prof_dlg = AddProfileDialog()
    prof_dlg.name_edit.setText("Robert Tester")
    data = prof_dlg.get_data()
    assert data["name"] == "Robert Tester"
    prof_dlg.close()

    # Add Device Dialog
    dev_dlg = AddDeviceDialog(discovered_devices=[])
    dev_dlg.name_edit.setText("Test Oximeter")
    dev_dlg.mac_edit.setText("00:11:22:33:44:55")
    dev_data = dev_dlg.get_data()
    assert dev_data["name"] == "Test Oximeter"
    assert dev_data["mac_address"] == "00:11:22:33:44:55"
    dev_dlg.close()

    contour_dlg = AddDeviceDialog(discovered_devices=[])
    contour_index = next(
        index for index, entry in enumerate(healthvitals_CATALOG) if entry.get("catalog_number") == "7383 / 7902H"
    )
    contour_dlg.catalog_combo.setCurrentIndex(contour_index)
    contour_data = contour_dlg.get_data()
    assert contour_data["serial_number"] == ""
    assert contour_data["model"] == "7383 / 7902H"
    assert "FCC ID: VN5-NG" in contour_data["hardware_details"]
    assert "1-800-348-8100" in contour_data["hardware_details"]
    assert "factory locked for US distribution" in contour_data["hardware_details"]
    contour_dlg.close()


def test_dashboard_card_opens_that_history(mock_db, monkeypatch):
    """A Home-style card click opens History filtered to that measurement."""
    monkeypatch.setattr(
        "health_vitals.google_health_sync.GoogleHealthClient.is_ready",
        lambda _self: False,
    )
    now = datetime.now(timezone.utc)
    mock_db.add_reading(
        Reading(
            id=None, profile_id=1, timestamp=now, reading_type="blood_pressure",
            val1=119, val2=85, val3=70, unit="mmHg",
        )
    )
    mock_db.add_reading(
        Reading(
            id=None, profile_id=1, timestamp=now, reading_type="glucose",
            val1=149, unit="mg/dL",
        )
    )
    window = MainWindow(db=mock_db)
    window.resize(1024, 700)
    window.show()
    QApplication.processEvents()

    glucose = window.dashboard_view.cards["glucose"]
    QTest.mouseClick(glucose, Qt.MouseButton.LeftButton, pos=glucose.val_label.pos())
    assert window.stack.currentIndex() == 1
    assert window.nav_buttons[1].isChecked()
    assert window.history_view.type_filter.currentData() == "glucose"
    assert window.history_view.table.rowCount() == 1
    assert window.history_view.table.item(0, 1).text() == "Blood Glucose"

    glucose.trend_btn.click()
    assert window.stack.currentIndex() == 2
    assert window.trends_view.vital_combo.currentData() == "glucose"

    pressure = window.dashboard_view.cards["blood_pressure"]
    QTest.mouseClick(pressure, Qt.MouseButton.LeftButton, pos=pressure.title_label.pos())
    assert window.stack.currentIndex() == 1
    assert window.history_view.type_filter.currentData() == "blood_pressure"
    assert window.history_view.table.rowCount() == 1
    assert window.history_view.table.item(0, 1).text() == "Blood Pressure"

    window.close()


def test_history_dropdown_shows_the_selected_type(mock_db):
    """Choosing a measurement keeps the profile and lists only that history."""
    now = datetime.now(timezone.utc)
    mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=now,
            reading_type="blood_pressure",
            val1=119,
            val2=85,
            val3=70,
            unit="mmHg",
            note="arm",
        )
    )
    mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=now,
            reading_type="glucose",
            val1=149,
            unit="mg/dL",
            note="meter",
        )
    )
    view = HistoryView(mock_db, 1)
    view.refresh()
    view.show()
    QApplication.processEvents()
    assert view.table.rowCount() == 2

    view.type_filter.setCurrentIndex(view.type_filter.findData("glucose"))
    assert view.profile_id == 1
    assert view.type_filter.currentData() == "glucose"
    assert view.table.rowCount() == 1
    assert view.table.item(0, 1).text() == "Blood Glucose"

    view.type_filter.setCurrentIndex(view.type_filter.findData("blood_pressure"))
    assert view.profile_id == 1
    assert view.table.rowCount() == 1
    assert view.table.item(0, 1).text() == "Blood Pressure"

    view.type_filter.setCurrentIndex(view.type_filter.findData("weight"))
    assert view.profile_id == 1
    assert view.table.rowCount() == 0

    view.type_filter.setCurrentIndex(0)
    assert view.profile_id == 1
    assert view.type_filter.currentData() == "all"
    assert view.table.rowCount() == 2

    view.search_edit.setText("meter")
    assert view.profile_id == 1
    assert view.table.rowCount() == 1
    assert view.table.item(0, 1).text() == "Blood Glucose"
    view.close()


def test_dismiss_does_not_complete_a_reminder(mock_db, monkeypatch):
    """Dismiss hides the prompt for today and does not log the medication as taken."""
    pid = mock_db.list_profiles()[0]["id"]
    window = MainWindow(db=mock_db)
    monkeypatch.setattr(window, "_prompt_reminder", lambda _reminder: "dismiss")
    mock_db.add_medication(pid, "Metformin", "500 mg", "Other")
    dismiss_id = mock_db.add_reminder(pid, "Metformin", "medication", "Metformin", "00:00")
    window._check_reminders()
    dismissed = next(row for row in mock_db.list_reminders(pid) if row["id"] == dismiss_id)
    assert dismissed["last_done"] == ""
    assert dismissed["last_prompted"]
    assert mock_db.list_medication_doses(pid) == []
    assert mock_db.due_reminders(pid, datetime.now().astimezone()) == []

    monkeypatch.setattr(window, "_prompt_reminder", lambda _reminder: "done")
    done_id = mock_db.add_reminder(pid, "Evening dose", "medication", "Metformin", "00:00")
    window._check_reminders()
    done = next(row for row in mock_db.list_reminders(pid) if row["id"] == done_id)
    assert done["last_done"] == datetime.now().astimezone().date().isoformat()
    assert len(mock_db.list_medication_doses(pid)) == 1
    window.close()


def test_close_joins_google_health_sync(mock_db, monkeypatch):
    """Closing the window waits for an in-flight Health Connect upload."""
    monkeypatch.setattr(
        "health_vitals.google_health_sync.GoogleHealthClient.is_ready",
        lambda _self: True,
    )

    def slow_upload(_self, _reading):
        time.sleep(0.6)
        return False, "stopped"

    monkeypatch.setattr(
        "health_vitals.google_health_sync.GoogleHealthClient.sync_blood_pressure",
        slow_upload,
    )
    now = datetime.now(timezone.utc)
    mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=now,
            reading_type="blood_pressure",
            val1=119,
            val2=85,
            val3=70,
            unit="mmHg",
        )
    )
    window = MainWindow(db=mock_db)
    worker = window.gh_sync_worker
    assert worker is not None
    deadline = time.monotonic() + 2
    while not worker.isRunning() and time.monotonic() < deadline:
        QApplication.processEvents()
        time.sleep(0.01)
    assert worker.isRunning()
    window.close()
    assert worker.isRunning() is False


def test_close_hides_window_immediately_and_cancels_device_sync(mock_db, monkeypatch):
    """Closing the window hides it instantly and cancels any in-flight BLE sync worker."""
    from health_vitals.bluetooth_sync import BleSyncWorker

    window = MainWindow(db=mock_db)
    window.show()
    assert window.isVisible()

    worker = BleSyncWorker(mac="00:5F:BF:00:00:01", profile_id=1, quiet=True)
    window.ble_coordinator.sync_worker = worker

    worker_running = True
    cancelled = []
    interrupted = []

    def fake_isRunning():
        return worker_running

    def fake_cancel():
        nonlocal worker_running
        cancelled.append(True)
        fake_requestInterruption()
        worker_running = False

    def fake_requestInterruption():
        interrupted.append(True)

    monkeypatch.setattr(worker, "isRunning", fake_isRunning)
    monkeypatch.setattr(worker, "cancel", fake_cancel)
    monkeypatch.setattr(worker, "requestInterruption", fake_requestInterruption)

    window.close()

    assert window.isVisible() is False
    assert cancelled == [True]
    assert interrupted == [True]
    assert window.ble_coordinator._shutting_down is True


def test_join_thread_terminates_unresponsive_worker():
    """If a thread ignores cooperative cancellation, _join_thread terminates it safely."""
    from PySide6.QtCore import QThread

    terminated = []

    class StubWorker(QThread):
        def isRunning(self):
            return True

        def cancel(self):
            pass

        def requestInterruption(self):
            pass

        def wait(self, _ms):
            return False

        def terminate(self):
            terminated.append(True)

    stub = StubWorker()
    MainWindow._join_thread(stub, timeout_ms=50)
    assert terminated == [True]


def test_assets_dir_finds_project_icons():
    root = assets_dir()
    assert (root / "history_glucose.png").is_file()
    assert (root / "health_vitals_icon.png").is_file()
    assert (root / "health_vitals_logo.png").is_file()
    assert not (root / "Health & VitalsIcon.png").exists()
    assert not (root / "Health & Vitals_logo.png").exists()
    assert not (root / "AppIcon_sidemenu.png").exists()
    assert (root / "icon_bell.png").is_file()
    package_icon = Path(health_vitals.__file__).resolve().parent / "assets" / "history_glucose.png"
    assert package_icon.is_file() is False
    assert root.name == "assets"


def test_posted_bp_and_glucose_zones():
    assert bp_zone(70, 50) == "Low blood pressure"
    assert bp_zone(100, 70) == "Normal blood pressure"
    assert bp_zone(119, 85) == "Pre - high blood pressure"
    assert bp_zone(150, 70) == "High blood pressure"
    assert bp_zone(100, 95) == "High blood pressure"
    assert mean_arterial_pressure(119, 85) == 96
    assert mean_arterial_pressure(120, 80) == 93
    assert glucose_band(69, True) == "LOW"
    assert glucose_band(75, True) == "BELOW TARGET"
    assert glucose_band(149, True) == "HIGH"
    assert glucose_band(160, False) == "TARGET"
    assert glucose_band(240, False) == "VERY HIGH"
    assert glucose_columns("Before meal") == ("before",)
    assert glucose_columns("After meal") == ("after",)
    assert glucose_columns("") == ("before", "after")


def test_home_card_shows_shipped_icon():
    card = VitalCard("glucose", VITAL_CONFIGS["glucose"])
    pixmap = card.icon_label.pixmap()
    assert pixmap is not None
    assert pixmap.isNull() is False
    card.deleteLater()


def test_reading_details_shows_meal_scale_and_pressure(mock_db):
    moment = datetime.now(timezone.utc).replace(microsecond=0)
    glucose_id = mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=moment,
            reading_type="glucose",
            val1=149,
            unit="mg/dL",
            tag="Before meal",
            note="Finger",
            device_source="Contour Next GEN",
        )
    )
    newer = mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=moment + timedelta(minutes=30),
            reading_type="glucose",
            val1=160,
            unit="mg/dL",
            tag="After meal",
            device_source="Contour Next GEN",
        )
    )
    mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=moment - timedelta(hours=1),
            reading_type="blood_pressure",
            val1=119,
            val2=85,
            val3=70,
            unit="mmHg",
            device_source="Omron BP7350",
        )
    )
    mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=moment,
            reading_type="blood_pressure",
            val1=127,
            val2=72,
            val3=68,
            unit="mmHg",
            device_source="Omron BP7350",
        )
    )
    shown = mock_db.get_all_readings(1, filter_type="glucose")
    dialog = ReadingDetailsDialog(mock_db, shown, 0)
    dialog.show()
    assert dialog.windowTitle() == "Details"
    assert dialog.findChild(QLabel, "ReadingValue").text() == "160"
    dialog.older_btn.click()
    assert dialog.findChild(QLabel, "ReadingValue").text() == "149"
    assert dialog.findChild(QLabel, "MealsValue").text() == "Before meal"
    assert dialog.findChild(QLabel, "MealsValue").isVisible()
    assert dialog.findChild(QLabel, "ReadingStatus").text() == "HIGH"
    assert dialog.findChild(QLabel, "SourceValue").text() == "Contour Next GEN"
    assert dialog.findChild(QLabel, "NoteValue").text() == "Finger"
    assert newer != glucose_id
    assert mock_db.get_reading(glucose_id).tag == "Before meal"
    dialog.glucose_chart.resize(700, 560)
    dialog.glucose_chart.repaint()
    marked = dialog.glucose_chart.placed_markers()
    assert [int(item["value"]) for item in marked] == [149]
    assert marked[0]["column"] == "before"
    assert marked[0]["band"] == "HIGH"
    assert marked[0]["current"] is True
    dialog.newer_btn.click()
    assert dialog.findChild(QLabel, "ReadingValue").text() == "160"
    assert dialog.findChild(QLabel, "ReadingStatus").text() == "TARGET"
    dialog.glucose_chart.repaint()
    newer_marks = dialog.glucose_chart.placed_markers()
    assert [int(item["value"]) for item in newer_marks] == [160]
    assert newer_marks[0]["column"] == "after"
    assert newer_marks[0]["band"] == "TARGET"
    assert newer_marks[0]["current"] is True

    pressure = ReadingDetailsDialog(mock_db, mock_db.get_all_readings(1, filter_type="blood_pressure"), 0)
    pressure.show()
    assert pressure.findChild(QLabel, "ReadingValue").text() == "127/72"
    pressure.bp_chart.resize(520, 480)
    pressure.bp_chart.repaint()
    opened = pressure.bp_chart.placed_markers()
    assert [(item["systolic"], item["diastolic"]) for item in opened] == [(127, 72)]
    assert opened[0]["current"] is True
    pressure.older_btn.click()
    assert pressure.findChild(QLabel, "ReadingValue").text() == "119/85"
    assert pressure.findChild(QLabel, "ReadingStatus").text() == "Pre - high blood pressure"
    assert pressure.findChild(QLabel, "SystolicValue").text() == "119"
    assert pressure.findChild(QLabel, "DiastolicValue").text() == "85"
    assert pressure.findChild(QLabel, "PulseValue").text() == "70 bpm"
    assert pressure.findChild(QLabel, "MapValue").text() == "96 mmHg"
    assert pressure.findChild(QLabel, "PulsePressureValue").text() == "34 mmHg"
    assert pressure.findChild(QLabel, "PulsePressureValue").isVisible()
    assert pressure.findChild(QLabel, "IrregularPulseValue").text() == "Not detected"
    assert "Pulse 70" in pressure.findChild(QLabel, "ReadingUnits").text()
    assert pressure.findChild(QLabel, "MealsValue").isVisible() is False
    pressure.bp_chart.resize(520, 480)
    pressure.bp_chart.repaint()
    points = pressure.bp_chart.placed_markers()
    assert [(item["systolic"], item["diastolic"]) for item in points] == [(119, 85)]
    assert points[0]["zone"] == "Pre - high blood pressure"
    assert points[0]["current"] is True
    assert pressure.bp_chart.plot_rect().contains(points[0]["x"], points[0]["y"])
    pressure.close()
    dialog.close()


def _widget_bottom(dialog, widget) -> int:
    return widget.mapTo(dialog, widget.rect().bottomLeft()).y()


def test_details_page_fits_without_a_scrollbar_and_expands(mock_db):
    moment = datetime.now(timezone.utc).replace(microsecond=0)
    mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=moment,
            reading_type="blood_pressure",
            val1=119,
            val2=85,
            val3=70,
            unit="mmHg",
            device_source="Omron BP7350",
        )
    )
    dialog = ReadingDetailsDialog(mock_db, mock_db.get_all_readings(1, filter_type="blood_pressure"), 0)
    dialog.show()
    QApplication.processEvents()
    flags = dialog.windowFlags()
    assert (flags & Qt.WindowType.WindowType_Mask) == Qt.WindowType.Window
    assert flags & Qt.WindowType.WindowMaximizeButtonHint
    assert flags & Qt.WindowType.WindowCloseButtonHint
    assert dialog.findChild(QScrollArea) is None
    assert [
        bar
        for bar in dialog.findChildren(QScrollBar)
        if bar.isVisible() and bar.orientation() == Qt.Orientation.Vertical
    ] == []
    expand = dialog.findChild(QPushButton, "DetailsExpand")
    assert expand is not None
    assert expand.text() == "Expand"
    screen = dialog.screen()
    assert screen is not None
    area = screen.availableGeometry()
    assert dialog.width() <= area.width()
    assert dialog.height() <= area.height()
    close = next(button for button in dialog.findChildren(QPushButton) if button.text() == "Close")
    assert close.isVisible()
    assert _widget_bottom(dialog, close) <= dialog.height()
    assert dialog.bp_chart.isVisible()
    assert _widget_bottom(dialog, dialog.bp_chart) <= _widget_bottom(dialog, close)
    assert dialog.findChild(QLabel, "SystolicValue").isVisible()
    expand.click()
    QApplication.processEvents()
    assert dialog.isMaximized()
    assert expand.text() == "Restore"
    assert dialog.findChild(QScrollArea) is None
    expand.click()
    QApplication.processEvents()
    assert dialog.isMaximized() is False
    assert expand.text() == "Expand"
    dialog._begin_edit()
    QApplication.processEvents()
    assert dialog.bp_chart.isVisible() is False
    assert dialog.bp_stats.isVisible() is False
    assert _widget_bottom(dialog, close) <= dialog.height()
    dialog._cancel_edit()
    assert dialog.bp_chart.isVisible()
    assert dialog.bp_stats.isVisible()
    dialog.close()


def test_details_edit_updates_the_same_row(mock_db):
    moment = datetime.now(timezone.utc).replace(microsecond=0)
    meter_id = mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=moment,
            reading_type="glucose",
            val1=149,
            unit="mg/dL",
            tag="Before meal",
            device_source="Contour Next GEN",
        )
    )
    manual_id = mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=moment + timedelta(minutes=5),
            reading_type="glucose",
            val1=100,
            unit="mg/dL",
            tag="Random",
            note="",
            device_source="Manual",
        )
    )
    meter = ReadingDetailsDialog(mock_db, mock_db.get_all_readings(1, filter_type="glucose"), 1)
    meter._begin_edit()
    meter.edit_primary.setValue(88)
    meter.edit_tag.setCurrentText("After meal")
    meter.edit_note.setText("checked")
    meter._save_edit()
    stored = mock_db.get_reading(meter_id)
    assert stored is not None
    assert stored.val1 == 149
    assert stored.tag == "After meal"
    assert stored.note == "checked"
    assert meter.findChild(QLabel, "ReadingStatus").text() == "TARGET"
    assert len(mock_db.get_all_readings(1, filter_type="glucose")) == 2

    manual_rows = [row for row in mock_db.get_all_readings(1, filter_type="glucose") if row.id == manual_id]
    manual = ReadingDetailsDialog(mock_db, manual_rows, 0)
    manual._begin_edit()
    manual.edit_primary.setValue(110)
    manual.edit_note.setText("edited")
    manual._save_edit()
    saved = mock_db.get_reading(manual_id)
    assert saved is not None
    assert saved.val1 == 110
    assert saved.note == "edited"
    assert len(mock_db.get_all_readings(1, filter_type="glucose")) == 2
    manual._delete_current()
    assert mock_db.get_reading(manual_id) is None
    assert len(mock_db.get_all_readings(1, filter_type="glucose")) == 1
    meter.close()
    manual.close()


def test_history_row_icon_opens_details(mock_db, monkeypatch):
    moment = datetime.now(timezone.utc).replace(microsecond=0)
    mock_db.add_reading(
        Reading(
            id=None,
            profile_id=1,
            timestamp=moment,
            reading_type="glucose",
            val1=149,
            unit="mg/dL",
            tag="Before meal",
            device_source="Contour Next GEN",
        )
    )
    view = HistoryView(mock_db, 1)
    view.refresh()
    icon = view.table.item(0, 1).icon()
    assert icon.isNull() is False
    labels = [button.text() for button in view.table.cellWidget(0, 7).findChildren(QPushButton)]
    assert "Details" in labels
    seen = {}

    def fake_exec(self):
        seen["title"] = self.windowTitle()
        seen["value"] = self.findChild(QLabel, "ReadingValue").text()
        seen["meals"] = self.findChild(QLabel, "MealsValue").text()
        return 0

    monkeypatch.setattr(ReadingDetailsDialog, "exec", fake_exec)
    view._open_details(0)
    assert seen["title"] == "Details"
    assert seen["value"] == "149"
    assert seen["meals"] == "Before meal"
    view.close()


def test_device_details_shows_icon_and_saved_fields():
    dialog = DeviceDetailsDialog(
        {
            "name": "Contour Next GEN",
            "model": "7383 / 7902H",
            "serial_number": "SN-000001",
            "category": "Blood Glucose Meter",
            "mac_address": "02:00:00:00:00:02",
            "connection_type": "Bluetooth LE",
            "hardware_details": "firmware 0400",
            "paired_at": "2026-10-11 20:00:00",
            "last_synced": "2026-10-11 20:15:00",
        }
    )
    dialog.show()
    assert dialog.windowTitle() == "Device Details"
    assert dialog.findChild(QLabel, "DeviceDetailsTitle").text() == "Device Details"
    pixmap = dialog.findChild(QLabel, "DeviceIcon").pixmap()
    assert pixmap is not None
    assert pixmap.isNull() is False
    data = dialog.get_data()
    assert data["serial_number"] == "SN-000001"
    assert data["model"] == "7383 / 7902H"
    assert data["mac_address"] == "02:00:00:00:00:02"
    assert "Last synced" in dialog.findChild(QLabel, "DeviceStatus").text()
    dialog.close()


def test_vital_card_update():
    """Verify VitalCard updates values, labels, and badges properly."""
    parent = QWidget()
    cfg = VITAL_CONFIGS["blood_pressure"]
    card = VitalCard("blood_pressure", config=cfg, parent=parent)
    now = datetime.now(timezone.utc)
    r = Reading(
        id=1, profile_id=1, timestamp=now, reading_type="blood_pressure",
        val1=118, val2=78, val3=68, unit="mmHg"
    )
    card.update_reading(r)
    assert "118/78" in card.val_label.text()
