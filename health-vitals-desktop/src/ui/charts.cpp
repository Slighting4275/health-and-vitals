#include "charts.h"

#include "core/vitals.h"
#include "theme.h"
#include "widgets.h"

#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <algorithm>
#include <cmath>

namespace hv::ui {

namespace {

QColor withAlpha(QColor c, int alpha)
{
    c.setAlpha(alpha);
    return c;
}

double niceStep(double range, int targetTicks)
{
    const double raw = range / std::max(1, targetTicks);
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    const double norm = raw / mag;
    double step = 10;
    if (norm <= 1)
        step = 1;
    else if (norm <= 2)
        step = 2;
    else if (norm <= 5)
        step = 5;
    return step * mag;
}

QFont smallFont(const QWidget *w, int px, bool bold = false)
{
    QFont f = w->font();
    f.setPixelSize(px);
    f.setBold(bold);
    return f;
}

} // namespace

std::optional<TargetBand> targetBand(const QString &type)
{
    if (type == u"blood_pressure")
        return TargetBand{90, 120};  // systolic
    if (type == u"glucose")
        return TargetBand{80, 180};
    if (type == u"oxygen")
        return TargetBand{95, 100};
    if (type == u"heart_rate")
        return TargetBand{60, 100};
    if (type == u"temperature")
        return TargetBand{36.1, 37.5};
    return std::nullopt;
}

// ---------------------------------------------------------------- TrendChart

TrendChart::TrendChart(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    setMinimumHeight(220);
    connect(&Theme::instance(), &Theme::changed, this, qOverload<>(&QWidget::update));
}

void TrendChart::setData(const QString &type, std::vector<Reading> readings, const QDateTime &from,
                         const QDateTime &to)
{
    m_type = type;
    m_readings = std::move(readings);
    std::sort(m_readings.begin(), m_readings.end(),
              [](const Reading &a, const Reading &b) { return a.timestamp < b.timestamp; });
    m_from = from;
    m_to = to;
    if (m_readings.size() > 0 && (!m_from.isValid() || m_readings.front().timestamp < m_from))
        m_from = m_readings.front().timestamp.addSecs(-3600);
    if (!m_to.isValid())
        m_to = QDateTime::currentDateTime();
    if (m_from >= m_to)
        m_from = m_to.addDays(-1);

    double lo = 1e18, hi = -1e18;
    for (const Reading &r : m_readings) {
        lo = std::min(lo, r.val1);
        hi = std::max(hi, r.val1);
        if (m_type == u"blood_pressure" && r.val2) {
            lo = std::min(lo, *r.val2);
            hi = std::max(hi, *r.val2);
        }
    }
    if (auto band = targetBand(m_type)) {
        lo = std::min(lo, band->low);
        hi = std::max(hi, band->high);
        if (m_type == u"blood_pressure")
            lo = std::min(lo, 60.0);
    }
    if (lo > hi) {
        lo = 0;
        hi = 1;
    }
    const double pad = std::max((hi - lo) * 0.12, 1.0);
    const double step = niceStep(hi - lo + 2 * pad, 5);
    m_yMin = std::floor((lo - pad) / step) * step;
    m_yMax = std::ceil((hi + pad) / step) * step;
    if (m_type == u"oxygen")
        m_yMax = std::max(hi, std::min(m_yMax, 101.0));  // SpO2 cannot exceed 100%
    m_hover = -1;
    update();
}

QRectF TrendChart::plotRect() const
{
    return QRectF(56, 34, width() - 56 - 20, height() - 34 - 40);
}

QPointF TrendChart::toPoint(const QDateTime &t, double v) const
{
    const QRectF r = plotRect();
    const double span = double(m_from.msecsTo(m_to));
    const double x = r.left() + r.width() * (span > 0 ? double(m_from.msecsTo(t)) / span : 0.5);
    const double y = r.bottom() - r.height() * (v - m_yMin) / (m_yMax - m_yMin);
    return {x, y};
}

void TrendChart::paintEvent(QPaintEvent *)
{
    const Palette &pal = Theme::instance().palette();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF plot = plotRect();

    // Grid and Y labels.
    p.setFont(smallFont(this, 11));
    const double step = niceStep(m_yMax - m_yMin, 5);
    for (double v = m_yMin; v <= m_yMax + 1e-9; v += step) {
        const double y = toPoint(m_from, v).y();
        p.setPen(QPen(pal.border, 1));
        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        p.setPen(pal.textMuted);
        const QString label = std::fabs(step) < 1 ? QString::number(v, 'f', 1) : QString::number(qRound(v));
        p.drawText(QRectF(0, y - 8, plot.left() - 8, 16), Qt::AlignRight | Qt::AlignVCenter, label);
    }

    // Target band.
    if (auto band = targetBand(m_type)) {
        const QPointF top = toPoint(m_from, std::min(band->high, m_yMax));
        const QPointF bottom = toPoint(m_from, std::max(band->low, m_yMin));
        QRectF zone(plot.left(), top.y(), plot.width(), bottom.y() - top.y());
        p.fillRect(zone, withAlpha(pal.good.fill, pal.dark ? 60 : 38));
        p.setPen(pal.good.text);
        p.setFont(smallFont(this, 10, true));
        const QString text = m_type == u"blood_pressure" ? QStringLiteral("✓ systolic target") : QStringLiteral("✓ target");
        p.drawText(zone.adjusted(6, 2, -6, -2), Qt::AlignRight | Qt::AlignTop, text);
        if (m_type == u"glucose") {
            const double y = toPoint(m_from, 130).y();
            p.setPen(QPen(pal.good.text, 1, Qt::DashLine));
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            p.drawText(QRectF(plot.left() + 6, y - 15, 200, 14), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("before-meal limit 130"));
        }
    }

    // X axis ticks across the whole period.
    const qint64 days = std::max<qint64>(1, m_from.daysTo(m_to));
    const int ticks = days <= 7 ? int(days) : 6;
    p.setFont(smallFont(this, 11));
    QLocale en(QLocale::English);
    for (int i = 0; i <= ticks; ++i) {
        const QDateTime t = m_from.addMSecs(qint64(double(m_from.msecsTo(m_to)) * i / ticks));
        const double x = toPoint(t, m_yMin).x();
        p.setPen(QPen(pal.border, 1));
        p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        p.setPen(pal.textMuted);
        const QString label = en.toString(t, days <= 7 ? QStringLiteral("ddd d") : QStringLiteral("MMM d"));
        p.drawText(QRectF(x - 40, plot.bottom() + 6, 80, 16), Qt::AlignHCenter | Qt::AlignTop, label);
    }

    const VitalConfig *config = vitalConfig(m_type);
    const QColor primary = config ? QColor(config->color) : pal.accent;
    const QColor secondary = pal.accentText;

    if (m_readings.empty()) {
        p.setPen(pal.textSecondary);
        p.setFont(smallFont(this, 13));
        p.drawText(plot, Qt::AlignCenter, QStringLiteral("No readings in this period"));
        return;
    }

    auto drawSeries = [&](auto valueOf, const QColor &color, bool primarySeries) {
        QPainterPath path;
        bool started = false;
        for (const Reading &r : m_readings) {
            const auto v = valueOf(r);
            if (!v)
                continue;
            const QPointF pt = toPoint(r.timestamp, *v);
            if (!started) {
                path.moveTo(pt);
                started = true;
            } else {
                path.lineTo(pt);
            }
        }
        p.setPen(QPen(color, 2));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        for (int i = 0; i < int(m_readings.size()); ++i) {
            const auto v = valueOf(m_readings[i]);
            if (!v)
                continue;
            const QPointF pt = toPoint(m_readings[i].timestamp, *v);
            const bool hot = i == m_hover;
            const ToneColors &tone = pal.tone(classify(m_readings[i]).tone);
            p.setPen(QPen(primarySeries ? tone.text : color, hot ? 3 : 2));
            p.setBrush(pal.card);
            p.drawEllipse(pt, hot ? 6 : 4, hot ? 6 : 4);
        }
    };
    drawSeries([](const Reading &r) { return std::optional<double>(r.val1); }, primary, true);
    if (m_type == u"blood_pressure")
        drawSeries([](const Reading &r) { return r.val2; }, secondary, false);

    // Legend and count.
    p.setFont(smallFont(this, 11, true));
    double lx = plot.left();
    auto legend = [&](const QString &name, const QColor &color) {
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawEllipse(QPointF(lx + 5, 16), 5, 5);
        p.setPen(pal.textSecondary);
        const int w = p.fontMetrics().horizontalAdvance(name);
        p.drawText(QRectF(lx + 14, 6, w + 4, 20), Qt::AlignVCenter, name);
        lx += w + 34;
    };
    if (m_type == u"blood_pressure") {
        legend(QStringLiteral("Systolic"), primary);
        legend(QStringLiteral("Diastolic"), secondary);
    } else {
        legend(config ? config->title : m_type, primary);
    }
    p.setPen(pal.textMuted);
    p.setFont(smallFont(this, 11));
    const int n = int(m_readings.size());
    p.drawText(QRectF(plot.left(), 6, plot.width(), 20), Qt::AlignRight | Qt::AlignVCenter,
               n == 1 ? QStringLiteral("1 reading in this period") : QStringLiteral("%1 readings in this period").arg(n));
}

void TrendChart::mouseMoveEvent(QMouseEvent *event)
{
    int best = -1;
    double bestDist = 18.0;
    for (int i = 0; i < int(m_readings.size()); ++i) {
        const QPointF pt = toPoint(m_readings[i].timestamp, m_readings[i].val1);
        const double d = std::hypot(pt.x() - event->position().x(), pt.y() - event->position().y());
        if (d < bestDist) {
            bestDist = d;
            best = i;
        }
    }
    if (best != m_hover) {
        m_hover = best;
        update();
    }
    if (best >= 0) {
        const Reading &r = m_readings[best];
        const Status s = classify(r);
        QToolTip::showText(event->globalPosition().toPoint(),
                           QStringLiteral("%1\n%2\n%3").arg(r.displayText(), formatWhen(r.timestamp), s.label), this);
    } else {
        QToolTip::hideText();
    }
}

void TrendChart::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}

// ----------------------------------------------------------------- Sparkline

Sparkline::Sparkline(QWidget *parent) : QWidget(parent)
{
    setMinimumHeight(30);
    connect(&Theme::instance(), &Theme::changed, this, qOverload<>(&QWidget::update));
}

void Sparkline::setData(const QString &type, std::vector<Reading> readings)
{
    m_type = type;
    m_readings = std::move(readings);
    std::sort(m_readings.begin(), m_readings.end(),
              [](const Reading &a, const Reading &b) { return a.timestamp < b.timestamp; });
    setAccessibleDescription(QStringLiteral("%1 readings in the last 14 days").arg(m_readings.size()));
    update();
}

void Sparkline::paintEvent(QPaintEvent *)
{
    const Palette &pal = Theme::instance().palette();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = rect().adjusted(4, 4, -4, -4);
    if (m_readings.size() < 2) {
        p.setPen(QPen(pal.border, 1, Qt::DashLine));
        p.drawLine(QPointF(r.left(), r.center().y()), QPointF(r.right(), r.center().y()));
        return;
    }
    double lo = 1e18, hi = -1e18;
    for (const Reading &x : m_readings) {
        lo = std::min(lo, x.val1);
        hi = std::max(hi, x.val1);
    }
    const auto band = targetBand(m_type);
    if (band) {
        lo = std::min(lo, band->low);
        hi = std::max(hi, band->high);
    }
    if (hi - lo < 1e-9)
        hi = lo + 1;
    const QDateTime t0 = m_readings.front().timestamp;
    const double span = std::max<double>(1, t0.msecsTo(m_readings.back().timestamp));
    auto pt = [&](const Reading &x) {
        return QPointF(r.left() + r.width() * double(t0.msecsTo(x.timestamp)) / span,
                       r.bottom() - r.height() * (x.val1 - lo) / (hi - lo));
    };
    if (band) {
        const double yTop = r.bottom() - r.height() * (band->high - lo) / (hi - lo);
        const double yBot = r.bottom() - r.height() * (band->low - lo) / (hi - lo);
        p.fillRect(QRectF(r.left(), yTop, r.width(), yBot - yTop), withAlpha(pal.good.fill, pal.dark ? 55 : 35));
    }
    QPainterPath path(pt(m_readings.front()));
    for (size_t i = 1; i < m_readings.size(); ++i)
        path.lineTo(pt(m_readings[i]));
    const VitalConfig *config = vitalConfig(m_type);
    p.setPen(QPen(config ? QColor(config->color) : pal.accent, 2));
    p.drawPath(path);
    const ToneColors &last = pal.tone(classify(m_readings.back()).tone);
    p.setBrush(last.text);
    p.setPen(Qt::NoPen);
    p.drawEllipse(pt(m_readings.back()), 3.5, 3.5);
}

// --------------------------------------------------------------- BpZoneChart

BpZoneChart::BpZoneChart(QWidget *parent) : QWidget(parent)
{
    connect(&Theme::instance(), &Theme::changed, this, qOverload<>(&QWidget::update));
    setAccessibleName(QStringLiteral("Blood pressure category chart"));
}

void BpZoneChart::setReadings(const Reading &current, std::vector<Reading> recent)
{
    m_current = current;
    m_recent = std::move(recent);
    update();
}

void BpZoneChart::paintEvent(QPaintEvent *)
{
    const Palette &pal = Theme::instance().palette();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF plot(52, 16, width() - 52 - 16, height() - 16 - 44);
    constexpr double xMin = 40, xMax = 130, yMin = 70, yMax = 200;
    auto X = [&](double dia) { return plot.left() + plot.width() * (dia - xMin) / (xMax - xMin); };
    auto Y = [&](double sys) { return plot.bottom() - plot.height() * (sys - yMin) / (yMax - yMin); };
    auto zone = [&](double dia, double sys) { return QRectF(QPointF(X(xMin), Y(sys)), QPointF(X(dia), Y(yMin))); };
    const int a = pal.dark ? 150 : 110;

    // Paint from the most severe outward-in; each smaller rectangle overrides.
    p.fillRect(plot, withAlpha(pal.danger.fill, a));                                  // Severe
    p.fillRect(zone(120, 180), withAlpha(pal.danger.fill, a - 40));                   // Stage 2
    p.fillRect(zone(90, 140), withAlpha(pal.warning.fill, a));                        // Stage 1
    p.fillRect(zone(80, 130), withAlpha(pal.caution.fill, a));                        // Elevated
    p.fillRect(zone(80, 120), withAlpha(pal.good.fill, a));                           // Normal
    p.fillRect(zone(60, 120), withAlpha(pal.info.fill, a));                           // Low (diastolic)
    p.fillRect(zone(80, 90), withAlpha(pal.info.fill, a));                            // Low (systolic)

    p.setFont(smallFont(this, 11, true));
    p.setPen(pal.textPrimary);
    auto label = [&](double dia, double sys, const QString &text) {
        p.drawText(QRectF(X(dia) - 70, Y(sys) - 9, 140, 18), Qt::AlignCenter, text);
    };
    label(125, 192, QStringLiteral("‼ Severe"));
    label(104, 160, QStringLiteral("‼ Stage 2"));
    label(84, 135, QStringLiteral("▲ Stage 1"));
    label(68, 125, QStringLiteral("◆ Elevated"));
    label(70, 105, QStringLiteral("✓ Normal"));
    label(50, 80, QStringLiteral("▼ Low"));

    p.setFont(smallFont(this, 11));
    p.setPen(pal.textMuted);
    for (int d = 40; d <= 130; d += 10)
        p.drawText(QRectF(X(d) - 15, plot.bottom() + 4, 30, 14), Qt::AlignCenter, QString::number(d));
    for (int s = 80; s <= 200; s += 20)
        p.drawText(QRectF(0, Y(s) - 7, plot.left() - 6, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(s));
    p.drawText(QRectF(plot.left(), plot.bottom() + 20, plot.width(), 16), Qt::AlignCenter,
               QStringLiteral("Diastolic (bottom number), mmHg"));
    p.save();
    p.translate(12, plot.center().y());
    p.rotate(-90);
    p.drawText(QRectF(-plot.height() / 2, -8, plot.height(), 16), Qt::AlignCenter,
               QStringLiteral("Systolic (top number), mmHg"));
    p.restore();

    p.setPen(QPen(pal.textSecondary, 1));
    p.setBrush(withAlpha(pal.textPrimary, 90));
    for (const Reading &r : m_recent) {
        if (!r.val2)
            continue;
        p.drawEllipse(QPointF(X(std::clamp(*r.val2, xMin, xMax)), Y(std::clamp(r.val1, yMin, yMax))), 3, 3);
    }
    if (m_current && m_current->val2) {
        const QPointF pt(X(std::clamp(*m_current->val2, xMin, xMax)), Y(std::clamp(m_current->val1, yMin, yMax)));
        p.setPen(QPen(pal.onAccent, 3));
        p.setBrush(pal.textPrimary);
        p.drawEllipse(pt, 7, 7);
        p.setPen(QPen(pal.textPrimary, 2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(pt, 11, 11);
    }
}

// -------------------------------------------------------- GlucoseTargetChart

GlucoseTargetChart::GlucoseTargetChart(QWidget *parent) : QWidget(parent)
{
    connect(&Theme::instance(), &Theme::changed, this, qOverload<>(&QWidget::update));
    setAccessibleName(QStringLiteral("Blood glucose target chart"));
}

void GlucoseTargetChart::setReading(const Reading &reading)
{
    m_reading = reading;
    update();
}

void GlucoseTargetChart::paintEvent(QPaintEvent *)
{
    if (!m_reading)
        return;
    const Palette &pal = Theme::instance().palette();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double mg = glucoseMgDl(*m_reading);
    const MealContext context = mealContext(m_reading->tag);
    const bool known = hasMealContext(m_reading->tag);

    struct Band {
        QString name;
        double from, to;
        Tone tone;
    };
    auto bands = [](double targetHigh) {
        return std::vector<Band>{{QStringLiteral("Very high"), 250, 400, Tone::Danger},
                                 {QStringLiteral("High"), targetHigh, 250, Tone::Warning},
                                 {QStringLiteral("In target"), 80, targetHigh, Tone::Good},
                                 {QStringLiteral("Below target"), 70, 80, Tone::Caution},
                                 {QStringLiteral("Low"), 40, 70, Tone::Danger}};
    };
    const double top = 34, bottom = height() - 16;
    auto Y = [&](double v) {
        // Piecewise scale so the narrow low bands stay readable.
        const double c = std::clamp(v, 40.0, 400.0);
        const double t = c <= 80 ? (c - 40) / 40 * 0.22 : c <= 250 ? 0.22 + (c - 80) / 170 * 0.58 : 0.8 + (c - 250) / 150 * 0.2;
        return bottom - (bottom - top) * t;
    };
    const double colW = (width() - 3 * 16) / 2.0;
    const struct {
        QString title;
        MealContext ctx;
        double high;
    } cols[] = {{QStringLiteral("Before a meal"), MealContext::BeforeMeal, 130},
                {QStringLiteral("After a meal"), MealContext::AfterMeal, 180}};
    for (int i = 0; i < 2; ++i) {
        const double x = 16 + i * (colW + 16);
        const bool applies = context == cols[i].ctx || (!known && cols[i].ctx == MealContext::AfterMeal) ||
                             (known && context == MealContext::Unknown);
        p.setPen(applies ? pal.textPrimary : pal.textMuted);
        p.setFont(smallFont(this, 12, true));
        p.drawText(QRectF(x, 6, colW, 22), Qt::AlignCenter,
                   cols[i].title + (applies ? QStringLiteral("  ◀ this reading") : QString()));
        for (const Band &b : bands(cols[i].high)) {
            QRectF r(x, Y(b.to), colW, Y(b.from) - Y(b.to));
            const ToneColors &tone = pal.tone(b.tone);
            p.setPen(QPen(applies ? tone.text : pal.border, 1));
            p.setBrush(withAlpha(tone.fill, applies ? (pal.dark ? 120 : 70) : 30));
            p.drawRoundedRect(r.adjusted(0, 1, 0, -1), 6, 6);
            p.setPen(applies ? pal.textPrimary : pal.textMuted);
            p.setFont(smallFont(this, 11, true));
            const QString range = b.to >= 400 ? QStringLiteral("over %1").arg(int(b.from))
                                  : b.from <= 40 ? QStringLiteral("under %1").arg(int(b.to))
                                                 : QStringLiteral("%1–%2").arg(int(b.from)).arg(int(b.to));
            if (r.height() >= 18)
                p.drawText(r.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                           QStringLiteral("%1  %2  %3").arg(tone.glyph, b.name, range));
        }
        if (applies) {
            const double y = Y(mg);
            p.setPen(QPen(pal.textPrimary, 2));
            p.drawLine(QPointF(x - 4, y), QPointF(x + colW + 4, y));
            const QString text = QStringLiteral(" %1 mg/dL ").arg(qRound(mg));
            QFont f = smallFont(this, 12, true);
            p.setFont(f);
            const int w = p.fontMetrics().horizontalAdvance(text) + 8;
            QRectF tag(x + colW - w - 6, y - 11, w, 22);
            p.setBrush(pal.textPrimary);
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(tag, 6, 6);
            p.setPen(pal.body);
            p.drawText(tag, Qt::AlignCenter, text);
        }
    }
}

} // namespace hv::ui
