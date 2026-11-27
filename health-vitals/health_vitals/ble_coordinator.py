"""Deep BLE device coordinator owning discovery, off-thread pairing, round-robin auto-sync, and shutdown."""

from collections.abc import Callable
from typing import Any, Protocol

from PySide6.QtCore import QObject, QThread, QTimer, Signal

from .bluetooth_sync import (
    BleScannerWorker,
    BleSyncWorker,
    auto_sync_device,
    is_bluetooth_powered,
    known_hardware_for,
    pair_and_trust_device,
    power_on_bluetooth,
    unpair_device,
)
from .database import DatabaseManager


class BleTransport(Protocol):
    """Seam for BlueZ/Bleak hardware operations and worker factories."""

    def is_powered(self) -> bool: ...
    def power_on(self) -> bool: ...
    def pair_and_trust(self, mac: str) -> bool: ...
    def unpair(self, mac: str) -> bool: ...
    def create_scanner(self, scan_duration: int) -> Any: ...
    def create_sync_worker(self, dev: dict, profile_id: int, quiet: bool) -> Any: ...


class BlueZBleakAdapter:
    """Production BLE transport backed by BlueZ and Bleak."""

    def is_powered(self) -> bool:
        return is_bluetooth_powered()

    def power_on(self) -> bool:
        return power_on_bluetooth()

    def pair_and_trust(self, mac: str) -> bool:
        ok, _msg = pair_and_trust_device(mac)
        return ok

    def unpair(self, mac: str) -> bool:
        return unpair_device(mac)

    def create_scanner(self, scan_duration: int) -> BleScannerWorker:
        return BleScannerWorker(scan_duration=scan_duration)

    def create_sync_worker(self, dev: dict, profile_id: int, quiet: bool) -> BleSyncWorker:
        return BleSyncWorker(
            mac=(dev.get("mac_address") or "").strip(),
            profile_id=profile_id,
            device_name=dev["name"],
            device_model=dev.get("model") or "",
            device_category=dev.get("category") or "Blood Pressure Monitor",
            timeout_secs=12.0,
            quiet=quiet,
        )


class _BleActionWorker(QThread):
    """Runs blocking bluetoothctl operations (pair/unpair/power_on) off the Qt UI thread."""

    done = Signal(bool)

    def __init__(self, fn: Callable[[], bool]):
        super().__init__()
        self._fn = fn

    def cancel(self):
        self.requestInterruption()

    def run(self):
        ok = False
        try:
            ok = bool(self._fn())
        except (OSError, RuntimeError):
            ok = False
        if not self.isInterruptionRequested():
            self.done.emit(ok)


class BleDeviceCoordinator(QObject):
    """Deep coordinator encapsulating BLE discovery, pairing, round-robin auto-sync, and shutdown."""

    devices_discovered = Signal(list)
    scan_finished = Signal()
    bt_power_changed = Signal(bool)
    device_list_changed = Signal()
    reading_synced = Signal()
    status_message = Signal(str)
    sync_started = Signal(dict, str, bool)
    sync_completed = Signal(dict, list, list, bool)
    sync_failed = Signal(dict, str, bool)

    def __init__(
        self,
        db: DatabaseManager,
        profile_id: int,
        parent: QObject | None = None,
        *,
        transport: BleTransport | None = None,
        start_timers: bool = True,
    ):
        super().__init__(parent)
        self.db = db
        self.profile_id = profile_id
        self.transport: BleTransport = transport or BlueZBleakAdapter()
        self.scanner_worker: Any = None
        self.sync_worker: Any = None
        self._action_worker: _BleActionWorker | None = None
        self._power_worker: _BleActionWorker | None = None
        self._auto_queue: list[dict] = []
        self._auto_queue_active = False
        self._auto_sync_cursor = 0
        self._shutting_down = False

        self._auto_sync_timer = QTimer(self)
        self._auto_sync_timer.setInterval(25_000)
        self._auto_sync_timer.timeout.connect(self.run_auto_sync_pass)

        self._auto_sync_soon = QTimer(self)
        self._auto_sync_soon.setSingleShot(True)
        self._auto_sync_soon.setInterval(5_000)
        self._auto_sync_soon.timeout.connect(self.run_auto_sync_pass)

        if start_timers:
            self._auto_sync_timer.start()
            self._auto_sync_soon.start()

    def set_profile(self, profile_id: int) -> None:
        self.profile_id = profile_id

    def is_powered(self) -> bool:
        return self.transport.is_powered()

    def probe_power_async(self) -> bool:
        """Check Bluetooth adapter power state off the Qt UI thread."""
        if self._shutting_down:
            return False
        if self._power_worker is not None and self._power_worker.isRunning():
            return False
        worker = _BleActionWorker(self.transport.is_powered)
        worker.done.connect(self.bt_power_changed.emit)
        self._power_worker = worker
        worker.start()
        return True

    def power_on_async(self) -> bool:
        """Power on Bluetooth off the UI thread and emit bt_power_changed."""
        if self._action_worker is not None and self._action_worker.isRunning():
            return False
        worker = _BleActionWorker(self.transport.power_on)
        worker.done.connect(lambda _ok: self.probe_power_async())
        self._action_worker = worker
        worker.start()
        return True

    def start_scan(self, scan_duration: int = 8) -> bool:
        if self._shutting_down:
            return False
        if self.scanner_worker is not None and self.scanner_worker.isRunning():
            return False
        worker = self.transport.create_scanner(scan_duration)
        worker.devices_found.connect(self.devices_discovered.emit)
        worker.finished.connect(self._on_scan_finished)
        self.scanner_worker = worker
        worker.start()
        return True

    def _on_scan_finished(self) -> None:
        self.scan_finished.emit()
        self.probe_power_async()

    def upsert_device(
        self,
        *,
        name: str,
        model: str,
        mac_address: str,
        category: str,
        connection_type: str,
        serial_number: str = "",
        hardware_details: str = "",
        apply_known_identity: bool = False,
    ) -> int:
        """Save or update a paired device, enriching blank fields from the known-meter catalog."""
        if apply_known_identity or not serial_number or not hardware_details:
            identity = known_hardware_for(name, model)
            if identity:
                model = model or identity.get("model", "")
                category = category or identity.get("category", "")
                serial_number = serial_number or identity.get("serial_number", "")
                hardware_details = hardware_details or identity.get("hardware_details", "")

        dev_id = self.db.upsert_device(
            profile_id=self.profile_id,
            name=name,
            model=model,
            mac_address=mac_address,
            category=category,
            connection_type=connection_type,
            serial_number=serial_number,
            hardware_details=hardware_details,
        )
        self.device_list_changed.emit()
        return dev_id

    def pair_and_save_device(
        self,
        *,
        name: str,
        model: str,
        mac_address: str,
        category: str,
        connection_type: str,
        serial_number: str = "",
        hardware_details: str = "",
        apply_known_identity: bool = False,
    ) -> int:
        """Persist device immediately and run BlueZ pair_and_trust off the UI thread."""
        dev_id = self.upsert_device(
            name=name,
            model=model,
            mac_address=mac_address,
            category=category,
            connection_type=connection_type,
            serial_number=serial_number,
            hardware_details=hardware_details,
            apply_known_identity=apply_known_identity,
        )
        mac = mac_address.strip()
        if mac and not (self._action_worker is not None and self._action_worker.isRunning()):
            worker = _BleActionWorker(lambda m=mac: self.transport.pair_and_trust(m))
            self._action_worker = worker
            worker.start()
        return dev_id

    def remove_device(self, device_id: int, mac: str | None) -> None:
        """Delete device from DB and unpair from BlueZ off the UI thread."""
        self.db.delete_device(device_id)
        self.device_list_changed.emit()
        cleaned = (mac or "").strip()
        if cleaned and not (self._action_worker is not None and self._action_worker.isRunning()):
            worker = _BleActionWorker(lambda m=cleaned: self.transport.unpair(m))
            self._action_worker = worker
            worker.start()

    def run_auto_sync_pass(self) -> None:
        """Visit eligible bonded meters round-robin while no scan or sync is active."""
        if self._shutting_down or self._auto_queue_active:
            return
        if self.sync_worker is not None and self.sync_worker.isRunning():
            return
        if self.scanner_worker is not None and self.scanner_worker.isRunning():
            return
        if not self.transport.is_powered():
            return
        eligible = [dev for dev in self.db.list_devices(self.profile_id) if auto_sync_device(dev)]
        if not eligible:
            return
        cursor = self._auto_sync_cursor % len(eligible)
        self._auto_sync_cursor = (cursor + 1) % len(eligible)
        self._auto_queue = eligible[cursor:] + eligible[:cursor]
        self._auto_queue_active = True
        self._auto_sync_next()

    def _auto_sync_next(self) -> None:
        if self._shutting_down:
            self._auto_queue = []
            self._auto_queue_active = False
            return
        if self.sync_worker is not None and self.sync_worker.isRunning():
            self._auto_queue = []
            self._auto_queue_active = False
            return
        if not self._auto_queue:
            self._auto_queue_active = False
            self._arm_next_auto_sync()
            return
        dev = self._auto_queue.pop(0)
        self.sync_device(dev, quiet=True, then=self._auto_sync_next)

    def _arm_next_auto_sync(self) -> None:
        if self._shutting_down or self._auto_sync_soon.isActive():
            return
        self._auto_sync_soon.setInterval(2_000)
        self._auto_sync_soon.start()

    def cancel_active_sync(self) -> None:
        worker = self.sync_worker
        if worker is not None and worker.isRunning() and hasattr(worker, "cancel"):
            worker.cancel()

    def sync_device(
        self,
        dev: dict,
        *,
        quiet: bool = False,
        then: Callable[[], None] | None = None,
    ) -> bool:
        """Run a BLE sync worker for one device, deduplicating and saving readings."""
        if self._shutting_down:
            return False
        mac = (dev.get("mac_address") or "").strip()
        if not mac:
            if not quiet:
                self.sync_failed.emit(
                    dev, f"{dev['name']} does not have a Bluetooth MAC address configured.", False
                )
            if then is not None:
                then()
            return False
        if self.sync_worker is not None and self.sync_worker.isRunning():
            if not quiet:
                self.status_message.emit("A meter sync is already running")
            if then is not None:
                then()
            return False

        worker = self.transport.create_sync_worker(dev, self.profile_id, quiet)
        self.sync_worker = worker

        def on_started(msg: str):
            if not self._shutting_down:
                self.sync_started.emit(dev, msg, quiet)

        def on_success(readings: list):
            if self._shutting_down:
                return
            fresh = self.db.record_synced_readings(self.profile_id, dev["id"], readings)
            if quiet and not fresh:
                return
            if not fresh:
                self.db.update_device_sync(dev["id"])
            self.device_list_changed.emit()
            self.reading_synced.emit()
            if quiet:
                if len(fresh) == 1:
                    saved = fresh[0].display_value
                else:
                    saved = f"{len(fresh)} readings, latest {fresh[-1].display_value}"
                self.status_message.emit(f"Saved from {dev['name']}: {saved}")
            self.sync_completed.emit(dev, fresh, readings, quiet)

        def on_error(err_msg: str):
            if not self._shutting_down:
                self.sync_failed.emit(dev, err_msg, quiet)

        def on_finished():
            if self.sync_worker is worker:
                self.sync_worker = None
            if not self._shutting_down and then is not None:
                then()

        worker.sync_started.connect(on_started)
        worker.sync_success.connect(on_success)
        worker.sync_error.connect(on_error)
        worker.finished.connect(on_finished)
        worker.start()
        return True

    def shutdown(self) -> None:
        """Stop auto-sync timers and cooperatively cancel/join all BLE workers."""
        self._shutting_down = True
        self._auto_queue = []
        self._auto_queue_active = False
        self._auto_sync_timer.stop()
        self._auto_sync_soon.stop()
        for worker, timeout_ms in (
            (self.sync_worker, 1500),
            (self.scanner_worker, 1000),
            (self._action_worker, 1000),
            (self._power_worker, 1000),
        ):
            if worker is not None and worker.isRunning():
                if hasattr(worker, "cancel"):
                    worker.cancel()
                worker.wait(timeout_ms)
