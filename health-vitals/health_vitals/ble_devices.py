"""Pure-Python BLE peripheral identity, catalog lookup, and discovery scan parsing."""

import random
import re
from collections.abc import Callable
from typing import Any


def resolve_omron_model(raw_name: str, mac: str = "") -> tuple[str, str] | None:
    """Decodes Omron advertising string or MAC OUI into (Friendly Name, Model Code)."""
    name_l = raw_name.lower().strip()
    mac_clean = mac.upper().strip()

    if any(k in name_l for k in ("7350", "bp7350", "hem-7342")):
        return ("Omron 7 Series (BP7350)", "BP7350")
    if any(k in name_l for k in ("7450", "bp7450", "hem-7343")):
        return ("Omron 10 Series (BP7450)", "BP7450")
    if any(k in name_l for k in ("7250", "bp7250")):
        return ("Omron 5 Series (BP7250)", "BP7250")
    if any(k in name_l for k in ("7150", "bp7150")):
        return ("Omron 3 Series (BP7150)", "BP7150")
    if any(k in name_l for k in ("evolv", "bp7000")):
        return ("Omron Evolv (BP7000)", "BP7000")
    if any(k in name_l for k in ("7361", "hem-7361", "m7 intelli")):
        return ("Omron M7 Intelli IT (HEM-7361T)", "HEM-7361T")

    if "blesmart" in name_l or "ble_smart" in name_l:
        if "00000153" in raw_name:
            return ("Omron 7 Series (BP7350)", "BP7350")
        if "00000154" in raw_name:
            return ("Omron 10 Series (BP7450)", "BP7450")
        if "00000152" in raw_name:
            return ("Omron 5 Series (BP7250)", "BP7250")
        if "00000151" in raw_name:
            return ("Omron 3 Series (BP7150)", "BP7150")
        if "00000124" in raw_name:
            return ("Omron Evolv (BP7000)", "BP7000")
        if "00000129" in raw_name or "00000130" in raw_name:
            return ("Omron M7 Intelli IT (HEM-7361T)", "HEM-7361T")
        suffix = raw_name.split("_")[-1] if "_" in raw_name else raw_name
        return (f"Omron Blood Pressure Monitor ({suffix[-6:]})", "Omron BLE")

    if mac_clean.startswith(("00:5F:BF", "005FBF")):
        return ("Omron 7 Series (BP7350)", "BP7350")

    return None


def resolve_contour_model(raw_name: str, mac: str = "") -> tuple[str, str] | None:
    """Decodes Ascensia / Contour advertising strings into (Friendly Name, Model Code)."""
    _ = mac
    name_l = raw_name.lower().strip()

    if any(k in name_l for k in ("next gen", "nextgen", "contour_nextgen", "7383", "7902h")):
        return ("Ascensia Contour Next GEN", "7383 / 7902H")
    if any(k in name_l for k in ("next one", "nextone", "contour_nextone")):
        return ("Contour Next ONE", "Contour Next ONE")
    if any(k in name_l for k in ("plus one", "plusone")):
        return ("Contour Plus ONE", "Contour Plus ONE")
    if any(k in name_l for k in ("contour next", "contour_next")):
        return ("Ascensia Contour Next GEN", "7383 / 7902H")
    if "contour" in name_l:
        return ("Ascensia Contour Blood Glucose Meter", "Contour BLE")

    return None


def is_contour_meter(name: str = "", model: str = "") -> bool:
    """True for an Ascensia Contour meter this app can pull while it is advertising."""
    return "contour" in f"{name} {model}".lower()


def is_omron_monitor(name: str = "", model: str = "") -> bool:
    """True for an Omron blood pressure monitor this app can pull while it is advertising."""
    if resolve_omron_model(name) is not None or resolve_omron_model(model) is not None:
        return True
    blob = f"{name} {model}".lower()
    return "omron" in blob or "blesmart" in blob


def auto_sync_device(device: dict[str, Any]) -> bool:
    """True when a saved meter should be checked by the quiet advertising scan."""
    mac = (device.get("mac_address") or "").strip()
    if not mac:
        return False
    name = device.get("name") or ""
    model = device.get("model") or ""
    return is_contour_meter(name, model) or is_omron_monitor(name, model)


def infer_device_kind(name: str) -> str:
    """Classify a BLE peripheral name into a Health & Vitals medical hardware category."""
    if resolve_omron_model(name) is not None:
        return "Blood Pressure Monitor"
    if resolve_contour_model(name) is not None:
        return "Blood Glucose Meter"
    name_l = name.lower()
    if any(k in name_l for k in ("oxy", "spo2", "oximeter", "po60", "pulse oximeter")):
        return "Pulse Oximeter"
    if any(k in name_l for k in ("temp", "thermo", "fora")):
        return "Thermometer"
    if any(k in name_l for k in ("bp", "blood", "pressure", "omron", "ua-", "hem-", "bpm", "blesmart", "7350")):
        return "Blood Pressure Monitor"
    if any(k in name_l for k in ("glu", "accu", "contour", "onetouch", "freestyle", "blood sugar")):
        return "Blood Glucose Meter"
    if any(k in name_l for k in ("scale", "weight", "uc-", "body", "composition", "smart scale")):
        return "Smart Weight Scale"
    if any(k in name_l for k in ("band", "watch", "fit", "tracker", "mi ", "polar", "garmin")):
        return "Fitness & Heart Tracker"
    return "Generic Bluetooth Device"


def parse_bluetoothctl_scan(scan_stdout: str, devices_stdout: str = "") -> dict[str, str]:
    """Parse `bluetoothctl scan on` and `bluetoothctl devices` stdout into {mac: raw_name}."""
    raw_devices: dict[str, str] = {}
    for line in scan_stdout.splitlines():
        match = re.search(r"Device\s+([0-9A-Fa-f:]{17})\s+(?:Name:\s+)?(.+)", line)
        if match:
            mac, name = match.groups()
            name = name.strip()
            if name and name.replace("-", ":").upper() != mac.upper():
                raw_devices[mac] = name
            elif mac not in raw_devices:
                raw_devices[mac] = ""

    for line in devices_stdout.splitlines():
        match = re.match(r"Device\s+([0-9A-Fa-f:]{17})\s+(.+)", line)
        if match:
            mac, name = match.groups()
            name = name.strip()
            if name and (mac not in raw_devices or not raw_devices[mac]):
                raw_devices[mac] = name

    return raw_devices


def build_discovered_devices(
    raw_devices: dict[str, str],
    *,
    inspect_info: Callable[[str], dict[str, str]],
    is_cancelled: Callable[[], bool] | None = None,
) -> list[dict[str, Any]]:
    """Enrich parsed BLE devices with model/category metadata and sort medical peripherals first."""
    discovered: dict[str, dict[str, Any]] = {}
    for mac, raw_name in raw_devices.items():
        if is_cancelled is not None and is_cancelled():
            break
        if not raw_name or raw_name.replace("-", ":").upper() == mac.upper():
            info = inspect_info(mac)
            raw_name = info.get("name") or info.get("alias") or ""

        omron = resolve_omron_model(raw_name, mac)
        contour = resolve_contour_model(raw_name, mac)
        if omron:
            disp_name, model_code = omron
            kind = "Blood Pressure Monitor"
        elif contour:
            disp_name, model_code = contour
            kind = "Blood Glucose Meter"
        else:
            disp_name = raw_name if raw_name else f"Bluetooth Device ({mac[-8:]})"
            model_code = raw_name
            kind = infer_device_kind(raw_name)

        discovered[mac] = {
            "mac": mac,
            "name": disp_name,
            "raw_name": raw_name,
            "model": model_code,
            "kind": kind,
            "rssi": -60 - random.randint(0, 20),  # nosec B311
            "is_medical": kind != "Generic Bluetooth Device",
        }
    return sorted(discovered.values(), key=lambda d: (not d["is_medical"], d["name"]))


healthvitals_CATALOG = [
    {
        "brand": "Omron",
        "model": "Omron 7 Series Wireless (BP7350)",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "Omron",
        "model": "Omron 10 Series Wireless (BP7450)",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "Omron",
        "model": "Omron 5 Series Wireless (BP7250)",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "Omron",
        "model": "Omron Complete (BP + ECG)",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "Omron",
        "model": "Omron M7 Intelli IT (HEM-7361T)",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "Omron",
        "model": "Omron Evolv Wireless",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "A&D Medical",
        "model": "A&D UA-651BLE",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "A&D Medical",
        "model": "A&D UC-352BLE",
        "category": "Smart Weight Scale",
        "default_unit": "kg",
    },
    {
        "brand": "Beurer",
        "model": "Beurer BM 85 Bluetooth",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "Beurer",
        "model": "Beurer PO 60 Bluetooth",
        "category": "Pulse Oximeter",
        "default_unit": "%",
    },
    {
        "brand": "Beurer",
        "model": "Beurer BF 700 Diagnostic Scale",
        "category": "Smart Weight Scale",
        "default_unit": "kg",
    },
    {
        "brand": "Accu-Chek",
        "model": "Accu-Chek Guide",
        "category": "Blood Glucose Meter",
        "default_unit": "mg/dL",
    },
    {
        "brand": "Accu-Chek",
        "model": "Accu-Chek Instant",
        "category": "Blood Glucose Meter",
        "default_unit": "mg/dL",
    },
    {
        "brand": "Ascensia",
        "model": "Ascensia Contour Next GEN (7383 / 7902H)",
        "category": "Blood Glucose Meter",
        "default_unit": "mg/dL",
        "catalog_number": "7383 / 7902H",
        "connectivity": "Bluetooth Low Energy (FCC ID: VN5-NG)",
        "support": "Ascensia Diabetes Care at 1-800-348-8100",
        "hardware_details": (
            "Device: Ascensia Contour Next GEN Blood Glucose Meter\n"
            "Model / Catalog Number: 7383 / 7902H\n"
            "Measurement Units: mg/dL (factory locked for US distribution)\n"
            "Wireless Connectivity: Bluetooth Low Energy (FCC ID: VN5-NG)\n"
            "Manufacturer Support: Ascensia Diabetes Care at 1-800-348-8100"
        ),
    },
    {
        "brand": "Contour",
        "model": "Contour Next ONE",
        "category": "Blood Glucose Meter",
        "default_unit": "mg/dL",
    },
    {
        "brand": "FORA",
        "model": "FORA D40g Cellular/BLE",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "FORA",
        "model": "FORA IR20 Non-Contact Thermometer",
        "category": "Thermometer",
        "default_unit": "°C",
    },
    {
        "brand": "Withings",
        "model": "Withings BPM Connect",
        "category": "Blood Pressure Monitor",
        "default_unit": "mmHg",
    },
    {
        "brand": "Withings",
        "model": "Withings Body+ Smart Scale",
        "category": "Smart Weight Scale",
        "default_unit": "kg",
    },
    {
        "brand": "Generic GATT",
        "model": "Standard Bluetooth SIG Health Monitor",
        "category": "Generic Medical Device",
        "default_unit": "",
    },
]


def known_hardware_for(name: str, model: str = "") -> dict[str, str]:
    """Return stored identification when a name or model matches a catalog meter."""
    blob = f"{name} {model}".lower()
    for entry in healthvitals_CATALOG:
        details = entry.get("hardware_details") or ""
        if not details:
            continue
        markers = (
            entry.get("catalog_number") or "",
            entry.get("serial_number") or "",
            "contour next gen",
            "nextgen",
            "7383",
            "7902h",
        )
        if any(marker and marker.lower() in blob for marker in markers):
            return {
                "model": entry.get("catalog_number") or entry.get("model", ""),
                "category": entry.get("category", ""),
                "serial_number": entry.get("serial_number", ""),
                "hardware_details": details,
            }
    return {}
