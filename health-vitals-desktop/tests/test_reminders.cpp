#include "core/reminders.h"

#include <QTest>

using namespace hv;

class RemindersTest : public QObject {
    Q_OBJECT
private slots:
    void dueAfterClockTimeOnly()
    {
        Reminder r;
        r.enabled = true;
        r.timeHhmm = QStringLiteral("08:00");
        const QDate day(2026, 11, 27);
        QVERIFY(!reminderIsDue(r, QDateTime(day, QTime(7, 59))));
        QVERIFY(reminderIsDue(r, QDateTime(day, QTime(8, 0))));
        r.enabled = false;
        QVERIFY(!reminderIsDue(r, QDateTime(day, QTime(9, 0))));
    }

    void doneHidesForTheDay()
    {
        Reminder r;
        r.timeHhmm = QStringLiteral("08:00");
        r.lastDone = QStringLiteral("2026-11-27");
        QVERIFY(!reminderIsDue(r, QDateTime(QDate(2026, 11, 27), QTime(9, 0))));
        QVERIFY(reminderIsDue(r, QDateTime(QDate(2026, 11, 28), QTime(9, 0))));
    }

    void snoozeComesBack()
    {
        Reminder r;
        r.timeHhmm = QStringLiteral("08:00");
        const QDateTime now(QDate(2026, 11, 27), QTime(8, 0));
        r.lastPrompted = toStoredTimestamp(now);
        r.snoozeUntil = toStoredTimestamp(now.addSecs(15 * 60));
        QVERIFY(!reminderIsDue(r, now.addSecs(10 * 60)));
        QVERIFY(reminderIsDue(r, now.addSecs(16 * 60)));
    }

    void doneOnMedicationReminderLogsDose()
    {
        Database db(QStringLiteral(":memory:"));
        const qint64 med = db.addMedication(1, QStringLiteral("Metformin"), QStringLiteral("500 mg"),
                                            QStringLiteral("Other"), QString());
        db.addReminder(1, QStringLiteral("Evening pill"), QStringLiteral("medication"), QStringLiteral("metformin"),
                       QStringLiteral("00:00"));
        ReminderScheduler scheduler(db);
        const QDateTime now = QDateTime::currentDateTime();
        const int processed = scheduler.processDue(1, now, [](const Reminder &) { return ReminderChoice::Done; });
        QCOMPARE(processed, 1);
        const auto doses = db.listMedicationDoses(1);
        QCOMPARE(doses.size(), size_t(1));
        QCOMPARE(doses.front().medicationId, med);
        QCOMPARE(scheduler.dueReminders(1, now).size(), size_t(0));
    }
};

QTEST_GUILESS_MAIN(RemindersTest)
#include "test_reminders.moc"
