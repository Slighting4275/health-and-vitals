"""Details dialog for one stored reading.

Blood pressure uses the systolic/diastolic zone grid. Glucose uses the ADA
type 2 target cards. Every saved test is marked. The open reading is highlighted.
"""

from PySide6.QtCore import QEvent, Qt
from PySide6.QtGui import QGuiApplication, QIcon, QPixmap, QShowEvent
from PySide6.QtWidgets import (
    QComboBox,
    QDialog,
    QDoubleSpinBox,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QLayout,
    QLineEdit,
    QMessageBox,
    QPushButton,
    QSizePolicy,
    QSpinBox,
    QTextEdit,
    QVBoxLayout,
    QWidget,
)

from ..assets_path import assets_dir
from ..chart_widget import HealthChartWidget
from ..database import DatabaseManager
from ..models import VITAL_CONFIGS, Reading
from ..vitals import (
    BP_ZONE_COLOR,
    GLUCOSE_COLOR,
    apply_reading_edit,
    bp_zone,
    glucose_band,
    glucose_columns,
    glucose_mg,
    is_manual_reading,
    mean_arterial_pressure,
    pulse_pressure,
    tags_for_vital,
)
from .range_charts import BloodPressureChart, GlucoseTargetChart


class ReadingDetailsDialog(QDialog):
    def __init__(
        self,
        db: DatabaseManager,
        readings: list[Reading],
        index: int,
        parent: QWidget | None = None,
    ):
        super().__init__(parent)
        self.db = db
        self.readings = list(readings)
        self.index = min(max(index, 0), max(len(self.readings) - 1, 0))
        self.setWindowTitle("Details")
        # A QDialog is a dialog-type window. Cinnamon draws only the close button
        # on those. A normal window gets minimize, maximize, and close.
        self.setWindowFlags(
            Qt.WindowType.Window
            | Qt.WindowType.CustomizeWindowHint
            | Qt.WindowType.WindowTitleHint
            | Qt.WindowType.WindowSystemMenuHint
            | Qt.WindowType.WindowMinimizeButtonHint
            | Qt.WindowType.WindowMaximizeButtonHint
            | Qt.WindowType.WindowCloseButtonHint
        )
        self.setMinimumSize(680, 520)
        self._did_fit = False
        self.setStyleSheet("""
            QDialog { background-color: #1E222B; color: #ECEFF1; }
            QLabel { color: #ECEFF1; }
            QPushButton { font-size: 16px; }
            QLineEdit, QSpinBox, QDoubleSpinBox, QTextEdit, QComboBox {
                background-color: #272C36; color: #FFFFFF;
                border: 1px solid #3A4252; border-radius: 6px; padding: 6px 10px; font-size: 16px;
            }
            QToolTip {
                color: #1A1612;
                background-color: #FFFDF8;
                border: 1px solid #C4BBA8;
                padding: 6px;
                font-size: 14px;
            }
        """)

        root = QVBoxLayout(self)
        root.setContentsMargins(20, 12, 20, 12)
        root.setSpacing(8)
        root.setSizeConstraint(QLayout.SizeConstraint.SetNoConstraint)

        toolbar = QHBoxLayout()
        self.type_icon = QLabel()
        self.title_label = QLabel("Details")
        self.title_label.setStyleSheet("font-size: 22px; font-weight: bold; color: #FFFFFF;")
        toolbar.addWidget(self.type_icon)
        toolbar.addWidget(self.title_label)
        toolbar.addStretch()
        self.expand_btn = QPushButton("Expand")
        self.expand_btn.setObjectName("DetailsExpand")
        self.expand_btn.clicked.connect(self._toggle_expand)
        self.expand_btn.setStyleSheet(
            "QPushButton { background-color: #272C36; color: #ECEFF1; border: 1px solid #3A4252;"
            " border-radius: 6px; padding: 6px 12px; font-weight: bold; }"
        )
        toolbar.addWidget(self.expand_btn)
        self.edit_btn = QPushButton("Edit")
        self.edit_btn.clicked.connect(self._begin_edit)
        self.delete_btn = QPushButton("Delete")
        self.delete_btn.clicked.connect(self._confirm_delete)
        for button, bg in ((self.edit_btn, "#37474F"), (self.delete_btn, "#C62828")):
            button.setStyleSheet(
                "QPushButton { background-color: " + bg + "; color: white; border: none;"
                " border-radius: 6px; padding: 6px 12px; font-weight: bold; }"
            )
        toolbar.addWidget(self.edit_btn)
        toolbar.addWidget(self.delete_btn)
        root.addLayout(toolbar)

        nav = QHBoxLayout()
        self.newer_btn = QPushButton("Newer")
        self.older_btn = QPushButton("Older")
        self.newer_btn.clicked.connect(self._show_newer)
        self.older_btn.clicked.connect(self._show_older)
        for button, icon_name in ((self.newer_btn, "icon_prev2.png"), (self.older_btn, "icon_next2.png")):
            icon_path = assets_dir() / icon_name
            if icon_path.is_file():
                button.setIcon(QIcon(str(icon_path)))
            button.setStyleSheet(
                "QPushButton { background-color: #272C36; color: #ECEFF1; border: 1px solid #3A4252;"
                " border-radius: 6px; padding: 6px 12px; }"
                "QPushButton:disabled { color: #546E7A; }"
            )
        self.date_label = QLabel("")
        self.date_label.setObjectName("ReadingDate")
        self.date_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.date_label.setStyleSheet("font-size: 18px; color: #F5F7FA;")
        nav.addWidget(self.newer_btn)
        nav.addStretch()
        nav.addWidget(self.date_label)
        nav.addStretch()
        nav.addWidget(self.older_btn)
        root.addLayout(nav)

        self.type_label = QLabel("")
        self.type_label.setStyleSheet("font-size: 16px; color: #F5F7FA;")
        self.type_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        root.addWidget(self.type_label)

        self.value_label = QLabel("--")
        self.value_label.setObjectName("ReadingValue")
        self.value_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.value_label.setWordWrap(True)
        self.value_label.setStyleSheet("font-size: 42px; font-weight: bold; color: #FFFFFF;")
        self.value_label.setSizePolicy(QSizePolicy.Policy.Preferred, QSizePolicy.Policy.Maximum)
        root.addWidget(self.value_label)

        self.units_label = QLabel("")
        self.units_label.setObjectName("ReadingUnits")
        self.units_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.units_label.setStyleSheet("font-size: 18px; color: #F5F7FA;")
        root.addWidget(self.units_label)

        self.status_label = QLabel("")
        self.status_label.setObjectName("ReadingStatus")
        self.status_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        root.addWidget(self.status_label)

        self.info_layout = QVBoxLayout()
        self.info_layout.setSpacing(6)
        self.meals_row, self.meals_value = self._info_row("Meals", "MealsValue")
        self.extra_row, self.extra_field, self.extra_value = self._named_info_row("ExtraValue")
        self.source_row, self.source_value = self._info_row("Source", "SourceValue")
        self.note_row, self.note_value = self._info_row("Note", "NoteValue")
        root.addLayout(self.info_layout)

        self.bp_stats = QWidget()
        stats = QGridLayout(self.bp_stats)
        stats.setContentsMargins(0, 4, 0, 4)
        stats.setHorizontalSpacing(8)
        stats.setVerticalSpacing(8)
        self.systolic_value = self._stat_cell(stats, 0, 0, "Systolic", "SystolicValue")
        self.diastolic_value = self._stat_cell(stats, 0, 1, "Diastolic", "DiastolicValue")
        self.pulse_value = self._stat_cell(stats, 0, 2, "Pulse", "PulseValue")
        self.map_value = self._stat_cell(stats, 1, 0, "Mean arterial pressure", "MapValue")
        self.pulse_pressure_value = self._stat_cell(stats, 1, 1, "Pulse pressure", "PulsePressureValue")
        self.irregular_value = self._stat_cell(stats, 1, 2, "Irregular pulse", "IrregularPulseValue")
        self.bp_stats.setSizePolicy(QSizePolicy.Policy.Preferred, QSizePolicy.Policy.Maximum)
        root.addWidget(self.bp_stats)

        self.bp_chart = BloodPressureChart()
        root.addWidget(self.bp_chart, 1)
        self.glucose_chart = GlucoseTargetChart()
        root.addWidget(self.glucose_chart, 1)

        self.chart = HealthChartWidget()
        self.chart.setMinimumHeight(140)
        root.addWidget(self.chart, 1)

        self.edit_panel = QWidget()
        edit_layout = QVBoxLayout(self.edit_panel)
        edit_layout.setContentsMargins(0, 8, 0, 0)
        edit_layout.setSpacing(8)
        self.edit_hint = QLabel("")
        self.edit_hint.setWordWrap(True)
        self.edit_hint.setStyleSheet("color: #F5F7FA; font-size: 16px;")
        edit_layout.addWidget(self.edit_hint)
        self.sys_row, self.edit_sys = self._spin_row("Systolic", 40, 260, " mmHg")
        self.dia_row, self.edit_dia = self._spin_row("Diastolic", 30, 180, " mmHg")
        self.pulse_row, self.edit_pulse = self._spin_row("Pulse", 30, 220, " bpm")
        self.primary_row, self.edit_primary = self._double_row("Value", 0, 200000, 1, "")
        self.secondary_row, self.edit_secondary = self._spin_row("Pulse", 30, 220, " bpm")
        self.sleep_row, self.edit_sleep_h, self.edit_sleep_m = self._sleep_row()
        self.tag_row, self.edit_tag = self._tag_row()
        self.note_edit_row, self.edit_note = self._line_row("Note")
        self.edit_note_body = QTextEdit()
        self.edit_note_body.setFixedHeight(90)
        edit_layout.addWidget(self.sys_row)
        edit_layout.addWidget(self.dia_row)
        edit_layout.addWidget(self.pulse_row)
        edit_layout.addWidget(self.primary_row)
        edit_layout.addWidget(self.secondary_row)
        edit_layout.addWidget(self.sleep_row)
        edit_layout.addWidget(self.tag_row)
        edit_layout.addWidget(self.note_edit_row)
        edit_layout.addWidget(self.edit_note_body)
        actions = QHBoxLayout()
        self.save_edit_btn = QPushButton("Save")
        self.cancel_edit_btn = QPushButton("Cancel")
        self.save_edit_btn.clicked.connect(self._save_edit)
        self.cancel_edit_btn.clicked.connect(self._cancel_edit)
        self.save_edit_btn.setStyleSheet(
            "QPushButton { background-color: #009688; color: white; border: none;"
            " border-radius: 6px; padding: 8px 16px; font-weight: bold; }"
        )
        self.cancel_edit_btn.setStyleSheet(
            "QPushButton { background-color: #37474F; color: white; border: none;"
            " border-radius: 6px; padding: 8px 16px; }"
        )
        actions.addStretch()
        actions.addWidget(self.cancel_edit_btn)
        actions.addWidget(self.save_edit_btn)
        edit_layout.addLayout(actions)
        self.edit_panel.setVisible(False)
        self.edit_panel.setSizePolicy(QSizePolicy.Policy.Preferred, QSizePolicy.Policy.Maximum)
        root.addWidget(self.edit_panel)

        close_btn = QPushButton("Close")
        close_btn.clicked.connect(self.accept)
        close_btn.setStyleSheet(
            "QPushButton { background-color: #009688; color: white; border: none;"
            " border-radius: 6px; padding: 8px 16px; font-weight: bold; }"
        )
        root.addWidget(close_btn, alignment=Qt.AlignmentFlag.AlignRight)

        if self.readings:
            self._render()
        self._fit_to_screen()

    def _screen_area(self):
        screen = self.screen() or QGuiApplication.primaryScreen()
        if screen is None:
            return None
        return screen.availableGeometry()

    def _fit_to_screen(self) -> None:
        """Size the page to the work area so the header, chart, and Close all stay visible."""
        layout = self.layout()
        if layout is not None:
            layout.activate()
        area = self._screen_area()
        if area is None:
            self.resize(920, 780)
            return
        short = area.width() < 760 or area.height() < 720
        margin = 8 if short else 24
        max_width = max(area.width() - margin, 320)
        max_height = max(area.height() - margin, 320)
        hint = self.sizeHint()
        chrome = hint.height()
        for widget in (self.bp_chart, self.glucose_chart, self.chart):
            if widget.isVisible():
                chrome = max(0, chrome - widget.sizeHint().height())
                break
        # A portrait chart wants height. Take it, then stop at the work area.
        width = min(max(hint.width(), 760), max_width)
        height = min(chrome + 640, max_height)
        width = max(int(width), 320)
        height = max(int(height), 320)
        self.setMinimumSize(min(680, width), min(520, height))
        self.resize(width, height)

    def _toggle_expand(self) -> None:
        if self.isMaximized():
            self.showNormal()
        else:
            self.showMaximized()
        self._sync_expand_button()

    def _sync_expand_button(self) -> None:
        self.expand_btn.setText("Restore" if self.isMaximized() else "Expand")

    def changeEvent(self, event: QEvent) -> None:
        super().changeEvent(event)
        if event.type() == QEvent.Type.WindowStateChange and hasattr(self, "expand_btn"):
            self._sync_expand_button()

    def showEvent(self, event: QShowEvent) -> None:
        super().showEvent(event)
        if self._did_fit or self.isMaximized():
            return
        self._did_fit = True
        self._fit_to_screen()

    def _stat_cell(self, grid: QGridLayout, row: int, column: int, title: str, object_name: str) -> QLabel:
        cell = QWidget()
        cell.setStyleSheet("background-color: #272C36; border-radius: 8px;")
        layout = QVBoxLayout(cell)
        layout.setContentsMargins(8, 6, 8, 6)
        layout.setSpacing(2)
        caption = QLabel(title)
        caption.setWordWrap(True)
        caption.setStyleSheet("color: #F5F7FA; font-size: 16px; background: transparent;")
        value = QLabel("—")
        value.setObjectName(object_name)
        value.setWordWrap(True)
        value.setStyleSheet("color: #FFFFFF; font-size: 22px; font-weight: bold; background: transparent;")
        layout.addWidget(caption)
        layout.addWidget(value)
        grid.addWidget(cell, row, column)
        return value

    def _info_row(self, title: str, object_name: str) -> tuple[QWidget, QLabel]:
        row, _field, value = self._named_info_row(object_name, title)
        return row, value

    def _named_info_row(self, object_name: str, title: str = "") -> tuple[QWidget, QLabel, QLabel]:
        row = QWidget()
        layout = QHBoxLayout(row)
        layout.setContentsMargins(0, 2, 0, 2)
        field = QLabel(title)
        field.setStyleSheet("color: #F5F7FA; font-size: 16px;")
        value = QLabel("")
        value.setObjectName(object_name)
        value.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        value.setStyleSheet("color: #FFFFFF; font-size: 18px;")
        layout.addWidget(field)
        layout.addStretch()
        layout.addWidget(value)
        self.info_layout.addWidget(row)
        return row, field, value

    def _spin_row(self, title: str, low: int, high: int, suffix: str) -> tuple[QWidget, QSpinBox]:
        row = QWidget()
        layout = QHBoxLayout(row)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.addWidget(QLabel(title))
        spin = QSpinBox()
        spin.setRange(low, high)
        spin.setSuffix(suffix)
        layout.addWidget(spin)
        return row, spin

    def _double_row(
        self, title: str, low: float, high: float, decimals: int, suffix: str
    ) -> tuple[QWidget, QDoubleSpinBox]:
        row = QWidget()
        layout = QHBoxLayout(row)
        layout.setContentsMargins(0, 0, 0, 0)
        self.primary_label = QLabel(title)
        layout.addWidget(self.primary_label)
        spin = QDoubleSpinBox()
        spin.setRange(low, high)
        spin.setDecimals(decimals)
        spin.setSuffix(suffix)
        layout.addWidget(spin)
        return row, spin

    def _sleep_row(self) -> tuple[QWidget, QSpinBox, QSpinBox]:
        row = QWidget()
        layout = QHBoxLayout(row)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.addWidget(QLabel("Sleep"))
        hours = QSpinBox()
        hours.setRange(0, 24)
        hours.setSuffix(" h")
        minutes = QSpinBox()
        minutes.setRange(0, 59)
        minutes.setSuffix(" m")
        layout.addWidget(hours)
        layout.addWidget(minutes)
        return row, hours, minutes

    def _tag_row(self) -> tuple[QWidget, QComboBox]:
        row = QWidget()
        layout = QHBoxLayout(row)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.addWidget(QLabel("Tag"))
        combo = QComboBox()
        combo.setEditable(True)
        layout.addWidget(combo)
        return row, combo

    def _line_row(self, title: str) -> tuple[QWidget, QLineEdit]:
        row = QWidget()
        layout = QHBoxLayout(row)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.addWidget(QLabel(title))
        edit = QLineEdit()
        layout.addWidget(edit)
        return row, edit

    def _current(self) -> Reading | None:
        if not self.readings:
            return None
        return self.readings[self.index]

    def _show_newer(self) -> None:
        self._step(-1)

    def _show_older(self) -> None:
        self._step(1)

    def _step(self, delta: int) -> None:
        nxt = self.index + delta
        if nxt < 0 or nxt >= len(self.readings):
            return
        self._end_edit()
        self.index = nxt
        self._render()

    def _render(self) -> None:
        reading = self._current()
        if reading is None:
            return
        cfg = VITAL_CONFIGS.get(reading.reading_type, {"title": reading.reading_type, "icon": "icon_health.png"})
        icon_path = assets_dir() / cfg.get("icon", "icon_health.png")
        if icon_path.is_file():
            pix = QPixmap(str(icon_path)).scaled(
                28, 28, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation
            )
            self.type_icon.setPixmap(pix)
        self.type_label.setText(str(cfg.get("title", reading.reading_type)))
        self.date_label.setText(reading.timestamp.strftime("%b %d, %Y    %H:%M"))
        self._show_value(reading)
        self._show_status(reading)
        self._show_bp_stats(reading)

        self.meals_value.setText(reading.tag)
        self.meals_row.setVisible(reading.reading_type == "glucose" and bool(reading.tag.strip()))

        if reading.reading_type == "oxygen" and reading.val2:
            self.extra_field.setText("Pulse")
            self.extra_value.setText(f"{int(reading.val2)} bpm")
            self.extra_row.setVisible(True)
        elif reading.reading_type == "weight" and reading.val2:
            self.extra_field.setText("BMI")
            self.extra_value.setText(f"{reading.val2:.1f}")
            self.extra_row.setVisible(True)
        else:
            self.extra_row.setVisible(False)

        self.source_value.setText(reading.device_source)
        self.source_row.setVisible(bool(reading.device_source.strip()))
        self.note_value.setText(reading.note)
        self.note_row.setVisible(reading.reading_type != "note" and bool(reading.note.strip()))

        kind = reading.reading_type
        self.bp_chart.setVisible(kind == "blood_pressure")
        self.glucose_chart.setVisible(kind == "glucose")
        if kind == "blood_pressure":
            self.bp_chart.set_readings([reading], reading.id)
        elif kind == "glucose":
            self.glucose_chart.set_readings([reading], reading.id)
        if kind in {"note", "blood_pressure", "glucose"}:
            self.chart.setVisible(False)
        else:
            series = self.db.get_readings_by_type(reading.profile_id, kind, limit=180)
            self.chart.setVisible(True)
            self.chart.set_data(kind, series, days=90)

        self.newer_btn.setEnabled(self.index > 0)
        self.older_btn.setEnabled(self.index < len(self.readings) - 1)
        viewing = not self.edit_panel.isVisible()
        self.value_label.setVisible(viewing)
        self.units_label.setVisible(viewing and bool(self.units_label.text()))

    def _show_value(self, reading: Reading) -> None:
        kind = reading.reading_type
        if kind == "blood_pressure":
            dia = int(reading.val2) if reading.val2 is not None else 0
            self.value_label.setText(f"{int(reading.val1)}/{dia}")
            unit = reading.unit or "mmHg"
            if reading.val3:
                unit = f"{unit}    Pulse {int(reading.val3)} bpm"
            else:
                unit = f"{unit}    Pulse —"
            self.units_label.setText(unit)
        elif kind == "glucose":
            if reading.unit == "mmol/L":
                self.value_label.setText(f"{reading.val1:.1f}")
            else:
                self.value_label.setText(str(int(reading.val1)))
            self.units_label.setText(reading.unit or "mg/dL")
        elif kind == "note":
            self.value_label.setText(reading.note or "Note")
            self.units_label.setText("")
        else:
            self.value_label.setText(reading.display_value)
            self.units_label.setText("")

    def _show_status(self, reading: Reading) -> None:
        if reading.reading_type == "blood_pressure" and reading.val2 is not None:
            zone = bp_zone(reading.val1, reading.val2)
            self.status_label.setText(zone)
            self.status_label.setStyleSheet(
                f"color: {BP_ZONE_COLOR[zone]}; font-size: 20px; font-weight: bold;"
            )
            return
        if reading.reading_type == "glucose":
            value = glucose_mg(reading)
            columns = glucose_columns(reading.tag)
            if columns == ("before",):
                band = glucose_band(value, True)
                color = GLUCOSE_COLOR[band]
            elif columns == ("after",):
                band = glucose_band(value, False)
                color = GLUCOSE_COLOR[band]
            else:
                before = glucose_band(value, True)
                after = glucose_band(value, False)
                band = f"Before meals {before}    ·    After meals {after}"
                color = GLUCOSE_COLOR[before]
            self.status_label.setText(band)
            self.status_label.setStyleSheet(f"color: {color}; font-size: 20px; font-weight: bold;")
            return
        status, color = reading.clinical_status
        self.status_label.setText(status)
        self.status_label.setStyleSheet(f"color: {color}; font-size: 18px; font-weight: bold;")

    def _show_bp_stats(self, reading: Reading) -> None:
        show = reading.reading_type == "blood_pressure" and reading.val2 is not None
        self.bp_stats.setVisible(show)
        if not show:
            return
        systolic = int(reading.val1)
        diastolic = int(reading.val2)
        self.systolic_value.setText(str(systolic))
        self.diastolic_value.setText(str(diastolic))
        if reading.val3:
            self.pulse_value.setText(f"{int(reading.val3)} bpm")
        else:
            self.pulse_value.setText("—")
        if reading.map_value is not None:
            arterial = int(reading.map_value + 0.5)
        else:
            arterial = mean_arterial_pressure(reading.val1, reading.val2)
        self.map_value.setText(f"{arterial} mmHg")
        self.pulse_pressure_value.setText(f"{pulse_pressure(systolic, diastolic)} mmHg")
        if reading.irregular_pulse:
            self.irregular_value.setText("Irregular pulse")
            self.irregular_value.setStyleSheet("color: #FF8A65; font-size: 22px; font-weight: bold; background: transparent;")
        else:
            self.irregular_value.setText("Not detected")
            self.irregular_value.setStyleSheet("color: #FFFFFF; font-size: 22px; font-weight: bold; background: transparent;")

    def _begin_edit(self) -> None:
        reading = self._current()
        if reading is None:
            return
        manual = is_manual_reading(reading)
        kind = reading.reading_type
        self.sys_row.setVisible(kind == "blood_pressure")
        self.dia_row.setVisible(kind == "blood_pressure")
        self.pulse_row.setVisible(kind == "blood_pressure")
        self.secondary_row.setVisible(kind == "oxygen")
        self.sleep_row.setVisible(kind == "sleep")
        self.primary_row.setVisible(kind not in {"blood_pressure", "sleep", "note"})
        self.tag_row.setVisible(kind != "note")
        self.note_edit_row.setVisible(kind != "note")
        self.edit_note_body.setVisible(kind == "note")

        if kind == "blood_pressure":
            self.edit_sys.setValue(int(reading.val1))
            self.edit_dia.setValue(int(reading.val2 or 0))
            self.edit_pulse.setValue(int(reading.val3 or 0))
        elif kind == "sleep":
            self.edit_sleep_h.setValue(int(reading.val1 // 60))
            self.edit_sleep_m.setValue(int(reading.val1 % 60))
        elif kind == "oxygen":
            self.primary_label.setText("SpO2")
            self.edit_primary.setSuffix(" %")
            self.edit_primary.setValue(reading.val1)
            self.edit_secondary.setValue(int(reading.val2 or 0))
        elif kind != "note":
            self.primary_label.setText("Value")
            self.edit_primary.setSuffix(f" {reading.unit}" if reading.unit else "")
            self.edit_primary.setValue(reading.val1)

        for box in (
            self.edit_sys,
            self.edit_dia,
            self.edit_pulse,
            self.edit_primary,
            self.edit_secondary,
            self.edit_sleep_h,
            self.edit_sleep_m,
        ):
            box.setEnabled(manual)

        tags = tags_for_vital(kind)
        if reading.tag and reading.tag not in tags:
            tags.insert(0, reading.tag)
        self.edit_tag.clear()
        self.edit_tag.addItems(tags)
        self.edit_tag.setCurrentText(reading.tag)
        self.edit_note.setText(reading.note)
        self.edit_note_body.setPlainText(reading.note)
        if manual:
            self.edit_hint.setText("Save changes on this same record.")
        else:
            self.edit_hint.setText("This value came from a meter. You can set the tag and the note.")
        self.bp_chart.setVisible(False)
        self.glucose_chart.setVisible(False)
        self.chart.setVisible(False)
        self.bp_stats.setVisible(False)
        self.edit_panel.setVisible(True)
        self.value_label.setVisible(False)
        self.units_label.setVisible(False)

    def _end_edit(self) -> None:
        self.edit_panel.setVisible(False)

    def _cancel_edit(self) -> None:
        self._end_edit()
        self._render()

    def _save_edit(self) -> None:
        reading = self._current()
        if reading is None:
            return
        kind = reading.reading_type
        val1: float | None = None
        val2: float | None = None
        val3: float | None = None
        if kind == "blood_pressure":
            val1 = float(self.edit_sys.value())
            val2 = float(self.edit_dia.value())
            val3 = float(self.edit_pulse.value())
        elif kind == "oxygen":
            val1 = float(self.edit_primary.value())
            val2 = float(self.edit_secondary.value())
        elif kind == "sleep":
            val1 = float(self.edit_sleep_h.value() * 60 + self.edit_sleep_m.value())
        elif kind != "note":
            val1 = float(self.edit_primary.value())

        apply_reading_edit(
            reading,
            val1=val1,
            val2=val2,
            val3=val3,
            tag=None if kind == "note" else self.edit_tag.currentText(),
            note=self.edit_note_body.toPlainText() if kind == "note" else self.edit_note.text(),
        )
        self.db.update_reading(reading)
        if reading.id is not None:
            stored = self.db.get_reading(reading.id)
            if stored is not None:
                self.readings[self.index] = stored
        self._end_edit()
        self._render()

    def _confirm_delete(self) -> None:
        answer = QMessageBox.question(
            self,
            "Confirm Delete",
            "Are you sure you want to delete this health reading?",
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
        )
        if answer == QMessageBox.StandardButton.Yes:
            self._delete_current()

    def _delete_current(self) -> None:
        reading = self._current()
        if reading is None:
            self.accept()
            return
        if reading.id is not None:
            self.db.delete_reading(reading.id)
        del self.readings[self.index]
        if not self.readings:
            self.accept()
            return
        self.index = min(self.index, len(self.readings) - 1)
        self._end_edit()
        self._render()
