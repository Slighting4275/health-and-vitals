import json
from datetime import datetime, timezone
from typing import Any

from PySide6.QtCore import QDateTime, Qt, QUrl
from PySide6.QtGui import QDesktopServices, QPixmap
from PySide6.QtWidgets import (
    QComboBox,
    QDateTimeEdit,
    QDialog,
    QDialogButtonBox,
    QDoubleSpinBox,
    QFileDialog,
    QFormLayout,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMessageBox,
    QPushButton,
    QSpinBox,
    QTextEdit,
    QVBoxLayout,
    QWidget,
)

from ..assets_path import assets_dir, device_icon_file
from ..google_health_sync import GoogleHealthConfig
from ..models import VITAL_CONFIGS, Reading
from ..vitals import compute_bmi, tags_for_vital


class AddReadingDialog(QDialog):
    def __init__(self, profile_id: int, initial_type: str = "blood_pressure", parent: QWidget | None = None):
        super().__init__(parent)
        self.profile_id = profile_id
        self.setWindowTitle("Log Health Measurement - Health & Vitals")
        self.setMinimumWidth(420)
        self.setStyleSheet("""
            QDialog {
                background-color: #1E222B;
                color: #ECEFF1;
            }
            QLabel {
                color: #ECEFF1;
                font-size: 13px;
            }
            QComboBox, QSpinBox, QDoubleSpinBox, QDateTimeEdit, QLineEdit {
                background-color: #272C36;
                color: #FFFFFF;
                border: 1px solid #3A4252;
                border-radius: 6px;
                padding: 6px 10px;
                font-size: 13px;
            }
            QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QDateTimeEdit:focus, QLineEdit:focus {
                border: 1px solid #009688;
            }
            QPushButton {
                background-color: #009688;
                color: white;
                border: none;
                border-radius: 6px;
                padding: 8px 16px;
                font-weight: bold;
            }
            QPushButton:hover {
                background-color: #00796B;
            }
        """)

        layout = QVBoxLayout(self)
        layout.setSpacing(16)

        # Header with icon
        header_layout = QHBoxLayout()
        self.icon_label = QLabel()
        self.title_label = QLabel("Record Health Reading")
        self.title_label.setStyleSheet("font-size: 16px; font-weight: bold; color: #FFFFFF;")
        header_layout.addWidget(self.icon_label)
        header_layout.addWidget(self.title_label)
        header_layout.addStretch()
        layout.addLayout(header_layout)

        # Form
        self.form = QFormLayout()
        self.form.setLabelAlignment(Qt.AlignmentFlag.AlignRight)
        self.form.setSpacing(12)

        # Measurement Type
        self.type_combo = QComboBox()
        for k, v in VITAL_CONFIGS.items():
            self.type_combo.addItem(v["title"], k)
        self.type_combo.setCurrentIndex(list(VITAL_CONFIGS.keys()).index(initial_type))
        self.type_combo.currentIndexChanged.connect(self._on_type_changed)
        self.form.addRow("Vital Type:", self.type_combo)

        # Timestamp
        self.time_edit = QDateTimeEdit(QDateTime.currentDateTime())
        self.time_edit.setCalendarPopup(True)
        self.time_edit.setDisplayFormat("yyyy-MM-dd HH:mm")
        self.form.addRow("Date & Time:", self.time_edit)

        # Dynamic measurement fields container
        self.fields_container = QWidget()
        self.fields_layout = QFormLayout(self.fields_container)
        self.fields_layout.setContentsMargins(0, 0, 0, 0)
        self.fields_layout.setSpacing(12)
        self.form.addRow(self.fields_container)

        # Tag & Notes
        self.tag_combo = QComboBox()
        self.tag_combo.setEditable(True)
        self.form.addRow("Context / Tag:", self.tag_combo)

        self.note_edit = QLineEdit()
        self.note_edit.setPlaceholderText("Optional observation or symptoms...")
        self.form.addRow("Notes:", self.note_edit)

        self.source_edit = QLineEdit("Manual Entry")
        self.form.addRow("Device Source:", self.source_edit)

        layout.addLayout(self.form)

        # Buttons
        self.button_box = QDialogButtonBox(
            QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel
        )
        self.button_box.accepted.connect(self.accept)
        self.button_box.rejected.connect(self.reject)
        layout.addWidget(self.button_box)

        self._on_type_changed()

    def _on_type_changed(self):
        self.generic_spin = None
        self.sleep_hours = None
        self.sleep_minutes = None
        # Clear existing dynamic fields
        while self.fields_layout.count() > 0:
            item = self.fields_layout.takeAt(0)
            if item is not None:
                w = item.widget()
                if w is not None:
                    w.deleteLater()

        curr_type = self.type_combo.currentData()
        cfg = VITAL_CONFIGS.get(curr_type, {})

        # Update header icon
        icon_path = assets_dir() / cfg.get("icon", "icon_health.png")
        if icon_path.is_file():
            pix = QPixmap(str(icon_path)).scaled(
                28, 28, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation
            )
            self.icon_label.setPixmap(pix)

        self.tag_combo.clear()

        if curr_type == "blood_pressure":
            self.sys_spin = QSpinBox()
            self.sys_spin.setRange(40, 260)
            self.sys_spin.setValue(120)
            self.sys_spin.setSuffix(" mmHg")
            self.fields_layout.addRow("Systolic (Upper):", self.sys_spin)

            self.dia_spin = QSpinBox()
            self.dia_spin.setRange(30, 180)
            self.dia_spin.setValue(80)
            self.dia_spin.setSuffix(" mmHg")
            self.fields_layout.addRow("Diastolic (Lower):", self.dia_spin)

            self.pulse_spin = QSpinBox()
            self.pulse_spin.setRange(30, 220)
            self.pulse_spin.setValue(72)
            self.pulse_spin.setSuffix(" bpm")
            self.fields_layout.addRow("Pulse Rate:", self.pulse_spin)

        elif curr_type == "glucose":
            self.glucose_spin = QDoubleSpinBox()
            self.glucose_spin.setRange(10.0, 600.0)
            self.glucose_spin.setValue(95.0)
            self.glucose_spin.setDecimals(1)
            self.glucose_spin.setSuffix(" mg/dL")
            self.fields_layout.addRow("Blood Glucose:", self.glucose_spin)

        elif curr_type == "oxygen":
            self.spo2_spin = QSpinBox()
            self.spo2_spin.setRange(60, 100)
            self.spo2_spin.setValue(98)
            self.spo2_spin.setSuffix(" %")
            self.fields_layout.addRow("SpO2 Level:", self.spo2_spin)

            self.ox_pulse_spin = QSpinBox()
            self.ox_pulse_spin.setRange(30, 220)
            self.ox_pulse_spin.setValue(72)
            self.ox_pulse_spin.setSuffix(" bpm")
            self.fields_layout.addRow("Pulse:", self.ox_pulse_spin)

        elif curr_type == "weight":
            self.weight_spin = QDoubleSpinBox()
            self.weight_spin.setRange(10.0, 350.0)
            self.weight_spin.setValue(75.0)
            self.weight_spin.setDecimals(1)
            self.weight_spin.setSuffix(" kg")
            self.fields_layout.addRow("Weight:", self.weight_spin)

            self.height_spin = QDoubleSpinBox()
            self.height_spin.setRange(50.0, 250.0)
            self.height_spin.setValue(178.0)
            self.height_spin.setDecimals(1)
            self.height_spin.setSuffix(" cm")
            self.fields_layout.addRow("Height (for BMI):", self.height_spin)

        elif curr_type == "heart_rate":
            self.hr_spin = QSpinBox()
            self.hr_spin.setRange(30, 240)
            self.hr_spin.setValue(70)
            self.hr_spin.setSuffix(" bpm")
            self.fields_layout.addRow("Heart Rate:", self.hr_spin)

        elif curr_type == "temperature":
            self.temp_spin = QDoubleSpinBox()
            self.temp_spin.setRange(32.0, 43.0)
            self.temp_spin.setValue(36.6)
            self.temp_spin.setDecimals(1)
            self.temp_spin.setSuffix(" °C")
            self.fields_layout.addRow("Body Temperature:", self.temp_spin)

        elif curr_type == "activity":
            self.steps_spin = QSpinBox()
            self.steps_spin.setRange(0, 100000)
            self.steps_spin.setValue(8500)
            self.steps_spin.setSuffix(" steps")
            self.fields_layout.addRow("Steps:", self.steps_spin)

        elif cfg.get("entry") == "sleep":
            self.sleep_hours = QSpinBox()
            self.sleep_hours.setRange(0, 16)
            self.sleep_hours.setValue(7)
            self.sleep_hours.setSuffix(" h")
            self.fields_layout.addRow("Hours:", self.sleep_hours)
            self.sleep_minutes = QSpinBox()
            self.sleep_minutes.setRange(0, 59)
            self.sleep_minutes.setValue(30)
            self.sleep_minutes.setSuffix(" min")
            self.fields_layout.addRow("Minutes:", self.sleep_minutes)

        elif cfg.get("entry") == "number":
            self.generic_spin = QDoubleSpinBox()
            self.generic_spin.setRange(float(cfg.get("min", 0)), float(cfg.get("max", 100000)))
            self.generic_spin.setDecimals(int(cfg.get("decimals", 0)))
            self.generic_spin.setValue(float(cfg.get("default", 0)))
            suffix = f" {cfg['unit']}" if cfg.get("unit") else ""
            self.generic_spin.setSuffix(suffix)
            self.fields_layout.addRow(f"{cfg['title']}:", self.generic_spin)

        self.tag_combo.addItems(tags_for_vital(curr_type))

    def get_reading(self) -> Reading:
        curr_type = self.type_combo.currentData()
        qdt = self.time_edit.dateTime()
        raw_dt = qdt.toPython()
        py_dt: datetime = raw_dt if isinstance(raw_dt, datetime) else datetime.now(timezone.utc).astimezone()

        val1 = 0.0
        val2 = None
        val3 = None
        unit = VITAL_CONFIGS[curr_type]["unit"]

        if curr_type == "blood_pressure":
            val1 = float(self.sys_spin.value())
            val2 = float(self.dia_spin.value())
            val3 = float(self.pulse_spin.value())
        elif curr_type == "glucose":
            val1 = float(self.glucose_spin.value())
        elif curr_type == "oxygen":
            val1 = float(self.spo2_spin.value())
            val2 = float(self.ox_pulse_spin.value())
        elif curr_type == "weight":
            val1 = float(self.weight_spin.value())
            val2 = compute_bmi(val1, float(self.height_spin.value()))
        elif curr_type == "heart_rate":
            val1 = float(self.hr_spin.value())
        elif curr_type == "temperature":
            val1 = float(self.temp_spin.value())
        elif curr_type == "activity":
            val1 = float(self.steps_spin.value())
        elif curr_type == "sleep" and self.sleep_hours is not None and self.sleep_minutes is not None:
            val1 = float(self.sleep_hours.value() * 60 + self.sleep_minutes.value())
        elif curr_type == "note":
            val1 = 0.0
        elif self.generic_spin is not None:
            val1 = float(self.generic_spin.value())

        return Reading(
            id=None,
            profile_id=self.profile_id,
            timestamp=py_dt,
            reading_type=curr_type,
            val1=val1,
            val2=val2,
            val3=val3,
            unit=unit,
            tag=self.tag_combo.currentText(),
            note=self.note_edit.text(),
            device_source=self.source_edit.text() or "Manual",
        )


class AddProfileDialog(QDialog):
    def __init__(self, parent: QWidget | None = None):
        super().__init__(parent)
        self.setWindowTitle("New User Profile - Health & Vitals")
        self.setMinimumWidth(380)
        self.setStyleSheet("""
            QDialog { background-color: #1E222B; color: #ECEFF1; }
            QLabel { color: #ECEFF1; font-size: 13px; }
            QLineEdit, QComboBox, QDoubleSpinBox {
                background-color: #272C36; color: #FFFFFF;
                border: 1px solid #3A4252; border-radius: 6px; padding: 6px 10px;
            }
            QPushButton {
                background-color: #009688; color: white; border: none;
                border-radius: 6px; padding: 8px 16px; font-weight: bold;
            }
        """)

        layout = QVBoxLayout(self)
        form = QFormLayout()

        self.name_edit = QLineEdit()
        self.name_edit.setPlaceholderText("e.g. John Doe")
        form.addRow("Full Name:", self.name_edit)

        self.gender_combo = QComboBox()
        self.gender_combo.addItems(["Male", "Female", "Other", "Not specified"])
        form.addRow("Gender:", self.gender_combo)

        self.birth_edit = QLineEdit("1990-01-01")
        form.addRow("Birth Date (YYYY-MM-DD):", self.birth_edit)

        self.height_spin = QDoubleSpinBox()
        self.height_spin.setRange(50.0, 250.0)
        self.height_spin.setValue(175.0)
        self.height_spin.setSuffix(" cm")
        form.addRow("Height:", self.height_spin)

        layout.addLayout(form)

        button_box = QDialogButtonBox(QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel)
        button_box.accepted.connect(self._validate_and_accept)
        button_box.rejected.connect(self.reject)
        layout.addWidget(button_box)

    def _validate_and_accept(self):
        if not self.name_edit.text().strip():
            QMessageBox.warning(self, "Invalid Name", "Please enter a profile name.")
            return
        self.accept()

    def get_data(self):
        return {
            "name": self.name_edit.text().strip(),
            "gender": self.gender_combo.currentText(),
            "birth_date": self.birth_edit.text().strip(),
            "height_cm": self.height_spin.value(),
        }


class AddDeviceDialog(QDialog):
    def __init__(self, discovered_devices: list[dict] | None = None, parent: QWidget | None = None):
        super().__init__(parent)
        self.discovered_devices = discovered_devices or []
        self.setWindowTitle("Add Medical Device - Health & Vitals")
        self.setMinimumWidth(440)
        self.setStyleSheet("""
            QDialog { background-color: #1E222B; color: #ECEFF1; }
            QLabel { color: #ECEFF1; font-size: 13px; }
            QLineEdit, QComboBox {
                background-color: #272C36; color: #FFFFFF;
                border: 1px solid #3A4252; border-radius: 6px; padding: 6px 10px; font-size: 13px;
            }
            QPushButton {
                background-color: #009688; color: white; border: none;
                border-radius: 6px; padding: 8px 16px; font-weight: bold;
            }
        """)

        from ..bluetooth_sync import healthvitals_CATALOG

        layout = QVBoxLayout(self)
        layout.setSpacing(14)

        header = QLabel("Pair & Add Medical Device")
        header.setStyleSheet("font-size: 16px; font-weight: bold; color: #FFFFFF;")
        layout.addWidget(header)

        form = QFormLayout()
        form.setSpacing(10)

        # Source type selector
        self.source_combo = QComboBox()
        self.source_combo.addItem("Device Catalog Presets", "catalog")
        if self.discovered_devices:
            self.source_combo.addItem(f"Nearby Discovered Devices ({len(self.discovered_devices)} found)", "discovered")
        self.source_combo.addItem("Custom Device Entry", "custom")
        self.source_combo.currentIndexChanged.connect(self._on_source_changed)
        form.addRow("Mode:", self.source_combo)

        # Catalog Selector
        self.catalog_combo = QComboBox()
        for dev in healthvitals_CATALOG:
            self.catalog_combo.addItem(f"{dev['brand']} — {dev['model']} ({dev['category']})", dev)
        self.catalog_combo.currentIndexChanged.connect(self._on_catalog_selected)
        form.addRow("Model Preset:", self.catalog_combo)

        # Discovered Selector
        self.discovered_combo = QComboBox()
        for d in self.discovered_devices:
            self.discovered_combo.addItem(f"{d['name']} ({d['mac']})", d)
        self.discovered_combo.currentIndexChanged.connect(self._on_discovered_selected)
        form.addRow("Discovered Device:", self.discovered_combo)
        self.discovered_combo.hide()

        # Editable fields
        self.name_edit = QLineEdit()
        form.addRow("Device Name / Nickname:", self.name_edit)

        self.model_edit = QLineEdit()
        form.addRow("Model Code:", self.model_edit)

        self.mac_edit = QLineEdit()
        self.mac_edit.setPlaceholderText("XX:XX:XX:XX:XX:XX")
        form.addRow("MAC Address:", self.mac_edit)

        self.category_combo = QComboBox()
        self.category_combo.addItems(
            [
                "Blood Pressure Monitor",
                "Blood Glucose Meter",
                "Pulse Oximeter",
                "Smart Weight Scale",
                "Thermometer",
                "Fitness & Heart Tracker",
                "Generic Medical Device",
            ]
        )
        form.addRow("Device Category:", self.category_combo)

        self.conn_type_combo = QComboBox()
        self.conn_type_combo.addItems(["Bluetooth LE", "Bluetooth Classic", "USB / Serial Direct"])
        form.addRow("Connection Type:", self.conn_type_combo)

        self.serial_edit = QLineEdit()
        self.serial_edit.setPlaceholderText("e.g. 1234567")
        form.addRow("Serial Number:", self.serial_edit)

        self.details_edit = QTextEdit()
        self.details_edit.setFixedHeight(75)
        self.details_edit.setPlaceholderText("Units, FCC ID, Manufacturer Support info...")
        form.addRow("Hardware Details & Specs:", self.details_edit)

        layout.addLayout(form)

        button_box = QDialogButtonBox(QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel)
        button_box.accepted.connect(self._validate_and_accept)
        button_box.rejected.connect(self.reject)
        layout.addWidget(button_box)

        self._on_catalog_selected()

    def _on_source_changed(self):
        mode = self.source_combo.currentData()
        if mode == "catalog":
            self.catalog_combo.show()
            self.discovered_combo.hide()
            self._on_catalog_selected()
        elif mode == "discovered":
            self.catalog_combo.hide()
            self.discovered_combo.show()
            self._on_discovered_selected()
        else:
            self.catalog_combo.hide()
            self.discovered_combo.hide()

    def _on_catalog_selected(self):
        dev = self.catalog_combo.currentData()
        if dev:
            self.name_edit.setText(dev["model"])
            self.model_edit.setText(dev.get("catalog_number") or dev["model"])
            idx = self.category_combo.findText(dev["category"])
            if idx >= 0:
                self.category_combo.setCurrentIndex(idx)
            self.serial_edit.setText(dev.get("serial_number", ""))
            self.details_edit.setPlainText(dev.get("hardware_details", ""))

    def _on_discovered_selected(self):
        d = self.discovered_combo.currentData()
        if d:
            self.name_edit.setText(d["name"])
            self.model_edit.setText(d["name"])
            self.mac_edit.setText(d["mac"])
            idx = self.category_combo.findText(d["kind"])
            if idx >= 0:
                self.category_combo.setCurrentIndex(idx)
            self.serial_edit.clear()
            self.details_edit.clear()

    def _validate_and_accept(self):
        if not self.name_edit.text().strip():
            QMessageBox.warning(self, "Missing Name", "Please enter a device name.")
            return
        self.accept()

    def get_data(self):
        return {
            "name": self.name_edit.text().strip(),
            "model": self.model_edit.text().strip(),
            "mac_address": self.mac_edit.text().strip(),
            "category": self.category_combo.currentText(),
            "connection_type": self.conn_type_combo.currentText(),
            "serial_number": self.serial_edit.text().strip(),
            "hardware_details": self.details_edit.toPlainText().strip(),
        }


class DeviceDetailsDialog(QDialog):
    """View and edit Hardware Details & Identification for a medical device."""

    def __init__(self, device: dict[str, Any], parent: QWidget | None = None):
        super().__init__(parent)
        self.device = device
        self.setWindowTitle("Device Details")
        self.setMinimumWidth(520)
        self.setStyleSheet("""
            QDialog { background-color: #1E222B; color: #ECEFF1; }
            QLabel { color: #ECEFF1; font-size: 13px; }
            QLineEdit, QComboBox, QTextEdit {
                background-color: #272C36; color: #FFFFFF;
                border: 1px solid #3A4252; border-radius: 6px; padding: 6px 10px; font-size: 13px;
            }
            QPushButton {
                background-color: #009688; color: white; border: none;
                border-radius: 6px; padding: 8px 16px; font-weight: bold;
            }
            QPushButton:hover { background-color: #00796B; }
        """)

        layout = QVBoxLayout(self)
        layout.setSpacing(14)

        header_row = QHBoxLayout()
        self.icon_label = QLabel()
        self.icon_label.setObjectName("DeviceIcon")
        icon_path = assets_dir() / device_icon_file(str(device.get("category") or ""))
        if icon_path.is_file():
            pix = QPixmap(str(icon_path)).scaled(
                72, 72, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation
            )
            self.icon_label.setPixmap(pix)
        header_row.addWidget(self.icon_label)
        titles = QVBoxLayout()
        header = QLabel("Device Details")
        header.setObjectName("DeviceDetailsTitle")
        header.setStyleSheet("font-size: 18px; font-weight: bold; color: #FFFFFF;")
        titles.addWidget(header)
        name_line = QLabel(str(device.get("name") or ""))
        name_line.setStyleSheet("font-size: 14px; color: #B0BEC5;")
        titles.addWidget(name_line)
        header_row.addLayout(titles)
        header_row.addStretch()
        layout.addLayout(header_row)

        form = QFormLayout()
        form.setSpacing(10)

        self.name_edit = QLineEdit(device.get("name", ""))
        form.addRow("Device name:", self.name_edit)

        self.model_edit = QLineEdit(device.get("model", ""))
        form.addRow("Model:", self.model_edit)

        self.serial_edit = QLineEdit(device.get("serial_number", ""))
        form.addRow("Serial number:", self.serial_edit)

        self.category_combo = QComboBox()
        self.category_combo.addItems([
            "Blood Pressure Monitor",
            "Blood Glucose Meter",
            "Pulse Oximeter",
            "Smart Weight Scale",
            "Thermometer",
            "Fitness & Heart Tracker",
            "Generic Medical Device",
        ])
        cat_idx = self.category_combo.findText(device.get("category", ""))
        if cat_idx >= 0:
            self.category_combo.setCurrentIndex(cat_idx)
        form.addRow("Category:", self.category_combo)

        self.mac_edit = QLineEdit(device.get("mac_address", ""))
        form.addRow("Bluetooth:", self.mac_edit)

        self.conn_type_combo = QComboBox()
        self.conn_type_combo.addItems(["Bluetooth LE", "Bluetooth Classic", "USB / Serial Direct"])
        conn_idx = self.conn_type_combo.findText(device.get("connection_type", "Bluetooth LE"))
        if conn_idx >= 0:
            self.conn_type_combo.setCurrentIndex(conn_idx)
        form.addRow("Connection:", self.conn_type_combo)

        self.details_edit = QTextEdit()
        self.details_edit.setFixedHeight(110)
        self.details_edit.setPlainText(device.get("hardware_details", ""))
        form.addRow("Hardware:", self.details_edit)

        paired_str = str(device.get("paired_at", "Unknown"))[:19]
        last_sync = str(device.get("last_synced", "Never"))[:19] if device.get("last_synced") else "Never"

        status_lbl = QLabel(f"Paired {paired_str}  |  Last synced {last_sync}")
        status_lbl.setObjectName("DeviceStatus")
        status_lbl.setStyleSheet("color: #90A4AE; font-size: 12px; margin-top: 4px;")
        form.addRow("Status:", status_lbl)

        layout.addLayout(form)

        button_box = QDialogButtonBox(QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel)
        button_box.accepted.connect(self._validate_and_accept)
        button_box.rejected.connect(self.reject)
        layout.addWidget(button_box)

    def _validate_and_accept(self):
        if not self.name_edit.text().strip():
            QMessageBox.warning(self, "Missing Name", "Please enter a device name.")
            return
        self.accept()

    def get_data(self) -> dict[str, str]:
        return {
            "name": self.name_edit.text().strip(),
            "model": self.model_edit.text().strip(),
            "serial_number": self.serial_edit.text().strip(),
            "category": self.category_combo.currentText(),
            "mac_address": self.mac_edit.text().strip(),
            "connection_type": self.conn_type_combo.currentText(),
            "hardware_details": self.details_edit.toPlainText().strip(),
        }


class GoogleHealthConfigDialog(QDialog):
    """Configuration dialog for Google Cloud OAuth 2.0 Client credentials."""

    def __init__(self, config: GoogleHealthConfig, parent: QWidget | None = None):
        super().__init__(parent)
        self.config = config
        self.setWindowTitle("Google Health API Configuration")
        self.setMinimumWidth(560)
        self.setStyleSheet("""
            QDialog {
                background-color: #1E222B;
                color: #ECEFF1;
            }
            QLabel {
                color: #ECEFF1;
                font-size: 13px;
            }
            QLineEdit {
                background-color: #272C36;
                color: #FFFFFF;
                border: 1px solid #3A4252;
                border-radius: 6px;
                padding: 7px 10px;
                font-size: 13px;
            }
            QLineEdit:focus {
                border: 1px solid #009688;
            }
            QPushButton {
                background-color: #009688;
                color: white;
                border: none;
                border-radius: 6px;
                padding: 8px 16px;
                font-weight: bold;
            }
            QPushButton:hover {
                background-color: #00796B;
            }
        """)

        layout = QVBoxLayout(self)
        layout.setSpacing(14)

        title = QLabel("Google Fit / Health Cloud API Credentials")
        title.setStyleSheet("font-size: 16px; font-weight: bold; color: #FFFFFF;")
        layout.addWidget(title)

        info = QLabel(
            "To auto-sync blood pressure measurements with your Google Account, "
            "provide your Google Cloud OAuth 2.0 Desktop Client credentials:<br><br>"
            "<b>Setup Instructions (1 minute):</b><br>"
            "1. Open <a href='https://console.cloud.google.com/' style='color:#0288D1;'>Google Cloud Console</a>.<br>"
            "2. Enable the <b>Fitness API</b> in APIs & Services.<br>"
            "3. Create Credentials -> <b>OAuth client ID</b> -> Application type: <b>Desktop App</b>.<br>"
            "4. Copy your Client ID and Client Secret below, or import the downloaded JSON."
        )
        info.setOpenExternalLinks(True)
        info.setStyleSheet("color: #B0BEC5; font-size: 12px; line-height: 1.4;")
        layout.addWidget(info)

        form = QFormLayout()
        form.setSpacing(10)

        self.client_id_edit = QLineEdit(self.config.client_id)
        self.client_id_edit.setPlaceholderText("e.g. 123456789-abc.apps.googleusercontent.com")
        form.addRow("Client ID:", self.client_id_edit)

        self.client_secret_edit = QLineEdit(self.config.client_secret)
        self.client_secret_edit.setPlaceholderText("e.g. GOCSPX-...")
        self.client_secret_edit.setEchoMode(QLineEdit.EchoMode.PasswordEchoOnEdit)
        form.addRow("Client Secret:", self.client_secret_edit)

        layout.addLayout(form)

        # Action Helper Buttons
        helper_row = QHBoxLayout()
        open_web_btn = QPushButton("Open Google Setup in Browser")
        open_web_btn.setStyleSheet("""
            QPushButton {
                background-color: #0288D1; color: white; border: none;
                border-radius: 6px; padding: 8px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #0277BD; }
        """)
        open_web_btn.clicked.connect(self._open_gcp_wizard)
        helper_row.addWidget(open_web_btn)

        auto_detect_btn = QPushButton("Auto-Detect from ~/Downloads")
        auto_detect_btn.setStyleSheet("""
            QPushButton {
                background-color: #455A64; color: white; border: none;
                border-radius: 6px; padding: 8px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #546E7A; }
        """)
        auto_detect_btn.clicked.connect(self._auto_detect)
        helper_row.addWidget(auto_detect_btn)
        helper_row.addStretch()
        layout.addLayout(helper_row)

        btn_row = QHBoxLayout()
        import_btn = QPushButton("Import Client JSON File")
        import_btn.setStyleSheet("""
            QPushButton {
                background-color: #37474F; color: #ECEFF1; border: 1px solid #546E7A;
                border-radius: 6px; padding: 7px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #455A64; }
        """)
        import_btn.clicked.connect(self._import_json)
        btn_row.addWidget(import_btn)
        btn_row.addStretch()

        save_btn = QPushButton("Save Credentials")
        save_btn.clicked.connect(self._save_and_accept)
        btn_row.addWidget(save_btn)

        cancel_btn = QPushButton("Cancel")
        cancel_btn.setStyleSheet("""
            QPushButton {
                background-color: #2E3644; color: #B0BEC5; border: 1px solid #3A4252;
                border-radius: 6px; padding: 7px 14px; font-size: 12px;
            }
            QPushButton:hover { background-color: #3A4252; color: #ECEFF1; }
        """)
        cancel_btn.clicked.connect(self.reject)
        btn_row.addWidget(cancel_btn)

        layout.addLayout(btn_row)

    def _open_gcp_wizard(self):
        QDesktopServices.openUrl(QUrl("https://console.cloud.google.com/apis/credentials/oauthclient"))

    def _auto_detect(self):
        if self.config.auto_discover_credentials():
            self.client_id_edit.setText(self.config.client_id)
            self.client_secret_edit.setText(self.config.client_secret)
            QMessageBox.information(
                self,
                "Credentials Found",
                "Successfully found and imported Google OAuth credentials from your Downloads folder!",
            )
        else:
            QMessageBox.information(
                self,
                "No File Found Yet",
                "No client_secret*.json was found in ~/Downloads.\n\n"
                "Click 'Open Google Setup in Browser', click Create -> Download JSON, then click Auto-Detect again.",
            )

    def _import_json(self):
        file_path, _ = QFileDialog.getOpenFileName(
            self, "Open Google OAuth Credentials JSON", "", "JSON Files (*.json)"
        )
        if file_path:
            try:
                with open(file_path, encoding="utf-8") as f:
                    data = json.load(f)
                client_info = data.get("installed") or data.get("web") or data
                c_id = client_info.get("client_id", "")
                c_sec = client_info.get("client_secret", "")
                if c_id:
                    self.client_id_edit.setText(c_id)
                if c_sec:
                    self.client_secret_edit.setText(c_sec)
                QMessageBox.information(self, "Credentials Loaded", "OAuth credentials loaded successfully!")
            except (OSError, json.JSONDecodeError) as exc:
                QMessageBox.warning(self, "Error Loading JSON", f"Could not parse credentials JSON: {exc}")

    def _save_and_accept(self):
        cid = self.client_id_edit.text().strip()
        csec = self.client_secret_edit.text().strip()
        if not cid or not csec:
            QMessageBox.warning(self, "Incomplete Credentials", "Please enter both Client ID and Client Secret.")
            return
        self.config.client_id = cid
        self.config.client_secret = csec
        self.config.save()
        self.accept()
