#include "devices.h"

#include <QRegularExpression>
#include <initializer_list>

namespace hv::ble {

namespace {

bool containsAny(const QString &haystack, std::initializer_list<const char *> needles)
{
    for (const char *n : needles) {
        if (haystack.contains(QLatin1StringView(n)))
            return true;
    }
    return false;
}

} // namespace

const std::vector<CatalogEntry> &catalog()
{
    static const std::vector<CatalogEntry> entries = [] {
        std::vector<CatalogEntry> e = {
            {"Omron", "Omron 7 Series Wireless (BP7350)", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"Omron", "Omron 10 Series Wireless (BP7450)", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"Omron", "Omron 5 Series Wireless (BP7250)", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"Omron", "Omron Complete (BP + ECG)", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"Omron", "Omron M7 Intelli IT (HEM-7361T)", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"Omron", "Omron Evolv Wireless", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"A&D Medical", "A&D UA-651BLE", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"A&D Medical", "A&D UC-352BLE", "Smart Weight Scale", "kg", {}, {}, {}},
            {"Beurer", "Beurer BM 85 Bluetooth", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"Beurer", "Beurer PO 60 Bluetooth", "Pulse Oximeter", "%", {}, {}, {}},
            {"Beurer", "Beurer BF 700 Diagnostic Scale", "Smart Weight Scale", "kg", {}, {}, {}},
            {"Accu-Chek", "Accu-Chek Guide", "Blood Glucose Meter", "mg/dL", {}, {}, {}},
            {"Accu-Chek", "Accu-Chek Instant", "Blood Glucose Meter", "mg/dL", {}, {}, {}},
            {"Ascensia", "Ascensia Contour Next GEN (7383 / 7902H)", "Blood Glucose Meter", "mg/dL", "7383 / 7902H",
             {},
             "Device: Ascensia Contour Next GEN Blood Glucose Meter\n"
             "Model / Catalog Number: 7383 / 7902H\n"
             "Measurement Units: mg/dL (factory locked for US distribution)\n"
             "Wireless Connectivity: Bluetooth Low Energy (FCC ID: VN5-NG)\n"
             "Manufacturer Support: Ascensia Diabetes Care at 1-800-348-8100"},
            {"Contour", "Contour Next ONE", "Blood Glucose Meter", "mg/dL", {}, {}, {}},
            {"FORA", "FORA D40g Cellular/BLE", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"FORA", "FORA IR20 Non-Contact Thermometer", "Thermometer", "°C", {}, {}, {}},
            {"Withings", "Withings BPM Connect", "Blood Pressure Monitor", "mmHg", {}, {}, {}},
            {"Withings", "Withings Body+ Smart Scale", "Smart Weight Scale", "kg", {}, {}, {}},
            {"Generic GATT", "Standard Bluetooth SIG Health Monitor", "Generic Medical Device", "", {}, {}, {}},
        };
        return e;
    }();
    return entries;
}

std::optional<std::pair<QString, QString>> resolveOmronModel(const QString &rawName, const QString &mac)
{
    const QString name = rawName.toLower().trimmed();
    const QString m = mac.toUpper().trimmed();
    using P = std::pair<QString, QString>;
    if (containsAny(name, {"7350", "bp7350", "hem-7342"}))
        return P{"Omron 7 Series (BP7350)", "BP7350"};
    if (containsAny(name, {"7450", "bp7450", "hem-7343"}))
        return P{"Omron 10 Series (BP7450)", "BP7450"};
    if (containsAny(name, {"7250", "bp7250"}))
        return P{"Omron 5 Series (BP7250)", "BP7250"};
    if (containsAny(name, {"7150", "bp7150"}))
        return P{"Omron 3 Series (BP7150)", "BP7150"};
    if (containsAny(name, {"evolv", "bp7000"}))
        return P{"Omron Evolv (BP7000)", "BP7000"};
    if (containsAny(name, {"7361", "hem-7361", "m7 intelli"}))
        return P{"Omron M7 Intelli IT (HEM-7361T)", "HEM-7361T"};
    if (name.contains(u"blesmart") || name.contains(u"ble_smart")) {
        if (rawName.contains(u"00000153"))
            return P{"Omron 7 Series (BP7350)", "BP7350"};
        if (rawName.contains(u"00000154"))
            return P{"Omron 10 Series (BP7450)", "BP7450"};
        if (rawName.contains(u"00000152"))
            return P{"Omron 5 Series (BP7250)", "BP7250"};
        if (rawName.contains(u"00000151"))
            return P{"Omron 3 Series (BP7150)", "BP7150"};
        if (rawName.contains(u"00000124"))
            return P{"Omron Evolv (BP7000)", "BP7000"};
        if (rawName.contains(u"00000129") || rawName.contains(u"00000130"))
            return P{"Omron M7 Intelli IT (HEM-7361T)", "HEM-7361T"};
        const QString suffix = rawName.contains(u'_') ? rawName.section(u'_', -1) : rawName;
        return P{QStringLiteral("Omron Blood Pressure Monitor (%1)").arg(suffix.right(6)), "Omron BLE"};
    }
    if (m.startsWith(u"00:5F:BF") || m.startsWith(u"005FBF"))
        return P{"Omron 7 Series (BP7350)", "BP7350"};
    return std::nullopt;
}

std::optional<std::pair<QString, QString>> resolveContourModel(const QString &rawName)
{
    const QString name = rawName.toLower().trimmed();
    using P = std::pair<QString, QString>;
    if (containsAny(name, {"next gen", "nextgen", "contour_nextgen", "7383", "7902h"}))
        return P{"Ascensia Contour Next GEN", "7383 / 7902H"};
    if (containsAny(name, {"next one", "nextone", "contour_nextone"}))
        return P{"Contour Next ONE", "Contour Next ONE"};
    if (containsAny(name, {"plus one", "plusone"}))
        return P{"Contour Plus ONE", "Contour Plus ONE"};
    if (containsAny(name, {"contour next", "contour_next"}))
        return P{"Ascensia Contour Next GEN", "7383 / 7902H"};
    if (name.contains(u"contour"))
        return P{"Ascensia Contour Blood Glucose Meter", "Contour BLE"};
    return std::nullopt;
}

bool isContourMeter(const QString &name, const QString &model)
{
    return (name + u' ' + model).toLower().contains(u"contour");
}

bool isOmronMonitor(const QString &name, const QString &model)
{
    if (resolveOmronModel(name) || resolveOmronModel(model))
        return true;
    const QString blob = (name + u' ' + model).toLower();
    return blob.contains(u"omron") || blob.contains(u"blesmart");
}

bool isGlucoseDevice(const QString &category, const QString &name)
{
    return category == u"Blood Glucose Meter" ||
           containsAny(name.toLower(), {"contour", "glu", "glucose", "accu", "onetouch"});
}

QString inferDeviceKind(const QString &name)
{
    if (resolveOmronModel(name))
        return QStringLiteral("Blood Pressure Monitor");
    if (resolveContourModel(name))
        return QStringLiteral("Blood Glucose Meter");
    const QString n = name.toLower();
    if (containsAny(n, {"oxy", "spo2", "oximeter", "po60", "pulse oximeter"}))
        return QStringLiteral("Pulse Oximeter");
    if (containsAny(n, {"temp", "thermo", "fora"}))
        return QStringLiteral("Thermometer");
    if (containsAny(n, {"bp", "blood", "pressure", "omron", "ua-", "hem-", "bpm", "blesmart", "7350"}))
        return QStringLiteral("Blood Pressure Monitor");
    if (containsAny(n, {"glu", "accu", "contour", "onetouch", "freestyle", "blood sugar"}))
        return QStringLiteral("Blood Glucose Meter");
    if (containsAny(n, {"scale", "weight", "uc-", "body", "composition", "smart scale"}))
        return QStringLiteral("Smart Weight Scale");
    if (containsAny(n, {"band", "watch", "fit", "tracker", "mi ", "polar", "garmin"}))
        return QStringLiteral("Fitness & Heart Tracker");
    return QStringLiteral("Generic Bluetooth Device");
}

bool autoSyncEligible(const QString &mac, const QString &name, const QString &model)
{
    if (mac.trimmed().isEmpty())
        return false;
    return isContourMeter(name, model) || isOmronMonitor(name, model);
}

std::optional<CatalogEntry> knownHardwareFor(const QString &name, const QString &model)
{
    const QString blob = (name + u' ' + model).toLower();
    for (const CatalogEntry &e : catalog()) {
        if (e.hardwareDetails.isEmpty())
            continue;
        const QStringList markers = {e.catalogNumber, e.serialNumber, QStringLiteral("contour next gen"),
                                     QStringLiteral("nextgen"), QStringLiteral("7383"), QStringLiteral("7902h")};
        for (const QString &marker : markers) {
            if (!marker.isEmpty() && blob.contains(marker.toLower())) {
                CatalogEntry out = e;
                out.model = e.catalogNumber.isEmpty() ? e.model : e.catalogNumber;
                return out;
            }
        }
    }
    return std::nullopt;
}

bool isValidMac(const QString &mac)
{
    static const QRegularExpression re(QStringLiteral("^([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}$"));
    return re.match(mac.trimmed()).hasMatch();
}

} // namespace hv::ble
