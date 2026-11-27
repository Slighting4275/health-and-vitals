"""Dashboard view with vital signs summary cards, clinical status badges, and quick log actions."""

from PySide6.QtCore import Qt, Signal
from PySide6.QtGui import QMouseEvent, QPixmap
from PySide6.QtWidgets import (
    QFrame,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QPushButton,
    QScrollArea,
    QVBoxLayout,
    QWidget,
)

from ..assets_path import assets_dir
from ..database import DatabaseManager
from ..models import VITAL_CONFIGS, Reading


class VitalCard(QFrame):
    log_requested = Signal(str)
    view_trends_requested = Signal(str)
    view_history_requested = Signal(str)

    def __init__(self, vital_key: str, config: dict, parent: QWidget | None = None):
        super().__init__(parent)
        self.vital_key = vital_key
        self.config = config

        self.setFrameShape(QFrame.Shape.StyledPanel)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setStyleSheet("""
            VitalCard {
                background-color: #232833;
                border: 1px solid #333A48;
                border-radius: 12px;
            }
            VitalCard:hover {
                border: 1px solid #009688;
                background-color: #272C38;
            }
        """)

        layout = QVBoxLayout(self)
        layout.setContentsMargins(18, 16, 18, 16)
        layout.setSpacing(10)

        # Top row: Icon + Title + Status Pill
        top_row = QHBoxLayout()
        top_row.setSpacing(10)

        # Icon
        self.icon_label = QLabel()
        icon_path = assets_dir() / config.get("icon", "icon_health.png")
        if icon_path.is_file():
            pix = QPixmap(str(icon_path)).scaled(
                26, 26, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation
            )
            self.icon_label.setPixmap(pix)
        top_row.addWidget(self.icon_label)

        # Title
        self.title_label = QLabel(config["title"])
        self.title_label.setStyleSheet("font-size: 14px; font-weight: bold; color: #ECEFF1;")
        top_row.addWidget(self.title_label)
        top_row.addStretch()

        # Clinical status pill
        self.status_pill = QLabel("No Data")
        self.status_pill.setStyleSheet("""
            background-color: #37474F;
            color: #CFD8DC;
            font-size: 11px;
            font-weight: bold;
            padding: 3px 8px;
            border-radius: 10px;
        """)
        top_row.addWidget(self.status_pill)
        layout.addLayout(top_row)

        # Value display
        self.val_label = QLabel("--")
        self.val_label.setStyleSheet("font-size: 26px; font-weight: bold; color: #FFFFFF; margin: 4px 0;")
        layout.addWidget(self.val_label)

        # Secondary info (e.g. pulse, tag, notes)
        self.sub_label = QLabel("No recent records")
        self.sub_label.setStyleSheet("font-size: 12px; color: #90A4AE;")
        layout.addWidget(self.sub_label)

        # Bottom row: Timestamp + Quick Log Button
        bottom_row = QHBoxLayout()
        self.time_label = QLabel("")
        self.time_label.setStyleSheet("font-size: 11px; color: #78909C;")
        bottom_row.addWidget(self.time_label)
        bottom_row.addStretch()

        self.trend_btn = QPushButton("Trends")
        self.trend_btn.setStyleSheet("""
            QPushButton {
                background-color: transparent;
                color: #80CBC4;
                border: 1px solid #00796B;
                border-radius: 5px;
                padding: 4px 10px;
                font-size: 11px;
                font-weight: bold;
            }
            QPushButton:hover {
                background-color: #004D40;
                color: #E0F2F1;
            }
        """)
        self.trend_btn.clicked.connect(lambda: self.view_trends_requested.emit(self.vital_key))
        bottom_row.addWidget(self.trend_btn)

        self.log_btn = QPushButton("+ Log")
        self.log_btn.setStyleSheet("""
            QPushButton {
                background-color: #009688;
                color: white;
                border: none;
                border-radius: 5px;
                padding: 4px 12px;
                font-size: 11px;
                font-weight: bold;
            }
            QPushButton:hover {
                background-color: #00796B;
            }
        """)
        self.log_btn.clicked.connect(lambda: self.log_requested.emit(self.vital_key))
        bottom_row.addWidget(self.log_btn)

        layout.addLayout(bottom_row)
        for label in (
            self.icon_label,
            self.title_label,
            self.status_pill,
            self.val_label,
            self.sub_label,
            self.time_label,
        ):
            label.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            self.view_history_requested.emit(self.vital_key)
        super().mouseReleaseEvent(event)

    def update_reading(self, reading: Reading | None):
        if reading is None:
            self.val_label.setText("--")
            self.sub_label.setText("No entries recorded yet")
            self.time_label.setText("")
            self.status_pill.setText("No Data")
            self.status_pill.setStyleSheet(
                "background-color: #37474F; color: #CFD8DC; font-size: 11px; "
                "font-weight: bold; padding: 3px 8px; border-radius: 10px;"
            )
            return

        self.val_label.setText(reading.display_value)

        # Clinical status pill
        status_text, color_hex = reading.clinical_status
        self.status_pill.setText(status_text)
        self.status_pill.setStyleSheet(f"""
            background-color: {color_hex};
            color: #FFFFFF;
            font-size: 11px;
            font-weight: bold;
            padding: 3px 8px;
            border-radius: 10px;
        """)

        # Sub info
        sub_parts = []
        if reading.tag:
            sub_parts.append(reading.tag)
        if reading.device_source and reading.device_source != "Manual":
            sub_parts.append(f"Source: {reading.device_source}")
        self.sub_label.setText(" • ".join(sub_parts) if sub_parts else "Manual Record")

        # Time
        now = reading.timestamp
        self.time_label.setText(now.strftime("%b %d, %H:%M"))


class DashboardView(QWidget):
    open_log_dialog = Signal(str)
    switch_to_trends = Signal(str)
    switch_to_history = Signal(str)

    def __init__(self, db: DatabaseManager, profile_id: int, parent: QWidget | None = None):
        super().__init__(parent)
        self.db = db
        self.profile_id = profile_id

        main_layout = QVBoxLayout(self)
        main_layout.setContentsMargins(24, 20, 24, 20)
        main_layout.setSpacing(16)

        # Header banner
        header = QHBoxLayout()
        header_text = QVBoxLayout()
        self.welcome_label = QLabel("Patient Vitals Dashboard")
        self.welcome_label.setStyleSheet("font-size: 20px; font-weight: bold; color: #FFFFFF;")
        self.subtitle_label = QLabel("Overview of recent biometric observations and clinical status")
        self.subtitle_label.setStyleSheet("font-size: 13px; color: #90A4AE;")
        header_text.addWidget(self.welcome_label)
        header_text.addWidget(self.subtitle_label)
        header.addLayout(header_text)
        header.addStretch()

        self.log_any_btn = QPushButton("+ Log Measurement")
        self.log_any_btn.setStyleSheet("""
            QPushButton {
                background-color: #009688;
                color: white;
                border: none;
                border-radius: 8px;
                padding: 10px 18px;
                font-size: 13px;
                font-weight: bold;
            }
            QPushButton:hover {
                background-color: #00796B;
            }
        """)
        self.log_any_btn.clicked.connect(lambda: self.open_log_dialog.emit("blood_pressure"))
        header.addWidget(self.log_any_btn)
        main_layout.addLayout(header)

        # Scroll area for cards grid
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setStyleSheet("background-color: transparent;")

        container = QWidget()
        container.setStyleSheet("background-color: transparent;")
        self.grid = QGridLayout(container)
        self.grid.setSpacing(16)
        self.grid.setContentsMargins(0, 8, 0, 8)

        self.cards: dict[str, VitalCard] = {}
        row = 0
        col = 0
        for vital_key, config in VITAL_CONFIGS.items():
            card = VitalCard(vital_key, config)
            card.log_requested.connect(self.open_log_dialog.emit)
            card.view_trends_requested.connect(self.switch_to_trends.emit)
            card.view_history_requested.connect(self.switch_to_history.emit)
            self.cards[vital_key] = card
            self.grid.addWidget(card, row, col)
            col += 1
            if col >= 2:
                col = 0
                row += 1

        scroll.setWidget(container)
        main_layout.addWidget(scroll)

    def refresh(self, profile_id: int | None = None):
        if profile_id is not None:
            self.profile_id = profile_id

        profile = self.db.get_profile(self.profile_id)
        if profile:
            self.welcome_label.setText(f"{profile['name']}'s Health Dashboard")

        latest = self.db.get_latest_readings(self.profile_id)
        for key, card in self.cards.items():
            card.update_reading(latest.get(key))
