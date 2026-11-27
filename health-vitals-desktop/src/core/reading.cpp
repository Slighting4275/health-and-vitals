#include "reading.h"

#include <QLocale>
#include <QTimeZone>

namespace hv {

namespace {

QString number(double value, int decimals)
{
    return QString::number(value, 'f', decimals);
}

QString wholeNumber(double value)
{
    return QString::number(static_cast<qint64>(value));
}

} // namespace

QString Reading::primaryText() const
{
    if (type == u"blood_pressure")
        return QStringLiteral("%1/%2 %3").arg(wholeNumber(val1), wholeNumber(val2.value_or(0)), unit);
    if (type == u"glucose")
        return unit == u"mmol/L" ? QStringLiteral("%1 %2").arg(number(val1, 1), unit)
                                 : QStringLiteral("%1 %2").arg(wholeNumber(val1), unit);
    if (type == u"oxygen")
        return QStringLiteral("%1%").arg(wholeNumber(val1));
    if (type == u"weight" || type == u"temperature")
        return QStringLiteral("%1 %2").arg(number(val1, 1), unit);
    if (type == u"heart_rate")
        return QStringLiteral("%1 %2").arg(wholeNumber(val1), unit);
    if (type == u"activity")
        return QStringLiteral("%1 steps").arg(QLocale(QLocale::English).toString(static_cast<qint64>(val1)));
    if (type == u"sleep") {
        const auto minutes = static_cast<qint64>(val1);
        return QStringLiteral("%1h %2m").arg(minutes / 60).arg(minutes % 60);
    }
    if (type == u"water")
        return QStringLiteral("%1 mL").arg(wholeNumber(val1));
    if (type == u"note")
        return note.isEmpty() ? QStringLiteral("Note") : note;
    if (type == u"respiration_rate")
        return QStringLiteral("%1 breaths/min").arg(wholeNumber(val1));
    if (type == u"stress")
        return wholeNumber(val1);
    return QStringLiteral("%1 %2").arg(QString::number(val1), unit).trimmed();
}

QString Reading::secondaryText() const
{
    if (type == u"blood_pressure" && val3 && *val3 > 0)
        return QStringLiteral("Pulse %1 bpm").arg(wholeNumber(*val3));
    if (type == u"oxygen" && val2 && *val2 > 0)
        return QStringLiteral("Pulse %1 bpm").arg(wholeNumber(*val2));
    if (type == u"weight" && val2 && *val2 > 0)
        return QStringLiteral("BMI %1").arg(number(*val2, 1));
    return {};
}

QString Reading::displayText() const
{
    const QString extra = secondaryText();
    return extra.isEmpty() ? primaryText() : QStringLiteral("%1 (%2)").arg(primaryText(), extra);
}

bool Reading::isManual() const
{
    const QString source = deviceSource.trimmed().toLower();
    return source.isEmpty() || source == u"manual" || source == u"manual entry";
}

const std::vector<VitalConfig> &vitalConfigs()
{
    static const std::vector<VitalConfig> configs = {
        {"blood_pressure", "Blood Pressure", "history_bloodpressure.png", "mmHg", "Systolic / diastolic and pulse",
         "#E53935", EntryKind::BloodPressure, 0, 300, 0, 0},
        {"glucose", "Blood Glucose", "history_glucose.png", "mg/dL", "Blood sugar", "#FB8C00", EntryKind::Glucose, 10,
         600, 0, 110},
        {"oxygen", "Blood Oxygen", "history_oxygen.png", "%", "Pulse oximetry (SpO2)", "#00ACC1", EntryKind::Oxygen,
         50, 100, 0, 98},
        {"heart_rate", "Heart Rate", "history_heartrate.png", "bpm", "Pulse", "#D81B60", EntryKind::Number, 20, 250,
         0, 70},
        {"weight", "Weight", "history_weight.png", "kg", "Body weight and BMI", "#43A047", EntryKind::Weight, 20, 350,
         1, 75},
        {"temperature", "Temperature", "history_temperature.png", "°C", "Body temperature", "#8E24AA",
         EntryKind::Number, 30, 45, 1, 36.8},
        {"activity", "Steps", "history_activity.png", "steps", "Daily step count", "#3949AB", EntryKind::Number, 0,
         200000, 0, 5000},
        {"sleep", "Sleep", "history_sleep.png", "min", "Time asleep", "#5E35B1", EntryKind::Sleep, 0, 1440, 0, 420},
        {"water", "Water", "history_water_intake.png", "mL", "Water intake", "#039BE5", EntryKind::Number, 0, 5000, 0,
         250},
        {"respiration_rate", "Breathing Rate", "history_respirationrate.png", "breaths/min", "Breaths per minute",
         "#00897B", EntryKind::Number, 4, 60, 0, 16},
        {"stress", "Stress", "history_stress.png", "score", "Stress score", "#6D4C41", EntryKind::Number, 0, 100, 0,
         20},
        {"note", "Note", "history_note.png", "", "Diary note", "#546E7A", EntryKind::Note, 0, 0, 0, 0},
    };
    return configs;
}

const VitalConfig *vitalConfig(const QString &key)
{
    for (const VitalConfig &config : vitalConfigs()) {
        if (config.key == key)
            return &config;
    }
    return nullptr;
}

QStringList medicationCategories()
{
    return {"Vitamins",     "Insulin",       "Pain relief",              "Allergy",  "Cold and flu",
            "Antibiotics",  "Mental health", "Heart and blood pressure", "Hormones", "Other"};
}

QString toStoredTimestamp(const QDateTime &moment)
{
    QDateTime local = moment.toLocalTime();
    local = local.toOffsetFromUtc(local.offsetFromUtc());
    // Python's isoformat() omits fractional seconds when they are zero.
    if (local.time().msec() == 0)
        return local.toString(Qt::ISODate);
    return local.toString(Qt::ISODateWithMs);
}

QDateTime fromStoredTimestamp(const QString &text)
{
    // SQLite CURRENT_TIMESTAMP writes "YYYY-MM-DD HH:MM:SS" in UTC with no
    // offset. Qt's ISO parser would accept it as local time, so match it first.
    if (text.size() == 19 && text.at(10) == u' ') {
        QDateTime utc = QDateTime::fromString(text, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        if (utc.isValid()) {
            utc.setTimeZone(QTimeZone::UTC);
            return utc.toLocalTime();
        }
    }
    QDateTime parsed = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!parsed.isValid())
        parsed = QDateTime::fromString(text, Qt::ISODate);
    return parsed.isValid() ? parsed.toLocalTime() : parsed;
}

} // namespace hv
