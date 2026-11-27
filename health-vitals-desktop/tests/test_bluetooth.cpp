// Bluetooth identity rules, packet decoding (including fuzzing), and the
// pairing decisions a sync makes, checked against a fake BlueZ.
#include "ble/bluez.h"
#include "ble/codec.h"
#include "ble/coordinator.h"
#include "ble/devices.h"
#include "ble/sync.h"

#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTest>
#include <cmath>

using namespace hv;
using namespace hv::ble;

namespace {

const QString kOmronMac = QStringLiteral("00:5F:BF:00:00:01");
const QString kContourMac = QStringLiteral("02:00:00:00:00:02");

// Records what a sync asks of BlueZ. Nothing reaches a real radio.
class FakeBluez : public Bluez {
public:
    bool bonded = false;
    bool pairResult = false;
    int pairCalls = 0;
    int discoveryStarts = 0;
    QList<bool> trustedCalls;

    QString devicePath(const QString &) override { return QString(); }
    bool isBonded(const QString &) override { return bonded; }
    void setTrusted(const QString &, bool trusted) override { trustedCalls << trusted; }
    void startDiscovery() override { ++discoveryStarts; }
    void stopDiscovery() override {}
    void pair(const QString &, std::function<void(bool, QString)> done) override
    {
        ++pairCalls;
        done(pairResult, pairResult ? QStringLiteral("Paired.") : QStringLiteral("Pairing was refused."));
    }
};

SyncRequest request(const QString &mac, const QString &name, const QString &model, const QString &category,
                    bool quiet)
{
    SyncRequest r;
    r.mac = mac;
    r.profileId = 1;
    r.deviceName = name;
    r.deviceModel = model;
    r.deviceCategory = category;
    r.quiet = quiet;
    return r;
}

} // namespace

class BluetoothTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qRegisterMetaType<hv::ble::SyncOutcome>(); }

    void macValidation()
    {
        for (const char *mac : {"00:11:22:33:44:55", "AA:BB:CC:DD:EE:FF", "a1:b2:c3:d4:e5:f6", "01:23:45:67:89:AB",
                                "00:5F:BF:00:00:01"})
            QVERIFY2(isValidMac(QString::fromLatin1(mac)), mac);
        for (const char *mac : {"00:11:22:33:44", "00:11:22:33:44:55:66", "GG:11:22:33:44:55", "00-11-22-33-44-55",
                                "rm -rf /", "; ls -la;", ""})
            QVERIFY2(!isValidMac(QString::fromLatin1(mac)), mac);
    }

    void omronModels()
    {
        const QString friendly = QStringLiteral("Omron 7 Series (BP7350)");
        auto advertised = resolveOmronModel(QStringLiteral("BLEsmart_00000153005FBF000001"), kOmronMac);
        QVERIFY(advertised);
        QCOMPARE(advertised->first, friendly);
        QCOMPARE(advertised->second, QStringLiteral("BP7350"));
        QCOMPARE(resolveOmronModel(QStringLiteral("Omron BP7350"))->first, friendly);
        QCOMPARE(resolveOmronModel(QStringLiteral("Unknown Name"), kOmronMac)->first, friendly);
        QVERIFY(!resolveOmronModel(QStringLiteral("Beurer PO60"), QStringLiteral("02:00:00:00:00:03")));
    }

    void contourModels()
    {
        auto gen = resolveContourModel(QStringLiteral("Contour Next GEN"));
        QVERIFY(gen);
        QCOMPARE(gen->first, QStringLiteral("Ascensia Contour Next GEN"));
        QCOMPARE(gen->second, QStringLiteral("7383 / 7902H"));
        QCOMPARE(resolveContourModel(QStringLiteral("Contour 7383"))->second, QStringLiteral("7383 / 7902H"));
        QVERIFY(!resolveContourModel(QStringLiteral("Omron BP7350")));
        QVERIFY(isContourMeter(QStringLiteral("Ascensia Contour Next GEN"), QStringLiteral("7383 / 7902H")));
        QVERIFY(!isContourMeter(QStringLiteral("Omron BP7350"), QStringLiteral("BP7350")));
    }

    void contourHardwareIdentity()
    {
        auto id = knownHardwareFor(QStringLiteral("Ascensia Contour Next GEN"), QStringLiteral("7383 / 7902H"));
        QVERIFY(id);
        QVERIFY(id->serialNumber.isEmpty());
        QCOMPARE(id->model, QStringLiteral("7383 / 7902H"));
        QCOMPARE(id->category, QStringLiteral("Blood Glucose Meter"));
        QCOMPARE(id->hardwareDetails,
                 QStringLiteral("Device: Ascensia Contour Next GEN Blood Glucose Meter\n"
                                "Model / Catalog Number: 7383 / 7902H\n"
                                "Measurement Units: mg/dL (factory locked for US distribution)\n"
                                "Wireless Connectivity: Bluetooth Low Energy (FCC ID: VN5-NG)\n"
                                "Manufacturer Support: Ascensia Diabetes Care at 1-800-348-8100"));
        QVERIFY(!knownHardwareFor(QStringLiteral("Omron BP7350"), QStringLiteral("BP7350")));
    }

    void deviceKinds_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("kind");
        const std::pair<const char *, const char *> rows[] = {
            {"BLEsmart_00000153005FBF60E837", "Blood Pressure Monitor"},
            {"Omron BP7350", "Blood Pressure Monitor"},
            {"Omron HEM-7361T", "Blood Pressure Monitor"},
            {"A&D UA-651BLE", "Blood Pressure Monitor"},
            {"Beurer PO60 Pulse Oximeter", "Pulse Oximeter"},
            {"Accu-Chek Instant Glucometer", "Blood Glucose Meter"},
            {"Contour Plus ONE Meter", "Blood Glucose Meter"},
            {"Withings Body Smart Scale", "Smart Weight Scale"},
            {"A&D UC-352BLE Weight", "Smart Weight Scale"},
            {"Fora IR20 Thermometer", "Thermometer"},
            {"Polar H10 Heart Strap", "Fitness & Heart Tracker"},
            {"Garmin Forerunner", "Fitness & Heart Tracker"},
            {"Unknown Wireless Dongle", "Generic Bluetooth Device"},
        };
        for (const auto &[name, kind] : rows)
            QTest::newRow(name) << QString::fromUtf8(name) << QString::fromUtf8(kind);
    }

    void deviceKinds()
    {
        QFETCH(QString, name);
        QFETCH(QString, kind);
        QCOMPARE(inferDeviceKind(name), kind);
    }

    void autoSyncPicksOmronAndContour()
    {
        QVERIFY(isOmronMonitor(QStringLiteral("Omron BP7350"), QStringLiteral("BP7350 (7 Series)")));
        QVERIFY(isOmronMonitor(QStringLiteral("BLESmart_00000153005FBF60E837")));
        QVERIFY(!isOmronMonitor(QStringLiteral("Ascensia Contour Next GEN"), QStringLiteral("7383 / 7902H")));
        QVERIFY(autoSyncEligible(kOmronMac, QStringLiteral("Omron BP7350"), QStringLiteral("BP7350 (7 Series)")));
        QVERIFY(autoSyncEligible(kContourMac, QStringLiteral("Ascensia Contour Next GEN"), QStringLiteral("7383 / 7902H")));
        QVERIFY(!autoSyncEligible(QString(), QStringLiteral("Omron BP7350"), QStringLiteral("BP7350")));
        QVERIFY(!autoSyncEligible(QStringLiteral("11:22:33:44:55:66"), QStringLiteral("Kitchen scale"),
                                  QStringLiteral("UC-352")));
    }

    void scanNamesMedicalDevices()
    {
        const DiscoveredDevice omron = describeDevice(kOmronMac, QStringLiteral("BLESmart_00000153005FBF000001"), -60);
        QCOMPARE(omron.name, QStringLiteral("Omron 7 Series (BP7350)"));
        QVERIFY(omron.medical);
        const DiscoveredDevice speaker =
            describeDevice(QStringLiteral("11:22:33:44:55:66"), QStringLiteral("Living Room Speaker"), -70);
        QCOMPARE(speaker.name, QStringLiteral("Living Room Speaker"));
        QVERIFY(!speaker.medical);
    }

    void omronBp7350Packet()
    {
        const QDateTime now(QDate(2026, 11, 27), QTime(12, 0));
        auto bp = parseBloodPressure(QByteArray::fromHex("1e770055006000ea070a0b1029075400010000"), now);
        QVERIFY(bp);
        QCOMPARE(bp->systolic, 119.0);
        QCOMPARE(bp->diastolic, 85.0);
        QCOMPARE(bp->meanArterial, 96.0);
        QCOMPARE(bp->pulse.value(), 84.0);
        QCOMPARE(bp->userId.value(), 1);
        QCOMPARE(bp->unit, QStringLiteral("mmHg"));
        QCOMPARE(bp->timestamp, QDateTime(QDate(2026, 10, 11), QTime(16, 41, 7)));
        QCOMPARE(bp->irregularPulse.value(), false);

        auto flagged = parseBloodPressure(QByteArray::fromHex("107700550060000400"), now);
        QVERIFY(flagged);
        QCOMPARE(flagged->systolic, 119.0);
        QCOMPARE(flagged->diastolic, 85.0);
        QCOMPARE(flagged->meanArterial, 96.0);
        QVERIFY(!flagged->pulse);
        QCOMPARE(flagged->irregularPulse.value(), true);
    }

    // Arbitrary bytes must never crash the decoders (under Fil-C an
    // out-of-bounds read would panic) and never yield a non-finite value.
    void fuzzBloodPressure()
    {
        const QDateTime now = QDateTime::currentDateTime();
        QRandomGenerator rng(0x5EED0001);
        for (int i = 0; i < 20000; ++i) {
            QByteArray data(int(rng.bounded(65)), Qt::Uninitialized);
            for (char &c : data)
                c = char(rng.bounded(256));
            const auto bp = parseBloodPressure(data, now);
            if (data.size() < 7) {
                QVERIFY(!bp);
                continue;
            }
            if (!bp)
                continue;
            QVERIFY(std::isfinite(bp->systolic));
            QVERIFY(std::isfinite(bp->diastolic));
            QVERIFY(bp->unit == u"mmHg" || bp->unit == u"kPa");
        }
    }

    void fuzzGlucose()
    {
        const QDateTime now = QDateTime::currentDateTime();
        QRandomGenerator rng(0x5EED0002);
        for (int i = 0; i < 20000; ++i) {
            QByteArray data(int(rng.bounded(65)), Qt::Uninitialized);
            for (char &c : data)
                c = char(rng.bounded(256));
            const auto g = parseGlucose(data, now);
            if (data.size() < 10) {
                QVERIFY(!g);
                continue;
            }
            if (g)
                QVERIFY(std::isfinite(g->mgDl));
        }
    }

    // A quiet (automatic) pass never pairs: an unbonded Contour is skipped.
    void quietUnbondedContourDoesNotPair()
    {
        FakeBluez bluez;
        SyncSession session(bluez, request(kContourMac, QStringLiteral("Ascensia Contour Next GEN"),
                                           QStringLiteral("7383 / 7902H"), QStringLiteral("Blood Glucose Meter"), true));
        QSignalSpy finished(&session, &SyncSession::finished);
        session.start();
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(bluez.pairCalls, 0);
        QCOMPARE(bluez.discoveryStarts, 0);
        QVERIFY(finished.first().first().value<SyncOutcome>().error.isEmpty());
    }

    // A manual sync of an unbonded Contour pairs first and stops if pairing fails.
    void manualUnbondedContourPairsFirst()
    {
        FakeBluez bluez;
        SyncSession session(bluez, request(kContourMac, QStringLiteral("Ascensia Contour Next GEN"),
                                           QStringLiteral("7383 / 7902H"), QStringLiteral("Blood Glucose Meter"), false));
        QSignalSpy finished(&session, &SyncSession::finished);
        session.start();
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(bluez.pairCalls, 1);
        QVERIFY(!finished.first().first().value<SyncOutcome>().error.isEmpty());
    }

    // A bonded Contour on a quiet pass waits for its advertisement; no pairing.
    void quietBondedContourWaitsWithoutPairing()
    {
        FakeBluez bluez;
        bluez.bonded = true;
        SyncSession session(bluez, request(kContourMac, QStringLiteral("Ascensia Contour Next GEN"),
                                           QStringLiteral("7383 / 7902H"), QStringLiteral("Blood Glucose Meter"), true));
        session.start();
        QCOMPARE(bluez.pairCalls, 0);
        QCOMPARE(bluez.discoveryStarts, 1);
        session.cancel();
    }

    // The Omron keeps its bond but is never trusted (the desktop would grab it)
    // and never paired, manual or quiet.
    void omronNeverPairs()
    {
        for (bool quiet : {false, true}) {
            FakeBluez bluez;
            SyncSession session(bluez, request(kOmronMac, QStringLiteral("Omron BP7350"), QStringLiteral("BP7350"),
                                               QStringLiteral("Blood Pressure Monitor"), quiet));
            session.start();
            QCOMPARE(bluez.pairCalls, 0);
            QCOMPARE(bluez.trustedCalls, QList<bool>{false});
            session.cancel();
        }
    }

    // A quiet Omron that is not advertising ends the pass without connecting.
    void quietOmronNotAdvertisingStaysDisconnected()
    {
        FakeBluez bluez;
        SyncSession session(bluez, request(kOmronMac, QStringLiteral("Omron BP7350"), QStringLiteral("BP7350"),
                                           QStringLiteral("Blood Pressure Monitor"), true));
        QSignalSpy finished(&session, &SyncSession::finished);
        QSignalSpy status(&session, &SyncSession::status);
        session.start();
        QVERIFY(finished.wait(15000));
        QCOMPARE(bluez.pairCalls, 0);
        for (const QList<QVariant> &s : status)
            QVERIFY2(!s.first().toString().startsWith(u"Connecting"), qPrintable(s.first().toString()));
        QVERIFY(finished.first().first().value<SyncOutcome>().readings.empty());
    }

    void invalidAddressFailsBeforeBluetooth()
    {
        FakeBluez bluez;
        SyncSession session(bluez, request(QStringLiteral("; ls -la;"), QStringLiteral("Omron BP7350"),
                                           QStringLiteral("BP7350"), QStringLiteral("Blood Pressure Monitor"), false));
        QSignalSpy finished(&session, &SyncSession::finished);
        session.start();
        QTRY_COMPARE(finished.count(), 1);
        QVERIFY(!finished.first().first().value<SyncOutcome>().error.isEmpty());
        QVERIFY(bluez.trustedCalls.isEmpty());
        QCOMPARE(bluez.pairCalls, 0);
    }
};

QTEST_GUILESS_MAIN(BluetoothTest)
#include "test_bluetooth.moc"
