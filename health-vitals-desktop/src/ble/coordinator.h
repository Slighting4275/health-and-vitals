// Health & Vitals: Bluetooth discovery, pairing, manual sync and the quiet
// round-robin auto-sync that picks up meters while they advertise.
#pragma once

#include "bluez.h"
#include "core/database.h"
#include "sync.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <deque>

namespace hv::ble {

struct DiscoveredDevice {
    QString mac;
    QString name;
    QString rawName;
    QString model;
    QString kind;
    std::optional<int> rssi;
    bool medical = false;
};

class Coordinator : public QObject {
    Q_OBJECT
public:
    Coordinator(Database &db, QObject *parent = nullptr);
    ~Coordinator() override;

    void setProfile(qint64 profileId) { m_profileId = profileId; }
    bool available() const { return m_bluez.available(); }
    bool isPowered() { return m_bluez.isPowered(); }
    void powerOn();
    bool isBusy() const { return m_session != nullptr || m_scanning; }

    void startScan(int seconds = 10);
    void stopScan();
    qint64 saveDevice(Device device, bool pair);
    void removeDevice(const Device &device);
    void syncDevice(const Device &device, bool quiet = false);
    void runAutoSyncPass();
    void shutdown();

signals:
    void powerChanged(bool powered);
    void deviceDiscovered(const hv::ble::DiscoveredDevice &device);
    void scanFinished();
    void devicesChanged();
    void statusMessage(const QString &message);
    void syncStarted(qint64 deviceId, bool quiet);
    void syncFinished(qint64 deviceId, int newReadings, const QString &error, bool quiet);
    void readingsSaved();

private:
    void onSessionFinished(const SyncOutcome &outcome);
    void nextQueued();

    Database &m_db;
    Bluez m_bluez;
    qint64 m_profileId = 1;
    bool m_scanning = false;
    bool m_shuttingDown = false;
    QTimer m_scanTimer;
    QTimer m_autoTimer;
    QTimer m_autoSoon;
    QPointer<SyncSession> m_session;
    std::deque<Device> m_queue;
    bool m_queueActive = false;
    int m_cursor = 0;
};

DiscoveredDevice describeDevice(const QString &mac, const QString &rawName, std::optional<int> rssi);

} // namespace hv::ble

Q_DECLARE_METATYPE(hv::ble::DiscoveredDevice)
