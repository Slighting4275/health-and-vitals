"""Trends and analytics view featuring interactive clinical charts and biostatistical summaries."""

from PySide6.QtCore import Signal
from PySide6.QtWidgets import (
    QButtonGroup,
    QComboBox,
    QFrame,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

from ..chart_widget import HealthChartWidget
from ..database import DatabaseManager
from ..models import VITAL_CONFIGS, Reading
from ..vitals import summarize_readings


class TrendsView(QWidget):
    open_log_dialog = Signal(str)

    def __init__(self, db: DatabaseManager, profile_id: int, parent: QWidget | None = None):
        super().__init__(parent)
        self.db = db
        self.profile_id = profile_id
        self.current_vital: str = "blood_pressure"
        self.current_days: int = 30

        layout = QVBoxLayout(self)
        layout.setContentsMargins(24, 20, 24, 20)
        layout.setSpacing(16)

        # Top Bar: Vitals Selector + Time Period Buttons
        top_bar = QHBoxLayout()
        top_bar.setSpacing(12)

        self.title_label = QLabel("Biometric Trends & Analysis")
        self.title_label.setStyleSheet("font-size: 20px; font-weight: bold; color: #FFFFFF;")
        top_bar.addWidget(self.title_label)
        top_bar.addStretch()

        # Vitals Dropdown
        self.vital_combo = QComboBox()
        for k, v in VITAL_CONFIGS.items():
            self.vital_combo.addItem(v["title"], k)
        self.vital_combo.setStyleSheet("""
            QComboBox {
                background-color: #272C36; color: #ECEFF1; border: 1px solid #3A4252;
                border-radius: 6px; padding: 6px 14px; font-size: 13px; min-width: 170px;
                font-weight: bold;
            }
        """)
        self.vital_combo.currentIndexChanged.connect(self._on_vital_changed)
        top_bar.addWidget(self.vital_combo)

        # Time range button group
        self.time_group = QButtonGroup(self)
        self.btn_7d = QPushButton("7D")
        self.btn_30d = QPushButton("30D")
        self.btn_90d = QPushButton("90D")
        self.btn_all = QPushButton("ALL")

        for btn, days in [(self.btn_7d, 7), (self.btn_30d, 30), (self.btn_90d, 90), (self.btn_all, 3650)]:
            btn.setCheckable(True)
            btn.setStyleSheet("""
                QPushButton {
                    background-color: #232833; color: #B0BEC5; border: 1px solid #37474F;
                    border-radius: 6px; padding: 6px 12px; font-size: 12px; font-weight: bold;
                }
                QPushButton:checked {
                    background-color: #009688; color: white; border: 1px solid #00796B;
                }
                QPushButton:hover:!checked { background-color: #2C3440; }
            """)
            btn.clicked.connect(lambda _, d=days: self._set_days(d))
            self.time_group.addButton(btn)
            top_bar.addWidget(btn)

        self.btn_30d.setChecked(True)

        layout.addLayout(top_bar)

        # Chart Container Frame
        chart_frame = QFrame()
        chart_frame.setFrameShape(QFrame.Shape.StyledPanel)
        chart_frame.setStyleSheet("""
            QFrame {
                background-color: #1E222B;
                border: 1px solid #333A48;
                border-radius: 10px;
            }
        """)
        chart_layout = QVBoxLayout(chart_frame)
        chart_layout.setContentsMargins(12, 12, 12, 12)

        self.chart = HealthChartWidget()
        chart_layout.addWidget(self.chart)
        layout.addWidget(chart_frame)

        # Statistics summary cards
        stats_layout = QGridLayout()
        stats_layout.setSpacing(14)

        card_avg, self.stat_avg_val = self._create_stat_card("Period Average", "--", "#00ACC1")
        card_min, self.stat_min_val = self._create_stat_card("Minimum Recorded", "--", "#43A047")
        card_max, self.stat_max_val = self._create_stat_card("Maximum Recorded", "--", "#E53935")
        card_in_range, self.stat_in_range_val = self._create_stat_card("In Normal Target", "--", "#8E24AA")

        stats_layout.addWidget(card_avg, 0, 0)
        stats_layout.addWidget(card_min, 0, 1)
        stats_layout.addWidget(card_max, 0, 2)
        stats_layout.addWidget(card_in_range, 0, 3)

        layout.addLayout(stats_layout)

    def _create_stat_card(self, title: str, default_val: str, accent_color: str) -> tuple[QFrame, QLabel]:
        card = QFrame()
        card.setFrameShape(QFrame.Shape.StyledPanel)
        card.setStyleSheet(f"""
            QFrame {{
                background-color: #232833;
                border: 1px solid #333A48;
                border-left: 4px solid {accent_color};
                border-radius: 8px;
                padding: 10px;
            }}
        """)
        c_layout = QVBoxLayout(card)
        c_layout.setContentsMargins(12, 8, 12, 8)
        c_layout.setSpacing(4)

        lbl_t = QLabel(title)
        lbl_t.setStyleSheet("font-size: 11px; color: #90A4AE; font-weight: bold;")
        c_layout.addWidget(lbl_t)

        lbl_v = QLabel(default_val)
        lbl_v.setStyleSheet("font-size: 18px; font-weight: bold; color: #FFFFFF;")
        c_layout.addWidget(lbl_v)

        return card, lbl_v

    def select_vital(self, vital_key: str):
        idx = self.vital_combo.findData(vital_key)
        if idx >= 0:
            self.vital_combo.setCurrentIndex(idx)

    def _on_vital_changed(self):
        self.current_vital = self.vital_combo.currentData()
        self.refresh()

    def _set_days(self, days: int):
        self.current_days = days
        self.refresh()

    def refresh(self, profile_id: int | None = None):
        if profile_id is not None:
            self.profile_id = profile_id

        readings = self.db.get_readings_by_type(
            self.profile_id,
            self.current_vital,
            limit=500,
            days=self.current_days if self.current_days < 1000 else None,
        )

        self.chart.set_data(self.current_vital, readings, days=self.current_days)
        self._update_stats(readings)

    def _update_stats(self, readings: list[Reading]):
        summary = summarize_readings(self.current_vital, readings)
        self.stat_avg_val.setText(summary.avg_text)
        self.stat_min_val.setText(summary.min_text)
        self.stat_max_val.setText(summary.max_text)
        self.stat_in_range_val.setText(summary.in_range_text)
