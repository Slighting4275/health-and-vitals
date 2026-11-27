"""Health & Vitals Health Desktop application entrypoint."""

import sys

from PySide6.QtGui import QFont, QIcon
from PySide6.QtWidgets import QApplication

from .assets_path import assets_dir
from .chart_widget import install_readable_tooltips
from .database import DatabaseManager
from .main_window import MainWindow


def main():
    """Application entrypoint, initializes QApplication and displays MainWindow."""
    # Set modern high DPI scaling attributes
    app = QApplication(sys.argv)
    install_readable_tooltips()
    app.setApplicationName("Health & Vitals")
    app.setOrganizationName("Health & Vitals")

    icon_path = assets_dir() / "health_vitals_icon.png"
    if icon_path.is_file():
        app.setWindowIcon(QIcon(str(icon_path)))

    # Set default modern font
    font = QFont("Inter")
    font.setPointSize(10)
    app.setFont(font)

    db = DatabaseManager()
    window = MainWindow(db)
    window.show()

    sys.exit(app.exec())


if __name__ == "__main__":
    main()
