"""Unit tests for Health & Vitals Health models and clinical classification logic."""

from datetime import datetime, timezone

from health_vitals.models import VITAL_CONFIGS, Reading


def test_vital_configs_contents():
    """Verify core vital configurations exist and have expected structure."""
    expected_keys = [
        "blood_pressure",
        "glucose",
        "oxygen",
        "heart_rate",
        "temperature",
        "weight",
        "activity",
    ]
    for key in expected_keys:
        assert key in VITAL_CONFIGS
        meta = VITAL_CONFIGS[key]
        assert "title" in meta
        assert "unit" in meta
        assert "icon" in meta
        assert "color" in meta
        assert "description" in meta


def test_reading_blood_pressure_clinical_status():
    """Verify blood pressure readings classify accurately into AHA clinical zones."""
    now = datetime.now(timezone.utc)

    # Normal: sys < 120 and dia < 80
    r_normal = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="blood_pressure",
        val1=115,
        val2=75,
        val3=68,
        unit="mmHg",
    )
    assert r_normal.display_value == "115/75 mmHg (Pulse: 68 bpm)"
    status, color = r_normal.clinical_status
    assert status == "Normal"
    assert color == "#388E3C"

    # Elevated: 120-129 and dia < 80
    r_elevated = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="blood_pressure",
        val1=124,
        val2=78,
        unit="mmHg",
    )
    status, color = r_elevated.clinical_status
    assert status == "Elevated"
    assert color == "#FBC02D"

    # Stage 1: 130-139 or 80-89
    r_stage1 = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="blood_pressure",
        val1=135,
        val2=82,
        unit="mmHg",
    )
    status, color = r_stage1.clinical_status
    assert status == "Stage 1 HTN"
    assert color == "#F57C00"

    # Stage 2: >= 140 or >= 90
    r_stage2 = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="blood_pressure",
        val1=150,
        val2=95,
        unit="mmHg",
    )
    status, color = r_stage2.clinical_status
    assert status == "Stage 2 HTN"
    assert color == "#E64A19"

    # Crisis: > 180 or > 120
    r_crisis = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="blood_pressure",
        val1=190,
        val2=125,
        unit="mmHg",
    )
    status, color = r_crisis.clinical_status
    assert status == "Crisis"
    assert color == "#D32F2F"


def test_reading_blood_glucose_clinical_status():
    """Verify glucose readings classify correctly."""
    now = datetime.now(timezone.utc)

    # Low: < 70
    r_low = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="glucose",
        val1=62,
        unit="mg/dL",
    )
    assert r_low.display_value == "62 mg/dL"
    status, color = r_low.clinical_status
    assert status == "Low (Hypo)"
    assert color == "#1976D2"

    # Fasting Normal: < 100
    r_norm = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="glucose",
        val1=88,
        unit="mg/dL",
        tag="Fasting",
    )
    status, color = r_norm.clinical_status
    assert status == "Normal"
    assert color == "#388E3C"

    # Fasting Elevated: 100-125
    r_pre = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="glucose",
        val1=112,
        unit="mg/dL",
        tag="Fasting",
    )
    status, color = r_pre.clinical_status
    assert status == "Elevated"
    assert color == "#F57C00"

    # Fasting High: > 125
    r_high = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="glucose",
        val1=145,
        unit="mg/dL",
        tag="Fasting",
    )
    status, color = r_high.clinical_status
    assert status == "High"
    assert color == "#D32F2F"


def test_reading_oxygen_saturation_clinical_status():
    """Verify SpO2 oxygen readings classification."""
    now = datetime.now(timezone.utc)

    # Normal: >= 95
    r_norm = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="oxygen",
        val1=98,
        val2=72,
        unit="%",
    )
    assert r_norm.display_value == "98%  (Pulse: 72 bpm)"
    status, color = r_norm.clinical_status
    assert status == "Normal"
    assert color == "#388E3C"

    # Mild Low: 91-94
    r_mild = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="oxygen",
        val1=92,
        unit="%",
    )
    status, color = r_mild.clinical_status
    assert status == "Mild Low"
    assert color == "#F57C00"

    # Low / Alert: < 91
    r_low = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="oxygen",
        val1=88,
        unit="%",
    )
    status, color = r_low.clinical_status
    assert status == "Low / Alert"
    assert color == "#D32F2F"


def test_reading_heart_rate_temperature_and_activity():
    """Verify heart rate, temperature, and activity status ranges."""
    now = datetime.now(timezone.utc)

    # Heart Rate: Bradycardia (< 60), Normal (60-100), Tachycardia (> 100)
    r_brady = Reading(id=None, profile_id=1, timestamp=now, reading_type="heart_rate", val1=52, unit="bpm")
    assert r_brady.clinical_status[0] == "Bradycardia"
    r_norm_hr = Reading(id=None, profile_id=1, timestamp=now, reading_type="heart_rate", val1=72, unit="bpm")
    assert r_norm_hr.clinical_status[0] == "Normal"
    r_tachy = Reading(id=None, profile_id=1, timestamp=now, reading_type="heart_rate", val1=115, unit="bpm")
    assert r_tachy.clinical_status[0] == "Tachycardia"

    # Temperature: Hypothermia (<35C), Normal (35-37.5C), Low Fever (37.5-38.3C), High Fever (>38.3C)
    r_norm_temp = Reading(id=None, profile_id=1, timestamp=now, reading_type="temperature", val1=36.8, unit="°C")
    assert r_norm_temp.clinical_status[0] == "Normal"
    r_fever = Reading(id=None, profile_id=1, timestamp=now, reading_type="temperature", val1=38.8, unit="°C")
    assert r_fever.clinical_status[0] == "High Fever"

    # Activity: steps display & classification
    r_act = Reading(id=None, profile_id=1, timestamp=now, reading_type="activity", val1=10500, unit="steps")
    assert r_act.display_value == "10,500 steps"
    assert r_act.clinical_status[0] == "Goal Met (10k+)"

    # Sleep formatting
    r_sleep = Reading(id=None, profile_id=1, timestamp=now, reading_type="sleep", val1=450, unit="mins")
    assert r_sleep.display_value == "7h 30m"


def test_reading_unknown_vital_and_defaults():
    """Verify fallbacks for unsupported or generic vitals."""
    now = datetime.now(timezone.utc)
    r_unknown = Reading(
        id=None,
        profile_id=1,
        timestamp=now,
        reading_type="custom_vital",
        val1=42.0,
        unit="pts",
    )
    assert r_unknown.display_value == "42.0 pts"
    status, color = r_unknown.clinical_status
    assert status == "Recorded"
    assert color == "#00838F"
