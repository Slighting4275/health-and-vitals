#include "ble/codec.h"

#include <QTest>

using namespace hv::ble;

class CodecTest : public QObject {
    Q_OBJECT
private slots:
    void sfloat()
    {
        QCOMPARE(sfloatToDouble(0x0072).value(), 114.0);
        QCOMPARE(sfloatToDouble(0xF4D2).value(), 123.4);  // exponent -1, mantissa 1234
        QVERIFY(!sfloatToDouble(0x07FF).has_value());     // NaN
        QVERIFY(!sfloatToDouble(0x0802).has_value());     // -INF
        QCOMPARE(sfloatToDouble(0x0FFF).value(), -1.0);   // negative mantissa
    }

    void bloodPressureWithEverything()
    {
        // flags: time, pulse, user, status; 114/72 MAP 86, 2026-11-27 02:52:10, pulse 78, user 1, irregular.
        const QByteArray packet = QByteArray::fromHex("1e" "7200" "4800" "5600" "ea07" "0b" "1b" "02" "34" "0a"
                                                      "4e00" "01" "0400");
        const QDateTime now(QDate(2030, 1, 1), QTime(0, 0));
        const auto m = parseBloodPressure(packet, now);
        QVERIFY(m.has_value());
        QCOMPARE(m->systolic, 114.0);
        QCOMPARE(m->diastolic, 72.0);
        QCOMPARE(m->meanArterial, 86.0);
        QCOMPARE(m->pulse.value(), 78.0);
        QCOMPARE(m->userId.value(), 1);
        QCOMPARE(m->irregularPulse.value(), true);
        QCOMPARE(m->unit, QStringLiteral("mmHg"));
        QCOMPARE(m->timestamp, QDateTime(QDate(2026, 11, 27), QTime(2, 52, 10)));
    }

    void bloodPressureTooShortOrReserved()
    {
        const QDateTime now = QDateTime::currentDateTime();
        QVERIFY(!parseBloodPressure(QByteArray::fromHex("00720048"), now).has_value());
        QVERIFY(!parseBloodPressure(QByteArray::fromHex("00" "ff07" "4800" "5600"), now).has_value());
    }

    void glucoseKgPerLiter()
    {
        // flags: time offset + concentration; seq 12; 2026-11-02 17:55:00; offset +0;
        // 172 mg/dL = 0.00172 kg/L = mantissa 172, exponent -5 (0xB0AC); type 1, location 15.
        const QByteArray packet =
            QByteArray::fromHex("03" "0c00" "ea07" "0b" "02" "11" "37" "00" "0000" "acb0" "f1");
        const auto m = parseGlucose(packet, QDateTime::currentDateTime());
        QVERIFY(m.has_value());
        QCOMPARE(m->sequenceNumber, 12);
        QCOMPARE(m->mgDl, 172.0);
        QCOMPARE(m->sampleType, QStringLiteral("Capillary Whole Blood"));
        QCOMPARE(m->sampleLocation, QStringLiteral("Location Not Available"));
        QCOMPARE(m->timestamp, QDateTime(QDate(2026, 11, 2), QTime(17, 55)));
    }

    void glucoseTimeOffsetApplies()
    {
        const QByteArray packet =
            QByteArray::fromHex("03" "0100" "ea07" "0b" "02" "11" "37" "00" "1e00" "acb0" "11");
        const auto m = parseGlucose(packet, QDateTime::currentDateTime());
        QVERIFY(m.has_value());
        QCOMPARE(m->timestamp, QDateTime(QDate(2026, 11, 2), QTime(18, 25)));
        QCOMPARE(m->sampleLocation, QStringLiteral("Finger"));
    }

    void currentTimeLayout()
    {
        const QByteArray payload = currentTimePayload(QDateTime(QDate(2026, 11, 29), QTime(9, 5, 7)));
        QCOMPARE(payload.toHex(), QByteArray("ea070b1d0905070700" "01"));  // Sunday = 7
    }
};

QTEST_GUILESS_MAIN(CodecTest)
#include "test_codec.moc"
