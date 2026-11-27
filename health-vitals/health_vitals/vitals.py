"""Single source of truth for vital classification, derived metrics, meal tags, summaries, and edit policy."""

import math
from dataclasses import dataclass
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from .models import Reading

MMOL_TO_MGDL = 18.0182

GLUCOSE_TAGS: tuple[str, ...] = (
    "Before meal",
    "After meal",
    "Fasting",
    "Before Breakfast",
    "After Breakfast",
    "Before Lunch",
    "After Lunch",
    "Before Dinner",
    "After Dinner",
    "Bedtime",
    "Random",
)

VITAL_TAGS: dict[str, tuple[str, ...]] = {
    "blood_pressure": ("Resting", "Morning", "Evening", "Post-exercise", "Sitting", "Lying down"),
    "glucose": GLUCOSE_TAGS,
    "oxygen": ("Resting", "Room Air", "On Oxygen", "Post-walk"),
    "weight": ("Morning (fasting)", "Evening", "Barefoot"),
    "heart_rate": ("Resting", "Active", "Post-workout", "Waking"),
    "temperature": ("Forehead", "Ear (Tympanic)", "Oral", "Armpit (Axillary)"),
    "activity": ("Daily Total", "Morning Walk", "Evening Run"),
    "sleep": ("Night", "Nap"),
    "water": ("Glass", "Bottle"),
    "respiration_rate": ("Resting", "After activity"),
    "stress": ("Resting", "Work", "Evening"),
    "note": (),
}

_NORMAL_CLINICAL_STATUSES = frozenset({"Normal", "Normal Weight", "Active", "Goal Met (10k+)"})


def tags_for_vital(vital_type: str) -> list[str]:
    """Return canonical preset tags for any vital type."""
    return list(VITAL_TAGS.get(vital_type, ()))


def compute_bmi(weight_kg: float, height_cm: float) -> float | None:
    """Calculate BMI rounded to one decimal when height is positive."""
    height_m = height_cm / 100.0
    if height_m <= 0:
        return None
    return round(weight_kg / (height_m**2), 1)


def apply_reading_edit(
    reading: "Reading",
    *,
    val1: float | None = None,
    val2: float | None = None,
    val3: float | None = None,
    tag: str | None = None,
    note: str | None = None,
) -> "Reading":
    """Apply an edit to a Reading, enforcing meter immutability and derived-field invalidation."""
    if is_manual_reading(reading):
        kind = reading.reading_type
        if kind == "blood_pressure":
            if val1 is not None:
                reading.val1 = float(val1)
            if val2 is not None:
                reading.val2 = float(val2)
            if val3 is not None:
                reading.val3 = float(val3)
            reading.map_value = None
        elif kind == "oxygen":
            if val1 is not None:
                reading.val1 = float(val1)
            if val2 is not None:
                reading.val2 = float(val2)
        elif kind == "weight":
            if val1 is not None:
                updated = float(val1)
                if updated != reading.val1:
                    reading.val2 = None
                reading.val1 = updated
        elif kind != "note" and val1 is not None:
            reading.val1 = float(val1)

    if reading.reading_type == "note":
        if note is not None:
            reading.note = note.strip()
    else:
        if tag is not None:
            reading.tag = tag.strip()
        if note is not None:
            reading.note = note.strip()
    return reading


@dataclass(frozen=True)
class PeriodSummary:
    """Formatted summary metrics for a period of readings of one vital type."""

    avg_text: str
    min_text: str
    max_text: str
    in_range_text: str


def is_manual_reading(reading: "Reading") -> bool:
    """Synced meter numbers stay as recorded; manual entries allow editing numeric values."""
    source = reading.device_source.strip().lower()
    return source in {"", "manual", "manual entry"}


def summarize_readings(vital_type: str, readings: list["Reading"]) -> PeriodSummary:
    """Compute formatted average, min, max, and percent-in-normal-range for a vital period."""
    if not readings:
        return PeriodSummary("--", "--", "--", "--")

    unit = readings[0].unit
    normal_cnt = sum(1 for r in readings if classify_reading(r)[0] in _NORMAL_CLINICAL_STATUSES)
    in_range_text = f"{(normal_cnt / len(readings)) * 100:.0f}% Normal"

    if vital_type == "blood_pressure":
        sys_vals = [r.val1 for r in readings]
        dia_vals = [r.val2 for r in readings if r.val2 is not None]
        avg_sys = sum(sys_vals) / len(sys_vals)
        avg_dia = sum(dia_vals) / len(dia_vals) if dia_vals else 0.0
        min_sys, max_sys = min(sys_vals), max(sys_vals)
        min_dia = min(dia_vals) if dia_vals else 0.0
        max_dia = max(dia_vals) if dia_vals else 0.0
        return PeriodSummary(
            avg_text=f"{int(avg_sys)}/{int(avg_dia)} {unit}",
            min_text=f"{int(min_sys)}/{int(min_dia)} {unit}",
            max_text=f"{int(max_sys)}/{int(max_dia)} {unit}",
            in_range_text=in_range_text,
        )

    vals = [r.val1 for r in readings]
    fmt = ".1f" if vital_type in ("temperature", "weight", "glucose") else ".0f"
    return PeriodSummary(
        avg_text=f"{sum(vals) / len(vals):{fmt}} {unit}",
        min_text=f"{min(vals):{fmt}} {unit}",
        max_text=f"{max(vals):{fmt}} {unit}",
        in_range_text=in_range_text,
    )

BP_HIGH = "High blood pressure"
BP_PRE = "Pre - high blood pressure"
BP_NORMAL = "Normal blood pressure"
BP_LOW = "Low blood pressure"

BP_ZONE_COLOR = {
    BP_HIGH: "#E23D2D",
    BP_PRE: "#F0A202",
    BP_NORMAL: "#3DAA45",
    BP_LOW: "#5C2D91",
}

GLUCOSE_VERY_HIGH = "VERY HIGH"
GLUCOSE_HIGH = "HIGH"
GLUCOSE_TARGET = "TARGET"
GLUCOSE_BELOW = "BELOW TARGET"
GLUCOSE_LOW = "LOW"

GLUCOSE_COLOR = {
    GLUCOSE_VERY_HIGH: "#FF3B30",
    GLUCOSE_HIGH: "#FF9F0A",
    GLUCOSE_TARGET: "#30D158",
    GLUCOSE_BELOW: "#FFD60A",
    GLUCOSE_LOW: "#BF5AF2",
}


def glucose_to_mg_dl(value: float, unit: str) -> float:
    """Convert glucose reading to mg/dL."""
    return value * MMOL_TO_MGDL if unit == "mmol/L" else value


def glucose_mg(reading: "Reading") -> float:
    """Return a Reading's glucose value in mg/dL."""
    return glucose_to_mg_dl(reading.val1, reading.unit)


def is_fasting_tag(tag: str) -> bool:
    """True when a reading tag indicates a fasting or before-meal measurement."""
    text = tag.lower()
    return "fasting" in text or "before" in text


def glucose_columns(tag: str) -> tuple[str, ...]:
    """Which glucose card column gets this test: before-meal, after-meal, or both."""
    before = is_fasting_tag(tag)
    after = "after" in tag.lower()
    if before and not after:
        return ("before",)
    if after and not before:
        return ("after",)
    return ("before", "after")


def mean_arterial_pressure(systolic: float, diastolic: float) -> int:
    """Calculated MAP in mmHg: diastolic plus one third of pulse pressure."""
    return math.floor(diastolic + (systolic - diastolic) / 3 + 0.5)


def pulse_pressure(systolic: float, diastolic: float) -> int:
    """Difference between systolic and diastolic pressure in mmHg."""
    return int(systolic) - int(diastolic)


def bp_zone(systolic: float, diastolic: float) -> str:
    """Poster grid zone name for the systolic-versus-diastolic chart."""
    if diastolic >= 90 or systolic >= 130:
        return BP_HIGH
    if diastolic >= 80 or systolic >= 110:
        return BP_PRE
    if systolic < 80 and diastolic < 60:
        return BP_LOW
    return BP_NORMAL


def glucose_band(value_mg: float, before_meal: bool) -> str:
    """ADA type 2 band for one column. 70–79 sits between Low and Target."""
    if value_mg < 70:
        return GLUCOSE_LOW
    if value_mg < 80:
        return GLUCOSE_BELOW
    if before_meal:
        if value_mg <= 130:
            return GLUCOSE_TARGET
        if value_mg < 240:
            return GLUCOSE_HIGH
        return GLUCOSE_VERY_HIGH
    if value_mg <= 180:
        return GLUCOSE_TARGET
    if value_mg < 240:
        return GLUCOSE_HIGH
    return GLUCOSE_VERY_HIGH


def classify_reading(reading: "Reading") -> tuple[str, str]:
    """Return (clinical_status_text, color_hex) for a Reading."""
    kind = reading.reading_type
    if kind == "blood_pressure":
        sys = reading.val1
        dia = reading.val2 or 0
        if sys > 180 or dia > 120:
            return "Crisis", "#D32F2F"
        if sys >= 140 or dia >= 90:
            return "Stage 2 HTN", "#E64A19"
        if (130 <= sys <= 139) or (80 <= dia <= 89):
            return "Stage 1 HTN", "#F57C00"
        if 120 <= sys <= 129 and dia < 80:
            return "Elevated", "#FBC02D"
        return "Normal", "#388E3C"

    if kind == "glucose":
        val_mg = glucose_mg(reading)
        if val_mg < 70:
            return "Low (Hypo)", "#1976D2"
        if is_fasting_tag(reading.tag):
            if val_mg < 100:
                return "Normal", "#388E3C"
            if val_mg <= 125:
                return "Elevated", "#F57C00"
            return "High", "#D32F2F"
        if val_mg < 140:
            return "Normal", "#388E3C"
        if val_mg <= 199:
            return "Elevated", "#F57C00"
        return "High", "#D32F2F"

    if kind == "oxygen":
        spo2 = reading.val1
        if spo2 >= 95:
            return "Normal", "#388E3C"
        if spo2 >= 91:
            return "Mild Low", "#F57C00"
        return "Low / Alert", "#D32F2F"

    if kind == "weight":
        bmi = reading.val2
        if not bmi:
            return "Logged", "#00838F"
        if bmi < 18.5:
            return "Underweight", "#1976D2"
        if bmi < 25.0:
            return "Normal Weight", "#388E3C"
        if bmi < 30.0:
            return "Overweight", "#F57C00"
        return "Obese", "#D32F2F"

    if kind == "heart_rate":
        hr = reading.val1
        if hr < 60:
            return "Bradycardia", "#1976D2"
        if hr <= 100:
            return "Normal", "#388E3C"
        return "Tachycardia", "#E64A19"

    if kind == "temperature":
        temp_c = reading.val1 if reading.unit in ("°C", "C") else (reading.val1 - 32) * 5 / 9
        if temp_c < 35.0:
            return "Hypothermia", "#1976D2"
        if temp_c <= 37.5:
            return "Normal", "#388E3C"
        if temp_c <= 38.3:
            return "Low Fever", "#F57C00"
        return "High Fever", "#D32F2F"

    if kind == "activity":
        steps = reading.val1
        if steps >= 10000:
            return "Goal Met (10k+)", "#388E3C"
        if steps >= 6000:
            return "Active", "#00838F"
        return "Moderate", "#78909C"

    return "Recorded", "#00838F"
