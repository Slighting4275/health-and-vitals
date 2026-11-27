// Readings built from Bluetooth packets, and device identity rules.
#include "ble/codec.h"
#include "ble/coordinator.h"
#include "ble/devices.h"
#include "ble/sync.h"
#include "core/vitals.h"

#include <QTest>

using namespace hv;
using namespace hv::ble;

class SyncTest : public QObject {
    Q_OBJECT
private slots:
    void glucoseReadingHasNoFakeMealTag()
    {
        GlucoseMeasurement m;
        m.sequenceNumber = 4;
        m.mgDl = 172;
        m.timestamp = QDateTime(QDate(2026, 11, 2), QTime(17, 55));
        m.sampleType = QStringLiteral("Capillary Whole Blood");
        m.sampleLocation = QStringLiteral("Location Not Available");
        SyncRequest req;
        req.profileId = 1;
        req.deviceName = QStringLiteral("Ascensia Contour Next GEN");
        const Reading r = readingFromGlucose(m, req);
        QCOMPARE(r.tag, QString());
        QVERIFY(r.note.contains(QStringLiteral("Capillary Whole Blood")));
        QVERIFY(r.note.contains(QStringLiteral("Seq #4")));
        QCOMPARE(r.deviceSource, req.deviceName);
        QVERIFY(!classify(r).hint.isEmpty());  // asks for a meal tag
    }

    void bloodPressureReadingKeepsMeterFields()
    {
        BloodPressureMeasurement m;
        m.systolic = 114;
        m.diastolic = 72;
        m.meanArterial = 86;
        m.pulse = 78;
        m.userId = 1;
        m.unit = QStringLiteral("mmHg");
        m.irregularPulse = false;
        m.timestamp = QDateTime::currentDateTime();
        SyncRequest req;
        req.deviceName = QStringLiteral("Omron BP7350");
        const Reading r = readingFromBloodPressure(m, req);
        QCOMPARE(r.tag, QStringLiteral("Resting (User 1)"));
        QCOMPARE(r.mapValue.value(), 86.0);
        QCOMPARE(r.val3.value(), 78.0);
        QVERIFY(!r.isManual());
    }

    void deviceIdentity()
    {
        QVERIFY(isOmronMonitor(QStringLiteral("BLEsmart_00000153ABCDEF")));
        QCOMPARE(resolveOmronModel(QStringLiteral("BLEsmart_00000153ABCDEF"))->second, QStringLiteral("BP7350"));
        QCOMPARE(resolveOmronModel(QString(), QStringLiteral("00:5F:BF:60:E8:37"))->second, QStringLiteral("BP7350"));
        QVERIFY(isContourMeter(QStringLiteral("Contour7830H6123456")));
        QCOMPARE(inferDeviceKind(QStringLiteral("PO60 Oximeter")), QStringLiteral("Pulse Oximeter"));
        QVERIFY(autoSyncEligible(QStringLiteral("00:5F:BF:60:E8:37"), QStringLiteral("Omron BP7350"), QString()));
        QVERIFY(!autoSyncEligible(QString(), QStringLiteral("Omron BP7350"), QString()));
        QVERIFY(isValidMac(QStringLiteral("d8:78:f0:fd:0b:71")));
        QVERIFY(!isValidMac(QStringLiteral("d8:78:f0:fd:0b")));
        QVERIFY(knownHardwareFor(QStringLiteral("Ascensia Contour Next GEN"), QStringLiteral("7383 / 7902H")).has_value());
    }

    void discoveredDevicesUseRealSignal()
    {
        const DiscoveredDevice d = describeDevice(QStringLiteral("00:5F:BF:60:E8:37"), QStringLiteral("BLEsmart_00000153"), -67);
        QCOMPARE(d.kind, QStringLiteral("Blood Pressure Monitor"));
        QVERIFY(d.medical);
        QCOMPARE(d.rssi.value(), -67);
        const DiscoveredDevice unknown = describeDevice(QStringLiteral("AA:BB:CC:DD:EE:FF"), QString(), std::nullopt);
        QVERIFY(!unknown.medical);
        QVERIFY(unknown.name.contains(QStringLiteral("DD:EE:FF")));
    }
};

QTEST_GUILESS_MAIN(SyncTest)
#include "test_sync.moc"
