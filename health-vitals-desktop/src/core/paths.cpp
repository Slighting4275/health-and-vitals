#include "paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace hv::paths {

namespace {

QString home()
{
    return QDir::homePath();
}

QString xdg(const char *variable, const QString &fallback)
{
    const QByteArray value = qgetenv(variable);
    if (!value.isEmpty() && QDir::isAbsolutePath(QString::fromLocal8Bit(value)))
        return QString::fromLocal8Bit(value);
    return fallback;
}

} // namespace

QString dataDir()
{
    return xdg("XDG_DATA_HOME", home() + QStringLiteral("/.local/share")) + QStringLiteral("/health-vitals");
}

QString configDir()
{
    return xdg("XDG_CONFIG_HOME", home() + QStringLiteral("/.config")) + QStringLiteral("/health-vitals");
}

QString legacyDataFile()
{
    return home() + QStringLiteral("/.local/share/health-vitals/health_vitals.db");
}

QString legacyConfigDir()
{
    return home() + QStringLiteral("/.config/health-vitals");
}

QString migrateLegacyFiles()
{
    QStringList copied;
    QDir().mkpath(dataDir());
    QDir().mkpath(configDir());

    const QString newDb = dataDir() + QStringLiteral("/health_vitals.db");
    const QFileInfo oldDb(legacyDataFile());
    if (!QFileInfo::exists(newDb) && oldDb.isFile() && oldDb.size() > 0) {
        if (QFile::copy(oldDb.absoluteFilePath(), newDb)) {
            QFile::setPermissions(newDb, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            copied << QStringLiteral("health database");
        }
    }

    const QString newGoogle = configDir() + QStringLiteral("/google_health.json");
    const QString oldGoogle = legacyConfigDir() + QStringLiteral("/google_health.json");
    if (!QFileInfo::exists(newGoogle) && QFileInfo(oldGoogle).isFile()) {
        if (QFile::copy(oldGoogle, newGoogle)) {
            QFile::setPermissions(newGoogle, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            copied << QStringLiteral("Google Health settings");
        }
    }
    return copied.join(QStringLiteral(", "));
}

} // namespace hv::paths
