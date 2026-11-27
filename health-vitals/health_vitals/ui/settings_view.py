"""Settings, profile management, Google Health Cloud, and local database view."""

import shutil

from PySide6.QtCore import QUrl, Signal
from PySide6.QtGui import QDesktopServices
from PySide6.QtWidgets import (
    QCheckBox,
    QComboBox,
    QFileDialog,
    QFrame,
    QHBoxLayout,
    QLabel,
    QMessageBox,
    QProgressDialog,
    QPushButton,
    QScrollArea,
    QVBoxLayout,
    QWidget,
)

from ..database import DatabaseManager
from ..google_health_sync import (
    HEALTH_CONNECT_PORT,
    GoogleHealthCoordinator,
)
from .dialogs import AddProfileDialog, GoogleHealthConfigDialog

_BRIDGE_CHECKING_TEXT = "Checking USB / Local Network Health Connect Bridge..."


class SettingsView(QWidget):
    profile_changed = Signal(int)

    def __init__(
        self,
        db: DatabaseManager,
        profile_id: int,
        parent: QWidget | None = None,
        *,
        gh_coordinator: GoogleHealthCoordinator | None = None,
    ):
        super().__init__(parent)
        self.db = db
        self.profile_id = profile_id

        self._owns_gh_coordinator = gh_coordinator is None
        self.gh_coordinator = gh_coordinator or GoogleHealthCoordinator(self)
        self.gh_config = self.gh_coordinator.config
        self.gh_client = self.gh_coordinator.client
        self._active_sync_progress: QProgressDialog | None = None
        self._active_oauth_progress: QProgressDialog | None = None

        self.gh_coordinator.status_changed.connect(
            lambda ok: self._apply_google_health_status(bridge_online=ok)
        )
        self.gh_coordinator.connect_probe_finished.connect(self._on_connect_probe_done)
        self.gh_coordinator.sync_progress.connect(self._on_sync_progress)
        self.gh_coordinator.sync_finished.connect(self._on_sync_finished)
        self.gh_coordinator.sync_error.connect(self._on_sync_error)
        self.gh_coordinator.oauth_code_received.connect(self._on_oauth_code)
        self.gh_coordinator.oauth_exchange_finished.connect(self._on_oauth_exchange_finished)
        self.gh_coordinator.oauth_server_error.connect(self._on_oauth_server_error)

        scroll = QScrollArea(self)
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setStyleSheet("background-color: transparent;")

        container = QWidget()
        container.setStyleSheet("background-color: transparent;")
        layout = QVBoxLayout(container)
        layout.setContentsMargins(24, 20, 24, 20)
        layout.setSpacing(20)

        # Title
        title = QLabel("Settings & Cloud Synchronization")
        title.setStyleSheet("font-size: 20px; font-weight: bold; color: #FFFFFF;")
        layout.addWidget(title)

        # 1. Profile Card
        prof_frame, pf_layout = self._create_card("Patient Profiles", "Manage user profiles and biometric targets")

        p_row = QHBoxLayout()
        p_row.addWidget(QLabel("Active Profile:"))
        self.profile_combo = QComboBox()
        self.profile_combo.setStyleSheet("""
            QComboBox {
                background-color: #272C36; color: #ECEFF1; border: 1px solid #3A4252;
                border-radius: 6px; padding: 6px 14px; font-size: 13px; min-width: 200px;
            }
        """)
        self.profile_combo.currentIndexChanged.connect(self._on_profile_selected)
        p_row.addWidget(self.profile_combo)

        self.add_prof_btn = QPushButton("+ New Profile")
        self.add_prof_btn.setStyleSheet("""
            QPushButton {
                background-color: #009688; color: white; border: none;
                border-radius: 6px; padding: 6px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #00796B; }
        """)
        self.add_prof_btn.clicked.connect(self._create_new_profile)
        p_row.addWidget(self.add_prof_btn)
        p_row.addStretch()
        pf_layout.addLayout(p_row)

        self.profile_info_label = QLabel("")
        self.profile_info_label.setStyleSheet("color: #90A4AE; font-size: 12px; margin-top: 6px;")
        pf_layout.addWidget(self.profile_info_label)
        layout.addWidget(prof_frame)

        # 2. Google Health / Google Fit Cloud Auto-Sync Card
        gh_frame, gh_layout = self._create_card(
            "Google Health / Google Fit Cloud Auto-Sync",
            "Direct REST API cloud synchronization with your Google Account",
        )

        gh_desc = QLabel(
            "Automatically upload blood pressure and pulse readings directly into Google Health (Google Fit). "
            "Biometric records are securely synchronized to your Google Account and appear in Google Fit "
            "on all your devices."
        )
        gh_desc.setStyleSheet("color: #B0BEC5; font-size: 13px; line-height: 1.4;")
        gh_layout.addWidget(gh_desc)

        # Status row
        status_row = QHBoxLayout()
        status_row.setSpacing(8)
        self.gh_dot = QLabel("●")
        self.gh_status_lbl = QLabel("Checking Google Health status...")
        self.gh_status_lbl.setStyleSheet("font-size: 13px; font-weight: bold; color: #ECEFF1;")
        status_row.addWidget(self.gh_dot)
        status_row.addWidget(self.gh_status_lbl)
        status_row.addStretch()
        gh_layout.addLayout(status_row)

        # Auto-sync checkbox
        self.gh_autosync_cb = QCheckBox("Automatically upload new measurements when synced from Omron monitor")
        self.gh_autosync_cb.setStyleSheet("color: #ECEFF1; font-size: 13px;")
        self.gh_autosync_cb.setChecked(self.gh_config.auto_sync_enabled)
        self.gh_autosync_cb.toggled.connect(self._toggle_google_autosync)
        gh_layout.addWidget(self.gh_autosync_cb)

        # Action Buttons
        gh_btns = QHBoxLayout()
        gh_btns.setSpacing(10)

        self.gh_connect_btn = QPushButton("Connect Google Account")
        self.gh_connect_btn.setStyleSheet("""
            QPushButton {
                background-color: #0F9D58; color: white; border: none;
                border-radius: 6px; padding: 8px 16px; font-size: 13px; font-weight: bold;
            }
            QPushButton:hover { background-color: #0B8043; }
        """)
        self.gh_connect_btn.clicked.connect(self._connect_google_health)
        gh_btns.addWidget(self.gh_connect_btn)

        self.gh_config_btn = QPushButton("API Credentials...")
        self.gh_config_btn.setStyleSheet("""
            QPushButton {
                background-color: #37474F; color: #ECEFF1; border: 1px solid #546E7A;
                border-radius: 6px; padding: 8px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #455A64; }
        """)
        self.gh_config_btn.clicked.connect(self._configure_google_credentials)
        gh_btns.addWidget(self.gh_config_btn)

        self.gh_sync_btn = QPushButton("Sync Now to Google")
        self.gh_sync_btn.setStyleSheet("""
            QPushButton {
                background-color: #0288D1; color: white; border: none;
                border-radius: 6px; padding: 8px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #0277BD; }
        """)
        self.gh_sync_btn.clicked.connect(self._sync_to_google_health_now)
        gh_btns.addWidget(self.gh_sync_btn)

        self.gh_disconnect_btn = QPushButton("Disconnect")
        self.gh_disconnect_btn.setStyleSheet("""
            QPushButton {
                background-color: #C62828; color: white; border: none;
                border-radius: 6px; padding: 8px 14px; font-size: 12px;
            }
            QPushButton:hover { background-color: #B71C1C; }
        """)
        self.gh_disconnect_btn.clicked.connect(self._disconnect_google_health)
        gh_btns.addWidget(self.gh_disconnect_btn)

        gh_btns.addStretch()
        gh_layout.addLayout(gh_btns)

        layout.addWidget(gh_frame)

        # 3. Health & Vitals Cloud Integration
        cloud_frame, cf_layout = self._create_card(
            "Health & Vitals Health Cloud Sync", "Official Health & Vitals Cloud Portal (example.invalid)"
        )

        c_info = QLabel(
            "Health & Vitals Desktop also connects to the official Health & Vitals Cloud ecosystem (<b>https://example.invalid</b>).<br/>"
            "You can synchronize biometric readings, access physician portals, "
            "and view multi-device historical reports."
        )
        c_info.setStyleSheet("color: #B0BEC5; font-size: 13px; line-height: 1.4;")
        cf_layout.addWidget(c_info)

        c_btns = QHBoxLayout()
        open_portal_btn = QPushButton("Open Health & Vitals Cloud Web Portal")
        open_portal_btn.setStyleSheet("""
            QPushButton {
                background-color: #0288D1; color: white; border: none;
                border-radius: 6px; padding: 8px 16px; font-size: 13px; font-weight: bold;
            }
            QPushButton:hover { background-color: #0277BD; }
        """)
        open_portal_btn.clicked.connect(self._open_healthvitals_portal)
        c_btns.addWidget(open_portal_btn)
        c_btns.addStretch()
        cf_layout.addLayout(c_btns)

        layout.addWidget(cloud_frame)

        # 4. Database & Storage Card
        db_frame, db_layout = self._create_card(
            "Local Storage & Privacy", "Full offline local database storage on your Linux system"
        )

        self.db_path_label = QLabel(f"Database Path: <code>{self.db.db_path}</code>")
        self.db_path_label.setStyleSheet("color: #90A4AE; font-size: 12px;")
        db_layout.addWidget(self.db_path_label)

        db_btns = QHBoxLayout()
        backup_btn = QPushButton("Backup Database")
        backup_btn.setStyleSheet("""
            QPushButton {
                background-color: #37474F; color: #ECEFF1; border: 1px solid #455A64;
                border-radius: 6px; padding: 6px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #455A64; }
        """)
        backup_btn.clicked.connect(self._backup_db)
        db_btns.addWidget(backup_btn)
        db_btns.addStretch()
        db_layout.addLayout(db_btns)

        layout.addWidget(db_frame)
        layout.addStretch()

        scroll.setWidget(container)
        outer_layout = QVBoxLayout(self)
        outer_layout.setContentsMargins(0, 0, 0, 0)
        outer_layout.addWidget(scroll)

        self._refresh_profiles()
        self._update_google_health_status()

    def _create_card(self, title: str, subtitle: str) -> tuple[QFrame, QVBoxLayout]:
        card = QFrame()
        card.setFrameShape(QFrame.Shape.StyledPanel)
        card.setStyleSheet("""
            QFrame {
                background-color: #232833;
                border: 1px solid #333A48;
                border-radius: 10px;
                padding: 14px;
            }
        """)
        lbl_t = QLabel(title)
        lbl_t.setStyleSheet("font-size: 15px; font-weight: bold; color: #FFFFFF;")
        lbl_s = QLabel(subtitle)
        lbl_s.setStyleSheet("font-size: 12px; color: #78909C; margin-bottom: 8px;")

        card_layout = QVBoxLayout(card)
        card_layout.addWidget(lbl_t)
        card_layout.addWidget(lbl_s)
        return card, card_layout

    def _update_google_health_status(self, bridge_online: bool | None = None):
        if bridge_online is None:
            self._apply_google_health_status(bridge_online=self.gh_coordinator.bridge_online, checking=True)
            self.gh_coordinator.probe_status(timeout=0.3)
            return
        self._apply_google_health_status(bridge_online=bridge_online)

    def _apply_google_health_status(self, bridge_online: bool, checking: bool = False):
        snap = self.gh_coordinator.status_snapshot(bridge_online=bridge_online)
        if snap.bridge_online:
            self.gh_dot.setStyleSheet("color: #00E676; font-size: 14px;")
            sync_time = snap.last_synced or "Never"
            self.gh_status_lbl.setText(
                f"Connected: Android Health Connect (Port {HEALTH_CONNECT_PORT} | Last Synced: {sync_time})"
            )
            self.gh_connect_btn.setText("Health Connect Bridge Online")
            self.gh_sync_btn.setText("Sync Now to Health Connect")
            self.gh_sync_btn.show()
            self.gh_disconnect_btn.hide()
        elif snap.authenticated:
            email_str = snap.user_email or "Authorized"
            self.gh_dot.setStyleSheet("color: #00E676; font-size: 14px;")
            sync_time = snap.last_synced or "Never"
            self.gh_status_lbl.setText(f"Connected: {email_str} (Last Synced: {sync_time})")
            self.gh_connect_btn.setText("Reconnect Account")
            self.gh_sync_btn.setText("Sync Now to Google")
            self.gh_sync_btn.show()
            self.gh_disconnect_btn.show()
        else:
            self.gh_dot.setStyleSheet("color: #78909C; font-size: 14px;")
            status_text = (
                _BRIDGE_CHECKING_TEXT
                if checking
                else "Health Connect Bridge Offline (Connect USB / Wi-Fi)"
            )
            self.gh_status_lbl.setText(status_text)
            self.gh_connect_btn.setText("Connect Google Account")
            self.gh_sync_btn.hide()
            self.gh_disconnect_btn.hide()

    def _toggle_google_autosync(self, checked: bool):
        self.gh_coordinator.set_auto_sync(checked)

    def _configure_google_credentials(self):
        dlg = GoogleHealthConfigDialog(self.gh_config, self)
        if dlg.exec():
            self._update_google_health_status()

    def _connect_google_health(self):
        if self.gh_coordinator.probe_for_connect(timeout=0.4):
            self.gh_connect_btn.setEnabled(False)
            self.gh_status_lbl.setText(_BRIDGE_CHECKING_TEXT)

    def _on_connect_probe_done(self, is_bridge: bool):
        self.gh_connect_btn.setEnabled(True)
        self._apply_google_health_status(bridge_online=is_bridge)
        if is_bridge:
            QMessageBox.information(
                self,
                "Health Connect Bridge Online",
                f"Connected directly to the Android Health Connect Bridge over USB/LAN "
                f"(Port {HEALTH_CONNECT_PORT}).",
            )
        else:
            self._start_google_oauth()

    def _start_google_oauth(self):
        if not self.gh_config.is_configured():
            if self.gh_config.auto_discover_credentials():
                self._update_google_health_status()
            else:
                dlg = GoogleHealthConfigDialog(self.gh_config, self)
                if not dlg.exec() or not self.gh_config.is_configured():
                    return

        progress = QProgressDialog(
            "Waiting for Google Account Authorization...\n\n"
            "Your default web browser has been opened.\n"
            "Please sign in and click 'Allow' to connect Health & Vitals to Google Health.",
            "Cancel",
            0,
            0,
            self,
        )
        progress.setWindowTitle("Google Health Authorization")
        progress.setMinimumDuration(0)
        progress.canceled.connect(self.gh_coordinator.stop_oauth)
        progress.show()
        self._active_oauth_progress = progress

        auth_url = self.gh_coordinator.start_oauth(port=8088)
        QDesktopServices.openUrl(QUrl(auth_url))

    def _on_oauth_code(self, code: str):
        progress = self._active_oauth_progress
        if progress is not None:
            progress.setLabelText("Exchanging authorization code with Google...")
        self.gh_coordinator.exchange_oauth_code_async(code)

    def _on_oauth_exchange_finished(self, ok: bool, msg: str):
        progress = self._active_oauth_progress
        if progress is not None:
            progress.close()
            self._active_oauth_progress = None
        if ok:
            snap = self.gh_coordinator.status_snapshot()
            QMessageBox.information(
                self,
                "Google Health Connected",
                f"Successfully authorized with Google Health!\n\n"
                f"Account: <b>{snap.user_email or 'Connected'}</b>\n"
                f"Auto-Sync is now active. Your measurements will sync automatically.",
            )
            self._sync_to_google_health_now()
        else:
            QMessageBox.warning(self, "Authorization Failed", msg)

    def _on_oauth_server_error(self, err_msg: str):
        if self._active_oauth_progress is not None:
            self._active_oauth_progress.close()
            self._active_oauth_progress = None
        QMessageBox.warning(self, "OAuth Server Error", err_msg)

    def _disconnect_google_health(self):
        reply = QMessageBox.question(
            self,
            "Disconnect Google Health",
            "Are you sure you want to disconnect Google Health auto-sync?",
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
        )
        if reply == QMessageBox.StandardButton.Yes:
            self.gh_coordinator.disconnect_oauth()
            QMessageBox.information(self, "Disconnected", "Google Health authorization removed.")

    def _sync_to_google_health_now(self):
        readings = self.db.get_all_readings(self.profile_id)
        bp_readings = [r for r in readings if r.reading_type == "blood_pressure"]
        if not bp_readings:
            QMessageBox.information(
                self,
                "No Measurements",
                "There are no blood pressure measurements to synchronize for this profile.",
            )
            return

        if not self.gh_coordinator.sync_readings(bp_readings, auto=False):
            return

        progress = QProgressDialog(
            f"Synchronizing {len(bp_readings)} reading(s) to Google Health...",
            "Cancel",
            0,
            len(bp_readings),
            self,
        )
        progress.setWindowTitle("Google Health Sync")
        progress.setMinimumDuration(0)
        progress.show()
        self._active_sync_progress = progress

    def _on_sync_progress(self, done: int, total: int):
        if self._active_sync_progress is not None:
            self._active_sync_progress.setValue(done)
            self._active_sync_progress.setLabelText(f"Uploading reading {done} of {total} to Google Health...")

    def _on_sync_finished(self, _success: int, errors: int, summary: str):
        if self._active_sync_progress is None:
            return
        self._active_sync_progress.close()
        self._active_sync_progress = None
        if errors == 0:
            QMessageBox.information(
                self,
                "Google Health Sync Complete",
                f"<b>{summary}</b>\n\nYour blood pressure and pulse records have been uploaded to Google Fit.",
            )
        else:
            QMessageBox.warning(self, "Sync Completed with Warnings", summary)

    def _on_sync_error(self, err_msg: str):
        if self._active_sync_progress is None:
            return
        self._active_sync_progress.close()
        self._active_sync_progress = None
        QMessageBox.warning(self, "Google Health Sync Error", err_msg)

    def _open_healthvitals_portal(self):
        if not QDesktopServices.openUrl(QUrl("https://example.invalid")):
            QMessageBox.warning(self, "Error", "Could not launch system web browser.")

    def _backup_db(self):
        dest, _ = QFileDialog.getSaveFileName(
            self, "Save Database Backup", "health_vitals_backup.db", "SQLite Database (*.db)"
        )
        if dest:
            shutil.copy2(self.db.db_path, dest)
            QMessageBox.information(self, "Backup Created", f"Database successfully backed up to:\n{dest}")

    def _create_new_profile(self):
        dlg = AddProfileDialog(self)
        if dlg.exec():
            data = dlg.get_data()
            new_id = self.db.add_profile(data["name"], data["gender"], data["birth_date"], data["height_cm"])
            self._refresh_profiles()
            # Select newly created profile
            idx = self.profile_combo.findData(new_id)
            if idx >= 0:
                self.profile_combo.setCurrentIndex(idx)

    def _on_profile_selected(self):
        pid = self.profile_combo.currentData()
        if pid and pid != self.profile_id:
            self.profile_id = pid
            self.profile_changed.emit(self.profile_id)
            self._update_profile_info()

    def _refresh_profiles(self):
        self.profile_combo.blockSignals(True)
        self.profile_combo.clear()
        profiles = self.db.list_profiles()
        current_idx = 0
        for i, p in enumerate(profiles):
            self.profile_combo.addItem(p["name"], p["id"])
            if p["id"] == self.profile_id:
                current_idx = i
        self.profile_combo.setCurrentIndex(current_idx)
        self.profile_combo.blockSignals(False)
        self._update_profile_info()

    def _update_profile_info(self):
        p = self.db.get_profile(self.profile_id)
        if p:
            self.profile_info_label.setText(
                f"Gender: {p.get('gender', 'N/A')} • DOB: {p.get('birth_date', 'N/A')} • "
                f"Height: {p.get('height_cm', 175)} cm • Target Weight: {p.get('weight_target_kg', 70)} kg"
            )

    def stop_background_work(self):
        """Shut down coordinator workers when SettingsView owns its own coordinator."""
        if self._owns_gh_coordinator:
            self.gh_coordinator.shutdown()

    def refresh(self, profile_id: int | None = None):
        if profile_id is not None:
            self.profile_id = profile_id
        self._refresh_profiles()
        self._update_google_health_status()
