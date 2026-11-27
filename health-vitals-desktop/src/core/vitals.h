// Health & Vitals: the single classifier every screen uses (review item P4).
//
// Blood pressure follows the AHA/ACC adult categories. Blood glucose follows
// the ADA targets for adults with diabetes: 80-130 mg/dL before a meal and
// under 180 mg/dL after a meal (also used when the meal context is unknown).
#pragma once

#include "reading.h"

#include <QString>
#include <vector>

namespace hv {

// Severity, independent of colour. The theme maps it to a colour AND a glyph,
// so status is never conveyed by colour alone (review item P9).
enum class Tone { Neutral, Info, Good, Caution, Warning, Danger };

struct Status {
    QString label;
    Tone tone = Tone::Neutral;
    bool inTarget = false;
    QString hint;  // extra guidance, e.g. a missing meal tag
};

enum class MealContext { Unknown, BeforeMeal, AfterMeal };

MealContext mealContext(const QString &tag);
bool hasMealContext(const QString &tag);
double glucoseMgDl(const Reading &reading);

Status classify(const Reading &reading);

// Blood-pressure category boundaries for chart zones, ordered low to high.
struct BpBand {
    QString label;
    Tone tone;
    double systolicFrom;  // inclusive lower edge
    double diastolicFrom;
};
const std::vector<BpBand> &bpBands();

// Glucose target range for a meal context, in mg/dL.
struct GlucoseTarget {
    double low;
    double high;
};
GlucoseTarget glucoseTarget(MealContext context);

int meanArterialPressure(double systolic, double diastolic);
int pulsePressure(double systolic, double diastolic);
std::optional<double> computeBmi(double weightKg, double heightCm);

struct PeriodSummary {
    QString average = QStringLiteral("--");
    QString minimum = QStringLiteral("--");
    QString maximum = QStringLiteral("--");
    QString inTarget = QStringLiteral("--");
    int count = 0;
};
PeriodSummary summarize(const QString &type, const std::vector<Reading> &readings);

QStringList tagsForVital(const QString &type);

// Applies an edit while keeping synced meter numbers as recorded.
void applyReadingEdit(Reading &reading, std::optional<double> val1, std::optional<double> val2,
                      std::optional<double> val3, const std::optional<QString> &tag,
                      const std::optional<QString> &note);

} // namespace hv
