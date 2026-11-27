"""Qt-free BLE GATT codecs and synchronization session for Omron BP and Ascensia Contour meters."""

import asyncio
import struct
from collections.abc import Callable
from dataclasses import dataclass
from datetime import datetime, timedelta, timezone
from typing import Any, Protocol

from .ble_devices import is_contour_meter, is_omron_monitor
from .models import Reading

BP_MEASUREMENT_UUID = "00002a35-0000-1000-8000-00805f9b34fb"
CURRENT_TIME_UUID = "00002a2b-0000-1000-8000-00805f9b34fb"
OMRON_RECORD_UUID = "c195da8a-0e23-4582-acd8-d446c77c45de"
GLUCOSE_SERVICE_UUID = "00001808-0000-1000-8000-00805f9b34fb"
GLUCOSE_MEASUREMENT_UUID = "00002a18-0000-1000-8000-00805f9b34fb"
GLUCOSE_CONTEXT_UUID = "00002a34-0000-1000-8000-00805f9b34fb"
GLUCOSE_RACP_UUID = "00002a52-0000-1000-8000-00805f9b34fb"
GLUCOSE_RACP_REPORT_ALL = bytes((0x01, 0x01))
GLUCOSE_FIRST_COMMAND_DELAY_SECS = 0.5

_SFLOAT_RESERVED = {0x07FE, 0x07FF, 0x0800, 0x0801, 0x0802}


def sfloat_to_float(raw: int) -> float:
    """Decode a 16-bit IEEE 11073 SFLOAT. Reserved values are rejected."""
    if raw in _SFLOAT_RESERVED:
        raise ValueError(f"reserved SFLOAT value 0x{raw:04X}")
    mantissa = raw & 0x0FFF
    if mantissa >= 0x0800:
        mantissa -= 0x1000
    exponent = (raw >> 12) & 0x0F
    if exponent >= 0x08:
        exponent -= 0x10
    return float(mantissa * (10**exponent))


def current_time_payload(moment: datetime) -> bytes:
    """Bluetooth Current Time characteristic, local clock. Monday is 1 and Sunday is 7."""
    return struct.pack(
        "<HBBBBBBBB",
        moment.year,
        moment.month,
        moment.day,
        moment.hour,
        moment.minute,
        moment.second,
        moment.weekday() + 1,
        0,
        1,
    )


def parse_blood_pressure_measurement(data: bytes) -> dict[str, Any]:
    """Parses standard Bluetooth SIG Blood Pressure Measurement characteristic (0x2A35)."""
    if len(data) < 7:
        raise ValueError(f"Packet too short: {len(data)} bytes")

    flags = data[0]
    is_kpa = bool(flags & 0x01)
    has_timestamp = bool(flags & 0x02)
    has_pulse = bool(flags & 0x04)
    has_user_id = bool(flags & 0x08)
    has_status = bool(flags & 0x10)

    systolic = sfloat_to_float(int.from_bytes(data[1:3], byteorder="little"))
    diastolic = sfloat_to_float(int.from_bytes(data[3:5], byteorder="little"))
    map_val = sfloat_to_float(int.from_bytes(data[5:7], byteorder="little"))

    offset = 7
    if has_timestamp and len(data) >= offset + 7:
        year = int.from_bytes(data[offset : offset + 2], byteorder="little")
        month, day, hour, minute, second = data[offset + 2 : offset + 7]
        offset += 7
        try:
            dt = datetime(year, month, day, hour, minute, second).astimezone()
        except (ValueError, OverflowError):
            dt = datetime.now(timezone.utc).astimezone()
    else:
        dt = datetime.now(timezone.utc).astimezone()

    pulse = None
    if has_pulse and len(data) >= offset + 2:
        pulse = sfloat_to_float(int.from_bytes(data[offset : offset + 2], byteorder="little"))
        offset += 2

    user_id = None
    if has_user_id and len(data) >= offset + 1:
        user_id = data[offset]
        offset += 1

    irregular_pulse = None
    if has_status and len(data) >= offset + 2:
        status = int.from_bytes(data[offset : offset + 2], byteorder="little")
        irregular_pulse = bool(status & 0x04)

    return {
        "systolic": systolic,
        "diastolic": diastolic,
        "map": map_val,
        "timestamp": dt,
        "pulse": pulse,
        "user_id": user_id,
        "unit": "kPa" if is_kpa else "mmHg",
        "irregular_pulse": irregular_pulse,
    }


def parse_glucose_measurement(data: bytes) -> dict[str, Any]:
    """Parses standard Bluetooth SIG Glucose Measurement characteristic (0x2A18)."""
    if len(data) < 10:
        raise ValueError(f"Packet too short for glucose measurement: {len(data)} bytes")

    flags = data[0]
    has_time_offset = bool(flags & 0x01)
    has_concentration = bool(flags & 0x02)
    is_mol_per_l = bool(flags & 0x04)

    seq_num = int.from_bytes(data[1:3], byteorder="little")
    year = int.from_bytes(data[3:5], byteorder="little")
    month, day, hour, minute, second = data[5:10]

    offset = 10
    time_offset_min = 0
    if has_time_offset and len(data) >= offset + 2:
        time_offset_min = int.from_bytes(data[offset : offset + 2], byteorder="little", signed=True)
        offset += 2

    try:
        dt = datetime(year, month, day, hour, minute, second).astimezone()
        if time_offset_min:
            dt += timedelta(minutes=time_offset_min)
    except (ValueError, OverflowError):
        dt = datetime.now(timezone.utc).astimezone()

    glucose_val = 0.0
    unit = "mg/dL"
    sample_type = "Capillary Whole Blood"
    sample_location = "Finger"

    if has_concentration and len(data) >= offset + 2:
        conc_float = sfloat_to_float(int.from_bytes(data[offset : offset + 2], byteorder="little"))
        offset += 2
        glucose_val = conc_float * 1000.0 * 18.0182 if is_mol_per_l else conc_float * 100000.0

        if len(data) >= offset + 1:
            type_loc = data[offset]
            t_nibble = type_loc & 0x0F
            l_nibble = (type_loc >> 4) & 0x0F
            type_map = {
                1: "Capillary Whole Blood",
                2: "Capillary Plasma",
                3: "Venous Whole Blood",
                4: "Venous Plasma",
                5: "Arterial Whole Blood",
                6: "Arterial Plasma",
                7: "Undetermined Whole Blood",
                8: "Undetermined Plasma",
                9: "Interstitial Fluid (ISF)",
                10: "Control Solution",
            }
            loc_map = {
                1: "Finger",
                2: "Alternate Site (AST)",
                3: "Earlobe",
                4: "Control Solution",
                15: "Location Not Available",
            }
            sample_type = type_map.get(t_nibble, "Capillary Whole Blood")
            sample_location = loc_map.get(l_nibble, "Finger")

    return {
        "sequence_number": seq_num,
        "glucose": round(glucose_val, 1),
        "unit": unit,
        "timestamp": dt,
        "sample_type": sample_type,
        "sample_location": sample_location,
    }


@dataclass(frozen=True)
class BleSyncRequest:
    """Parameters for one BLE meter synchronization session."""

    mac: str
    profile_id: int
    device_name: str
    device_model: str = ""
    device_category: str = "Blood Pressure Monitor"
    quiet: bool = False
    listen_slice_secs: float = 0.1


@dataclass(frozen=True)
class BleSyncOutcome:
    """Structured result of a BLE synchronization session."""

    readings: list[Reading]
    error: str | None = None


class BleLinkAdapter(Protocol):
    """Seam for BlueZ bonding, BLE advertisement waiting, and GATT client lifecycle."""

    def release_autoconnect(self, mac: str) -> None: ...
    def is_bonded(self, mac: str) -> bool: ...
    def pair_display_yes_no(self, mac: str) -> tuple[bool, str]: ...
    def settle_secs(self) -> float: ...
    async def await_advertisement(self, mac: str) -> Any | None: ...
    async def sleep_or_cancel(self, seconds: float) -> None: ...
    async def open_client(self, target: Any) -> Any | None: ...
    async def disconnect_quiet(self, client: Any) -> None: ...


def _ignore_side_packet(_sender: Any, _data: bytearray) -> None:
    return


class BleSyncSession:
    """Deep Qt-free protocol engine for Omron BP7350 and Ascensia Contour Next GEN transfers."""

    def __init__(
        self,
        link: BleLinkAdapter,
        *,
        link_errors: tuple[type[BaseException], ...] = (OSError,),
    ):
        self.link = link
        self._link_errors = link_errors

    async def run(
        self,
        req: BleSyncRequest,
        *,
        is_cancelled: Callable[[], bool] = lambda: False,
        on_status: Callable[[str], None] | None = None,
        on_reading: Callable[[Reading], None] | None = None,
    ) -> BleSyncOutcome:
        """Execute one full BLE sync session and return readings or a formatted error."""
        readings: list[Reading] = []
        is_glucose = (
            req.device_category == "Blood Glucose Meter"
            or any(k in req.device_name.lower() for k in ("contour", "glu", "glucose", "accu", "onetouch"))
        )

        def bp_handler(_sender: Any, data: bytearray):
            try:
                parsed = parse_blood_pressure_measurement(bytes(data))
                reading = Reading(
                    id=None,
                    profile_id=req.profile_id,
                    timestamp=parsed["timestamp"],
                    reading_type="blood_pressure",
                    val1=parsed["systolic"],
                    val2=parsed["diastolic"],
                    val3=parsed["pulse"],
                    unit=parsed["unit"],
                    map_value=parsed["map"],
                    irregular_pulse=parsed["irregular_pulse"],
                    tag=f"Resting (User {parsed['user_id']})" if parsed["user_id"] else "Resting",
                    note=f"Synchronized via BLE from {req.device_name}",
                    device_source=req.device_name,
                )
                readings.append(reading)
                if on_reading is not None:
                    on_reading(reading)
            except (ValueError, KeyError, IndexError, TypeError):
                pass

        def glucose_handler(_sender: Any, data: bytearray):
            try:
                parsed = parse_glucose_measurement(bytes(data))
                tag_parts = [parsed.get("sample_location", "Finger")]
                if parsed.get("sample_type"):
                    tag_parts.append(parsed["sample_type"])
                reading = Reading(
                    id=None,
                    profile_id=req.profile_id,
                    timestamp=parsed["timestamp"],
                    reading_type="glucose",
                    val1=parsed["glucose"],
                    unit=parsed["unit"],
                    tag=" / ".join(tag_parts),
                    note=f"Seq #{parsed['sequence_number']} synchronized via BLE from {req.device_name}",
                    device_source=req.device_name,
                )
                readings.append(reading)
                if on_reading is not None:
                    on_reading(reading)
            except (ValueError, KeyError, IndexError, TypeError):
                pass

        transfer_error: Exception | None = None
        try:
            contour = is_contour_meter(req.device_name, req.device_model)
            omron = is_omron_monitor(req.device_name, req.device_model)
            if omron:
                self.link.release_autoconnect(req.mac)
            if contour and not self.link.is_bonded(req.mac):
                if req.quiet:
                    return BleSyncOutcome(readings=[])
                paired, detail = self.link.pair_display_yes_no(req.mac)
                if on_status is not None:
                    on_status(detail)
                if not paired:
                    raise RuntimeError(detail)

            target: Any = req.mac
            if req.quiet and (contour or omron):
                found = await self.link.await_advertisement(req.mac)
                if found is None or is_cancelled():
                    return BleSyncOutcome(readings=[])
                await self.link.sleep_or_cancel(self.link.settle_secs())
                if is_cancelled():
                    return BleSyncOutcome(readings=[])
                target = found
            if is_cancelled():
                return BleSyncOutcome(readings=[])

            if on_status is not None:
                on_status(f"Connecting to {req.device_name} ({req.mac})...")
            client = await self.link.open_client(target)
            if client is None:
                return BleSyncOutcome(readings=[])

            notified: list[str] = []
            try:
                if not client.is_connected:
                    raise RuntimeError(f"Could not connect to {req.mac}")
                if not contour and not omron and not req.quiet and not self.link.is_bonded(req.mac):
                    try:
                        await client.pair()
                    except self._link_errors:
                        pass

                try:
                    if is_glucose:
                        for char_uuid, handler in (
                            (GLUCOSE_MEASUREMENT_UUID, glucose_handler),
                            (GLUCOSE_CONTEXT_UUID, _ignore_side_packet),
                            (GLUCOSE_RACP_UUID, _ignore_side_packet),
                        ):
                            await client.start_notify(char_uuid, handler)
                            notified.append(char_uuid)
                        await asyncio.sleep(GLUCOSE_FIRST_COMMAND_DELAY_SECS)
                        await client.write_gatt_char(
                            GLUCOSE_RACP_UUID,
                            GLUCOSE_RACP_REPORT_ALL,
                            response=True,
                        )
                    else:
                        try:
                            await client.write_gatt_char(
                                CURRENT_TIME_UUID,
                                current_time_payload(datetime.now(timezone.utc).astimezone()),
                                response=True,
                            )
                        except self._link_errors:
                            pass
                        await client.start_notify(BP_MEASUREMENT_UUID, bp_handler)
                        notified.append(BP_MEASUREMENT_UUID)
                        for char_uuid, handler in (
                            (OMRON_RECORD_UUID, bp_handler),
                            (GLUCOSE_RACP_UUID, _ignore_side_packet),
                        ):
                            try:
                                await client.start_notify(char_uuid, handler)
                            except self._link_errors:
                                continue
                            notified.append(char_uuid)
                        if req.listen_slice_secs:
                            await asyncio.sleep(GLUCOSE_FIRST_COMMAND_DELAY_SECS)
                        try:
                            await client.write_gatt_char(
                                GLUCOSE_RACP_UUID,
                                GLUCOSE_RACP_REPORT_ALL,
                                response=True,
                            )
                        except self._link_errors:
                            pass

                    last_count = 0
                    idle_ticks = 0
                    listen_ticks = 60 if is_glucose else 150
                    for _ in range(listen_ticks):
                        if is_cancelled():
                            break
                        await asyncio.sleep(req.listen_slice_secs)
                        if len(readings) > last_count:
                            last_count = len(readings)
                            idle_ticks = 0
                        elif last_count > 0:
                            idle_ticks += 1
                            if idle_ticks >= 20:
                                break
                finally:
                    if not is_cancelled():
                        for char_uuid in notified:
                            try:
                                await asyncio.wait_for(client.stop_notify(char_uuid), timeout=0.3)
                            except (*self._link_errors, asyncio.CancelledError):
                                pass
            finally:
                await self.link.disconnect_quiet(client)
        except asyncio.CancelledError:
            pass
        except Exception as exc:  # noqa: BLE001 # pylint: disable=broad-exception-caught
            transfer_error = exc

        if readings and not is_cancelled():
            return BleSyncOutcome(readings=readings)
        if is_cancelled() or req.quiet:
            return BleSyncOutcome(readings=[])
        return BleSyncOutcome(readings=[], error=self._format_error(req, is_glucose, transfer_error))

    @staticmethod
    def _format_error(req: BleSyncRequest, is_glucose: bool, transfer_error: Exception | None) -> str:
        if transfer_error is not None:
            if is_glucose:
                return (
                    f"Bluetooth communication with {req.device_name} ({req.mac}) "
                    f"timed out or disconnected:\n{transfer_error}\n\n"
                    "Please ensure:\n"
                    "1. Your Contour Next GEN is powered on and within range.\n"
                    "2. The Bluetooth symbol on the display is active."
                )
            return (
                f"Bluetooth communication with {req.device_name} ({req.mac}) "
                f"timed out or disconnected:\n{transfer_error}\n\n"
                "Leave Health & Vitals open and take the reading again. "
                "The monitor turns Bluetooth on by itself when the measurement finishes."
            )
        if is_glucose:
            return (
                f"Connected to {req.device_name}, but it sent no stored glucose records.\n\n"
                "Turn the meter on so the display is lit, then sync again. "
                "A saved bond is reused. A new pairing code is not requested."
            )
        return (
            "Connected to monitor, but no new measurement was transmitted.\n\n"
            "Leave Health & Vitals open and take the reading again. "
            "The monitor turns Bluetooth on by itself when the measurement finishes."
        )
