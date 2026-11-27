"""Main application window for Health & Vitals Desktop featuring the sidebar, view navigation, and brand theming."""

from datetime import datetime

from PySide6.QtCore import QSize, Qt, QTimer
from PySide6.QtGui import QCloseEvent, QIcon, QPixmap
from PySide6.QtWidgets import (
    QApplication,
    QButtonGroup,
    QComboBox,
    QFrame,
    QHBoxLayout,
    QLabel,
    QMainWindow,
    QMessageBox,
    QPushButton,
    QStackedWidget,
    QVBoxLayout,
    QWidget,
)

from .assets_path import assets_dir
from .ble_coordinator import BleDeviceCoordinator
from .database import DatabaseManager
from .google_health_sync import GoogleHealthCoordinator
from .reminders import ReminderScheduler
from .ui.dashboard_view import DashboardView
from .ui.devices_view import DevicesView
from .ui.dialogs import AddReadingDialog
from .ui.history_view import HistoryView
from .ui.medications_view import MedicationsView
from .ui.reminders_view import RemindersView
from .ui.settings_view import SettingsView
from .ui.trends_view import TrendsView


class MainWindow(QMainWindow):
    def __init__(self, db: DatabaseManager):
        super().__init__()
        self.db = db
        self.active_profile_id = 1
        self.gh_coordinator = GoogleHealthCoordinator(self)
        self.ble_coordinator = BleDeviceCoordinator(self.db, self.active_profile_id, parent=self)
        self.reminder_scheduler = ReminderScheduler(self.db)

        # Check existing profiles
        profiles = self.db.list_profiles()
        if profiles:
            self.active_profile_id = profiles[0]["id"]

        self.setWindowTitle("Health & Vitals")
        self.resize(1180, 780)
        self.setMinimumSize(960, 640)

        app_icon_path = assets_dir() / "health_vitals_icon.png"
        if app_icon_path.is_file():
            self.setWindowIcon(QIcon(str(app_icon_path)))

        self._apply_global_styles()
        self._init_ui()

    def _apply_global_styles(self):
        self.setStyleSheet("""
            QMainWindow {
                background-color: #171A21;
            }
            QWidget {
                color: #ECEFF1;
                font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Helvetica, Arial, sans-serif;
            }
            QToolTip {
                color: #1A1612;
                background-color: #FFFDF8;
                border: 1px solid #C4BBA8;
                padding: 6px;
                font-size: 14px;
            }
            QScrollBar:vertical {
                border: none;
                background: #171A21;
                width: 8px;
                border-radius: 4px;
            }
            QScrollBar::handle:vertical {
                background: #37474F;
                min-height: 20px;
                border-radius: 4px;
            }
            QScrollBar::handle:vertical:hover {
                background: #009688;
            }
            QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
                height: 0px;
            }
        """)

    def _apply_nav_icon(self, button: QPushButton, normal: str, selected: str, checked: bool) -> None:
        icon_file = selected if checked else normal
        button.setProperty("icon_file", icon_file)
        icon_path = assets_dir() / icon_file
        if icon_path.is_file():
            button.setIcon(QIcon(str(icon_path)))
            button.setIconSize(QSize(20, 20))

    def _init_ui(self):
        central_widget = QWidget()
        self.setCentralWidget(central_widget)

        main_layout = QHBoxLayout(central_widget)
        main_layout.setContentsMargins(0, 0, 0, 0)
        main_layout.setSpacing(0)

        # Left Sidebar
        sidebar = QFrame()
        sidebar.setFixedWidth(240)
        sidebar.setStyleSheet("""
            QFrame {
                background-color: #1D212A;
                border-right: 1px solid #2B3240;
            }
        """)
        s_layout = QVBoxLayout(sidebar)
        s_layout.setContentsMargins(16, 20, 16, 20)
        s_layout.setSpacing(10)

        # Logo Header
        logo_layout = QHBoxLayout()
        logo_label = QLabel()
        logo_path = assets_dir() / "health_vitals_logo.png"
        if logo_path.is_file():
            logo_pix = QPixmap(str(logo_path)).scaled(
                208, 42, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation
            )
            logo_label.setPixmap(logo_pix)
        else:
            logo_label.setText("Health & Vitals")
            logo_label.setStyleSheet("font-size: 18px; font-weight: bold; color: #FF1744;")
        logo_layout.addWidget(logo_label)
        logo_layout.addStretch()
        s_layout.addLayout(logo_layout)

        # Subtitle
        sub_title = QLabel("Connected Health Desktop")
        sub_title.setStyleSheet("font-size: 11px; color: #78909C; margin-bottom: 12px;")
        s_layout.addWidget(sub_title)

        # Profile Quick Selector in Sidebar
        prof_box = QFrame()
        prof_box.setStyleSheet("""
            QFrame {
                background-color: #262C38;
                border-radius: 8px;
                padding: 6px;
                margin-bottom: 10px;
            }
        """)
        pb_layout = QVBoxLayout(prof_box)
        pb_layout.setContentsMargins(8, 6, 8, 6)
        pb_layout.setSpacing(4)

        p_lbl = QLabel("CURRENT PROFILE")
        p_lbl.setStyleSheet("font-size: 10px; font-weight: bold; color: #80CBC4;")
        pb_layout.addWidget(p_lbl)

        self.sidebar_profile_combo = QComboBox()
        self.sidebar_profile_combo.setStyleSheet("""
            QComboBox {
                background-color: transparent;
                color: #FFFFFF;
                border: none;
                font-size: 13px;
                font-weight: bold;
                padding: 2px 4px;
            }
        """)
        self.sidebar_profile_combo.currentIndexChanged.connect(self._on_sidebar_profile_changed)
        pb_layout.addWidget(self.sidebar_profile_combo)
        s_layout.addWidget(prof_box)

        # Navigation Buttons
        self.nav_group = QButtonGroup(self)
        self.nav_buttons = []

        nav_items = [
            ("Dashboard", "tab_icon_home.png", "tab_icon_home_sel.png", 0),
            ("History", "tab_icon_history.png", "tab_icon_history_sel.png", 1),
            ("Trends & Charts", "tab_icon_reports.png", "tab_icon_reports_sel.png", 2),
            ("Devices & BLE", "tab_icon_devices.png", "tab_icon_devices_sel.png", 3),
            ("Settings & Cloud", "tab_icon_menu.png", "tab_icon_menu_sel.png", 4),
            ("Reminders", "icon_bell.png", "icon_bell.png", 5),
            ("Medications", "icon_medication.png", "icon_medication.png", 6),
        ]

        for text, icon_file, selected_icon, index in nav_items:
            btn = QPushButton(text)
            btn.setCheckable(True)
            btn.toggled.connect(
                lambda checked, b=btn, normal=icon_file, selected=selected_icon: self._apply_nav_icon(
                    b, normal, selected, checked
                )
            )
            self._apply_nav_icon(btn, icon_file, selected_icon, False)
            btn.setStyleSheet("""
                QPushButton {
                    background-color: transparent;
                    color: #B0BEC5;
                    border: none;
                    border-radius: 8px;
                    padding: 10px 14px;
                    text-align: left;
                    font-size: 13px;
                    font-weight: 500;
                }
                QPushButton:hover {
                    background-color: #272E3B;
                    color: #ECEFF1;
                }
                QPushButton:checked {
                    background-color: #009688;
                    color: #FFFFFF;
                    font-weight: bold;
                }
            """)
            btn.clicked.connect(lambda _, idx=index: self._switch_view(idx))
            self.nav_group.addButton(btn)
            self.nav_buttons.append(btn)
            s_layout.addWidget(btn)

        self.nav_buttons[0].setChecked(True)

        s_layout.addStretch()

        # Quick Log Button in Sidebar
        log_btn = QPushButton("+ Quick Log Vital")
        log_btn.setStyleSheet("""
            QPushButton {
                background-color: #00897B;
                color: white;
                border: none;
                border-radius: 8px;
                padding: 11px;
                font-size: 13px;
                font-weight: bold;
            }
            QPushButton:hover { background-color: #00796B; }
        """)
        log_btn.clicked.connect(lambda: self._open_log_dialog("blood_pressure"))
        s_layout.addWidget(log_btn)

        # Version stamp
        ver_lbl = QLabel("Health & Vitals v3.12.11")
        ver_lbl.setStyleSheet("font-size: 10px; color: #546E7A; text-align: center; margin-top: 6px;")
        ver_lbl.setAlignment(Qt.AlignmentFlag.AlignCenter)
        s_layout.addWidget(ver_lbl)

        main_layout.addWidget(sidebar)

        # Right Content Area (QStackedWidget)
        self.stack = QStackedWidget()
        self.stack.setStyleSheet("background-color: #171A21;")

        # Views
        self.dashboard_view = DashboardView(self.db, self.active_profile_id)
        self.history_view = HistoryView(self.db, self.active_profile_id)
        self.trends_view = TrendsView(self.db, self.active_profile_id)
        self.devices_view = DevicesView(
            self.db, self.active_profile_id, ble_coordinator=self.ble_coordinator
        )
        self.settings_view = SettingsView(
            self.db, self.active_profile_id, gh_coordinator=self.gh_coordinator
        )
        self.reminders_view = RemindersView(self.db, self.active_profile_id)
        self.medications_view = MedicationsView(self.db, self.active_profile_id)

        # Signals
        self.dashboard_view.open_log_dialog.connect(self._open_log_dialog)
        self.dashboard_view.switch_to_trends.connect(self._switch_to_trends_vital)
        self.dashboard_view.switch_to_history.connect(self._switch_to_history_vital)
        self.history_view.open_log_dialog.connect(self._open_log_dialog)
        self.devices_view.reading_synced.connect(self._refresh_all_views)
        self.settings_view.profile_changed.connect(self._set_active_profile)

        self.stack.addWidget(self.dashboard_view)
        self.stack.addWidget(self.history_view)
        self.stack.addWidget(self.trends_view)
        self.stack.addWidget(self.devices_view)
        self.stack.addWidget(self.settings_view)
        self.stack.addWidget(self.reminders_view)
        self.stack.addWidget(self.medications_view)

        main_layout.addWidget(self.stack)

        self._refresh_profile_list()
        self._refresh_all_views()
        self._reminder_dialog_open = False
        self.reminder_timer = QTimer(self)
        self.reminder_timer.setInterval(30_000)
        self.reminder_timer.timeout.connect(self._check_reminders)
        self.reminder_timer.start()
        QTimer.singleShot(2_000, self._check_reminders)

    def _switch_view(self, index: int):
        self.stack.setCurrentIndex(index)
        self.nav_buttons[index].setChecked(True)
        # Refresh current view
        curr = self.stack.currentWidget()
        refresh_fn = getattr(curr, "refresh", None)
        if callable(refresh_fn):
            refresh_fn(self.active_profile_id)

    def _switch_to_trends_vital(self, vital_key: str):
        self.trends_view.select_vital(vital_key)
        self._switch_view(2)

    def _switch_to_history_vital(self, vital_key: str):
        self.history_view.select_type(vital_key)
        self._switch_view(1)

    def _open_log_dialog(self, initial_type: str = "blood_pressure"):
        dlg = AddReadingDialog(self.active_profile_id, initial_type=initial_type, parent=self)
        if dlg.exec():
            reading = dlg.get_reading()
            self.db.add_reading(reading)
            self._refresh_all_views()

    def _refresh_all_views(self):
        self.dashboard_view.refresh(self.active_profile_id)
        self.history_view.refresh(self.active_profile_id)
        self.trends_view.refresh(self.active_profile_id)
        self.devices_view.refresh(self.active_profile_id)
        self.settings_view.refresh(self.active_profile_id)
        self.reminders_view.refresh(self.active_profile_id)
        self.medications_view.refresh(self.active_profile_id)
        self._trigger_google_health_autosync()

    @property
    def gh_sync_worker(self):
        return self.gh_coordinator.sync_worker

    def _trigger_google_health_autosync(self):
        readings = self.db.get_all_readings(self.active_profile_id)
        self.gh_coordinator.sync_readings(readings, auto=True)

    def closeEvent(self, event: QCloseEvent):
        """Stop meter auto-sync, then join workers that can still be running."""
        self.hide()
        if hasattr(self, "reminder_timer"):
            self.reminder_timer.stop()
        self.ble_coordinator.shutdown()
        self.gh_coordinator.shutdown()
        super().closeEvent(event)

    @classmethod
    def _join_thread(cls, worker: object, timeout_ms: int = 1500) -> None:
        running = getattr(worker, "isRunning", None)
        if not callable(running) or not running():
            return
        cancel = getattr(worker, "cancel", None)
        if callable(cancel):
            cancel()
        interrupt = getattr(worker, "requestInterruption", None)
        if callable(interrupt):
            interrupt()
        wait = getattr(worker, "wait", None)
        if not callable(wait):
            return
        slice_ms = 40
        elapsed = 0
        while worker.isRunning() and elapsed < timeout_ms:
            QApplication.processEvents()
            if wait(slice_ms):
                return
            elapsed += slice_ms
        if worker.isRunning():
            terminate = getattr(worker, "terminate", None)
            if callable(terminate):
                terminate()
                wait(200)

    def _refresh_profile_list(self):
        self.sidebar_profile_combo.blockSignals(True)
        self.sidebar_profile_combo.clear()
        profiles = self.db.list_profiles()
        curr_idx = 0
        for i, p in enumerate(profiles):
            self.sidebar_profile_combo.addItem(p["name"], p["id"])
            if p["id"] == self.active_profile_id:
                curr_idx = i
        self.sidebar_profile_combo.setCurrentIndex(curr_idx)
        self.sidebar_profile_combo.blockSignals(False)

    def _on_sidebar_profile_changed(self):
        pid = self.sidebar_profile_combo.currentData()
        if pid:
            self._set_active_profile(pid)

    def _check_reminders(self):
        if self._reminder_dialog_open:
            return
        now = datetime.now().astimezone()
        self._reminder_dialog_open = True
        try:
            processed = self.reminder_scheduler.process_due(
                self.active_profile_id, now, self._prompt_reminder
            )
        finally:
            self._reminder_dialog_open = False
        if processed:
            self.reminders_view.refresh(self.active_profile_id)
            self.medications_view.refresh(self.active_profile_id)

    def _prompt_reminder(self, reminder: dict) -> str:
        box = QMessageBox(self)
        box.setWindowTitle("Reminder")
        subject = reminder.get("subject") or ""
        box.setText(f"{reminder['title']}\n{reminder['time_hhmm']}  {subject}".strip())
        done = box.addButton("Done", QMessageBox.ButtonRole.AcceptRole)
        snooze = box.addButton("Snooze 15 min", QMessageBox.ButtonRole.ActionRole)
        box.addButton("Dismiss", QMessageBox.ButtonRole.RejectRole)
        box.exec()
        clicked = box.clickedButton()
        if clicked == done:
            return "done"
        if clicked == snooze:
            return "snooze"
        return "dismiss"

    def _set_active_profile(self, profile_id: int):
        self.active_profile_id = profile_id
        self._refresh_profile_list()
        self._refresh_all_views()
