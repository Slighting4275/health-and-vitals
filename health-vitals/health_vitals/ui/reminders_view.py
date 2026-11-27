"""Local reminders for measurements and medications.

Health & Vitals Health's free Reminders menu item. Alerts fire while the desktop app is open.
"""

from datetime import datetime, time

from PySide6.QtCore import Qt, QTime
from PySide6.QtWidgets import (
    QComboBox,
    QDialog,
    QDialogButtonBox,
    QFormLayout,
    QHBoxLayout,
    QHeaderView,
    QLabel,
    QLineEdit,
    QMessageBox,
    QPushButton,
    QTableWidget,
    QTableWidgetItem,
    QTimeEdit,
    QVBoxLayout,
    QWidget,
)

from ..database import DatabaseManager
from ..models import VITAL_CONFIGS

_TABLE_STYLE = """
    QTableWidget {
        background-color: #1E222B; color: #ECEFF1;
        gridline-color: #2E3644; border: 1px solid #333A48; border-radius: 8px;
    }
    QTableWidget::item { padding: 6px 10px; }
    QHeaderView::section {
        background-color: #171A21; color: #B0BEC5; padding: 8px; border: none;
        border-bottom: 2px solid #009688; font-weight: bold;
    }
"""

_FIELD_STYLE = """
    QDialog { background-color: #1E222B; color: #ECEFF1; }
    QLabel { color: #ECEFF1; font-size: 13px; }
    QLineEdit, QComboBox, QTimeEdit {
        background-color: #272C36; color: #FFFFFF;
        border: 1px solid #3A4252; border-radius: 6px; padding: 6px 10px;
    }
"""


class AddReminderDialog(QDialog):
    def __init__(self, subjects_for_kind, parent: QWidget | None = None):
        super().__init__(parent)
        self._subjects_for_kind = subjects_for_kind
        self.setWindowTitle("Add Reminder")
        self.setMinimumWidth(420)
        self.setStyleSheet(_FIELD_STYLE)

        layout = QVBoxLayout(self)
        form = QFormLayout()
        self.title_edit = QLineEdit()
        self.title_edit.setPlaceholderText("Check blood glucose")
        form.addRow("Title:", self.title_edit)

        self.kind_combo = QComboBox()
        self.kind_combo.addItem("Measurement", "measurement")
        self.kind_combo.addItem("Medication", "medication")
        self.kind_combo.currentIndexChanged.connect(self._fill_subjects)
        form.addRow("Kind:", self.kind_combo)

        self.subject_combo = QComboBox()
        self.subject_combo.setEditable(True)
        form.addRow("For:", self.subject_combo)

        self.time_edit = QTimeEdit(QTime(8, 0))
        self.time_edit.setDisplayFormat("HH:mm")
        form.addRow("Time:", self.time_edit)
        layout.addLayout(form)

        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel)
        buttons.accepted.connect(self._accept_if_valid)
        buttons.rejected.connect(self.reject)
        layout.addWidget(buttons)
        self._fill_subjects()

    def _fill_subjects(self):
        kind = self.kind_combo.currentData()
        current = self.subject_combo.currentText()
        self.subject_combo.clear()
        self.subject_combo.addItems(self._subjects_for_kind(kind))
        if current:
            self.subject_combo.setCurrentText(current)

    def _accept_if_valid(self):
        if not self.title_edit.text().strip():
            QMessageBox.warning(self, "Reminder", "Enter a title.")
            return
        self.accept()

    def values(self) -> dict[str, str]:
        clock: time = self.time_edit.time().toPython()
        return {
            "title": self.title_edit.text().strip(),
            "kind": self.kind_combo.currentData(),
            "subject": self.subject_combo.currentText().strip(),
            "time_hhmm": f"{clock.hour:02d}:{clock.minute:02d}",
        }


class RemindersView(QWidget):
    def __init__(self, db: DatabaseManager, profile_id: int, parent: QWidget | None = None):
        super().__init__(parent)
        self.db = db
        self.profile_id = profile_id

        layout = QVBoxLayout(self)
        layout.setContentsMargins(24, 20, 24, 20)
        layout.setSpacing(12)

        header = QHBoxLayout()
        title = QLabel("Reminders")
        title.setStyleSheet("font-size: 20px; font-weight: bold; color: #FFFFFF;")
        header.addWidget(title)
        header.addStretch()
        add_btn = QPushButton("+ Add Reminder")
        add_btn.setStyleSheet(
            "QPushButton { background-color: #009688; color: white; border: none; "
            "border-radius: 6px; padding: 7px 14px; font-weight: bold; }"
        )
        add_btn.clicked.connect(self._add_reminder)
        header.addWidget(add_btn)
        layout.addLayout(header)

        hint = QLabel("Reminders appear while Health & Vitals is open. Done hides one for the rest of the day.")
        hint.setStyleSheet("color: #90A4AE; font-size: 12px;")
        hint.setWordWrap(True)
        layout.addWidget(hint)

        self.table = QTableWidget(0, 6)
        self.table.setHorizontalHeaderLabels(["Time", "Title", "Kind", "For", "Today", ""])
        self.table.verticalHeader().setVisible(False)
        self.table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
        self.table.setSelectionMode(QTableWidget.SelectionMode.NoSelection)
        self.table.setStyleSheet(_TABLE_STYLE)
        self.table.horizontalHeader().setSectionResizeMode(1, QHeaderView.ResizeMode.Stretch)
        layout.addWidget(self.table)

    def refresh(self, profile_id: int | None = None):
        if profile_id is not None:
            self.profile_id = profile_id
        rows = self.db.list_reminders(self.profile_id)
        today = datetime.now().astimezone().date().isoformat()
        self.table.setRowCount(len(rows))
        for row_index, reminder in enumerate(rows):
            self.table.setItem(row_index, 0, QTableWidgetItem(reminder["time_hhmm"]))
            self.table.setItem(row_index, 1, QTableWidgetItem(reminder["title"]))
            kind_label = "Medication" if reminder["kind"] == "medication" else "Measurement"
            self.table.setItem(row_index, 2, QTableWidgetItem(kind_label))
            self.table.setItem(row_index, 3, QTableWidgetItem(reminder["subject"]))
            done = "Done" if reminder.get("last_done") == today else ""
            if not reminder["enabled"]:
                done = "Off"
            status = QTableWidgetItem(done)
            status.setTextAlignment(Qt.AlignmentFlag.AlignCenter)
            self.table.setItem(row_index, 4, status)

            delete_btn = QPushButton("Delete")
            delete_btn.setStyleSheet(
                "QPushButton { background-color: #C62828; color: white; border: none; "
                "border-radius: 4px; padding: 3px 8px; }"
            )
            delete_btn.clicked.connect(lambda _, rid=reminder["id"]: self._delete(rid))
            self.table.setCellWidget(row_index, 5, delete_btn)
        self.table.setColumnWidth(0, 70)
        self.table.setColumnWidth(2, 120)
        self.table.setColumnWidth(4, 70)
        self.table.setColumnWidth(5, 80)

    def _subjects(self, kind: str) -> list[str]:
        if kind == "medication":
            return [item["name"] for item in self.db.list_medications(self.profile_id)]
        return [config["title"] for config in VITAL_CONFIGS.values()]

    def _add_reminder(self):
        dialog = AddReminderDialog(self._subjects, self)
        if not dialog.exec():
            return
        values = dialog.values()
        self.db.add_reminder(
            self.profile_id,
            values["title"],
            values["kind"],
            values["subject"],
            values["time_hhmm"],
        )
        self.refresh()

    def _delete(self, reminder_id: int):
        self.db.delete_reminder(reminder_id)
        self.refresh()
