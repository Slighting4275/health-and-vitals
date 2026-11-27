#include "paths.h"

#include <QDir>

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

} // namespace hv::paths
