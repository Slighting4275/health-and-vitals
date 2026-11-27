// Health & Vitals: one stored measurement and the per-vital display configuration.
#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

namespace hv {

struct Reading {
    std::optional<qint64> id;
    qint64 profileId = 0;
    QDateTime timestamp;
    QString type;  // blood_pressure, glucose, oxygen, ...
    double val1 = 0.0;
    std::optional<double> val2;
    std::optional<double> val3;
    QString unit;
    QString tag;
    QString note;
    QString deviceSource = QStringLiteral("Manual");
    std::optional<double> mapValue;
    std::optional<bool> irregularPulse;

    // Value without secondary measurements, e.g. "114/72 mmHg".
    QString primaryText() const;
    // Secondary measurement, e.g. "Pulse 78 bpm" or "BMI 23.1". Empty when none.
    QString secondaryText() const;
    // Both, for exports and tooltips.
    QString displayText() const;
    bool isManual() const;
};

enum class EntryKind { BloodPressure, Glucose, Oxygen, Weight, Sleep, Number, Note };

struct VitalConfig {
    QString key;
    QString title;
    QString icon;
    QString unit;
    QString description;
    QString color;  // series colour for charts
    EntryKind entry = EntryKind::Number;
    double minValue = 0;
    double maxValue = 1000;
    int decimals = 0;
    double defaultValue = 0;
};

const std::vector<VitalConfig> &vitalConfigs();
const VitalConfig *vitalConfig(const QString &key);
QStringList medicationCategories();

// ISO 8601 with the local UTC offset, matching what the Python client stored.
QString toStoredTimestamp(const QDateTime &moment);
QDateTime fromStoredTimestamp(const QString &text);

} // namespace hv
