"""Custom high-performance vector chart widget for health vitals visualization."""

import math
from datetime import datetime, timedelta

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import (
    QBrush,
    QColor,
    QFont,
    QLinearGradient,
    QPainter,
    QPainterPath,
    QPalette,
    QPen,
)
from PySide6.QtWidgets import QApplication, QToolTip, QWidget

TOOLTIP_STYLE = (
    "QToolTip {"
    " color: #1A1612;"
    " background-color: #FFFDF8;"
    " border: 1px solid #C4BBA8;"
    " padding: 6px;"
    " font-size: 14px;"
    "}"
)


def install_readable_tooltips() -> None:
    """Give every tooltip dark text on a cream card. The app theme otherwise leaves black on gray."""
    app = QApplication.instance()
    if app is None:
        return
    sheet = app.styleSheet()
    if "QToolTip" in sheet and "#FFFDF8" in sheet:
        return
    app.setStyleSheet(f"{sheet}\n{TOOLTIP_STYLE}")


def apply_readable_tooltip(widget: QWidget) -> None:
    """Attach the cream tooltip to the widget that owns the hover."""
    install_readable_tooltips()
    widget.setStyleSheet(TOOLTIP_STYLE)
    palette = widget.palette()
    palette.setColor(QPalette.ColorRole.ToolTipBase, QColor("#FFFDF8"))
    palette.setColor(QPalette.ColorRole.ToolTipText, QColor("#1A1612"))
    widget.setPalette(palette)


def tip_html(body: str) -> str:
    """Rich-text tips ignore the palette unless the colors are in the HTML."""
    return '<div style="color:#1A1612; background-color:#FFFDF8; font-size:14px;">' + body + "</div>"

from .models import Reading


class HealthChartWidget(QWidget):
    def __init__(self, parent: QWidget | None = None):
        super().__init__(parent)
        self.setMouseTracking(True)
        self.setMinimumHeight(280)
        apply_readable_tooltip(self)

        self.reading_type: str = "blood_pressure"
        self.readings: list[Reading] = []
        self.hovered_point: tuple[QPointF, Reading, str] | None = None
        self.days_filter: int = 30
        self._rendered_points: list[tuple[QPointF, Reading, str]] = []

    def set_data(self, reading_type: str, readings: list[Reading], days: int = 30):
        self.reading_type = reading_type
        self.days_filter = days
        self.readings = sorted(readings, key=lambda r: r.timestamp)
        self.hovered_point = None
        self.update()

    def mouseMoveEvent(self, event):
        pos = event.position()
        found = False
        chart_points = getattr(self, "_rendered_points", [])

        for pt, reading, label in chart_points:
            dist = math.hypot(pt.x() - pos.x(), pt.y() - pos.y())
            if dist < 12:
                self.hovered_point = (pt, reading, label)
                status, _ = reading.clinical_status
                tip_text = f"<b>{reading.timestamp.strftime('%b %d, %Y %H:%M')}</b><br/>"
                tip_text += f"{label}: <b>{reading.display_value}</b><br/>"
                tip_text += f"Status: {status}"
                if reading.tag:
                    tip_text += f" ({reading.tag})"
                if reading.note:
                    tip_text += f"<br/><i>Note: {reading.note}</i>"
                QToolTip.showText(self.mapToGlobal(event.pos()), tip_html(tip_text), self)
                found = True
                self.update()
                break

        if not found and self.hovered_point is not None:
            self.hovered_point = None
            QToolTip.hideText()
            self.update()

    def paintEvent(self, _event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)

        rect = self.rect()
        painter.fillRect(rect, QColor("#1E222B"))

        margin_left = 65
        margin_right = 35
        margin_top = 35
        margin_bottom = 45

        plot_w = rect.width() - margin_left - margin_right
        plot_h = rect.height() - margin_top - margin_bottom

        if plot_w <= 40 or plot_h <= 40:
            return

        plot_rect = QRectF(margin_left, margin_top, plot_w, plot_h)

        # Plot background
        painter.fillRect(plot_rect, QColor("#171A21"))

        if not self.readings:
            painter.setPen(QColor("#78909C"))
            painter.setFont(QFont("Inter", 11))
            msg = "No readings available for this period.\nClick '+ Add Reading' above to log data."
            painter.drawText(plot_rect, Qt.AlignmentFlag.AlignCenter, msg)
            return

        # Determine min / max time
        start_time = min(r.timestamp for r in self.readings)
        end_time = max(r.timestamp for r in self.readings)
        time_span = max((end_time - start_time).total_seconds(), 3600)

        # Determine y range
        all_vals = []
        for r in self.readings:
            all_vals.append(r.val1)
            if r.val2 is not None and self.reading_type == "blood_pressure":
                all_vals.append(r.val2)

        min_val = min(all_vals)
        max_val = max(all_vals)

        # Apply standard clinical y-axis bounds
        y_min: float
        y_max: float
        if self.reading_type == "blood_pressure":
            y_min = min(50, math.floor(min_val / 10) * 10)
            y_max = max(180, math.ceil(max_val / 10) * 10)
        elif self.reading_type == "glucose":
            y_min = min(50, math.floor(min_val / 20) * 20)
            y_max = max(220, math.ceil(max_val / 20) * 20)
        elif self.reading_type == "oxygen":
            y_min = min(85, math.floor(min_val / 5) * 5)
            y_max = 100
        elif self.reading_type == "weight":
            y_min = math.floor(min_val - 5)
            y_max = math.ceil(max_val + 5)
        elif self.reading_type == "heart_rate":
            y_min = min(40, math.floor(min_val / 10) * 10)
            y_max = max(130, math.ceil(max_val / 10) * 10)
        elif self.reading_type == "temperature":
            y_min = min(35.0, math.floor(min_val * 2) / 2)
            y_max = max(39.0, math.ceil(max_val * 2) / 2)
        else:
            y_min = math.floor(min_val * 0.9)
            y_max = math.ceil(max_val * 1.1)

        if y_max <= y_min:
            y_max = y_min + 10

        y_range = y_max - y_min

        # Draw clinical target zone backgrounds
        self._draw_zones(painter, plot_rect, y_min, y_max)

        # Draw grid lines and labels
        painter.setPen(QPen(QColor("#2A313D"), 1, Qt.PenStyle.DashLine))
        font_axis = QFont("Inter", 8)
        painter.setFont(font_axis)

        # 5 horizontal grid lines
        grid_steps = 5
        for i in range(grid_steps + 1):
            val = y_min + (y_range / grid_steps) * i
            y = plot_rect.bottom() - (plot_rect.height() * (val - y_min) / y_range)

            painter.setPen(QPen(QColor("#2C3440"), 1, Qt.PenStyle.SolidLine))
            painter.drawLine(QPointF(plot_rect.left(), y), QPointF(plot_rect.right(), y))

            painter.setPen(QColor("#8A99AD"))
            val_str = f"{val:.1f}" if self.reading_type in ("temperature", "weight") else f"{int(val)}"
            painter.drawText(
                QRectF(10, y - 9, margin_left - 15, 18),
                Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter,
                val_str,
            )

        # Draw time grid lines (4 vertical labels)
        for i in range(4):
            t_ratio = i / 3.0
            x = plot_rect.left() + plot_rect.width() * t_ratio
            t_val = start_time + timedelta(seconds=time_span * t_ratio)
            t_str = t_val.strftime("%b %d")

            painter.setPen(QPen(QColor("#2C3440"), 1, Qt.PenStyle.SolidLine))
            painter.drawLine(QPointF(x, plot_rect.top()), QPointF(x, plot_rect.bottom()))

            painter.setPen(QColor("#8A99AD"))
            painter.drawText(QRectF(x - 35, plot_rect.bottom() + 8, 70, 20), Qt.AlignmentFlag.AlignCenter, t_str)

        # Calculate data points
        def to_point(ts: datetime, val: float) -> QPointF:
            secs = (ts - start_time).total_seconds()
            px = plot_rect.left() + (secs / time_span) * plot_rect.width()
            py = plot_rect.bottom() - ((val - y_min) / y_range) * plot_rect.height()
            return QPointF(px, py)

        self._rendered_points.clear()

        if self.reading_type == "blood_pressure":
            # Primary series: Systolic (Red)
            sys_pts = [to_point(r.timestamp, r.val1) for r in self.readings]
            self._draw_series(painter, sys_pts, QColor("#EF5350"), QColor("#B71C1C"))
            for pt, r in zip(sys_pts, self.readings, strict=True):
                self._rendered_points.append((pt, r, "Systolic"))

            # Secondary series: Diastolic (Teal/Blue)
            dia_pts = [to_point(r.timestamp, r.val2 or 0) for r in self.readings]
            self._draw_series(painter, dia_pts, QColor("#26A69A"), QColor("#004D40"))
            for pt, r in zip(dia_pts, self.readings, strict=True):
                self._rendered_points.append((pt, r, "Diastolic"))

            # Draw legend
            self._draw_legend(painter, plot_rect, [("Systolic", QColor("#EF5350")), ("Diastolic", QColor("#26A69A"))])

        elif self.reading_type == "glucose":
            pts = [to_point(r.timestamp, r.val1) for r in self.readings]
            self._draw_series(painter, pts, QColor("#FFA726"), QColor("#E65100"))
            for pt, r in zip(pts, self.readings, strict=True):
                self._rendered_points.append((pt, r, "Glucose"))
            self._draw_legend(painter, plot_rect, [("Blood Glucose", QColor("#FFA726"))])

        elif self.reading_type == "oxygen":
            pts = [to_point(r.timestamp, r.val1) for r in self.readings]
            self._draw_series(painter, pts, QColor("#29B6F6"), QColor("#01579B"))
            for pt, r in zip(pts, self.readings, strict=True):
                self._rendered_points.append((pt, r, "SpO2"))
            self._draw_legend(painter, plot_rect, [("SpO2 %", QColor("#29B6F6"))])

        elif self.reading_type == "weight":
            pts = [to_point(r.timestamp, r.val1) for r in self.readings]
            self._draw_series(painter, pts, QColor("#66BB6A"), QColor("#1B5E20"))
            for pt, r in zip(pts, self.readings, strict=True):
                self._rendered_points.append((pt, r, "Weight"))
            self._draw_legend(painter, plot_rect, [("Weight (kg)", QColor("#66BB6A"))])

        else:
            pts = [to_point(r.timestamp, r.val1) for r in self.readings]
            self._draw_series(painter, pts, QColor("#AB47BC"), QColor("#4A148C"))
            for pt, r in zip(pts, self.readings, strict=True):
                self._rendered_points.append((pt, r, self.reading_type.title()))
            self._draw_legend(painter, plot_rect, [(self.reading_type.title(), QColor("#AB47BC"))])

        # Highlight hovered point
        if self.hovered_point:
            h_pt, _, _ = self.hovered_point
            painter.setPen(QPen(QColor("#FFFFFF"), 2.5))
            painter.setBrush(QColor("#00E676"))
            painter.drawEllipse(h_pt, 6.5, 6.5)

    def _draw_zones(self, painter: QPainter, rect: QRectF, y_min: float, y_max: float):
        """Render subtle colored clinical threshold bands in the background."""
        y_range = y_max - y_min

        def y_coord(val: float) -> float:
            ratio = (val - y_min) / y_range
            return rect.bottom() - ratio * rect.height()

        if self.reading_type == "blood_pressure":
            # Normal zone: < 120 (Systolic) / < 80 (Diastolic)
            y_120 = max(rect.top(), y_coord(120))
            y_80 = min(rect.bottom(), y_coord(80))
            if y_120 < y_80:
                zone_rect = QRectF(rect.left(), y_120, rect.width(), y_80 - y_120)
                painter.fillRect(zone_rect, QColor(46, 125, 50, 25))

        elif self.reading_type == "glucose":
            # Target normal zone: 70 - 130 mg/dL
            y_130 = y_coord(min(y_max, 130))
            y_70 = y_coord(max(y_min, 70))
            if y_130 < y_70:
                zone_rect = QRectF(rect.left(), y_130, rect.width(), y_70 - y_130)
                painter.fillRect(zone_rect, QColor(46, 125, 50, 30))

        elif self.reading_type == "oxygen":
            # Healthy zone >= 95%
            y_95 = y_coord(95)
            if y_95 > rect.top():
                zone_rect = QRectF(rect.left(), rect.top(), rect.width(), y_95 - rect.top())
                painter.fillRect(zone_rect, QColor(46, 125, 50, 30))

    def _draw_series(self, painter: QPainter, pts: list[QPointF], line_color: QColor, fill_color: QColor):
        if not pts:
            return

        # Smooth curve path
        path = QPainterPath()
        path.moveTo(pts[0])
        for i in range(1, len(pts)):
            p0 = pts[i - 1]
            p1 = pts[i]
            ctrl1 = QPointF(p0.x() + (p1.x() - p0.x()) / 2, p0.y())
            ctrl2 = QPointF(p0.x() + (p1.x() - p0.x()) / 2, p1.y())
            path.cubicTo(ctrl1, ctrl2, p1)

        # Draw area under curve
        area_path = QPainterPath(path)
        area_path.lineTo(pts[-1].x(), self.rect().height() - 45)
        area_path.lineTo(pts[0].x(), self.rect().height() - 45)
        area_path.closeSubpath()

        gradient = QLinearGradient(0, pts[0].y(), 0, self.rect().height() - 45)
        gradient.setColorAt(0.0, QColor(fill_color.red(), fill_color.green(), fill_color.blue(), 50))
        gradient.setColorAt(1.0, QColor(fill_color.red(), fill_color.green(), fill_color.blue(), 0))
        painter.fillPath(area_path, gradient)

        # Draw stroke
        painter.setPen(QPen(line_color, 2.5, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        painter.drawPath(path)

        # Draw point dots
        painter.setPen(QPen(line_color.darker(130), 1.5))
        painter.setBrush(QBrush(line_color.lighter(120)))
        for pt in pts:
            painter.drawEllipse(pt, 3.5, 3.5)

    def _draw_legend(self, painter: QPainter, plot_rect: QRectF, items: list[tuple[str, QColor]]):
        painter.setFont(QFont("Inter", 8, QFont.Weight.Bold))
        cur_x = plot_rect.right() - 10
        y = plot_rect.top() - 14

        for name, color in reversed(items):
            cur_x -= len(name) * 7 + 24
            # Circle
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(color)
            painter.drawEllipse(QPointF(cur_x + 5, y + 5), 4, 4)
            # Text
            painter.setPen(QColor("#CFD8DC"))
            painter.drawText(
                QRectF(cur_x + 14, y, len(name) * 8 + 10, 16),
                Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter,
                name,
            )
