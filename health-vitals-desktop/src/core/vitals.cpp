#include "vitals.h"

#include <algorithm>
#include <cmath>

namespace hv {

namespace {

constexpr double kMmolToMgDl = 18.0182;

QString formatValue(const QString &type, double value)
{
    const bool decimal = type == u"temperature" || type == u"weight";
    return QString::number(value, 'f', decimal ? 1 : 0);
}

} // namespace

MealContext mealContext(const QString &tag)
{
    const QString text = tag.toLower();
    const bool before = text.contains(u"fasting") || text.contains(u"before") || text.contains(u"bedtime");
    const bool after = text.contains(u"after");
    if (before && !after)
        return MealContext::BeforeMeal;
    if (after && !before)
        return MealContext::AfterMeal;
    return MealContext::Unknown;
}

bool hasMealContext(const QString &tag)
{
    const QString text = tag.toLower();
    return mealContext(tag) != MealContext::Unknown || text.contains(u"random");
}

double glucoseMgDl(const Reading &reading)
{
    return reading.unit == u"mmol/L" ? reading.val1 * kMmolToMgDl : reading.val1;
}

GlucoseTarget glucoseTarget(MealContext context)
{
    if (context == MealContext::BeforeMeal)
        return {80.0, 130.0};
    return {80.0, 180.0};
}

const std::vector<BpBand> &bpBands()
{
    static const std::vector<BpBand> bands = {
        {QStringLiteral("Normal"), Tone::Good, 0, 0},
        {QStringLiteral("Elevated"), Tone::Caution, 120, 1000},
        {QStringLiteral("Stage 1 high"), Tone::Warning, 130, 80},
        {QStringLiteral("Stage 2 high"), Tone::Danger, 140, 90},
        {QStringLiteral("Severe"), Tone::Danger, 181, 121},
    };
    return bands;
}

Status classify(const Reading &reading)
{
    const QString &type = reading.type;
    if (type == u"blood_pressure") {
        const double sys = reading.val1;
        const double dia = reading.val2.value_or(0);
        if (sys > 180 || dia > 120)
            return {QStringLiteral("Severe"), Tone::Danger, false,
                    QStringLiteral("Very high. Retest after 5 minutes of rest; seek care if it stays this high.")};
        if (sys >= 140 || dia >= 90)
            return {QStringLiteral("Stage 2 high"), Tone::Danger, false, {}};
        if (sys >= 130 || dia >= 80)
            return {QStringLiteral("Stage 1 high"), Tone::Warning, false, {}};
        if (sys >= 120)
            return {QStringLiteral("Elevated"), Tone::Caution, false, {}};
        if (sys < 90 || dia < 60)
            return {QStringLiteral("Low"), Tone::Info, false, {}};
        return {QStringLiteral("Normal"), Tone::Good, true, {}};
    }

    if (type == u"glucose") {
        const double mg = glucoseMgDl(reading);
        const MealContext context = mealContext(reading.tag);
        const QString hint = hasMealContext(reading.tag)
                                 ? QString()
                                 : QStringLiteral("No meal tag. Judged against the after-meal target (under 180).");
        if (mg < 54)
            return {QStringLiteral("Very low"), Tone::Danger, false, hint};
        if (mg < 70)
            return {QStringLiteral("Low"), Tone::Danger, false, hint};
        if (mg < 80)
            return {QStringLiteral("Below target"), Tone::Caution, false, hint};
        const GlucoseTarget target = glucoseTarget(context);
        if (mg <= target.high)
            return {QStringLiteral("In target"), Tone::Good, true, hint};
        if (mg <= 250)
            return {QStringLiteral("High"), Tone::Warning, false, hint};
        return {QStringLiteral("Very high"), Tone::Danger, false, hint};
    }

    if (type == u"oxygen") {
        if (reading.val1 >= 95)
            return {QStringLiteral("Normal"), Tone::Good, true, {}};
        if (reading.val1 >= 91)
            return {QStringLiteral("Mildly low"), Tone::Warning, false, {}};
        return {QStringLiteral("Low"), Tone::Danger, false, {}};
    }

    if (type == u"weight") {
        if (!reading.val2 || *reading.val2 <= 0)
            return {QStringLiteral("Logged"), Tone::Neutral, false, {}};
        const double bmi = *reading.val2;
        if (bmi < 18.5)
            return {QStringLiteral("Underweight"), Tone::Info, false, {}};
        if (bmi < 25.0)
            return {QStringLiteral("Healthy weight"), Tone::Good, true, {}};
        if (bmi < 30.0)
            return {QStringLiteral("Overweight"), Tone::Warning, false, {}};
        return {QStringLiteral("Obese"), Tone::Danger, false, {}};
    }

    if (type == u"heart_rate") {
        if (reading.val1 < 60)
            return {QStringLiteral("Slow"), Tone::Info, false, {}};
        if (reading.val1 <= 100)
            return {QStringLiteral("Normal"), Tone::Good, true, {}};
        return {QStringLiteral("Fast"), Tone::Warning, false, {}};
    }

    if (type == u"temperature") {
        const bool celsius = reading.unit == u"°C" || reading.unit == u"C";
        const double c = celsius ? reading.val1 : (reading.val1 - 32.0) * 5.0 / 9.0;
        if (c < 35.0)
            return {QStringLiteral("Too cold"), Tone::Info, false, {}};
        if (c <= 37.5)
            return {QStringLiteral("Normal"), Tone::Good, true, {}};
        if (c <= 38.3)
            return {QStringLiteral("Low fever"), Tone::Warning, false, {}};
        return {QStringLiteral("High fever"), Tone::Danger, false, {}};
    }

    if (type == u"activity") {
        if (reading.val1 >= 10000)
            return {QStringLiteral("Goal met"), Tone::Good, true, {}};
        if (reading.val1 >= 6000)
            return {QStringLiteral("Active"), Tone::Good, true, {}};
        return {QStringLiteral("Light day"), Tone::Neutral, false, {}};
    }

    return {QStringLiteral("Recorded"), Tone::Neutral, false, {}};
}

int meanArterialPressure(double systolic, double diastolic)
{
    return static_cast<int>(std::floor(diastolic + (systolic - diastolic) / 3.0 + 0.5));
}

int pulsePressure(double systolic, double diastolic)
{
    return static_cast<int>(systolic) - static_cast<int>(diastolic);
}

std::optional<double> computeBmi(double weightKg, double heightCm)
{
    const double meters = heightCm / 100.0;
    if (meters <= 0)
        return std::nullopt;
    return std::round(weightKg / (meters * meters) * 10.0) / 10.0;
}

PeriodSummary summarize(const QString &type, const std::vector<Reading> &readings)
{
    PeriodSummary summary;
    if (readings.empty())
        return summary;
    summary.count = static_cast<int>(readings.size());
    const QString unit = readings.front().unit;
    const auto inTarget = std::count_if(readings.begin(), readings.end(),
                                        [](const Reading &r) { return classify(r).inTarget; });
    summary.inTarget = QStringLiteral("%1%").arg(qRound(100.0 * double(inTarget) / double(readings.size())));

    if (type == u"blood_pressure") {
        double sumSys = 0, sumDia = 0, minSys = 1e9, maxSys = -1e9, minDia = 1e9, maxDia = -1e9;
        int dias = 0;
        for (const Reading &r : readings) {
            sumSys += r.val1;
            minSys = std::min(minSys, r.val1);
            maxSys = std::max(maxSys, r.val1);
            if (r.val2) {
                sumDia += *r.val2;
                minDia = std::min(minDia, *r.val2);
                maxDia = std::max(maxDia, *r.val2);
                ++dias;
            }
        }
        const double avgDia = dias ? sumDia / dias : 0;
        if (!dias)
            minDia = maxDia = 0;
        summary.average = QStringLiteral("%1/%2 %3").arg(int(sumSys / readings.size())).arg(int(avgDia)).arg(unit);
        summary.minimum = QStringLiteral("%1/%2 %3").arg(int(minSys)).arg(int(minDia)).arg(unit);
        summary.maximum = QStringLiteral("%1/%2 %3").arg(int(maxSys)).arg(int(maxDia)).arg(unit);
        return summary;
    }

    double sum = 0, lo = 1e18, hi = -1e18;
    for (const Reading &r : readings) {
        sum += r.val1;
        lo = std::min(lo, r.val1);
        hi = std::max(hi, r.val1);
    }
    summary.average = QStringLiteral("%1 %2").arg(formatValue(type, sum / readings.size()), unit).trimmed();
    summary.minimum = QStringLiteral("%1 %2").arg(formatValue(type, lo), unit).trimmed();
    summary.maximum = QStringLiteral("%1 %2").arg(formatValue(type, hi), unit).trimmed();
    return summary;
}

QStringList tagsForVital(const QString &type)
{
    if (type == u"blood_pressure")
        return {"Resting", "Morning", "Evening", "Post-exercise", "Sitting", "Lying down"};
    if (type == u"glucose")
        return {"Fasting",      "Before breakfast", "After breakfast", "Before lunch", "After lunch",
                "Before dinner", "After dinner",    "Before meal",     "After meal",   "Bedtime",
                "Random"};
    if (type == u"oxygen")
        return {"Resting", "Room air", "On oxygen", "After a walk"};
    if (type == u"weight")
        return {"Morning (fasting)", "Evening", "Barefoot"};
    if (type == u"heart_rate")
        return {"Resting", "Active", "After a workout", "Waking"};
    if (type == u"temperature")
        return {"Forehead", "Ear", "Oral", "Armpit"};
    if (type == u"activity")
        return {"Daily total", "Morning walk", "Evening run"};
    if (type == u"sleep")
        return {"Night", "Nap"};
    if (type == u"water")
        return {"Glass", "Bottle"};
    if (type == u"respiration_rate")
        return {"Resting", "After activity"};
    if (type == u"stress")
        return {"Resting", "Work", "Evening"};
    return {};
}

void applyReadingEdit(Reading &reading, std::optional<double> val1, std::optional<double> val2,
                      std::optional<double> val3, const std::optional<QString> &tag,
                      const std::optional<QString> &note)
{
    if (reading.isManual()) {
        if (reading.type == u"blood_pressure") {
            if (val1)
                reading.val1 = *val1;
            if (val2)
                reading.val2 = *val2;
            if (val3)
                reading.val3 = *val3;
            reading.mapValue.reset();
        } else if (reading.type == u"oxygen") {
            if (val1)
                reading.val1 = *val1;
            if (val2)
                reading.val2 = *val2;
        } else if (reading.type == u"weight") {
            if (val1 && *val1 != reading.val1) {
                reading.val2.reset();  // BMI no longer matches
                reading.val1 = *val1;
            }
        } else if (reading.type != u"note" && val1) {
            reading.val1 = *val1;
        }
    }
    if (reading.type == u"note") {
        if (note)
            reading.note = note->trimmed();
        return;
    }
    // Tags and notes stay editable on synced readings, so a meal context can be added (P6).
    if (tag)
        reading.tag = tag->trimmed();
    if (note)
        reading.note = note->trimmed();
}

} // namespace hv
