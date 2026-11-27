// Health & Vitals: Bluetooth meter identity and the supported-device catalog.
#pragma once

#include <QString>
#include <optional>
#include <utility>
#include <vector>

namespace hv::ble {

struct CatalogEntry {
    QString brand;
    QString model;
    QString category;
    QString unit;
    QString catalogNumber;
    QString serialNumber;
    QString hardwareDetails;
};

const std::vector<CatalogEntry> &catalog();

// (friendly name, model code)
std::optional<std::pair<QString, QString>> resolveOmronModel(const QString &rawName, const QString &mac = QString());
std::optional<std::pair<QString, QString>> resolveContourModel(const QString &rawName);
bool isContourMeter(const QString &name, const QString &model = QString());
bool isOmronMonitor(const QString &name, const QString &model = QString());
bool isGlucoseDevice(const QString &category, const QString &name);
QString inferDeviceKind(const QString &name);
// Meters this app pulls automatically while they advertise.
bool autoSyncEligible(const QString &mac, const QString &name, const QString &model);
std::optional<CatalogEntry> knownHardwareFor(const QString &name, const QString &model);
bool isValidMac(const QString &mac);

} // namespace hv::ble
