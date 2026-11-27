#include "database.h"

#include "paths.h"
#include "vitals.h"

#include <QAtomicInt>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <tuple>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStringConverter>
#include <QTextStream>

namespace hv {

namespace {

QAtomicInt g_connectionCounter;

QVariant optionalValue(const std::optional<double> &value)
{
    return value ? QVariant(*value) : QVariant(QMetaType(QMetaType::Double));
}

QVariant optionalBool(const std::optional<bool> &value)
{
    return value ? QVariant(*value ? 1 : 0) : QVariant(QMetaType(QMetaType::Int));
}

std::optional<double> toOptional(const QVariant &value)
{
    if (value.isNull())
        return std::nullopt;
    return value.toDouble();
}

QString csvField(const QString &text)
{
    if (text.contains(u',') || text.contains(u'"') || text.contains(u'\n')) {
        QString quoted = text;
        quoted.replace(u'"', QStringLiteral("\"\""));
        return u'"' + quoted + u'"';
    }
    return text;
}

QString optionalNumber(const std::optional<double> &value)
{
    return value ? QString::number(*value) : QString();
}

// Location / sample-type words the Python BLE code stored in the glucose tag.
const QStringList kMeterTagWords = {
    "Finger", "Alternate Site (AST)", "Earlobe", "Control Solution", "Location Not Available",
    "Capillary Whole Blood", "Capillary Plasma", "Venous Whole Blood", "Venous Plasma", "Arterial Whole Blood",
    "Arterial Plasma", "Undetermined Whole Blood", "Undetermined Plasma", "Interstitial Fluid (ISF)",
};

bool isMeterMetadataTag(const QString &tag)
{
    const QStringList parts = tag.split(QStringLiteral(" / "));
    if (parts.isEmpty() || tag.trimmed().isEmpty())
        return false;
    for (const QString &part : parts) {
        if (!kMeterTagWords.contains(part.trimmed()))
            return false;
    }
    return true;
}

} // namespace

QString Database::defaultPath()
{
    return paths::dataDir() + QStringLiteral("/health_vitals.db");
}

Database::Database(const QString &path)
{
    if (path.isEmpty()) {
        paths::migrateLegacyFiles();
        m_path = defaultPath();
    } else {
        m_path = path;
    }
    if (m_path != u":memory:")
        QDir().mkpath(QFileInfo(m_path).absolutePath());

    m_connectionName = QStringLiteral("health-vitals-%1").arg(g_connectionCounter.fetchAndAddRelaxed(1));
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    db.setDatabaseName(m_path);
    if (!db.open()) {
        m_lastError = db.lastError().text();
        return;
    }
    QSqlQuery pragma(db);
    pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    initSchema();
    migrateGlucoseMeterTags();
}

Database::~Database()
{
    {
        QSqlDatabase db = QSqlDatabase::database(m_connectionName, false);
        if (db.isOpen())
            db.close();
    }
    QSqlDatabase::removeDatabase(m_connectionName);
}

bool Database::isOpen() const
{
    return QSqlDatabase::database(m_connectionName, false).isOpen();
}

bool Database::exec(QSqlQuery &query)
{
    if (query.exec())
        return true;
    m_lastError = query.lastError().text();
    qWarning("Health & Vitals database error: %s", qPrintable(m_lastError));
    return false;
}

void Database::initSchema()
{
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    const QStringList statements = {
        QStringLiteral(R"(CREATE TABLE IF NOT EXISTS profiles (
            id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL,
            gender TEXT DEFAULT 'Not specified', birth_date TEXT,
            height_cm REAL DEFAULT 175.0, weight_target_kg REAL DEFAULT 70.0,
            created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP))"),
        QStringLiteral(R"(CREATE TABLE IF NOT EXISTS readings (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            profile_id INTEGER NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,
            timestamp TIMESTAMP NOT NULL, reading_type TEXT NOT NULL,
            val1 REAL NOT NULL, val2 REAL, val3 REAL, unit TEXT NOT NULL,
            tag TEXT DEFAULT '', note TEXT DEFAULT '', device_source TEXT DEFAULT 'Manual',
            map_value REAL, irregular_pulse INTEGER,
            created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP))"),
        QStringLiteral(R"(CREATE TABLE IF NOT EXISTS devices (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            profile_id INTEGER NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,
            name TEXT NOT NULL, model TEXT DEFAULT '', mac_address TEXT DEFAULT '',
            category TEXT DEFAULT 'Generic Medical Device', connection_type TEXT DEFAULT 'Bluetooth LE',
            serial_number TEXT DEFAULT '', hardware_details TEXT DEFAULT '',
            paired_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP, last_synced TIMESTAMP))"),
        QStringLiteral(R"(CREATE TABLE IF NOT EXISTS medications (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            profile_id INTEGER NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,
            name TEXT NOT NULL, dose TEXT DEFAULT '', category TEXT DEFAULT 'Other',
            note TEXT DEFAULT '', active INTEGER DEFAULT 1,
            created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP))"),
        QStringLiteral(R"(CREATE TABLE IF NOT EXISTS medication_doses (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            medication_id INTEGER NOT NULL REFERENCES medications(id) ON DELETE CASCADE,
            profile_id INTEGER NOT NULL, taken_at TIMESTAMP NOT NULL, note TEXT DEFAULT ''))"),
        QStringLiteral(R"(CREATE TABLE IF NOT EXISTS reminders (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            profile_id INTEGER NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,
            title TEXT NOT NULL, kind TEXT NOT NULL, subject TEXT DEFAULT '',
            time_hhmm TEXT NOT NULL, enabled INTEGER DEFAULT 1,
            last_done TEXT DEFAULT '', last_prompted TEXT DEFAULT '', snooze_until TEXT DEFAULT ''))"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS app_settings (key TEXT PRIMARY KEY, value TEXT NOT NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_readings_profile_type ON readings(profile_id, reading_type)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_readings_time ON readings(timestamp)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_devices_profile ON devices(profile_id)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_medications_profile ON medications(profile_id)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_doses_profile ON medication_doses(profile_id, taken_at)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_reminders_profile ON reminders(profile_id)"),
    };
    for (const QString &sql : statements) {
        QSqlQuery query(db);
        query.prepare(sql);
        exec(query);
    }

    auto columns = [&db](const QString &table) {
        QStringList names;
        QSqlQuery info(db);
        info.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table));
        while (info.next())
            names << info.value(1).toString();
        return names;
    };
    const QStringList readingCols = columns(QStringLiteral("readings"));
    QSqlQuery alter(db);
    if (!readingCols.contains(u"map_value"))
        alter.exec(QStringLiteral("ALTER TABLE readings ADD COLUMN map_value REAL"));
    if (!readingCols.contains(u"irregular_pulse"))
        alter.exec(QStringLiteral("ALTER TABLE readings ADD COLUMN irregular_pulse INTEGER"));
    const QStringList deviceCols = columns(QStringLiteral("devices"));
    if (!deviceCols.contains(u"serial_number"))
        alter.exec(QStringLiteral("ALTER TABLE devices ADD COLUMN serial_number TEXT DEFAULT ''"));
    if (!deviceCols.contains(u"hardware_details"))
        alter.exec(QStringLiteral("ALTER TABLE devices ADD COLUMN hardware_details TEXT DEFAULT ''"));

    QSqlQuery count(db);
    count.exec(QStringLiteral("SELECT COUNT(*) FROM profiles"));
    if (count.next() && count.value(0).toInt() == 0) {
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral("INSERT INTO profiles (name, gender, birth_date, height_cm) VALUES (?, ?, ?, ?)"));
        insert.addBindValue(QStringLiteral("Primary User"));
        insert.addBindValue(QStringLiteral("Not specified"));
        insert.addBindValue(QString());
        insert.addBindValue(175.0);
        exec(insert);
    }
}

void Database::migrateGlucoseMeterTags()
{
    // P6: the old BLE code put the meter's sample location and type into the
    // tag, which hid the missing meal context. Move that text into the note.
    if (setting(QStringLiteral("migration.glucose_meter_tags")) == u"done")
        return;
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    db.transaction();
    QSqlQuery select(db);
    select.exec(QStringLiteral("SELECT id, tag, note FROM readings WHERE reading_type = 'glucose' AND tag != ''"));
    std::vector<std::tuple<qint64, QString, QString>> updates;
    while (select.next()) {
        const QString tag = select.value(1).toString();
        if (!isMeterMetadataTag(tag))
            continue;
        const QString meterInfo = QStringList(tag.split(QStringLiteral(" / "))).join(QStringLiteral(" · "));
        const QString note = select.value(2).toString();
        updates.emplace_back(select.value(0).toLongLong(), QString(),
                             note.isEmpty() ? meterInfo : meterInfo + QStringLiteral(" · ") + note);
    }
    for (const auto &[id, tag, note] : updates) {
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE readings SET tag = ?, note = ? WHERE id = ?"));
        update.addBindValue(tag);
        update.addBindValue(note);
        update.addBindValue(id);
        exec(update);
    }
    db.commit();
    setSetting(QStringLiteral("migration.glucose_meter_tags"), QStringLiteral("done"));
}

std::vector<Profile> Database::listProfiles()
{
    std::vector<Profile> profiles;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "SELECT id, name, gender, birth_date, height_cm, weight_target_kg FROM profiles ORDER BY id"));
    if (!exec(query))
        return profiles;
    while (query.next()) {
        profiles.push_back({query.value(0).toLongLong(), query.value(1).toString(), query.value(2).toString(),
                            query.value(3).toString(), query.value(4).toDouble(), query.value(5).toDouble()});
    }
    return profiles;
}

std::optional<Profile> Database::profile(qint64 id)
{
    for (const Profile &p : listProfiles()) {
        if (p.id == id)
            return p;
    }
    return std::nullopt;
}

qint64 Database::addProfile(const QString &name, const QString &gender, const QString &birthDate, double heightCm)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("INSERT INTO profiles (name, gender, birth_date, height_cm) VALUES (?, ?, ?, ?)"));
    query.addBindValue(name.trimmed());
    query.addBindValue(gender);
    query.addBindValue(birthDate);
    query.addBindValue(heightCm);
    return exec(query) ? query.lastInsertId().toLongLong() : 0;
}

Reading Database::rowToReading(const QSqlQuery &query) const
{
    const QSqlRecord rec = query.record();
    auto value = [&](const char *name) { return query.value(rec.indexOf(QLatin1StringView(name))); };
    Reading r;
    r.id = value("id").toLongLong();
    r.profileId = value("profile_id").toLongLong();
    r.timestamp = fromStoredTimestamp(value("timestamp").toString());
    r.type = value("reading_type").toString();
    r.val1 = value("val1").toDouble();
    r.val2 = toOptional(value("val2"));
    r.val3 = toOptional(value("val3"));
    r.unit = value("unit").toString();
    r.tag = value("tag").toString();
    r.note = value("note").toString();
    r.deviceSource = value("device_source").toString();
    if (r.deviceSource.isEmpty())
        r.deviceSource = QStringLiteral("Manual");
    r.mapValue = toOptional(value("map_value"));
    const QVariant irregular = value("irregular_pulse");
    if (!irregular.isNull())
        r.irregularPulse = irregular.toInt() != 0;
    return r;
}

bool Database::hasReading(qint64 profileId, const QString &type, const QDateTime &timestamp)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("SELECT 1 FROM readings WHERE profile_id = ? AND reading_type = ? AND timestamp = ?"));
    query.addBindValue(profileId);
    query.addBindValue(type);
    query.addBindValue(toStoredTimestamp(timestamp));
    return exec(query) && query.next();
}

qint64 Database::addReading(const Reading &reading)
{
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    const QString stamp = toStoredTimestamp(reading.timestamp);
    QSqlQuery existing(db);
    existing.prepare(
        QStringLiteral("SELECT id FROM readings WHERE profile_id = ? AND reading_type = ? AND timestamp = ?"));
    existing.addBindValue(reading.profileId);
    existing.addBindValue(reading.type);
    existing.addBindValue(stamp);
    if (exec(existing) && existing.next())
        return existing.value(0).toLongLong();

    QSqlQuery insert(db);
    insert.prepare(QStringLiteral(
        "INSERT INTO readings (profile_id, timestamp, reading_type, val1, val2, val3, unit, tag, note, "
        "device_source, map_value, irregular_pulse) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    insert.addBindValue(reading.profileId);
    insert.addBindValue(stamp);
    insert.addBindValue(reading.type);
    insert.addBindValue(reading.val1);
    insert.addBindValue(optionalValue(reading.val2));
    insert.addBindValue(optionalValue(reading.val3));
    insert.addBindValue(reading.unit);
    insert.addBindValue(reading.tag);
    insert.addBindValue(reading.note);
    insert.addBindValue(reading.deviceSource);
    insert.addBindValue(optionalValue(reading.mapValue));
    insert.addBindValue(optionalBool(reading.irregularPulse));
    return exec(insert) ? insert.lastInsertId().toLongLong() : 0;
}

void Database::deleteReading(qint64 id)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("DELETE FROM readings WHERE id = ?"));
    query.addBindValue(id);
    exec(query);
}

std::optional<Reading> Database::reading(qint64 id)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("SELECT * FROM readings WHERE id = ?"));
    query.addBindValue(id);
    if (exec(query) && query.next())
        return rowToReading(query);
    return std::nullopt;
}

void Database::updateReading(const Reading &reading)
{
    if (!reading.id)
        return;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "UPDATE readings SET val1 = ?, val2 = ?, val3 = ?, unit = ?, tag = ?, note = ?, map_value = ?, "
        "irregular_pulse = ? WHERE id = ? AND profile_id = ?"));
    query.addBindValue(reading.val1);
    query.addBindValue(optionalValue(reading.val2));
    query.addBindValue(optionalValue(reading.val3));
    query.addBindValue(reading.unit);
    query.addBindValue(reading.tag);
    query.addBindValue(reading.note);
    query.addBindValue(optionalValue(reading.mapValue));
    query.addBindValue(optionalBool(reading.irregularPulse));
    query.addBindValue(*reading.id);
    query.addBindValue(reading.profileId);
    exec(query);
}

std::vector<Reading> Database::latestReadings(qint64 profileId)
{
    // Timestamps carry UTC offsets, so order in code rather than by text.
    std::vector<Reading> latest;
    for (const Reading &r : allReadings(profileId, QString(), 100000)) {
        auto it = std::find_if(latest.begin(), latest.end(), [&](const Reading &x) { return x.type == r.type; });
        if (it == latest.end())
            latest.push_back(r);
        else if (r.timestamp > it->timestamp)
            *it = r;
    }
    return latest;
}

std::vector<Reading> Database::readingsByType(qint64 profileId, const QString &type, int limit,
                                              std::optional<int> days)
{
    std::vector<Reading> out;
    const QDateTime cutoff = days ? QDateTime::currentDateTime().addDays(-*days) : QDateTime();
    for (const Reading &r : allReadings(profileId, type, 100000)) {
        if (cutoff.isValid() && r.timestamp < cutoff)
            continue;
        out.push_back(r);
    }
    std::sort(out.begin(), out.end(), [](const Reading &a, const Reading &b) { return a.timestamp < b.timestamp; });
    if (limit > 0 && static_cast<int>(out.size()) > limit)
        out.erase(out.begin(), out.end() - limit);
    return out;
}

std::vector<Reading> Database::readingsBetween(qint64 profileId, const QString &type, const QDateTime &from,
                                               const QDateTime &to)
{
    std::vector<Reading> out;
    for (const Reading &r : allReadings(profileId, type, 100000)) {
        if (r.timestamp >= from && r.timestamp < to)
            out.push_back(r);
    }
    std::sort(out.begin(), out.end(), [](const Reading &a, const Reading &b) { return a.timestamp < b.timestamp; });
    return out;
}

std::vector<Reading> Database::allReadings(qint64 profileId, const QString &type, int limit)
{
    std::vector<Reading> out;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    if (!type.isEmpty() && type != u"all") {
        query.prepare(QStringLiteral("SELECT * FROM readings WHERE profile_id = ? AND reading_type = ?"));
        query.addBindValue(profileId);
        query.addBindValue(type);
    } else {
        query.prepare(QStringLiteral("SELECT * FROM readings WHERE profile_id = ?"));
        query.addBindValue(profileId);
    }
    if (!exec(query))
        return out;
    while (query.next())
        out.push_back(rowToReading(query));
    std::sort(out.begin(), out.end(), [](const Reading &a, const Reading &b) { return a.timestamp > b.timestamp; });
    if (limit > 0 && static_cast<int>(out.size()) > limit)
        out.resize(limit);
    return out;
}

std::vector<Reading> Database::recordSyncedReadings(qint64 profileId, qint64 deviceId,
                                                    const std::vector<Reading> &readings)
{
    std::vector<Reading> fresh;
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    db.transaction();
    for (Reading reading : readings) {
        reading.profileId = profileId;
        if (hasReading(profileId, reading.type, reading.timestamp))
            continue;
        const qint64 id = addReading(reading);
        if (id > 0) {
            reading.id = id;
            fresh.push_back(reading);
        }
    }
    db.commit();
    // P10: always record the sync time, in local time with its offset.
    markDeviceSynced(deviceId);
    return fresh;
}

int Database::exportCsv(qint64 profileId, const QString &path)
{
    const std::vector<Reading> readings = allReadings(profileId, QString(), 100000);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return -1;
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << "Timestamp,Type,Value1,Value2,Value3,Unit,Tag,Status,Device,Notes\n";
    for (const Reading &r : readings) {
        const QStringList row = {r.timestamp.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                 r.type,
                                 QString::number(r.val1),
                                 optionalNumber(r.val2),
                                 optionalNumber(r.val3),
                                 r.unit,
                                 r.tag,
                                 classify(r).label,
                                 r.deviceSource,
                                 r.note};
        QStringList escaped;
        for (const QString &field : row)
            escaped << csvField(field);
        out << escaped.join(u',') << '\n';
    }
    return static_cast<int>(readings.size());
}

int Database::exportJson(qint64 profileId, const QString &path)
{
    const std::vector<Reading> readings = allReadings(profileId, QString(), 100000);
    QJsonArray array;
    for (const Reading &r : readings) {
        QJsonObject o;
        o[QStringLiteral("timestamp")] = toStoredTimestamp(r.timestamp);
        o[QStringLiteral("reading_type")] = r.type;
        o[QStringLiteral("val1")] = r.val1;
        o[QStringLiteral("val2")] = r.val2 ? QJsonValue(*r.val2) : QJsonValue();
        o[QStringLiteral("val3")] = r.val3 ? QJsonValue(*r.val3) : QJsonValue();
        o[QStringLiteral("unit")] = r.unit;
        o[QStringLiteral("tag")] = r.tag;
        o[QStringLiteral("device_source")] = r.deviceSource;
        o[QStringLiteral("note")] = r.note;
        array.append(o);
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return -1;
    file.write(QJsonDocument(array).toJson(QJsonDocument::Indented));
    return static_cast<int>(readings.size());
}

namespace {

Device rowToDevice(const QSqlQuery &query)
{
    const QSqlRecord rec = query.record();
    auto value = [&](const char *name) { return query.value(rec.indexOf(QLatin1StringView(name))); };
    Device d;
    d.id = value("id").toLongLong();
    d.profileId = value("profile_id").toLongLong();
    d.name = value("name").toString();
    d.model = value("model").toString();
    d.macAddress = value("mac_address").toString();
    d.category = value("category").toString();
    d.connectionType = value("connection_type").toString();
    d.serialNumber = value("serial_number").toString();
    d.hardwareDetails = value("hardware_details").toString();
    d.pairedAt = fromStoredTimestamp(value("paired_at").toString());
    d.lastSynced = fromStoredTimestamp(value("last_synced").toString());
    return d;
}

} // namespace

std::vector<Device> Database::listDevices(qint64 profileId)
{
    std::vector<Device> devices;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("SELECT * FROM devices WHERE profile_id = ? ORDER BY id"));
    query.addBindValue(profileId);
    if (!exec(query))
        return devices;
    while (query.next())
        devices.push_back(rowToDevice(query));
    return devices;
}

std::optional<Device> Database::device(qint64 id)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("SELECT * FROM devices WHERE id = ?"));
    query.addBindValue(id);
    if (exec(query) && query.next())
        return rowToDevice(query);
    return std::nullopt;
}

qint64 Database::addDevice(const Device &device)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "INSERT INTO devices (profile_id, name, model, mac_address, category, connection_type, serial_number, "
        "hardware_details, paired_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(device.profileId);
    query.addBindValue(device.name);
    query.addBindValue(device.model);
    query.addBindValue(device.macAddress.trimmed());
    query.addBindValue(device.category);
    query.addBindValue(device.connectionType.isEmpty() ? QStringLiteral("Bluetooth LE") : device.connectionType);
    query.addBindValue(device.serialNumber.trimmed());
    query.addBindValue(device.hardwareDetails);
    query.addBindValue(toStoredTimestamp(QDateTime::currentDateTime()));
    return exec(query) ? query.lastInsertId().toLongLong() : 0;
}

void Database::updateDevice(const Device &device)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "UPDATE devices SET name = ?, model = ?, mac_address = ?, category = ?, connection_type = ?, "
        "serial_number = ?, hardware_details = ? WHERE id = ?"));
    query.addBindValue(device.name);
    query.addBindValue(device.model);
    query.addBindValue(device.macAddress.trimmed());
    query.addBindValue(device.category);
    query.addBindValue(device.connectionType);
    query.addBindValue(device.serialNumber.trimmed());
    query.addBindValue(device.hardwareDetails);
    query.addBindValue(device.id);
    exec(query);
}

qint64 Database::upsertDevice(const Device &device)
{
    const QString mac = device.macAddress.trimmed();
    const QString serial = device.serialNumber.trimmed();
    for (const Device &existing : listDevices(device.profileId)) {
        const bool macMatch = !mac.isEmpty() && existing.macAddress.trimmed().compare(mac, Qt::CaseInsensitive) == 0;
        const bool serialMatch = !serial.isEmpty() && existing.serialNumber.trimmed() == serial;
        if (macMatch || serialMatch) {
            Device merged = existing;
            merged.name = device.name;
            merged.model = device.model;
            merged.category = device.category;
            merged.connectionType = device.connectionType.isEmpty() ? existing.connectionType : device.connectionType;
            if (!mac.isEmpty())
                merged.macAddress = mac;
            if (!serial.isEmpty())
                merged.serialNumber = serial;
            if (!device.hardwareDetails.isEmpty())
                merged.hardwareDetails = device.hardwareDetails;
            updateDevice(merged);
            return existing.id;
        }
    }
    return addDevice(device);
}

void Database::deleteDevice(qint64 id)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("DELETE FROM devices WHERE id = ?"));
    query.addBindValue(id);
    exec(query);
}

void Database::markDeviceSynced(qint64 id)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("UPDATE devices SET last_synced = ? WHERE id = ?"));
    query.addBindValue(toStoredTimestamp(QDateTime::currentDateTime()));
    query.addBindValue(id);
    exec(query);
}

qint64 Database::addMedication(qint64 profileId, const QString &name, const QString &dose, const QString &category,
                               const QString &note)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(
        QStringLiteral("INSERT INTO medications (profile_id, name, dose, category, note) VALUES (?, ?, ?, ?, ?)"));
    query.addBindValue(profileId);
    query.addBindValue(name.trimmed());
    query.addBindValue(dose.trimmed());
    query.addBindValue(category);
    query.addBindValue(note.trimmed());
    return exec(query) ? query.lastInsertId().toLongLong() : 0;
}

std::vector<Medication> Database::listMedications(qint64 profileId)
{
    std::vector<Medication> meds;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "SELECT id, name, dose, category, note FROM medications WHERE profile_id = ? AND active = 1 "
        "ORDER BY name COLLATE NOCASE"));
    query.addBindValue(profileId);
    if (!exec(query))
        return meds;
    while (query.next()) {
        meds.push_back({query.value(0).toLongLong(), query.value(1).toString(), query.value(2).toString(),
                        query.value(3).toString(), query.value(4).toString()});
    }
    return meds;
}

void Database::deleteMedication(qint64 id)
{
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    QSqlQuery doses(db);
    doses.prepare(QStringLiteral("DELETE FROM medication_doses WHERE medication_id = ?"));
    doses.addBindValue(id);
    exec(doses);
    QSqlQuery med(db);
    med.prepare(QStringLiteral("DELETE FROM medications WHERE id = ?"));
    med.addBindValue(id);
    exec(med);
}

qint64 Database::logMedicationDose(qint64 medicationId, qint64 profileId, const QDateTime &takenAt,
                                   const QString &note)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "INSERT INTO medication_doses (medication_id, profile_id, taken_at, note) VALUES (?, ?, ?, ?)"));
    query.addBindValue(medicationId);
    query.addBindValue(profileId);
    query.addBindValue(toStoredTimestamp(takenAt));
    query.addBindValue(note);
    return exec(query) ? query.lastInsertId().toLongLong() : 0;
}

std::vector<MedicationDose> Database::listMedicationDoses(qint64 profileId, int limit)
{
    std::vector<MedicationDose> doses;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "SELECT d.id, d.medication_id, d.taken_at, m.name, m.dose FROM medication_doses d "
        "LEFT JOIN medications m ON m.id = d.medication_id WHERE d.profile_id = ?"));
    query.addBindValue(profileId);
    if (!exec(query))
        return doses;
    while (query.next()) {
        doses.push_back({query.value(0).toLongLong(), query.value(1).toLongLong(),
                         fromStoredTimestamp(query.value(2).toString()), query.value(3).toString(),
                         query.value(4).toString()});
    }
    std::sort(doses.begin(), doses.end(),
              [](const MedicationDose &a, const MedicationDose &b) { return a.takenAt > b.takenAt; });
    if (static_cast<int>(doses.size()) > limit)
        doses.resize(limit);
    return doses;
}

qint64 Database::addReminder(qint64 profileId, const QString &title, const QString &kind, const QString &subject,
                             const QString &timeHhmm, bool enabled)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "INSERT INTO reminders (profile_id, title, kind, subject, time_hhmm, enabled) VALUES (?, ?, ?, ?, ?, ?)"));
    query.addBindValue(profileId);
    query.addBindValue(title.trimmed());
    query.addBindValue(kind);
    query.addBindValue(subject.trimmed());
    query.addBindValue(timeHhmm);
    query.addBindValue(enabled ? 1 : 0);
    return exec(query) ? query.lastInsertId().toLongLong() : 0;
}

std::vector<Reminder> Database::listReminders(qint64 profileId)
{
    std::vector<Reminder> reminders;
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "SELECT id, profile_id, title, kind, subject, time_hhmm, enabled, last_done, last_prompted, snooze_until "
        "FROM reminders WHERE profile_id = ? ORDER BY time_hhmm, id"));
    query.addBindValue(profileId);
    if (!exec(query))
        return reminders;
    while (query.next()) {
        Reminder r;
        r.id = query.value(0).toLongLong();
        r.profileId = query.value(1).toLongLong();
        r.title = query.value(2).toString();
        r.kind = query.value(3).toString();
        r.subject = query.value(4).toString();
        r.timeHhmm = query.value(5).toString();
        r.enabled = query.value(6).toInt() != 0;
        r.lastDone = query.value(7).toString();
        r.lastPrompted = query.value(8).toString();
        r.snoozeUntil = query.value(9).toString();
        reminders.push_back(r);
    }
    return reminders;
}

void Database::deleteReminder(qint64 id)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("DELETE FROM reminders WHERE id = ?"));
    query.addBindValue(id);
    exec(query);
}

void Database::setReminderEnabled(qint64 id, bool enabled)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("UPDATE reminders SET enabled = ? WHERE id = ?"));
    query.addBindValue(enabled ? 1 : 0);
    query.addBindValue(id);
    exec(query);
}

void Database::completeReminder(qint64 id, const QString &day)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("UPDATE reminders SET last_done = ?, snooze_until = '' WHERE id = ?"));
    query.addBindValue(day);
    query.addBindValue(id);
    exec(query);
}

void Database::snoozeReminder(qint64 id, const QDateTime &until)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("UPDATE reminders SET snooze_until = ? WHERE id = ?"));
    query.addBindValue(toStoredTimestamp(until));
    query.addBindValue(id);
    exec(query);
}

void Database::markReminderPrompted(qint64 id, const QDateTime &when)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("UPDATE reminders SET last_prompted = ? WHERE id = ?"));
    query.addBindValue(toStoredTimestamp(when));
    query.addBindValue(id);
    exec(query);
}

QString Database::setting(const QString &key, const QString &fallback)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral("SELECT value FROM app_settings WHERE key = ?"));
    query.addBindValue(key);
    if (exec(query) && query.next())
        return query.value(0).toString();
    return fallback;
}

void Database::setSetting(const QString &key, const QString &value)
{
    QSqlQuery query(QSqlDatabase::database(m_connectionName));
    query.prepare(QStringLiteral(
        "INSERT INTO app_settings (key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value"));
    query.addBindValue(key);
    query.addBindValue(value);
    exec(query);
}

} // namespace hv
