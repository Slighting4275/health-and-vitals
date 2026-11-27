// Health & Vitals: Bluetooth SIG GATT codecs for blood pressure and glucose meters.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <optional>

namespace hv::ble {

inline constexpr const char *kBpMeasurementUuid = "00002a35-0000-1000-8000-00805f9b34fb";
inline constexpr const char *kCurrentTimeUuid = "00002a2b-0000-1000-8000-00805f9b34fb";
inline constexpr const char *kOmronRecordUuid = "c195da8a-0e23-4582-acd8-d446c77c45de";
inline constexpr const char *kGlucoseServiceUuid = "00001808-0000-1000-8000-00805f9b34fb";
inline constexpr const char *kGlucoseMeasurementUuid = "00002a18-0000-1000-8000-00805f9b34fb";
inline constexpr const char *kGlucoseContextUuid = "00002a34-0000-1000-8000-00805f9b34fb";
inline constexpr const char *kGlucoseRacpUuid = "00002a52-0000-1000-8000-00805f9b34fb";

// Record Access Control Point: report all stored records.
QByteArray racpReportAll();

// IEEE 11073 16-bit SFLOAT. Reserved values (NaN, NRes, +/-INF) return nullopt.
std::optional<double> sfloatToDouble(quint16 raw);

// Current Time characteristic in local time; Monday is 1, Sunday is 7.
QByteArray currentTimePayload(const QDateTime &moment);

struct BloodPressureMeasurement {
    double systolic = 0;
    double diastolic = 0;
    double meanArterial = 0;
    QDateTime timestamp;
    std::optional<double> pulse;
    std::optional<int> userId;
    QString unit;
    std::optional<bool> irregularPulse;
};

struct GlucoseMeasurement {
    int sequenceNumber = 0;
    double mgDl = 0;
    QDateTime timestamp;
    QString sampleType;
    QString sampleLocation;
};

// Both return nullopt for short or malformed packets. `now` is used when the
// packet carries no valid timestamp.
std::optional<BloodPressureMeasurement> parseBloodPressure(const QByteArray &data, const QDateTime &now);
std::optional<GlucoseMeasurement> parseGlucose(const QByteArray &data, const QDateTime &now);

} // namespace hv::ble
