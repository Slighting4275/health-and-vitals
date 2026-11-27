// Health & Vitals: SQLite storage. Same schema as the Python client, so one
// database file works with both while the C++ client replaces it.
#pragma once

#include "reading.h"

#include <QDateTime>
#include <QSqlDatabase>
#include <QString>
#include <QVariantMap>
#include <optional>
#include <vector>

namespace hv {

struct Profile {
    qint64 id = 0;
    QString name;
    QString gender;
    QString birthDate;
    double heightCm = 175.0;
    double weightTargetKg = 70.0;
};

struct Device {
    qint64 id = 0;
    qint64 profileId = 0;
    QString name;
    QString model;
    QString macAddress;
    QString category;
    QString connectionType;
    QString serialNumber;
    QString hardwareDetails;
    QDateTime pairedAt;
    QDateTime lastSynced;
};

struct Medication {
    qint64 id = 0;
    QString name;
    QString dose;
    QString category;
    QString note;
};

struct MedicationDose {
    qint64 id = 0;
    qint64 medicationId = 0;
    QDateTime takenAt;
    QString medicationName;
    QString medicationDose;
};

struct Reminder {
    qint64 id = 0;
    qint64 profileId = 0;
    QString title;
    QString kind;  // measurement | medication
    QString subject;
    QString timeHhmm;
    bool enabled = true;
    QString lastDone;
    QString lastPrompted;
    QString snoozeUntil;
};

class Database {
public:
    // Opens (and creates) the database. An empty path opens the default
    // location, migrating the old health-vitals file by copying it once.
    explicit Database(const QString &path = QString());
    ~Database();
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    bool isOpen() const;
    QString path() const { return m_path; }
    QString lastError() const { return m_lastError; }

    std::vector<Profile> listProfiles();
    std::optional<Profile> profile(qint64 id);
    qint64 addProfile(const QString &name, const QString &gender, const QString &birthDate, double heightCm);

    qint64 addReading(const Reading &reading);  // returns the existing id for a duplicate timestamp
    bool hasReading(qint64 profileId, const QString &type, const QDateTime &timestamp);
    void deleteReading(qint64 id);
    std::optional<Reading> reading(qint64 id);
    void updateReading(const Reading &reading);
    std::vector<Reading> latestReadings(qint64 profileId);  // newest per type
    std::vector<Reading> readingsByType(qint64 profileId, const QString &type, int limit,
                                        std::optional<int> days);
    std::vector<Reading> readingsBetween(qint64 profileId, const QString &type, const QDateTime &from,
                                         const QDateTime &to);
    std::vector<Reading> allReadings(qint64 profileId, const QString &type = QString(), int limit = 300);
    std::vector<Reading> recordSyncedReadings(qint64 profileId, qint64 deviceId, const std::vector<Reading> &readings);

    int exportCsv(qint64 profileId, const QString &path);
    int exportJson(qint64 profileId, const QString &path);

    std::vector<Device> listDevices(qint64 profileId);
    std::optional<Device> device(qint64 id);
    qint64 addDevice(const Device &device);
    void updateDevice(const Device &device);
    qint64 upsertDevice(const Device &device);  // matched by MAC or serial number
    void deleteDevice(qint64 id);
    void markDeviceSynced(qint64 id);

    qint64 addMedication(qint64 profileId, const QString &name, const QString &dose, const QString &category,
                         const QString &note);
    std::vector<Medication> listMedications(qint64 profileId);
    void deleteMedication(qint64 id);
    qint64 logMedicationDose(qint64 medicationId, qint64 profileId, const QDateTime &takenAt,
                             const QString &note = QString());
    std::vector<MedicationDose> listMedicationDoses(qint64 profileId, int limit = 50);

    qint64 addReminder(qint64 profileId, const QString &title, const QString &kind, const QString &subject,
                       const QString &timeHhmm, bool enabled = true);
    std::vector<Reminder> listReminders(qint64 profileId);
    void deleteReminder(qint64 id);
    void setReminderEnabled(qint64 id, bool enabled);
    void completeReminder(qint64 id, const QString &day);
    void snoozeReminder(qint64 id, const QDateTime &until);
    void markReminderPrompted(qint64 id, const QDateTime &when);

    // Settings persisted beside the data (hidden vitals, last logged type, theme).
    QString setting(const QString &key, const QString &fallback = QString());
    void setSetting(const QString &key, const QString &value);

    static QString defaultPath();

private:
    void initSchema();
    void migrateGlucoseMeterTags();
    Reading rowToReading(const class QSqlQuery &query) const;
    bool exec(class QSqlQuery &query);

    QString m_path;
    QString m_connectionName;
    QString m_lastError;
};

} // namespace hv
