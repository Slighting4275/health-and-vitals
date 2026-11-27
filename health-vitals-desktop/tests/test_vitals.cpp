#include "core/vitals.h"

#include <QTest>
#include <QTimeZone>

using namespace hv;

namespace {

Reading bp(double sys, double dia)
{
    Reading r;
    r.type = QStringLiteral("blood_pressure");
    r.val1 = sys;
    r.val2 = dia;
    r.unit = QStringLiteral("mmHg");
    return r;
}

Reading glucose(double mg, const QString &tag)
{
    Reading r;
    r.type = QStringLiteral("glucose");
    r.val1 = mg;
    r.unit = QStringLiteral("mg/dL");
    r.tag = tag;
    return r;
}

} // namespace

class VitalsTest : public QObject {
    Q_OBJECT
private slots:
    void bloodPressureUsesAhaCategories()
    {
        QCOMPARE(classify(bp(114, 72)).label, QStringLiteral("Normal"));
        QVERIFY(classify(bp(114, 72)).inTarget);
        QCOMPARE(classify(bp(121, 75)).label, QStringLiteral("Elevated"));
        QCOMPARE(classify(bp(119, 85)).label, QStringLiteral("Stage 1 high"));
        QCOMPARE(classify(bp(130, 75)).label, QStringLiteral("Stage 1 high"));
        QCOMPARE(classify(bp(145, 70)).label, QStringLiteral("Stage 2 high"));
        QCOMPARE(classify(bp(185, 100)).label, QStringLiteral("Severe"));
        QCOMPARE(classify(bp(85, 55)).label, QStringLiteral("Low"));
    }

    void glucoseUsesAdaTargetsByMealContext()
    {
        QCOMPARE(classify(glucose(120, QStringLiteral("Fasting"))).label, QStringLiteral("In target"));
        QCOMPARE(classify(glucose(150, QStringLiteral("Before dinner"))).label, QStringLiteral("High"));
        QCOMPARE(classify(glucose(172, QStringLiteral("After lunch"))).label, QStringLiteral("In target"));
        QCOMPARE(classify(glucose(200, QStringLiteral("After lunch"))).label, QStringLiteral("High"));
        QCOMPARE(classify(glucose(260, QStringLiteral("After lunch"))).label, QStringLiteral("Very high"));
        QCOMPARE(classify(glucose(75, QStringLiteral("Fasting"))).label, QStringLiteral("Below target"));
        QCOMPARE(classify(glucose(60, QStringLiteral("Fasting"))).label, QStringLiteral("Low"));
        QCOMPARE(classify(glucose(50, QStringLiteral("Fasting"))).label, QStringLiteral("Very low"));
    }

    void glucoseWithoutMealTagExplainsTheTarget()
    {
        const Status status = classify(glucose(172, QString()));
        QCOMPARE(status.label, QStringLiteral("In target"));
        QVERIFY(status.hint.contains(QStringLiteral("No meal tag")));
        QVERIFY(classify(glucose(172, QStringLiteral("After dinner"))).hint.isEmpty());
        QVERIFY(classify(glucose(172, QStringLiteral("Random"))).hint.isEmpty());
    }

    void mmolGlucoseIsConverted()
    {
        Reading r = glucose(7.0, QStringLiteral("Fasting"));
        r.unit = QStringLiteral("mmol/L");
        QVERIFY(qAbs(glucoseMgDl(r) - 126.13) < 0.01);
        QCOMPARE(classify(r).label, QStringLiteral("In target"));
    }

    void displaySplitsPrimaryAndSecondary()
    {
        Reading r = bp(114, 72);
        r.val3 = 78;
        QCOMPARE(r.primaryText(), QStringLiteral("114/72 mmHg"));
        QCOMPARE(r.secondaryText(), QStringLiteral("Pulse 78 bpm"));
        QCOMPARE(r.displayText(), QStringLiteral("114/72 mmHg (Pulse 78 bpm)"));
    }

    void summaryCountsInTarget()
    {
        const std::vector<Reading> readings = {bp(114, 72), bp(130, 75), bp(118, 70), bp(150, 95)};
        const PeriodSummary s = summarize(QStringLiteral("blood_pressure"), readings);
        QCOMPARE(s.inTarget, QStringLiteral("50%"));
        QCOMPARE(s.minimum, QStringLiteral("114/70 mmHg"));
        QCOMPARE(s.maximum, QStringLiteral("150/95 mmHg"));
        QCOMPARE(s.count, 4);
    }

    void syncedValuesStayButTagsAreEditable()
    {
        Reading r = glucose(172, QString());
        r.deviceSource = QStringLiteral("Ascensia Contour Next GEN");
        applyReadingEdit(r, 999.0, std::nullopt, std::nullopt, QStringLiteral(" After lunch "), std::nullopt);
        QCOMPARE(r.val1, 172.0);
        QCOMPARE(r.tag, QStringLiteral("After lunch"));
    }

    void manualWeightEditClearsBmi()
    {
        Reading r;
        r.type = QStringLiteral("weight");
        r.val1 = 80;
        r.val2 = 25.2;
        applyReadingEdit(r, 79.0, std::nullopt, std::nullopt, std::nullopt, std::nullopt);
        QCOMPARE(r.val1, 79.0);
        QVERIFY(!r.val2.has_value());
    }

    void bmiAndPressureMath()
    {
        QCOMPARE(computeBmi(70, 178).value(), 22.1);
        QVERIFY(!computeBmi(70, 0).has_value());
        QCOMPARE(meanArterialPressure(120, 80), 93);
        QCOMPARE(pulsePressure(120, 80), 40);
    }

    void storedTimestampsRoundTrip()
    {
        const QString python = QStringLiteral("2026-11-27T02:52:00-08:00");
        const QDateTime parsed = fromStoredTimestamp(python);
        QVERIFY(parsed.isValid());
        QCOMPARE(parsed.toUTC(), QDateTime(QDate(2026, 11, 27), QTime(10, 52), QTimeZone::UTC));
        // SQLite CURRENT_TIMESTAMP is UTC without an offset (the old last_synced bug, P10).
        const QDateTime sqlite = fromStoredTimestamp(QStringLiteral("2026-11-27 17:52:29"));
        QCOMPARE(sqlite.toUTC(), QDateTime(QDate(2026, 11, 27), QTime(17, 52, 29), QTimeZone::UTC));
    }
};

QTEST_GUILESS_MAIN(VitalsTest)
#include "test_vitals.moc"
