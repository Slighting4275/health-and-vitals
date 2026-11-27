"""Blood-pressure grid and glucose target cards for the Details page.

The pictures are drawn by the Rust chart-render binary with tiny-skia, at the
poster proportions (690×1024 and 687×1024, doubled). The widget shows that
image fitted to the Details column, so the frame, labels, and markers stay
in proportion.
"""

import json
import math
import subprocess
from datetime import datetime
from pathlib import Path

from PySide6.QtCore import QRectF, QSize, Qt
from PySide6.QtGui import QPainter, QPixmap, QResizeEvent
from PySide6.QtWidgets import QSizePolicy, QToolTip, QWidget

from ..chart_widget import apply_readable_tooltip, tip_html
from ..models import Reading
from ..vitals import (
    bp_zone,
    glucose_columns,
    glucose_mg,
)


def _renderer_binary() -> Path:
    root = Path(__file__).resolve().parents[2]
    release = root / "chart-render" / "target" / "release" / "chart-render"
    debug = root / "chart-render" / "target" / "debug" / "chart-render"
    if release.is_file():
        return release
    if debug.is_file():
        return debug
    raise FileNotFoundError(f"chart-render is not built ({release})")


def render_chart(payload: dict) -> tuple[bytes, dict]:
    """Ask the tiny-skia renderer for one poster and its marker geometry."""
    completed = subprocess.run(
        [str(_renderer_binary())],
        input=json.dumps(payload).encode(),
        capture_output=True,
        check=False,
    )
    if completed.returncode != 0:
        detail = completed.stderr.decode(errors="replace").strip()
        raise RuntimeError(detail or f"chart-render exited {completed.returncode}")
    return _decode_chart(completed.stdout)


def _decode_chart(blob: bytes) -> tuple[bytes, dict]:
    header = b"healthvitals1\n"
    if not blob.startswith(header) or len(blob) < len(header) + 4:
        raise RuntimeError("chart-render returned an unexpected image")
    rest = blob[len(header) :]
    size = int.from_bytes(rest[:4], "little")
    meta = json.loads(rest[4 : 4 + size])
    png = rest[4 + size :]
    if not png.startswith(b"\x89PNG"):
        raise RuntimeError("chart-render image is not a PNG")
    return png, meta


def _when(reading: Reading) -> str:
    stamp = reading.timestamp
    if isinstance(stamp, datetime):
        return stamp.strftime("%b %d %H:%M")
    return ""


class _PosterChart(QWidget):
    """Shows one tiny-skia poster, scaled to the widget with its aspect kept."""

    def __init__(self, kind: str, parent: QWidget | None = None):
        super().__init__(parent)
        self._kind = kind
        self._readings: list[Reading] = []
        self._current_id: int | None = None
        self._pixmap = QPixmap()
        self._meta: dict = {"width": 1380, "height": 2048, "plot": {"x": 0, "y": 0, "w": 1, "h": 1}, "markers": []}
        self._cache_key = ""
        self._error = ""
        self._painted_height = 0
        self.setMouseTracking(True)
        self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Expanding)
        self.setMinimumSize(240, 96)
        apply_readable_tooltip(self)

    def sizeHint(self) -> QSize:
        return QSize(480, 320)

    def _output_height(self) -> int:
        """Pixel height of the PNG. Text is drawn at this size, then shown 1:1."""
        ratio = float(self.devicePixelRatioF() or 1.0)
        aspect = 1380 / 2048 if self._kind == "blood_pressure" else 1374 / 2048
        avail_w = max(self.width(), 1) * ratio
        avail_h = max(self.height(), 1) * ratio
        height = avail_h if avail_w / avail_h > aspect else avail_w / aspect
        stepped = int(height // 64) * 64
        return max(640, min(stepped, 1600))

    def resizeEvent(self, event: QResizeEvent) -> None:
        super().resizeEvent(event)
        if self._output_height() != self._painted_height:
            self._cache_key = ""
            self.update()

    def _fit(self) -> QRectF:
        image_w = float(self._meta.get("width") or 1)
        image_h = float(self._meta.get("height") or 1)
        bounds = QRectF(self.rect())
        scale = min(bounds.width() / image_w, bounds.height() / image_h)
        width = image_w * scale
        height = image_h * scale
        return QRectF(
            bounds.left() + (bounds.width() - width) / 2.0,
            bounds.top() + (bounds.height() - height) / 2.0,
            width,
            height,
        )

    def _scale(self) -> tuple[QRectF, float, float]:
        fit = self._fit()
        image_w = float(self._meta.get("width") or 1)
        image_h = float(self._meta.get("height") or 1)
        return fit, fit.width() / image_w, fit.height() / image_h

    def plot_rect(self) -> QRectF:
        self._ensure()
        fit, sx, sy = self._scale()
        plot = self._meta.get("plot") or {}
        return QRectF(
            fit.left() + float(plot.get("x", 0)) * sx,
            fit.top() + float(plot.get("y", 0)) * sy,
            float(plot.get("w", 0)) * sx,
            float(plot.get("h", 0)) * sy,
        )

    def _ensure(self) -> None:
        payload = self._payload()
        key = json.dumps(payload, sort_keys=True, default=str)
        if key == self._cache_key and not self._pixmap.isNull():
            return
        try:
            png, meta = render_chart(payload)
        except (OSError, RuntimeError, json.JSONDecodeError) as exc:
            self._error = str(exc)
            self._pixmap = QPixmap()
            self._cache_key = ""
            return
        pixmap = QPixmap()
        if not pixmap.loadFromData(png, "PNG"):
            self._error = "chart image could not be loaded"
            self._cache_key = ""
            return
        self._pixmap = pixmap
        self._meta = meta
        self._error = ""
        self._cache_key = key
        self._painted_height = int(meta.get("height") or 0)

    def paintEvent(self, _event):
        self._ensure()
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        if self._pixmap.isNull():
            painter.drawText(self.rect(), int(Qt.AlignmentFlag.AlignCenter), self._error or "Chart")
            return
        painter.drawPixmap(self._fit().toRect(), self._pixmap)

    def mouseMoveEvent(self, event):
        pos = event.position()
        for marker in self.placed_markers():
            if math.hypot(marker["x"] - pos.x(), marker["y"] - pos.y()) <= 16:
                QToolTip.showText(self.mapToGlobal(event.pos()), tip_html(self._tip(marker)), self)
                return
        QToolTip.hideText()

    def _payload(self) -> dict:
        return {
            "kind": self._kind,
            "current_id": self._current_id,
            "readings": [],
            "height": self._output_height(),
        }

    def _tip(self, _marker: dict) -> str:
        return ""


class BloodPressureChart(_PosterChart):
    """Cream systolic/diastolic grid for the one reading open on Details."""

    def __init__(self, parent: QWidget | None = None):
        super().__init__("blood_pressure", parent)
        self.setObjectName("BloodPressureChart")

    def set_readings(self, readings: list[Reading], current_id: int | None) -> None:
        self._readings = [row for row in readings if row.val2 is not None]
        self._current_id = current_id
        self._cache_key = ""
        self.update()

    def _payload(self) -> dict:
        return {
            "kind": "blood_pressure",
            "current_id": self._current_id,
            "height": self._output_height(),
            "readings": [
                {
                    "id": row.id,
                    "systolic": row.val1,
                    "diastolic": float(row.val2 or 0),
                    "when": _when(row),
                }
                for row in self._readings
            ],
        }

    def placed_markers(self) -> list[dict]:
        self._ensure()
        if self._error:
            raise RuntimeError(self._error)
        fit, sx, sy = self._scale()
        by_id = {row.id: row for row in self._readings}
        placed = []
        for marker in self._meta.get("markers", []):
            reading = by_id.get(marker.get("id"))
            if reading is None:
                continue
            placed.append(
                {
                    "id": reading.id,
                    "zone": bp_zone(reading.val1, float(reading.val2 or 0)),
                    "current": bool(marker.get("current")),
                    "x": fit.left() + float(marker["x"]) * sx,
                    "y": fit.top() + float(marker["y"]) * sy,
                    "systolic": reading.val1,
                    "diastolic": float(reading.val2 or 0),
                    "pulse": reading.val3,
                    "when": reading.timestamp,
                }
            )
        return placed

    def _tip(self, marker: dict) -> str:
        pulse = f"Pulse {int(marker['pulse'])} bpm" if marker.get("pulse") else "Pulse not stored"
        when = marker["when"]
        stamp = when.strftime("%b %d, %Y %H:%M") if isinstance(when, datetime) else ""
        value = f"{int(marker['systolic'])}/{int(marker['diastolic'])}"
        return f"{stamp}<br/><b>{value}</b><br/>{pulse}<br/>{marker['zone']}"


class GlucoseTargetChart(_PosterChart):
    """Two ADA target columns for the one glucose reading open on Details."""

    def __init__(self, parent: QWidget | None = None):
        super().__init__("glucose", parent)
        self.setObjectName("GlucoseTargetChart")

    def set_readings(self, readings: list[Reading], current_id: int | None) -> None:
        self._readings = list(readings)
        self._current_id = current_id
        self._cache_key = ""
        self.update()

    def _payload(self) -> dict:
        rows = []
        for row in self._readings:
            rows.append(
                {
                    "id": row.id,
                    "value": glucose_mg(row),
                    "columns": list(glucose_columns(row.tag)),
                    "when": _when(row),
                }
            )
        return {"kind": "glucose", "current_id": self._current_id, "height": self._output_height(), "readings": rows}

    def placed_markers(self) -> list[dict]:
        self._ensure()
        if self._error:
            raise RuntimeError(self._error)
        fit, sx, sy = self._scale()
        by_id = {row.id: row for row in self._readings}
        placed = []
        for marker in self._meta.get("markers", []):
            reading = by_id.get(marker.get("id"))
            if reading is None:
                continue
            placed.append(
                {
                    "id": reading.id,
                    "column": marker.get("column"),
                    "band": marker.get("band"),
                    "current": bool(marker.get("current")),
                    "value": float(marker.get("value") or 0),
                    "x": fit.left() + float(marker["x"]) * sx,
                    "y": fit.top() + float(marker["y"]) * sy,
                    "when": reading.timestamp,
                    "tag": reading.tag,
                }
            )
        return placed

    def _tip(self, marker: dict) -> str:
        when = marker["when"]
        stamp = when.strftime("%b %d, %Y %H:%M") if isinstance(when, datetime) else ""
        side = "Before meals" if marker["column"] == "before" else "After meals"
        meal = marker.get("tag") or "No meal tag"
        value = round(float(marker["value"]))
        return f"{stamp}<br/><b>{value} mg/dL</b><br/>{side}<br/>{marker['band']}<br/>{meal}"
