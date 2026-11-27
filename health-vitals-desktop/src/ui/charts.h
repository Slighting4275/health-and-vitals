// Health & Vitals: charts drawn with QPainter. These replace the Rust
// chart-render helper (review item F1), so every chart is Fil-C code.
#pragma once

#include "core/reading.h"

#include <QWidget>
#include <optional>
#include <vector>

namespace hv::ui {

// Normal / target band for a vital's primary value, if it has one.
struct TargetBand {
    double low;
    double high;
};
std::optional<TargetBand> targetBand(const QString &type);

class TrendChart : public QWidget {
    Q_OBJECT
public:
    explicit TrendChart(QWidget *parent = nullptr);
    // The axis always spans [from, to] (review item P5).
    void setData(const QString &type, std::vector<Reading> readings, const QDateTime &from, const QDateTime &to);
    QSize minimumSizeHint() const override { return {320, 220}; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QRectF plotRect() const;
    QPointF toPoint(const QDateTime &t, double v) const;

    QString m_type;
    std::vector<Reading> m_readings;
    QDateTime m_from, m_to;
    double m_yMin = 0, m_yMax = 1;
    int m_hover = -1;
};

class Sparkline : public QWidget {
    Q_OBJECT
public:
    explicit Sparkline(QWidget *parent = nullptr);
    void setData(const QString &type, std::vector<Reading> readings);
    QSize sizeHint() const override { return {160, 36}; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_type;
    std::vector<Reading> m_readings;
};

// Systolic-versus-diastolic grid with the AHA categories.
class BpZoneChart : public QWidget {
    Q_OBJECT
public:
    explicit BpZoneChart(QWidget *parent = nullptr);
    void setReadings(const Reading &current, std::vector<Reading> recent);
    QSize sizeHint() const override { return {420, 340}; }
    QSize minimumSizeHint() const override { return {300, 260}; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::optional<Reading> m_current;
    std::vector<Reading> m_recent;
};

// Before-meal and after-meal ADA target columns with the reading marked.
class GlucoseTargetChart : public QWidget {
    Q_OBJECT
public:
    explicit GlucoseTargetChart(QWidget *parent = nullptr);
    void setReading(const Reading &reading);
    QSize sizeHint() const override { return {420, 320}; }
    QSize minimumSizeHint() const override { return {300, 260}; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::optional<Reading> m_reading;
};

} // namespace hv::ui
