"""Medical devices view for Bluetooth LE discovery, pairing, and live data synchronization."""

from PySide6.QtCore import QSize, Qt, Signal
from PySide6.QtGui import QIcon
from PySide6.QtWidgets import (
    QFrame,
    QHBoxLayout,
    QHeaderView,
    QLabel,
    QMessageBox,
    QProgressBar,
    QProgressDialog,
    QPushButton,
    QScrollArea,
    QTableWidget,
    QTableWidgetItem,
    QVBoxLayout,
    QWidget,
)

from ..assets_path import assets_dir, device_icon_file
from ..ble_coordinator import BleDeviceCoordinator
from ..bluetooth_sync import is_contour_meter
from ..database import DatabaseManager
from .dialogs import AddDeviceDialog, DeviceDetailsDialog


class DevicesView(QWidget):
    reading_synced = Signal()

    def __init__(
        self,
        db: DatabaseManager,
        profile_id: int,
        parent: QWidget | None = None,
        *,
        ble_coordinator: BleDeviceCoordinator | None = None,
    ):
        super().__init__(parent)
        self.db = db
        self.profile_id = profile_id
        self._owns_ble_coordinator = ble_coordinator is None
        self.ble_coordinator = ble_coordinator or BleDeviceCoordinator(db, profile_id, parent=self)
        self.last_discovered_devices: list = []
        self._active_sync_progress: QProgressDialog | None = None

        self.ble_coordinator.devices_discovered.connect(self._on_devices_found)
        self.ble_coordinator.scan_finished.connect(self._on_scan_finished)
        self.ble_coordinator.bt_power_changed.connect(self._apply_bt_status)
        self.ble_coordinator.device_list_changed.connect(self._refresh_paired_table)
        self.ble_coordinator.reading_synced.connect(self.reading_synced.emit)
        self.ble_coordinator.status_message.connect(self.bt_status_label_update)
        self.ble_coordinator.sync_started.connect(self._on_sync_started)
        self.ble_coordinator.sync_completed.connect(self._on_sync_completed)
        self.ble_coordinator.sync_failed.connect(self._on_sync_failed)

        scroll = QScrollArea(self)
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setStyleSheet("background-color: transparent;")

        container = QWidget()
        container.setStyleSheet("background-color: transparent;")
        layout = QVBoxLayout(container)
        layout.setContentsMargins(24, 20, 24, 20)
        layout.setSpacing(18)

        # Header with Bluetooth Status & Actions
        header = QHBoxLayout()
        h_text = QVBoxLayout()
        self.title_label = QLabel("Connected Medical Hardware")
        self.title_label.setStyleSheet("font-size: 20px; font-weight: bold; color: #FFFFFF;")

        # Bluetooth adapter status indicator
        status_row = QHBoxLayout()
        status_row.setSpacing(8)
        self.bt_dot = QLabel("●")
        self.bt_status_label = QLabel("Checking Bluetooth status...")
        self.bt_status_label.setStyleSheet("font-size: 13px; color: #90A4AE;")
        status_row.addWidget(self.bt_dot)
        status_row.addWidget(self.bt_status_label)
        status_row.addStretch()

        h_text.addWidget(self.title_label)
        h_text.addLayout(status_row)
        header.addLayout(h_text)
        header.addStretch()

        self.power_bt_btn = QPushButton("Power On Bluetooth")
        self.power_bt_btn.setStyleSheet("""
            QPushButton {
                background-color: #37474F; color: #ECEFF1; border: 1px solid #546E7A;
                border-radius: 8px; padding: 9px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #455A64; }
        """)
        self.power_bt_btn.clicked.connect(self._toggle_power_bluetooth)
        header.addWidget(self.power_bt_btn)

        self.add_dev_btn = QPushButton("+ Add Device")
        self.add_dev_btn.setStyleSheet("""
            QPushButton {
                background-color: #00897B; color: white; border: none;
                border-radius: 8px; padding: 9px 16px; font-size: 13px; font-weight: bold;
            }
            QPushButton:hover { background-color: #00796B; }
        """)
        self.add_dev_btn.clicked.connect(self._open_add_device_dialog)
        header.addWidget(self.add_dev_btn)

        self.scan_btn = QPushButton("Scan for Nearby Devices")
        self.scan_btn.setStyleSheet("""
            QPushButton {
                background-color: #009688; color: white; border: none;
                border-radius: 8px; padding: 9px 16px; font-size: 13px; font-weight: bold;
            }
            QPushButton:hover { background-color: #00796B; }
        """)
        self.scan_btn.clicked.connect(self._start_scan)
        header.addWidget(self.scan_btn)

        layout.addLayout(header)

        # Scan progress bar
        self.scan_progress = QProgressBar()
        self.scan_progress.setRange(0, 0)
        self.scan_progress.setFixedHeight(4)
        self.scan_progress.setTextVisible(False)
        self.scan_progress.setStyleSheet("QProgressBar::chunk { background-color: #009688; }")
        self.scan_progress.hide()
        layout.addWidget(self.scan_progress)

        # SECTION 1: Paired & Configured Devices Table
        my_dev_title = QLabel("My Paired & Configured Devices")
        my_dev_title.setStyleSheet("font-size: 15px; font-weight: bold; color: #FFFFFF; margin-top: 6px;")
        layout.addWidget(my_dev_title)

        self.paired_table = QTableWidget()
        self.paired_table.setColumnCount(6)
        self.paired_table.setHorizontalHeaderLabels(
            ["Device Name / Model", "Category", "MAC Address", "Connection", "Last Synced", "Actions"]
        )
        self.paired_table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.Interactive)
        self.paired_table.horizontalHeader().setStretchLastSection(True)
        self.paired_table.verticalHeader().setVisible(False)
        self.paired_table.setIconSize(QSize(22, 22))
        self.paired_table.verticalHeader().setDefaultSectionSize(36)
        self.paired_table.setStyleSheet("""
            QTableWidget {
                background-color: #1E222B;
                color: #ECEFF1;
                gridline-color: #2E3644;
                border: 1px solid #333A48;
                border-radius: 8px;
                min-height: 180px;
            }
            QHeaderView::section {
                background-color: #171A21;
                color: #B0BEC5;
                padding: 8px;
                border: none;
                border-bottom: 2px solid #009688;
                font-weight: bold;
            }
        """)
        layout.addWidget(self.paired_table)

        # SECTION 2: Discovered Live Devices Table
        disc_title = QLabel("Discovered Live Bluetooth LE Broadcasts")
        disc_title.setStyleSheet("font-size: 15px; font-weight: bold; color: #FFFFFF; margin-top: 10px;")
        layout.addWidget(disc_title)

        self.disc_table = QTableWidget()
        self.disc_table.setColumnCount(5)
        self.disc_table.setHorizontalHeaderLabels(
            ["Broadcast Name", "MAC Address", "Inferred Category", "Signal (RSSI)", "Quick Action"]
        )
        self.disc_table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.Interactive)
        self.disc_table.horizontalHeader().setStretchLastSection(True)
        self.disc_table.verticalHeader().setVisible(False)
        self.disc_table.setStyleSheet("""
            QTableWidget {
                background-color: #1E222B;
                color: #ECEFF1;
                gridline-color: #2E3644;
                border: 1px solid #333A48;
                border-radius: 8px;
                min-height: 160px;
            }
            QHeaderView::section {
                background-color: #171A21;
                color: #B0BEC5;
                padding: 8px;
                border: none;
                border-bottom: 2px solid #009688;
                font-weight: bold;
            }
        """)
        layout.addWidget(self.disc_table)

        # SECTION 3: Hardware Synchronization Guide Frame
        guide_frame = QFrame()
        guide_frame.setFrameShape(QFrame.Shape.StyledPanel)
        guide_frame.setStyleSheet("""
            QFrame {
                background-color: #232833;
                border: 1px solid #333A48;
                border-radius: 8px;
                padding: 16px;
            }
        """)
        gf_layout = QVBoxLayout(guide_frame)
        gf_layout.setSpacing(10)

        g_title = QLabel("Medical Hardware Synchronization Guides")
        g_title.setStyleSheet("font-size: 15px; font-weight: bold; color: #FFFFFF;")
        gf_layout.addWidget(g_title)

        omron_guide = QLabel(
            "<b>Omron BP7350 Wireless Blood Pressure Monitor:</b><br>"
            "While Health & Vitals is open it watches for this monitor. "
            "Take a reading and leave the monitor where it is. "
            "It turns Bluetooth on by itself when the measurement finishes, and Health & Vitals saves the result. "
            "The Sync button does the same pull on demand.<br>"
            "Health & Vitals uses the saved bond, sets the clock, and requests the stored records. It does not pair again."
        )
        omron_guide.setStyleSheet("font-size: 13px; color: #B0BEC5;")
        gf_layout.addWidget(omron_guide)

        contour_guide = QLabel(
            "<b>Ascensia Contour Next GEN Blood Glucose Meter (Model 7383 / 7902H):</b><br>"
            "• <b>Hardware Specs:</b> Factory locked mg/dL (US distribution) | BLE FCC ID: VN5-NG | Support: Ascensia Diabetes Care at 1-800-348-8100.<br>"
            "• <b>Sync:</b> While Health & Vitals is open it watches for this meter. "
            "Turn it on, or take a reading, and the stored result is saved without pressing Sync. "
            "The Sync button does the same pull on demand.<br>"
            "• <b>Protocol:</b> Health & Vitals syncs directly via Bluetooth SIG standard Glucose Service (0x1808 / 0x2A18) "
            "and Record Access Control Point (0x2A52)."
        )
        contour_guide.setStyleSheet("font-size: 13px; color: #B0BEC5;")
        gf_layout.addWidget(contour_guide)

        layout.addWidget(guide_frame)

        # Attach container to scroll area
        scroll.setWidget(container)

        # Outer layout
        outer_layout = QVBoxLayout(self)
        outer_layout.setContentsMargins(0, 0, 0, 0)
        outer_layout.addWidget(scroll)

        self.paired_table.setColumnWidth(0, 220)
        self.paired_table.setColumnWidth(1, 170)
        self.paired_table.setColumnWidth(2, 150)
        self.paired_table.setColumnWidth(3, 120)
        self.paired_table.setColumnWidth(4, 150)
        self.paired_table.setColumnWidth(5, 300)
        self.paired_table.cellDoubleClicked.connect(self._on_paired_cell_double_clicked)

        self.disc_table.setColumnWidth(0, 220)
        self.disc_table.setColumnWidth(1, 180)
        self.disc_table.setColumnWidth(2, 200)
        self.disc_table.setColumnWidth(3, 110)
        self.disc_table.setColumnWidth(4, 160)

        self._check_bt_status()
        self._refresh_paired_table()

    def bt_status_label_update(self, text: str) -> None:
        self.bt_status_label.setText(text)

    def _check_bt_status(self):
        self.ble_coordinator.probe_power_async()

    def _apply_bt_status(self, powered: bool):
        if powered:
            self.bt_dot.setStyleSheet("color: #00E676; font-size: 14px;")
            self.bt_status_label.setText("Bluetooth: Active & Powered On (hci0 Central)")
            self.power_bt_btn.hide()
        else:
            self.bt_dot.setStyleSheet("color: #E53935; font-size: 14px;")
            self.bt_status_label.setText("Bluetooth: Powered Off or Blocked")
            self.power_bt_btn.show()

    def _toggle_power_bluetooth(self):
        self.ble_coordinator.power_on_async()

    def _start_scan(self):
        self._check_bt_status()
        if not self.ble_coordinator.start_scan(scan_duration=8):
            return
        self.scan_btn.setEnabled(False)
        self.scan_btn.setText("Scanning (8s)...")
        self.scan_progress.show()

    def _on_devices_found(self, devices: list):
        self.last_discovered_devices = devices
        self.disc_table.setRowCount(len(devices))

        for row, dev in enumerate(devices):
            self.disc_table.setItem(row, 0, QTableWidgetItem(dev["name"]))
            self.disc_table.setItem(row, 1, QTableWidgetItem(dev["mac"]))
            self.disc_table.setItem(row, 2, QTableWidgetItem(dev["kind"]))
            self.disc_table.setItem(row, 3, QTableWidgetItem(f"{dev['rssi']} dBm"))

            add_btn = QPushButton("+ Add Device")
            add_btn.setStyleSheet("""
                QPushButton {
                    background-color: #00796B; color: white; border: none;
                    border-radius: 4px; padding: 4px 10px; font-size: 11px; font-weight: bold;
                }
                QPushButton:hover { background-color: #00897B; }
            """)
            add_btn.clicked.connect(lambda _, d=dev: self._add_discovered_device(d))
            self.disc_table.setCellWidget(row, 4, add_btn)

    def _on_scan_finished(self):
        self.scan_btn.setEnabled(True)
        self.scan_btn.setText("Scan for Nearby Devices")
        self.scan_progress.hide()

    def _add_discovered_device(self, dev: dict):
        self.ble_coordinator.pair_and_save_device(
            name=dev["name"],
            model=dev.get("model", dev["name"]),
            mac_address=dev["mac"],
            category=dev["kind"],
            connection_type="Bluetooth LE",
            apply_known_identity=True,
        )
        QMessageBox.information(
            self, "Device Added", f"Successfully added {dev['name']} ({dev['mac']}) to your medical hardware!"
        )

    def _open_add_device_dialog(self):
        dlg = AddDeviceDialog(discovered_devices=self.last_discovered_devices, parent=self)
        if dlg.exec():
            data = dlg.get_data()
            self.ble_coordinator.pair_and_save_device(
                name=data["name"],
                model=data["model"],
                mac_address=data["mac_address"],
                category=data["category"],
                connection_type=data["connection_type"],
                serial_number=data["serial_number"],
                hardware_details=data["hardware_details"],
            )

    def _refresh_paired_table(self):
        devices = self.db.list_devices(self.profile_id)
        self.paired_table.setRowCount(len(devices))

        for row, dev in enumerate(devices):
            display_name = dev["name"]
            if dev.get("model") and dev["model"] != dev["name"]:
                display_name += f" ({dev['model']})"
            if dev.get("serial_number"):
                display_name += f" · S/N {dev['serial_number']}"

            name_item = QTableWidgetItem(display_name)
            icon_path = assets_dir() / device_icon_file(dev.get("category") or "")
            if icon_path.is_file():
                name_item.setIcon(QIcon(str(icon_path)))
            details = (dev.get("hardware_details") or "").strip()
            if details:
                name_item.setToolTip(details)
            self.paired_table.setItem(row, 0, name_item)
            self.paired_table.setItem(row, 1, QTableWidgetItem(dev.get("category", "")))
            self.paired_table.setItem(row, 2, QTableWidgetItem(dev.get("mac_address", "")))
            self.paired_table.setItem(row, 3, QTableWidgetItem(dev.get("connection_type", "BLE")))

            sync_str = dev.get("last_synced") or "Not yet synced"
            self.paired_table.setItem(row, 4, QTableWidgetItem(str(sync_str)[:19]))

            # Action buttons widget
            act_widget = QWidget()
            act_layout = QHBoxLayout(act_widget)
            act_layout.setContentsMargins(2, 2, 2, 2)
            act_layout.setSpacing(6)

            sync_btn = QPushButton("Sync")
            sync_btn.setStyleSheet("""
                QPushButton {
                    background-color: #00796B; color: white; border: none;
                    border-radius: 4px; padding: 4px 8px; font-size: 11px; font-weight: bold;
                }
                QPushButton:hover { background-color: #00897B; }
            """)
            sync_btn.clicked.connect(lambda _, d=dev: self._sync_device(d))
            act_layout.addWidget(sync_btn)

            details_btn = QPushButton("Details")
            details_btn.setStyleSheet("""
                QPushButton {
                    background-color: #37474F; color: white; border: none;
                    border-radius: 4px; padding: 4px 8px; font-size: 11px; font-weight: bold;
                }
                QPushButton:hover { background-color: #455A64; }
            """)
            details_btn.clicked.connect(lambda _, d=dev: self._open_device_details(d))
            act_layout.addWidget(details_btn)

            del_btn = QPushButton("Remove")
            del_btn.setStyleSheet("""
                QPushButton {
                    background-color: #C62828; color: white; border: none;
                    border-radius: 4px; padding: 4px 8px; font-size: 11px;
                }
                QPushButton:hover { background-color: #B71C1C; }
            """)
            dev_id = dev["id"]
            mac_addr = dev.get("mac_address", "")
            del_btn.clicked.connect(lambda _, did=dev_id, mac=mac_addr: self._remove_device(did, mac))
            act_layout.addWidget(del_btn)

            self.paired_table.setCellWidget(row, 5, act_widget)

    def stop_background_work(self) -> None:
        """Stop coordinator background work when DevicesView owns its coordinator."""
        if self._owns_ble_coordinator:
            self.ble_coordinator.shutdown()

    def _sync_device(self, dev: dict, quiet: bool = False):
        mac = (dev.get("mac_address") or "").strip()
        if not mac:
            if not quiet:
                QMessageBox.warning(
                    self,
                    "No MAC Address",
                    f"{dev['name']} does not have a Bluetooth MAC address configured.",
                )
            return

        if not self.ble_coordinator.sync_device(dev, quiet=quiet):
            return

        if not quiet:
            contour = is_contour_meter(dev.get("name") or "", dev.get("model") or "")
            if contour:
                wake = "Turn the meter on so the display is lit."
            else:
                wake = (
                    "Take a reading if you have not just finished one.\n"
                    "The monitor turns Bluetooth on by itself at the end of the measurement."
                )
            progress = QProgressDialog(
                f"Connecting to {dev['name']} ({mac})...\n\n{wake}",
                "Cancel",
                0,
                0,
                self,
            )
            progress.setWindowTitle("Synchronizing Bluetooth Hardware")
            progress.setWindowModality(Qt.WindowModality.WindowModal)
            progress.setMinimumDuration(0)
            progress.canceled.connect(self.ble_coordinator.cancel_active_sync)
            progress.show()
            self._active_sync_progress = progress

    def _on_sync_started(self, _dev: dict, msg: str, quiet: bool):
        if not quiet and self._active_sync_progress is not None:
            self._active_sync_progress.setLabelText(f"{msg}\n\nWaiting for stored measurements.")

    def _on_sync_completed(self, dev: dict, fresh: list, readings: list, quiet: bool):
        if not quiet and self._active_sync_progress is not None:
            self._active_sync_progress.close()
            self._active_sync_progress = None
        if quiet:
            return
        summary = "\n".join(
            f"• {r.timestamp.strftime('%Y-%m-%d %H:%M')}: {r.display_value}" for r in (fresh or readings)
        )
        QMessageBox.information(
            self,
            "Hardware Sync Complete",
            f"Successfully retrieved <b>{len(fresh or readings)} reading(s)</b> "
            f"directly from <b>{dev['name']}</b>:\n\n{summary}",
        )

    def _on_sync_failed(self, _dev: dict, err_msg: str, quiet: bool):
        if not quiet and self._active_sync_progress is not None:
            self._active_sync_progress.close()
            self._active_sync_progress = None
        if not quiet:
            QMessageBox.warning(self, "Bluetooth Sync Incomplete", err_msg)

    def _open_device_details(self, dev: dict):
        current = self.db.get_device(dev["id"]) or dev
        dlg = DeviceDetailsDialog(current, parent=self)
        if dlg.exec():
            data = dlg.get_data()
            self.db.update_device(
                current["id"],
                name=data["name"],
                model=data["model"],
                mac_address=data["mac_address"],
                category=data["category"],
                connection_type=data["connection_type"],
                serial_number=data["serial_number"],
                hardware_details=data["hardware_details"],
            )
            self._refresh_paired_table()

    def _on_paired_cell_double_clicked(self, row: int, _column: int):
        devices = self.db.list_devices(self.profile_id)
        if 0 <= row < len(devices):
            self._open_device_details(devices[row])

    def _remove_device(self, device_id: int, mac: str | None):
        reply = QMessageBox.question(
            self,
            "Remove Device",
            "Are you sure you want to remove this medical device?",
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
        )
        if reply == QMessageBox.StandardButton.Yes:
            self.ble_coordinator.remove_device(device_id, mac)

    def refresh(self, profile_id: int | None = None):
        if profile_id is not None:
            self.profile_id = profile_id
            self.ble_coordinator.set_profile(profile_id)
        self._check_bt_status()
        self._refresh_paired_table()
