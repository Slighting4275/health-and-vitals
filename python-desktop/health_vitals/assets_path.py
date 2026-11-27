"""Locate the Health & Vitals icon set shipped beside the package."""

from pathlib import Path


def assets_dir() -> Path:
    """Return the directory that holds health_vitals_icon.png and the history icons.

    The package folder has no assets directory. The PNGs live in the project
    assets directory next to the health_vitals package. A copied package-local
    set is preferred when that copy actually contains the icons.
    """
    package_dir = Path(__file__).resolve().parent
    candidates = (package_dir / "assets", package_dir.parent / "assets")
    for path in candidates:
        if (path / "health_vitals_icon.png").is_file():
            return path
    return candidates[-1]


def device_icon_file(category: str) -> str:
    """Icon file for a saved device category. Unknown categories use the health icon."""
    icons = {
        "Blood Pressure Monitor": "history_bloodpressure.png",
        "Blood Glucose Meter": "history_glucose.png",
        "Pulse Oximeter": "Generic_Oxygen.png",
        "Smart Weight Scale": "history_weight.png",
        "Thermometer": "history_temperature.png",
        "Fitness & Heart Tracker": "Generic_Activity_Tracker.png",
    }
    return icons.get(category, "icon_health.png")
