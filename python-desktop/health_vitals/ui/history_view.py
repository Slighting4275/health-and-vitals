"""History and logbook view for browsing, filtering, deleting, and exporting health records."""

from PySide6.QtCore import QSize, Qt, Signal
from PySide6.QtGui import QColor, QFont, QIcon
from PySide6.QtWidgets import (
    QAbstractItemView,
    QComboBox,
    QFileDialog,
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

from ..assets_path import assets_dir
from ..database import DatabaseManager
from ..models import VITAL_CONFIGS, Reading
from .reading_details import ReadingDetailsDialog


class HistoryView(QWidget):
    open_log_dialog = Signal(str)

    def __init__(self, db: DatabaseManager, profile_id: int, parent: QWidget | None = None):
        super().__init__(parent)
        self.db = db
        self.profile_id = profile_id
        self._shown: list[Reading] = []

        layout = QVBoxLayout(self)
        layout.setContentsMargins(24, 20, 24, 20)
        layout.setSpacing(16)

        # Top Control Bar
        top_bar = QHBoxLayout()
        top_bar.setSpacing(12)

        self.title_label = QLabel("Measurement History")
        self.title_label.setStyleSheet("font-size: 20px; font-weight: bold; color: #FFFFFF;")
        top_bar.addWidget(self.title_label)
        top_bar.addStretch()

        # Type Filter
        self.type_filter = QComboBox()
        self.type_filter.addItem("All Measurements", "all")
        for k, v in VITAL_CONFIGS.items():
            self.type_filter.addItem(v["title"], k)
        self.type_filter.setStyleSheet("""
            QComboBox {
                background-color: #272C36; color: #ECEFF1; border: 1px solid #3A4252;
                border-radius: 6px; padding: 6px 12px; font-size: 13px; min-width: 160px;
            }
        """)
        self.type_filter.currentIndexChanged.connect(self._apply_filter)
        top_bar.addWidget(self.type_filter)

        # Search box
        self.search_edit = QLineEdit()
        self.search_edit.setPlaceholderText("Filter notes or device...")
        self.search_edit.setStyleSheet("""
            QLineEdit {
                background-color: #272C36; color: #ECEFF1; border: 1px solid #3A4252;
                border-radius: 6px; padding: 6px 12px; font-size: 13px; min-width: 180px;
            }
        """)
        self.search_edit.textChanged.connect(self._apply_filter)
        top_bar.addWidget(self.search_edit)

        # Add Reading button
        self.add_btn = QPushButton("+ Add Record")
        self.add_btn.setStyleSheet("""
            QPushButton {
                background-color: #009688; color: white; border: none;
                border-radius: 6px; padding: 7px 14px; font-weight: bold; font-size: 13px;
            }
            QPushButton:hover { background-color: #00796B; }
        """)
        self.add_btn.clicked.connect(self._on_add_clicked)
        top_bar.addWidget(self.add_btn)

        layout.addLayout(top_bar)

        # Table Widget
        self.table = QTableWidget()
        self.table.setColumnCount(8)
        self.table.setHorizontalHeaderLabels(
            ["Date & Time", "Measurement", "Value", "Status", "Tag", "Device Source", "Notes", "Action"]
        )
        self.table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.Interactive)
        self.table.horizontalHeader().setStretchLastSection(True)
        self.table.verticalHeader().setVisible(False)
        self.table.setAlternatingRowColors(True)
        self.table.setSelectionBehavior(QAbstractItemView.SelectionBehavior.SelectRows)
        self.table.setEditTriggers(QAbstractItemView.EditTrigger.NoEditTriggers)
        self.table.setIconSize(QSize(22, 22))
        self.table.verticalHeader().setDefaultSectionSize(36)
        self.table.cellDoubleClicked.connect(self._open_details)
        self.table.setStyleSheet("""
            QTableWidget {
                background-color: #1E222B;
                color: #ECEFF1;
                gridline-color: #2E3644;
                border: 1px solid #333A48;
                border-radius: 8px;
            }
            QTableWidget::item { padding: 6px 10px; }
            QTableWidget::item:alternate { background-color: #232833; }
            QTableWidget::item:selected { background-color: #004D40; color: #FFFFFF; }
            QHeaderView::section {
                background-color: #171A21;
                color: #B0BEC5;
                padding: 8px;
                border: none;
                border-bottom: 2px solid #009688;
                font-weight: bold;
            }
        """)
        layout.addWidget(self.table)

        # Bottom Bar: Stats and Export Buttons
        bottom_bar = QHBoxLayout()
        self.status_count_label = QLabel("Showing 0 records")
        self.status_count_label.setStyleSheet("color: #90A4AE; font-size: 13px;")
        bottom_bar.addWidget(self.status_count_label)
        bottom_bar.addStretch()

        btn_export_csv = QPushButton("Export to CSV")
        btn_export_csv.setStyleSheet("""
            QPushButton {
                background-color: #37474F; color: #ECEFF1; border: 1px solid #455A64;
                border-radius: 6px; padding: 6px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #455A64; }
        """)
        btn_export_csv.clicked.connect(self._export_csv)
        bottom_bar.addWidget(btn_export_csv)

        btn_export_json = QPushButton("Export to JSON")
        btn_export_json.setStyleSheet("""
            QPushButton {
                background-color: #37474F; color: #ECEFF1; border: 1px solid #455A64;
                border-radius: 6px; padding: 6px 14px; font-size: 12px; font-weight: bold;
            }
            QPushButton:hover { background-color: #455A64; }
        """)
        btn_export_json.clicked.connect(self._export_json)
        bottom_bar.addWidget(btn_export_json)

        layout.addLayout(bottom_bar)

    def select_type(self, vital_key: str) -> None:
        """Show history for one measurement. Unknown keys leave the current filter."""
        index = self.type_filter.findData(vital_key)
        if index < 0:
            return
        self.search_edit.blockSignals(True)
        self.search_edit.clear()
        self.search_edit.blockSignals(False)
        if self.type_filter.currentIndex() != index:
            self.type_filter.setCurrentIndex(index)
        else:
            self.refresh()

    def _on_add_clicked(self):
        vital_type = self.type_filter.currentData()
        if vital_type == "all":
            vital_type = "blood_pressure"
        self.open_log_dialog.emit(vital_type)

    def _apply_filter(self) -> None:
        """Reload the table. The combo index and the search text are not a profile id."""
        self.refresh()

    def refresh(self, profile_id: int | None = None):
        if profile_id is not None:
            self.profile_id = profile_id

        f_type = self.type_filter.currentData()
        search_kw = self.search_edit.text().strip().lower()

        readings = self.db.get_all_readings(self.profile_id, filter_type=f_type, limit=500)

        # Filter by keyword if any
        if search_kw:
            readings = [
                r
                for r in readings
                if search_kw in r.note.lower() or search_kw in r.device_source.lower() or search_kw in r.tag.lower()
            ]

        self.table.setRowCount(len(readings))
        self._shown = readings
        icons = assets_dir()

        for row, r in enumerate(readings):
            # Time
            time_item = QTableWidgetItem(r.timestamp.strftime("%Y-%m-%d %H:%M"))
            time_item.setTextAlignment(Qt.AlignmentFlag.AlignCenter)
            self.table.setItem(row, 0, time_item)

            # Measurement Type with icon
            cfg = VITAL_CONFIGS.get(r.reading_type, {"title": r.reading_type.title(), "icon": "icon_health.png"})
            type_item = QTableWidgetItem(cfg["title"])
            icon_path = icons / cfg.get("icon", "icon_health.png")
            if icon_path.is_file():
                type_item.setIcon(QIcon(str(icon_path)))
            self.table.setItem(row, 1, type_item)

            # Value
            val_item = QTableWidgetItem(r.display_value)
            val_item.setFont(QFont("Inter", 10, QFont.Weight.Bold))
            self.table.setItem(row, 2, val_item)

            # Status Badge
            status_text, color_hex = r.clinical_status
            status_item = QTableWidgetItem(status_text)
            status_item.setForeground(QColor(color_hex))
            status_item.setFont(QFont("Inter", 9, QFont.Weight.Bold))
            status_item.setTextAlignment(Qt.AlignmentFlag.AlignCenter)
            self.table.setItem(row, 3, status_item)

            # Tag
            tag_item = QTableWidgetItem(r.tag)
            tag_item.setForeground(QColor("#90A4AE"))
            self.table.setItem(row, 4, tag_item)

            # Device
            dev_item = QTableWidgetItem(r.device_source)
            dev_item.setForeground(QColor("#B0BEC5"))
            self.table.setItem(row, 5, dev_item)

            # Notes
            note_item = QTableWidgetItem(r.note)
            self.table.setItem(row, 6, note_item)

            action = QWidget()
            action_layout = QHBoxLayout(action)
            action_layout.setContentsMargins(2, 2, 2, 2)
            action_layout.setSpacing(4)
            details_btn = QPushButton("Details")
            details_btn.setStyleSheet("""
                QPushButton {
                    background-color: #37474F; color: white; border: none;
                    border-radius: 4px; padding: 3px 8px; font-size: 11px; font-weight: bold;
                }
                QPushButton:hover { background-color: #455A64; }
            """)
            details_btn.clicked.connect(lambda _, idx=row: self._open_details(idx))
            action_layout.addWidget(details_btn)
            del_btn = QPushButton("Delete")
            del_btn.setStyleSheet("""
                QPushButton {
                    background-color: #C62828; color: white; border: none;
                    border-radius: 4px; padding: 3px 8px; font-size: 11px;
                }
                QPushButton:hover { background-color: #B71C1C; }
            """)
            del_btn.clicked.connect(lambda _, rid=r.id: self._delete_record(rid))
            action_layout.addWidget(del_btn)
            self.table.setCellWidget(row, 7, action)

        self.table.setColumnWidth(0, 150)
        self.table.setColumnWidth(1, 170)
        self.table.setColumnWidth(2, 160)
        self.table.setColumnWidth(3, 110)
        self.table.setColumnWidth(4, 120)
        self.table.setColumnWidth(5, 140)
        self.table.setColumnWidth(6, 160)
        self.table.setColumnWidth(7, 150)

        self.status_count_label.setText(f"Showing {len(readings)} records")

    def _open_details(self, index: int, _column: int = 0) -> None:
        if index < 0 or index >= len(self._shown):
            return
        dialog = ReadingDetailsDialog(self.db, self._shown, index, parent=self)
        dialog.exec()
        self.refresh()

    def _delete_record(self, reading_id: int | None):
        if reading_id is None:
            return
        reply = QMessageBox.question(
            self,
            "Confirm Delete",
            "Are you sure you want to delete this health reading?",
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
        )
        if reply == QMessageBox.StandardButton.Yes:
            self.db.delete_reading(reading_id)
            self.refresh()

    def _export_csv(self):
        path, _ = QFileDialog.getSaveFileName(self, "Export CSV", "health_vitals_export.csv", "CSV Files (*.csv)")
        if path:
            count = self.db.export_csv(self.profile_id, path)
            QMessageBox.information(self, "Export Successful", f"Exported {count} records to:\n{path}")

    def _export_json(self):
        path, _ = QFileDialog.getSaveFileName(self, "Export JSON", "health_vitals_export.json", "JSON Files (*.json)")
        if path:
            count = self.db.export_json(self.profile_id, path)
            QMessageBox.information(self, "Export Successful", f"Exported {count} records to:\n{path}")
