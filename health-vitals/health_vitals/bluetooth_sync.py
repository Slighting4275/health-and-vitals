"""Bluetooth Low Energy live scanner, adapter manager, and device intake for Health & Vitals Desktop."""

import asyncio
import contextlib
import random  # nosec B311
import re
import shutil
import subprocess  # nosec B404
import time
from datetime import datetime, timezone
from typing import Any

from PySide6.QtCore import QThread, Signal

from .ble_devices import (
    healthvitals_CATALOG,
    auto_sync_device,
    build_discovered_devices,
    infer_device_kind,
    is_contour_meter,
    is_omron_monitor,
    known_hardware_for,
    parse_bluetoothctl_scan,
    resolve_contour_model,
    resolve_omron_model,
)
from .ble_session import (
    BP_MEASUREMENT_UUID,
    CURRENT_TIME_UUID,
    GLUCOSE_CONTEXT_UUID,
    GLUCOSE_FIRST_COMMAND_DELAY_SECS,
    GLUCOSE_MEASUREMENT_UUID,
    GLUCOSE_RACP_REPORT_ALL,
    GLUCOSE_RACP_UUID,
    GLUCOSE_SERVICE_UUID,
    OMRON_RECORD_UUID,
    BleSyncRequest,
    BleSyncSession,
    current_time_payload,
    parse_blood_pressure_measurement,
    parse_glucose_measurement,
    sfloat_to_float,
)
from .models import Reading

__all__ = [
    "ADVERTISE_SETTLE_SECS",
    "BP_MEASUREMENT_UUID",
    "CURRENT_TIME_UUID",
    "GLUCOSE_CONTEXT_UUID",
    "GLUCOSE_FIRST_COMMAND_DELAY_SECS",
    "GLUCOSE_MEASUREMENT_UUID",
    "GLUCOSE_RACP_REPORT_ALL",
    "GLUCOSE_RACP_UUID",
    "GLUCOSE_SERVICE_UUID",
    "healthvitals_CATALOG",
    "OMRON_RECORD_UUID",
    "QUIET_SCAN_SECS",
    "BleScannerWorker",
    "BleSyncWorker",
    "auto_sync_device",
    "current_time_payload",
    "generate_simulated_reading",
    "is_bluetooth_powered",
    "is_contour_meter",
    "is_omron_monitor",
    "known_hardware_for",
    "pair_and_trust_device",
    "parse_blood_pressure_measurement",
    "parse_glucose_measurement",
    "power_on_bluetooth",
    "resolve_contour_model",
    "resolve_omron_model",
    "sfloat_to_float",
    "unpair_device",
]

BT_CTL = shutil.which("bluetoothctl") or "/usr/bin/bluetoothctl"
RFKILL = shutil.which("rfkill") or "/usr/sbin/rfkill"
MAC_PATTERN = re.compile(r"^([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}$")


def is_bluetooth_powered() -> bool:
    """Check if the Linux Bluetooth adapter is unblocked and powered on."""
    if not shutil.which("bluetoothctl"):
        return False
    try:
        proc = subprocess.run(
            [BT_CTL, "show"],
            capture_output=True,
            text=True,
            timeout=3,
            check=False,
        )  # nosec B603
        return "Powered: yes" in proc.stdout
    except (subprocess.SubprocessError, OSError):
        return False


def power_on_bluetooth() -> bool:
    """Unblock via rfkill and power on the Bluetooth controller."""
    try:
        if shutil.which("rfkill"):
            subprocess.run([RFKILL, "unblock", "bluetooth"], capture_output=True, timeout=3, check=False)  # nosec B603
        if shutil.which("bluetoothctl"):
            subprocess.run([BT_CTL, "power", "on"], capture_output=True, timeout=5, check=False)  # nosec B603
        return is_bluetooth_powered()
    except (subprocess.SubprocessError, OSError):
        return False


def bluetooth_pair_succeeded(stdout: str, stderr: str, returncode: int, info_text: str = "") -> bool:
    """True only when bluetoothctl actually bonded the peripheral.

    bluetoothctl can exit 0 after printing ``Failed to pair``.
    """
    blob = f"{stdout}\n{stderr}".lower()
    if any(
        token in blob
        for token in (
            "failed to pair",
            "not available",
            "authenticationfailed",
            "authentication failed",
            "org.bluez.error",
        )
    ):
        return False
    if "successful" in blob or "already paired" in blob:
        return True
    if "paired: yes" in info_text.lower():
        return True
    return returncode == 0 and "attempting to pair" not in blob


def pair_and_trust_device(mac: str) -> tuple[bool, str]:
    """Pair and trust a Bluetooth device using bluetoothctl."""
    if not shutil.which("bluetoothctl"):
        return False, "bluetoothctl not found on system"
    if not MAC_PATTERN.match(mac):
        return False, f"Invalid MAC address format: {mac}"
    try:
        subprocess.run([BT_CTL, "trust", mac], capture_output=True, text=True, timeout=5, check=False)  # nosec B603
        pair_res = subprocess.run(
            [BT_CTL, "--agent", "NoInputNoOutput", "--timeout", "20", "pair", mac],
            capture_output=True,
            text=True,
            timeout=25,
            check=False,
        )  # nosec B603
        info_res = subprocess.run(
            [BT_CTL, "info", mac],
            capture_output=True,
            text=True,
            timeout=5,
            check=False,
        )  # nosec B603
        if bluetooth_pair_succeeded(pair_res.stdout, pair_res.stderr, pair_res.returncode, info_res.stdout):
            return True, "Paired and trusted successfully"
        err_msg = pair_res.stdout.strip() or pair_res.stderr.strip() or info_res.stdout.strip() or "Pairing timed out"
        return False, err_msg
    except (subprocess.SubprocessError, OSError) as e:
        return False, str(e)


def release_bluetooth_autoconnect(mac: str) -> None:
    """Keep the bond, and stop blueman from connecting and then dropping the monitor."""
    if not MAC_PATTERN.match(mac):
        return
    try:
        import dbus
    except ImportError:
        return
    try:
        bus = dbus.SystemBus()
        objects = dbus.Interface(bus.get_object("org.bluez", "/"), "org.freedesktop.DBus.ObjectManager")
        device_path = None
        for path, ifaces in objects.GetManagedObjects().items():
            dev = ifaces.get("org.bluez.Device1")
            if dev and str(dev.get("Address", "")).upper() == mac.upper():
                device_path = path
                break
        if device_path is None:
            return
        props = dbus.Interface(bus.get_object("org.bluez", device_path), "org.freedesktop.DBus.Properties")
        props.Set("org.bluez.Device1", "Trusted", dbus.Boolean(False))
    except (OSError, dbus.exceptions.DBusException):
        return


def device_is_bonded(mac: str) -> bool:
    """True when BlueZ reports this controller already bonded to the device."""
    if not shutil.which("bluetoothctl") or not MAC_PATTERN.match(mac):
        return False
    try:
        res = subprocess.run(
            [BT_CTL, "info", mac],
            capture_output=True,
            text=True,
            timeout=5,
            check=False,
        )  # nosec B603
    except (subprocess.SubprocessError, OSError):
        return False
    text = res.stdout.lower()
    return "bonded: yes" in text or "paired: yes" in text


def pair_with_display_yes_no(mac: str, timeout_secs: float = 30.0) -> tuple[bool, str]:
    """Bond once the way Health & Vitals Health does on Android.

    Health & Vitals calls ``BluetoothDevice.createBond()``. For passkey confirmation and
    consent it calls ``setPairingConfirmation(true)`` after one second. The
    number is shown; it is not typed.
    """
    if not MAC_PATTERN.match(mac):
        return False, f"Invalid MAC address format: {mac}"
    try:
        import dbus
        import dbus.mainloop.glib
        import dbus.service
        from gi.repository import GLib
    except ImportError as exc:
        return False, f"BlueZ confirmation agent is unavailable: {exc}"

    class Rejected(dbus.DBusException):
        _dbus_error_name = "org.bluez.Error.Rejected"

    agent_path = "/org/healthvitals/desktop/DisplayYesNo"
    agent_iface = "org.bluez.Agent1"

    class ConfirmAgent(dbus.service.Object):
        def __init__(self, bus):
            super().__init__(bus, agent_path)
            self.passkey: int | None = None

        @dbus.service.method(agent_iface, in_signature="os", out_signature="")
        def DisplayPinCode(self, _device, pincode):
            self.passkey = int(str(pincode)) if str(pincode).isdigit() else None

        @dbus.service.method(agent_iface, in_signature="ouq", out_signature="")
        def DisplayPasskey(self, _device, passkey, _entered):
            self.passkey = int(passkey)

        @dbus.service.method(agent_iface, in_signature="ou", out_signature="")
        def RequestConfirmation(self, _device, passkey):
            self.passkey = int(passkey)

        @dbus.service.method(agent_iface, in_signature="o", out_signature="")
        def RequestAuthorization(self, _device):
            return

        @dbus.service.method(agent_iface, in_signature="os", out_signature="")
        def AuthorizeService(self, _device, _uuid):
            return

        @dbus.service.method(agent_iface, in_signature="o", out_signature="s")
        def RequestPinCode(self, _device):
            raise Rejected("This meter uses passkey confirmation, not a typed PIN")

        @dbus.service.method(agent_iface, in_signature="o", out_signature="u")
        def RequestPasskey(self, _device):
            raise Rejected("This meter uses passkey confirmation, not a typed code")

        @dbus.service.method(agent_iface, in_signature="", out_signature="")
        def Cancel(self):
            return

        @dbus.service.method(agent_iface, in_signature="", out_signature="")
        def Release(self):
            return

    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    manager = dbus.Interface(bus.get_object("org.bluez", "/org/bluez"), "org.bluez.AgentManager1")
    objects = dbus.Interface(bus.get_object("org.bluez", "/"), "org.freedesktop.DBus.ObjectManager")
    device_path = None
    for path, ifaces in objects.GetManagedObjects().items():
        dev = ifaces.get("org.bluez.Device1")
        if dev and str(dev.get("Address", "")).upper() == mac.upper():
            device_path = path
            break
    if device_path is None:
        return False, f"BlueZ does not know {mac}. Put the meter in pairing mode and scan again."

    agent = ConfirmAgent(bus)
    state = {"done": False, "ok": False, "detail": "Pairing timed out"}
    loop = GLib.MainLoop()

    def finish(ok: bool, detail: str) -> bool:
        if state["done"]:
            return False
        state["done"] = True
        state["ok"] = ok
        state["detail"] = detail
        try:
            manager.UnregisterAgent(agent_path)
        except dbus.exceptions.DBusException:
            pass
        loop.quit()
        return False

    try:
        manager.RegisterAgent(agent_path, "DisplayYesNo")
        manager.RequestDefaultAgent(agent_path)
    except dbus.exceptions.DBusException as exc:
        return False, f"Could not register the pairing agent: {exc}"

    props = dbus.Interface(bus.get_object("org.bluez", device_path), "org.freedesktop.DBus.Properties")
    try:
        props.Set("org.bluez.Device1", "Trusted", dbus.Boolean(True))
    except dbus.exceptions.DBusException:
        pass
    device = dbus.Interface(bus.get_object("org.bluez", device_path), "org.bluez.Device1")

    def on_ok():
        shown = f"{agent.passkey:06d}" if agent.passkey is not None else "no code shown"
        finish(True, f"Paired. Confirmed passkey {shown}.")

    def on_err(exc):
        text = str(exc)
        if agent.passkey is None and "Authentication" in text:
            text = (
                "Authentication failed before a passkey appeared. "
                "Hold Up on the meter until the blue light flashes, then sync once."
            )
        elif agent.passkey is not None:
            text = f"Passkey {agent.passkey:06d} was shown, then pairing failed: {exc}"
        finish(False, text)

    def start_pair():
        device.Pair(reply_handler=on_ok, error_handler=on_err, timeout=int(timeout_secs))
        return False

    GLib.timeout_add(200, start_pair)
    GLib.timeout_add(int(timeout_secs * 1000) + 2000, lambda: finish(False, state["detail"]))
    loop.run()
    return state["ok"], state["detail"]


def unpair_device(mac: str) -> bool:
    """Remove device from bluetoothctl."""
    if not shutil.which("bluetoothctl") or not MAC_PATTERN.match(mac):
        return False
    try:
        res = subprocess.run(
            [BT_CTL, "remove", mac],
            capture_output=True,
            text=True,
            timeout=5,
            check=False,
        )  # nosec B603
        return res.returncode == 0
    except (subprocess.SubprocessError, OSError):
        return False


def inspect_ble_device_info(mac: str) -> dict[str, Any]:
    """Retrieve cached BlueZ metadata (Name, Alias, UUIDs, ManufacturerData)."""
    if not shutil.which("bluetoothctl") or not MAC_PATTERN.match(mac):
        return {}
    try:
        proc = subprocess.run(
            [BT_CTL, "info", mac],
            capture_output=True,
            text=True,
            timeout=2,
            check=False,
        )  # nosec B603
        data: dict[str, Any] = {"uuids": []}
        for line in proc.stdout.splitlines():
            line_s = line.strip()
            if line_s.startswith("Name:"):
                data["name"] = line_s.split("Name:", 1)[1].strip()
            elif line_s.startswith("Alias:"):
                data["alias"] = line_s.split("Alias:", 1)[1].strip()
            elif line_s.startswith("UUID:"):
                data["uuids"].append(line_s.split("UUID:", 1)[1].strip().lower())
            elif line_s.startswith("ManufacturerData.Key:"):
                data["mfg_key"] = line_s.split("Key:", 1)[1].strip()
        return data
    except (subprocess.SubprocessError, OSError):
        return {}


class BleScannerWorker(QThread):
    """Background worker for discovering Bluetooth Low Energy medical peripherals."""

    devices_found = Signal(list)
    scan_status = Signal(str)
    finished = Signal()

    def __init__(self, scan_duration: int = 8):
        super().__init__()
        self.scan_duration = scan_duration
        self._is_cancelled = False
        self._scan_proc: subprocess.Popen[str] | None = None

    def cancel(self):
        """Stop an in-progress discovery immediately so the window can close."""
        self._is_cancelled = True
        self.requestInterruption()
        proc = self._scan_proc
        if proc is not None and proc.poll() is None:
            try:
                proc.kill()
            except OSError:
                pass

    def run(self):
        """Perform discovery scan and parse BlueZ device entries."""
        if self._is_cancelled:
            self.finished.emit()
            return
        discovered: dict[str, dict[str, Any]] = {}

        if not is_bluetooth_powered():
            self.scan_status.emit("Enabling Bluetooth controller...")
            power_on_bluetooth()

        if shutil.which("bluetoothctl") and not self._is_cancelled:
            self.scan_status.emit("Scanning for active Bluetooth LE broadcasts...")
            scan_stdout = ""
            try:
                proc = subprocess.Popen(
                    [BT_CTL, "--timeout", str(self.scan_duration), "scan", "on"],
                    stdout=subprocess.PIPE,
                    stderr=subprocess.DEVNULL,
                    text=True,
                )  # nosec B603
                self._scan_proc = proc
                if self._is_cancelled:
                    try:
                        proc.kill()
                    except OSError:
                        pass
                try:
                    scan_stdout, _stderr = proc.communicate(timeout=self.scan_duration + 3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    scan_stdout, _stderr = proc.communicate()
            except (subprocess.SubprocessError, OSError):
                scan_stdout = ""
            finally:
                self._scan_proc = None
            if self._is_cancelled:
                self.finished.emit()
                return

            devices_stdout = ""
            try:
                proc = subprocess.run(
                    [BT_CTL, "devices"],
                    capture_output=True,
                    text=True,
                    timeout=4,
                    check=False,
                )  # nosec B603
                devices_stdout = proc.stdout
            except (subprocess.SubprocessError, OSError):
                devices_stdout = ""

            raw_devices = parse_bluetoothctl_scan(scan_stdout, devices_stdout)
            results = build_discovered_devices(
                raw_devices,
                inspect_info=inspect_ble_device_info,
                is_cancelled=lambda: self._is_cancelled,
            )
            discovered = {d["mac"]: d for d in results}

        if self._is_cancelled:
            self.finished.emit()
            return
        results = sorted(discovered.values(), key=lambda d: (not d["is_medical"], d["name"]))
        self.devices_found.emit(results)
        self.finished.emit()

    def _infer_device_kind(self, name: str) -> str:
        return infer_device_kind(name)


# Let BlueZ finish the scan before the connection, or the monitor accepts the link and drops it.
ADVERTISE_SETTLE_SECS = 0.3
# Long enough to see the radio the monitor turns on by itself at the end of a reading.
QUIET_SCAN_SECS = 8.0


class BleSyncWorker(QThread):
    """Background worker for synchronizing real measurements over Bluetooth Low Energy."""

    sync_started = Signal(str)
    reading_received = Signal(object)
    sync_success = Signal(list)
    sync_error = Signal(str)
    finished = Signal()

    def __init__(
        self,
        mac: str,
        profile_id: int,
        device_name: str = "Omron BP7350",
        device_category: str = "Blood Pressure Monitor",
        timeout_secs: float = 12.0,
        quiet: bool = False,
        device_model: str = "",
        listen_slice_secs: float = 0.1,
    ):
        super().__init__()
        self.mac = mac
        self.profile_id = profile_id
        self.device_name = device_name
        self.device_model = device_model
        self.device_category = device_category
        self.timeout_secs = timeout_secs
        self.quiet = quiet
        self.listen_slice_secs = listen_slice_secs
        self._is_cancelled = False
        self._loop: asyncio.AbstractEventLoop | None = None
        self._main_task: asyncio.Task | None = None

    def cancel(self):
        """Request cooperative cancellation of the BLE synchronization task."""
        self._is_cancelled = True
        self.requestInterruption()
        loop = self._loop
        task = self._main_task
        if loop is not None and loop.is_running() and task is not None and not task.done():
            loop.call_soon_threadsafe(task.cancel)

    async def _sleep_or_cancel(self, seconds: float) -> None:
        """Sleep in short slices so closing the window is not stuck behind a long wait."""
        if seconds <= 0 or self._is_cancelled:
            return
        deadline = time.monotonic() + seconds
        while not self._is_cancelled and time.monotonic() < deadline:
            await asyncio.sleep(min(0.05, max(0.0, deadline - time.monotonic())))

    async def _await_advertisement(self, scanner_cls: type):
        """Return the device once this MAC advertises. Cancel returns within one slice."""
        if self._is_cancelled:
            return None
        found: dict[str, Any] = {}
        seen = asyncio.Event()
        loop = asyncio.get_running_loop()

        def on_detect(device: Any, _advertisement: Any) -> None:
            address = str(getattr(device, "address", "") or "")
            if address.upper() != self.mac.upper():
                return

            def store() -> None:
                found["device"] = device
                seen.set()

            loop.call_soon_threadsafe(store)

        from bleak.exc import BleakError

        scanner = scanner_cls(detection_callback=on_detect)
        try:
            await scanner.start()
            await asyncio.sleep(0)
            deadline = time.monotonic() + QUIET_SCAN_SECS
            while not self._is_cancelled and not seen.is_set() and time.monotonic() < deadline:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    break
                with contextlib.suppress(TimeoutError, asyncio.CancelledError):
                    await asyncio.wait_for(seen.wait(), timeout=min(0.05, remaining))
            return None if self._is_cancelled else found.get("device")
        except asyncio.CancelledError:
            return None
        finally:
            stop = getattr(scanner, "stop", None)
            if stop is not None:
                with contextlib.suppress(BleakError, OSError, asyncio.CancelledError):
                    await asyncio.wait_for(stop(), timeout=0.5)

    async def _disconnect_quiet(self, client: Any) -> None:
        from bleak.exc import BleakError

        if not getattr(client, "is_connected", False):
            return
        with contextlib.suppress(BleakError, OSError, asyncio.CancelledError):
            await asyncio.wait_for(client.disconnect(), timeout=0.5)

    async def _open_client(self, target: Any):
        """Connect, but drop the attempt within one slice after cancel()."""
        from bleak import BleakClient
        from bleak.exc import BleakError

        client = BleakClient(target, timeout=self.timeout_secs)
        task = asyncio.create_task(client.connect())
        try:
            while not task.done():
                if self._is_cancelled:
                    task.cancel()
                    with contextlib.suppress(asyncio.CancelledError, BleakError, OSError):
                        await asyncio.wait_for(asyncio.shield(task), timeout=0.1)
                    await self._disconnect_quiet(client)
                    return None
                with contextlib.suppress(TimeoutError, asyncio.CancelledError):
                    await asyncio.wait_for(asyncio.shield(task), 0.05)
            await task
            if self._is_cancelled:
                await self._disconnect_quiet(client)
                return None
            return client
        except asyncio.CancelledError:
            task.cancel()
            await self._disconnect_quiet(client)
            return None
        except (BleakError, OSError):
            await self._disconnect_quiet(client)
            raise

    def run(self):
        if self._is_cancelled:
            self.finished.emit()
            return
        try:
            # pylint: disable=import-outside-toplevel
            from bleak.exc import BleakError
        except ImportError:
            self.sync_error.emit(
                "python-bleak library is required for direct Bluetooth LE synchronization."
            )
            self.finished.emit()
            return

        worker = self

        class _WorkerBleLinkAdapter:
            def release_autoconnect(self, mac: str) -> None:
                release_bluetooth_autoconnect(mac)

            def is_bonded(self, mac: str) -> bool:
                return device_is_bonded(mac)

            def pair_display_yes_no(self, mac: str) -> tuple[bool, str]:
                return pair_with_display_yes_no(mac)

            def settle_secs(self) -> float:
                return ADVERTISE_SETTLE_SECS

            async def await_advertisement(self, _mac: str) -> Any | None:
                from bleak import BleakScanner

                return await worker._await_advertisement(BleakScanner)

            async def sleep_or_cancel(self, seconds: float) -> None:
                await worker._sleep_or_cancel(seconds)

            async def open_client(self, target: Any) -> Any | None:
                return await worker._open_client(target)

            async def disconnect_quiet(self, client: Any) -> None:
                await worker._disconnect_quiet(client)

        session = BleSyncSession(
            _WorkerBleLinkAdapter(),
            link_errors=(BleakError, OSError),
        )
        req = BleSyncRequest(
            mac=self.mac,
            profile_id=self.profile_id,
            device_name=self.device_name,
            device_model=self.device_model,
            device_category=self.device_category,
            quiet=self.quiet,
            listen_slice_secs=self.listen_slice_secs,
        )

        outcome = None
        loop = asyncio.new_event_loop()
        self._loop = loop
        asyncio.set_event_loop(loop)

        async def main_coro():
            nonlocal outcome
            self._main_task = asyncio.current_task()
            try:
                outcome = await session.run(
                    req,
                    is_cancelled=lambda: self._is_cancelled,
                    on_status=self.sync_started.emit,
                    on_reading=self.reading_received.emit,
                )
            except asyncio.CancelledError:
                pass
            finally:
                self._main_task = None

        try:
            loop.run_until_complete(main_coro())
        except asyncio.CancelledError:
            pass
        finally:
            self._loop = None
            with contextlib.suppress(Exception):
                pending = [t for t in asyncio.all_tasks(loop) if not t.done()]
                for t in pending:
                    t.cancel()
                if pending:
                    loop.run_until_complete(asyncio.gather(*pending, return_exceptions=True))
                loop.close()

        if outcome is not None:
            if outcome.readings and not self._is_cancelled:
                self.sync_success.emit(outcome.readings)
            elif outcome.error and not self._is_cancelled:
                self.sync_error.emit(outcome.error)
        self.finished.emit()


def generate_simulated_reading(device_name: str, profile_id: int) -> Reading | None:
    """Generate realistic measurement data based on device type."""
    now = datetime.now(timezone.utc).astimezone()
    name_l = device_name.lower()

    bp_keywords = (
        "bp", "blood", "pressure", "omron", "hem", "evolv",
        "withings bpm", "m7", "7350", "bp7350", "blesmart",
    )
    if any(k in name_l for k in bp_keywords):
        sys = random.randint(116, 134)  # nosec B311
        dia = random.randint(74, 86)  # nosec B311
        pulse = random.randint(64, 82)  # nosec B311
        return Reading(
            id=None,
            profile_id=profile_id,
            timestamp=now,
            reading_type="blood_pressure",
            val1=float(sys),
            val2=float(dia),
            val3=float(pulse),
            unit="mmHg",
            tag="Resting",
            note="Transmitted via BLE",
            device_source=device_name,
        )

    if any(k in name_l for k in ("oxy", "spo2", "oximeter", "beurer po", "po60", "po 60")):
        spo2 = random.randint(96, 99)  # nosec B311
        pulse = random.randint(68, 78)  # nosec B311
        return Reading(
            id=None,
            profile_id=profile_id,
            timestamp=now,
            reading_type="oxygen",
            val1=float(spo2),
            val2=float(pulse),
            unit="%",
            tag="Resting",
            note="Transmitted via BLE",
            device_source=device_name,
        )

    if any(k in name_l for k in ("glu", "accu", "contour", "instant", "freestyle", "blood sugar")):
        val = random.randint(88, 120)  # nosec B311
        return Reading(
            id=None,
            profile_id=profile_id,
            timestamp=now,
            reading_type="glucose",
            val1=float(val),
            unit="mg/dL",
            tag="Fasting",
            note="Transmitted via BLE",
            device_source=device_name,
        )

    if any(k in name_l for k in ("scale", "weight", "a&d uc", "body+", "bf 700", "uc-352")):
        w = round(random.uniform(74.0, 78.0), 1)  # nosec B311
        bmi = round(w / (1.78**2), 1)
        return Reading(
            id=None,
            profile_id=profile_id,
            timestamp=now,
            reading_type="weight",
            val1=float(w),
            val2=float(bmi),
            unit="kg",
            note="Transmitted via BLE",
            device_source=device_name,
        )

    if any(k in name_l for k in ("temp", "thermo", "ir20", "fora ir")):
        temp = round(random.uniform(36.4, 37.1), 1)  # nosec B311
        return Reading(
            id=None,
            profile_id=profile_id,
            timestamp=now,
            reading_type="temperature",
            val1=float(temp),
            unit="°C",
            tag="Forehead",
            note="Transmitted via BLE",
            device_source=device_name,
        )

    # Generic Blood Pressure fallback
    return Reading(
        id=None,
        profile_id=profile_id,
        timestamp=now,
        reading_type="blood_pressure",
        val1=120.0,
        val2=80.0,
        val3=72.0,
        unit="mmHg",
        note="Transmitted via BLE",
        device_source=device_name,
    )
