"""Medical data models, standard clinical classifications, and formatting for Health & Vitals Desktop."""

from dataclasses import dataclass
from datetime import datetime

from .vitals import classify_reading


@dataclass
class Reading:
    id: int | None
    profile_id: int
    timestamp: datetime
    reading_type: str
    val1: float
    val2: float | None = None
    val3: float | None = None
    unit: str = ""
    tag: str = ""
    note: str = ""
    device_source: str = "Manual"
    map_value: float | None = None
    irregular_pulse: bool | None = None

    @property
    def display_value(self) -> str:
        if self.reading_type == "blood_pressure":
            sys = int(self.val1)
            dia = int(self.val2) if self.val2 is not None else 0
            pulse_str = f" (Pulse: {int(self.val3)} bpm)" if self.val3 else ""
            return f"{sys}/{dia} {self.unit}{pulse_str}"
        if self.reading_type == "glucose":
            return f"{self.val1:.1f} {self.unit}" if self.unit == "mmol/L" else f"{int(self.val1)} {self.unit}"
        if self.reading_type == "oxygen":
            pulse_str = f" (Pulse: {int(self.val2)} bpm)" if self.val2 else ""
            return f"{int(self.val1)}% {pulse_str}"
        if self.reading_type == "weight":
            bmi_str = f" (BMI: {self.val2:.1f})" if self.val2 else ""
            return f"{self.val1:.1f} {self.unit}{bmi_str}"
        if self.reading_type == "heart_rate":
            return f"{int(self.val1)} {self.unit}"
        if self.reading_type == "temperature":
            return f"{self.val1:.1f} {self.unit}"
        if self.reading_type == "activity":
            return f"{int(self.val1):,} steps"
        if self.reading_type == "sleep":
            hrs = int(self.val1 // 60)
            mins = int(self.val1 % 60)
            return f"{hrs}h {mins}m"
        if self.reading_type == "water":
            return f"{int(self.val1)} mL"
        if self.reading_type == "note":
            return self.note or "Note"
        if self.reading_type == "respiration_rate":
            return f"{int(self.val1)} breaths/min"
        if self.reading_type == "stress":
            return f"{int(self.val1)}"
        return f"{self.val1} {self.unit}"

    @property
    def clinical_status(self) -> tuple[str, str]:
        """Returns (status_text, color_hex)."""
        return classify_reading(self)


VITAL_CONFIGS = {
    "blood_pressure": {
        "title": "Blood Pressure",
        "icon": "history_bloodpressure.png",
        "unit": "mmHg",
        "description": "Systolic / Diastolic & Pulse",
        "color": "#E53935",
    },
    "glucose": {
        "title": "Blood Glucose",
        "icon": "history_glucose.png",
        "unit": "mg/dL",
        "description": "Blood Sugar Level",
        "color": "#FB8C00",
    },
    "oxygen": {
        "title": "Blood Oxygen (SpO2)",
        "icon": "history_oxygen.png",
        "unit": "%",
        "description": "Pulse Oximetry",
        "color": "#00ACC1",
    },
    "heart_rate": {
        "title": "Heart Rate",
        "icon": "history_heartrate.png",
        "unit": "bpm",
        "description": "Pulse & Resting Rate",
        "color": "#D81B60",
    },
    "weight": {
        "title": "Weight & BMI",
        "icon": "history_weight.png",
        "unit": "kg",
        "description": "Body Mass & Composition",
        "color": "#43A047",
    },
    "temperature": {
        "title": "Body Temperature",
        "icon": "history_temperature.png",
        "unit": "°C",
        "description": "Thermometer Reading",
        "color": "#8E24AA",
    },
    "activity": {
        "title": "Daily Activity",
        "icon": "history_activity.png",
        "unit": "steps",
        "description": "Pedometers & Trackers",
        "color": "#3949AB",
    },
    "sleep": {
        "title": "Sleep",
        "icon": "history_sleep.png",
        "unit": "min",
        "description": "Hours asleep",
        "color": "#5E35B1",
        "entry": "sleep",
        "tags": ["Night", "Nap"],
    },
    "water": {
        "title": "Water",
        "icon": "history_water_intake.png",
        "unit": "mL",
        "description": "Water intake",
        "color": "#039BE5",
        "entry": "number",
        "min": 0,
        "max": 5000,
        "decimals": 0,
        "default": 250,
        "tags": ["Glass", "Bottle"],
    },
    "respiration_rate": {
        "title": "Respiration Rate",
        "icon": "history_respirationrate.png",
        "unit": "breaths/min",
        "description": "Breaths per minute",
        "color": "#00897B",
        "entry": "number",
        "min": 4,
        "max": 60,
        "decimals": 0,
        "default": 16,
        "tags": ["Resting", "After activity"],
    },
    "stress": {
        "title": "Stress",
        "icon": "history_stress.png",
        "unit": "score",
        "description": "Stress score",
        "color": "#6D4C41",
        "entry": "number",
        "min": 0,
        "max": 100,
        "decimals": 0,
        "default": 20,
        "tags": ["Resting", "Work", "Evening"],
    },
    "note": {
        "title": "Note",
        "icon": "history_note.png",
        "unit": "",
        "description": "Diary note",
        "color": "#546E7A",
        "entry": "note",
        "tags": [],
    },
}

# Android medication categories from Health & Vitals Health's medication list.
MEDICATION_CATEGORIES = [
    "Vitamins",
    "Insulin",
    "Pain relief",
    "Allergy",
    "Cold and flu",
    "Antibiotics",
    "Mental health",
    "Heart and blood pressure",
    "Hormones",
    "Other",
]
