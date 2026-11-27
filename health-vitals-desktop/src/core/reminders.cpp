#include "reminders.h"

#include <QTimeZone>

namespace hv {

bool reminderIsDue(const Reminder &reminder, const QDateTime &now)
{
    if (!reminder.enabled)
        return false;
    const QString today = now.date().toString(Qt::ISODate);
    if (reminder.lastDone == today)
        return false;

    QDateTime snooze;
    if (!reminder.snoozeUntil.isEmpty()) {
        snooze = fromStoredTimestamp(reminder.snoozeUntil);
        if (snooze.isValid() && now < snooze)
            return false;
    }

    const QStringList parts = reminder.timeHhmm.split(u':');
    if (parts.size() != 2)
        return false;
    const QTime clock(parts[0].toInt(), parts[1].toInt());
    const QDateTime scheduled(now.date(), clock, now.timeZone());
    if (!snooze.isValid() && now < scheduled)
        return false;

    if (!reminder.lastPrompted.isEmpty()) {
        const QDateTime prompted = fromStoredTimestamp(reminder.lastPrompted);
        if (prompted.isValid()) {
            if (snooze.isValid()) {
                if (prompted >= snooze)
                    return false;
            } else if (prompted.date() == now.date()) {
                return false;
            }
        }
    }
    return true;
}

std::vector<Reminder> ReminderScheduler::dueReminders(qint64 profileId, const QDateTime &now)
{
    std::vector<Reminder> due;
    for (const Reminder &r : m_db.listReminders(profileId)) {
        if (reminderIsDue(r, now))
            due.push_back(r);
    }
    return due;
}

int ReminderScheduler::processDue(qint64 profileId, const QDateTime &now,
                                  const std::function<ReminderChoice(const Reminder &)> &prompt)
{
    const std::vector<Reminder> due = dueReminders(profileId, now);
    for (const Reminder &reminder : due) {
        m_db.markReminderPrompted(reminder.id, now);
        switch (prompt(reminder)) {
        case ReminderChoice::Done:
            m_db.completeReminder(reminder.id, now.date().toString(Qt::ISODate));
            logMedicationIfNamed(profileId, reminder, now);
            break;
        case ReminderChoice::Snooze:
            m_db.snoozeReminder(reminder.id, now.addSecs(60LL * m_snoozeMinutes));
            break;
        case ReminderChoice::Dismiss:
            break;
        }
    }
    return static_cast<int>(due.size());
}

void ReminderScheduler::logMedicationIfNamed(qint64 profileId, const Reminder &reminder, const QDateTime &when)
{
    if (reminder.kind != u"medication")
        return;
    const QString subject = reminder.subject.trimmed().toLower();
    if (subject.isEmpty())
        return;
    for (const Medication &med : m_db.listMedications(profileId)) {
        if (med.name.trimmed().toLower() == subject) {
            m_db.logMedicationDose(med.id, profileId, when);
            return;
        }
    }
}

} // namespace hv
