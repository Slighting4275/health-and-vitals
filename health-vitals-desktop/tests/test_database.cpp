#include "core/database.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

using namespace hv;

namespace {

Reading makeReading(qint64 profile, const QString &type, double v1, const QDateTime &when)
{
    Reading r;
    r.profileId = profile;
    r.type = type;
    r.val1 = v1;
    r.unit = type == u"glucose" ? QStringLiteral("mg/dL") : QStringLiteral("mmHg");
    r.timestamp = when;
    if (type == u"blood_pressure")
        r.val2 = 72;
    return r;
}

} // namespace

class DatabaseTest : public QObject {
    Q_OBJECT
private slots:
    void createsDefaultProfile()
    {
        Database db(QStringLiteral(":memory:"));
        QVERIFY(db.isOpen());
        QCOMPARE(db.listProfiles().size(), size_t(1));
    }

    void duplicateTimestampIsNotInsertedTwice()
    {
        Database db(QStringLiteral(":memory:"));
        const QDateTime when = QDateTime::currentDateTime().addSecs(-60);
        const qint64 first = db.addReading(makeReading(1, QStringLiteral("blood_pressure"), 114, when));
        const qint64 again = db.addReading(makeReading(1, QStringLiteral("blood_pressure"), 120, when));
        QCOMPARE(first, again);
        QCOMPARE(db.allReadings(1).size(), size_t(1));
    }

    void latestPerTypeUsesRealTimeOrder()
    {
        Database db(QStringLiteral(":memory:"));
        const QDateTime base(QDate(2026, 11, 1), QTime(12, 0));
        db.addReading(makeReading(1, QStringLiteral("glucose"), 100, base));
        db.addReading(makeReading(1, QStringLiteral("glucose"), 150, base.addDays(2)));
        db.addReading(makeReading(1, QStringLiteral("blood_pressure"), 118, base.addDays(1)));
        const auto latest = db.latestReadings(1);
        QCOMPARE(latest.size(), size_t(2));
        for (const Reading &r : latest) {
            if (r.type == u"glucose")
                QCOMPARE(r.val1, 150.0);
        }
    }

    void syncedReadingsSkipDuplicatesAndStampDevice()
    {
        Database db(QStringLiteral(":memory:"));
        Device d;
        d.profileId = 1;
        d.name = QStringLiteral("Omron BP7350");
        d.macAddress = QStringLiteral("00:11:22:33:44:55");
        const qint64 deviceId = db.addDevice(d);
        const QDateTime when(QDate(2026, 11, 20), QTime(8, 0));
        const std::vector<Reading> batch = {makeReading(1, QStringLiteral("blood_pressure"), 114, when),
                                            makeReading(1, QStringLiteral("blood_pressure"), 116, when.addSecs(60))};
        QCOMPARE(db.recordSyncedReadings(1, deviceId, batch).size(), size_t(2));
        QCOMPARE(db.recordSyncedReadings(1, deviceId, batch).size(), size_t(0));
        const auto device = db.device(deviceId);
        QVERIFY(device && device->lastSynced.isValid());
        QVERIFY(qAbs(device->lastSynced.secsTo(QDateTime::currentDateTime())) < 60);
    }

    void upsertMatchesMacCaseInsensitively()
    {
        Database db(QStringLiteral(":memory:"));
        Device d;
        d.profileId = 1;
        d.name = QStringLiteral("Meter");
        d.macAddress = QStringLiteral("aa:bb:cc:dd:ee:ff");
        const qint64 id = db.upsertDevice(d);
        d.macAddress = QStringLiteral("AA:BB:CC:DD:EE:FF");
        d.name = QStringLiteral("Contour");
        QCOMPARE(db.upsertDevice(d), id);
        QCOMPARE(db.device(id)->name, QStringLiteral("Contour"));
    }

    void glucoseMeterTagsMoveToNotes()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("old.db"));
        {
            Database seed(path);
            Reading r = makeReading(1, QStringLiteral("glucose"), 172, QDateTime::currentDateTime());
            r.tag = QStringLiteral("Location Not Available / Capillary Whole Blood");
            r.note = QStringLiteral("Seq #3");
            seed.addReading(r);
            Reading tagged = makeReading(1, QStringLiteral("glucose"), 110, QDateTime::currentDateTime().addSecs(-9));
            tagged.tag = QStringLiteral("Fasting");
            seed.addReading(tagged);
            // The empty database already ran the migration; mark it pending again.
            seed.setSetting(QStringLiteral("migration.glucose_meter_tags"), QStringLiteral("pending"));
        }
        Database db(path);
        for (const Reading &r : db.allReadings(1, QStringLiteral("glucose"))) {
            if (r.val1 == 172.0) {
                QCOMPARE(r.tag, QString());
                QCOMPARE(r.note, QStringLiteral("Location Not Available · Capillary Whole Blood · Seq #3"));
            } else {
                QCOMPARE(r.tag, QStringLiteral("Fasting"));
            }
        }
    }

    void exportsWriteEveryReading()
    {
        QTemporaryDir dir;
        Database db(QStringLiteral(":memory:"));
        Reading r = makeReading(1, QStringLiteral("blood_pressure"), 114, QDateTime::currentDateTime());
        r.note = QStringLiteral("after coffee, \"strong\"");
        db.addReading(r);
        QCOMPARE(db.exportCsv(1, dir.filePath(QStringLiteral("a.csv"))), 1);
        QCOMPARE(db.exportJson(1, dir.filePath(QStringLiteral("a.json"))), 1);
        QFile csv(dir.filePath(QStringLiteral("a.csv")));
        QVERIFY(csv.open(QIODevice::ReadOnly));
        QVERIFY(csv.readAll().contains("\"after coffee, \"\"strong\"\"\""));
    }

    void settingsPersist()
    {
        Database db(QStringLiteral(":memory:"));
        QCOMPARE(db.setting(QStringLiteral("theme"), QStringLiteral("system")), QStringLiteral("system"));
        db.setSetting(QStringLiteral("theme"), QStringLiteral("dark"));
        db.setSetting(QStringLiteral("theme"), QStringLiteral("light"));
        QCOMPARE(db.setting(QStringLiteral("theme")), QStringLiteral("light"));
    }
};

QTEST_GUILESS_MAIN(DatabaseTest)
#include "test_database.moc"
