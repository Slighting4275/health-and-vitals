// Health & Vitals: data and configuration locations, and the one-time copy
// from the old health-vitals locations. The old files are never deleted.
#pragma once

#include <QString>

namespace hv::paths {

QString dataDir();    // ~/.local/share/health-vitals
QString configDir();  // ~/.config/health-vitals
QString legacyDataFile();
QString legacyConfigDir();

// Copies legacy files that do not exist yet at the new location.
// Returns a short description of what was copied, or an empty string.
QString migrateLegacyFiles();

} // namespace hv::paths
