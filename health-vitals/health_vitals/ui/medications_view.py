"""Local medication list and dose log.

Health & Vitals Health's free Medications menu item. Doses stay in the local database.
"""

from datetime import datetime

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
    QVBoxLayout,
    QWidget,
)

from ..database import DatabaseManager
from ..models import MEDICATION_CATEGORIES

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
    QLineEdit, QComboBox {
        background-color: #272C36; color: #FFFFFF;
        border: 1px solid #3A4252; border-radius: 6px; padding: 6px 10px;
    }
"""


class AddMedicationDialog(QDialog):
    def __init__(self, parent: QWidget | None = None):
        super().__init__(parent)
        self.setWindowTitle("Add Medication")
        self.setMinimumWidth(420)
        self.setStyleSheet(_FIELD_STYLE)
        layout = QVBoxLayout(self)
        form = QFormLayout()
        self.name_edit = QLineEdit()
        form.addRow("Name:", self.name_edit)
        self.dose_edit = QLineEdit()
        self.dose_edit.setPlaceholderText("10 mg")
        form.addRow("Dose:", self.dose_edit)
        self.category_combo = QComboBox()
        self.category_combo.addItems(MEDICATION_CATEGORIES)
        self.category_combo.setCurrentText("Other")
        form.addRow("Category:", self.category_combo)
        self.note_edit = QLineEdit()
        form.addRow("Note:", self.note_edit)
        layout.addLayout(form)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel)
        buttons.accepted.connect(self._accept_if_valid)
        buttons.rejected.connect(self.reject)
        layout.addWidget(buttons)

    def _accept_if_valid(self):
        if not self.name_edit.text().strip():
            QMessageBox.warning(self, "Medication", "Enter a name.")
            return
        self.accept()

    def values(self) -> dict[str, str]:
        return {
            "name": self.name_edit.text().strip(),
            "dose": self.dose_edit.text().strip(),
            "category": self.category_combo.currentText(),
            "note": self.note_edit.text().strip(),
        }


class MedicationsView(QWidget):
    def __init__(self, db: DatabaseManager, profile_id: int, parent: QWidget | None = None):
        super().__init__(parent)
        self.db = db
        self.profile_id = profile_id

        layout = QVBoxLayout(self)
        layout.setContentsMargins(24, 20, 24, 20)
        layout.setSpacing(12)

        header = QHBoxLayout()
        title = QLabel("Medications")
        title.setStyleSheet("font-size: 20px; font-weight: bold; color: #FFFFFF;")
        header.addWidget(title)
        header.addStretch()
        add_btn = QPushButton("+ Add Medication")
        add_btn.setStyleSheet(
            "QPushButton { background-color: #009688; color: white; border: none; "
            "border-radius: 6px; padding: 7px 14px; font-weight: bold; }"
        )
        add_btn.clicked.connect(self._add_medication)
        header.addWidget(add_btn)
        layout.addLayout(header)

        self.table = QTableWidget(0, 5)
        self.table.setHorizontalHeaderLabels(["Name", "Dose", "Category", "", ""])
        self.table.verticalHeader().setVisible(False)
        self.table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
        self.table.setSelectionMode(QTableWidget.SelectionMode.NoSelection)
        self.table.setStyleSheet(_TABLE_STYLE)
        self.table.horizontalHeader().setSectionResizeMode(0, QHeaderView.ResizeMode.Stretch)
        layout.addWidget(self.table, stretch=3)

        doses_label = QLabel("Taken")
        doses_label.setStyleSheet("font-size: 16px; font-weight: bold; color: #FFFFFF;")
        layout.addWidget(doses_label)
        self.doses = QTableWidget(0, 3)
        self.doses.setHorizontalHeaderLabels(["When", "Medication", "Dose"])
        self.doses.verticalHeader().setVisible(False)
        self.doses.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
        self.doses.setSelectionMode(QTableWidget.SelectionMode.NoSelection)
        self.doses.setStyleSheet(_TABLE_STYLE)
        self.doses.horizontalHeader().setSectionResizeMode(1, QHeaderView.ResizeMode.Stretch)
        layout.addWidget(self.doses, stretch=2)

    def refresh(self, profile_id: int | None = None):
        if profile_id is not None:
            self.profile_id = profile_id
        meds = self.db.list_medications(self.profile_id)
        self.table.setRowCount(len(meds))
        for row_index, med in enumerate(meds):
            self.table.setItem(row_index, 0, QTableWidgetItem(med["name"]))
            self.table.setItem(row_index, 1, QTableWidgetItem(med["dose"]))
            self.table.setItem(row_index, 2, QTableWidgetItem(med["category"]))
            taken = QPushButton("Taken")
            taken.setStyleSheet(
                "QPushButton { background-color: #00897B; color: white; border: none; "
                "border-radius: 4px; padding: 3px 8px; }"
            )
            taken.clicked.connect(lambda _, mid=med["id"]: self._log_dose(mid))
            self.table.setCellWidget(row_index, 3, taken)
            delete_btn = QPushButton("Delete")
            delete_btn.setStyleSheet(
                "QPushButton { background-color: #C62828; color: white; border: none; "
                "border-radius: 4px; padding: 3px 8px; }"
            )
            delete_btn.clicked.connect(lambda _, mid=med["id"]: self._delete(mid))
            self.table.setCellWidget(row_index, 4, delete_btn)

        doses = self.db.list_medication_doses(self.profile_id)
        self.doses.setRowCount(len(doses))
        for row_index, dose in enumerate(doses):
            taken_at = dose["taken_at"].replace("T", " ")[:16]
            self.doses.setItem(row_index, 0, QTableWidgetItem(taken_at))
            self.doses.setItem(row_index, 1, QTableWidgetItem(dose.get("medication_name") or ""))
            self.doses.setItem(row_index, 2, QTableWidgetItem(dose.get("medication_dose") or ""))

    def _add_medication(self):
        dialog = AddMedicationDialog(self)
        if not dialog.exec():
            return
        values = dialog.values()
        self.db.add_medication(
            self.profile_id, values["name"], values["dose"], values["category"], values["note"]
        )
        self.refresh()

    def _log_dose(self, medication_id: int):
        self.db.log_medication_dose(medication_id, self.profile_id, datetime.now().astimezone())
        self.refresh()

    def _delete(self, medication_id: int):
        self.db.delete_medication(medication_id)
        self.refresh()
