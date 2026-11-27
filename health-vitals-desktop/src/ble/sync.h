// Health & Vitals: one Bluetooth meter sync, as an asynchronous state machine
// on the Qt event loop (no threads; BlueZ calls are asynchronous D-Bus calls).
#pragma once

#include "core/reading.h"

#include <QDBusMessage>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <functional>

namespace hv::ble {

class Bluez;

struct SyncRequest {
    QString mac;
    qint64 profileId = 0;
    qint64 deviceId = 0;
    QString deviceName;
    QString deviceModel;
    QString deviceCategory = QStringLiteral("Blood Pressure Monitor");
    bool quiet = false;  // automatic background pass: no pairing, no error dialogs
    int listenSliceMs = 100;
};

struct SyncOutcome {
    std::vector<Reading> readings;
    QString error;
};

// Readings built from decoded packets (exposed for tests).
Reading readingFromBloodPressure(const struct BloodPressureMeasurement &m, const SyncRequest &req);
Reading readingFromGlucose(const struct GlucoseMeasurement &m, const SyncRequest &req);

class SyncSession : public QObject {
    Q_OBJECT
public:
    SyncSession(Bluez &bluez, SyncRequest request, QObject *parent = nullptr);
    const SyncRequest &request() const { return m_req; }
    void start();
    void cancel();
    bool isCancelled() const { return m_cancelled; }

signals:
    void status(const QString &message);
    void readingReceived(const hv::Reading &reading);
    void finished(const hv::ble::SyncOutcome &outcome);

private:
    void awaitAdvertisement();
    void connectDevice();
    void waitForServices();
    void subscribe();
    void listen();
    void cleanup();
    void fail(const QString &message);
    void finish();
    void callAsync(const QString &path, const QString &interface, const QString &method, const QVariantList &args,
                   int timeoutMs, std::function<void(const QDBusMessage &)> done);
    void onValue(const QString &path, const QByteArray &value);
    QString formatError() const;

    Bluez &m_bluez;
    SyncRequest m_req;
    bool m_glucose = false;
    bool m_contour = false;
    bool m_omron = false;
    bool m_cancelled = false;
    bool m_done = false;
    QString m_devicePath;
    QString m_transferError;
    QStringList m_notified;
    QStringList m_bpPaths;
    QString m_glucosePath;
    std::vector<Reading> m_readings;
    QTimer m_timeout;
    QTimer m_tick;
    int m_ticks = 0;
    int m_idleTicks = 0;
    size_t m_lastCount = 0;
    QMetaObject::Connection m_seenConnection;
    QMetaObject::Connection m_propsConnection;
};

} // namespace hv::ble

Q_DECLARE_METATYPE(hv::ble::SyncOutcome)
