// Health & Vitals: when a reminder is due, and what Done / Snooze / Dismiss do.
#pragma once

#include "database.h"

#include <QDateTime>
#include <functional>

namespace hv {

enum class ReminderChoice { Done, Snooze, Dismiss };

bool reminderIsDue(const Reminder &reminder, const QDateTime &now);

class ReminderScheduler {
public:
    explicit ReminderScheduler(Database &db, int snoozeMinutes = 15) : m_db(db), m_snoozeMinutes(snoozeMinutes) {}

    std::vector<Reminder> dueReminders(qint64 profileId, const QDateTime &now);
    // Prompts each due reminder and applies the choice. Returns how many were processed.
    int processDue(qint64 profileId, const QDateTime &now,
                   const std::function<ReminderChoice(const Reminder &)> &prompt);

private:
    void logMedicationIfNamed(qint64 profileId, const Reminder &reminder, const QDateTime &when);

    Database &m_db;
    int m_snoozeMinutes;
};

} // namespace hv
