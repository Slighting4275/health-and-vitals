// Health & Vitals: data and configuration locations (XDG base directories).
#pragma once

#include <QString>

namespace hv::paths {

QString dataDir();    // ~/.local/share/health-vitals
QString configDir();  // ~/.config/health-vitals

} // namespace hv::paths
