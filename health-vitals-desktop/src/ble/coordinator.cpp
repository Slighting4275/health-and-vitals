#include "coordinator.h"

#include "devices.h"

namespace hv::ble {

DiscoveredDevice describeDevice(const QString &mac, const QString &rawName, std::optional<int> rssi)
{
    DiscoveredDevice d;
    d.mac = mac;
    d.rawName = rawName;
    d.rssi = rssi;
    if (auto omron = resolveOmronModel(rawName, mac)) {
        d.name = omron->first;
        d.model = omron->second;
        d.kind = QStringLiteral("Blood Pressure Monitor");
    } else if (auto contour = resolveContourModel(rawName)) {
        d.name = contour->first;
        d.model = contour->second;
        d.kind = QStringLiteral("Blood Glucose Meter");
    } else {
        d.name = rawName.isEmpty() ? QStringLiteral("Bluetooth device (%1)").arg(mac.right(8)) : rawName;
        d.model = rawName;
        d.kind = inferDeviceKind(rawName);
    }
    d.medical = d.kind != u"Generic Bluetooth Device";
    return d;
}

Coordinator::Coordinator(Database &db, QObject *parent) : QObject(parent), m_db(db), m_bluez(this)
{
    qRegisterMetaType<DiscoveredDevice>();
    m_scanTimer.setSingleShot(true);
    connect(&m_scanTimer, &QTimer::timeout, this, &Coordinator::stopScan);
    connect(&m_bluez, &Bluez::deviceSeen, this, [this](const SeenDevice &seen) {
        if (m_scanning)
            emit deviceDiscovered(describeDevice(seen.mac, seen.name, seen.rssi));
    });
    connect(&m_bluez, &Bluez::devicePropertyChanged, this, [this](const QString &path, const QVariantMap &changed) {
        if (path == m_bluez.adapterPath() && changed.contains(QStringLiteral("Powered")))
            emit powerChanged(changed.value(QStringLiteral("Powered")).toBool());
    });
    m_autoTimer.setInterval(25000);
    connect(&m_autoTimer, &QTimer::timeout, this, &Coordinator::runAutoSyncPass);
    m_autoSoon.setSingleShot(true);
    m_autoSoon.setInterval(5000);
    connect(&m_autoSoon, &QTimer::timeout, this, &Coordinator::runAutoSyncPass);
    if (m_bluez.available()) {
        m_autoTimer.start();
        m_autoSoon.start();
    }
}

Coordinator::~Coordinator()
{
    shutdown();
}

void Coordinator::powerOn()
{
    m_bluez.setPowered(true);
    QTimer::singleShot(1500, this, [this] { emit powerChanged(m_bluez.isPowered()); });
}

void Coordinator::startScan(int seconds)
{
    if (m_shuttingDown || m_scanning || m_session)
        return;
    m_scanning = true;
    m_bluez.startDiscovery();
    m_scanTimer.start(seconds * 1000);
}

void Coordinator::stopScan()
{
    if (!m_scanning)
        return;
    m_scanning = false;
    m_scanTimer.stop();
    m_bluez.stopDiscovery();
    emit scanFinished();
}

qint64 Coordinator::saveDevice(Device device, bool pair)
{
    device.profileId = m_profileId;
    if (device.serialNumber.isEmpty() || device.hardwareDetails.isEmpty()) {
        if (auto known = knownHardwareFor(device.name, device.model)) {
            if (device.model.isEmpty())
                device.model = known->model;
            if (device.category.isEmpty())
                device.category = known->category;
            if (device.serialNumber.isEmpty())
                device.serialNumber = known->serialNumber;
            if (device.hardwareDetails.isEmpty())
                device.hardwareDetails = known->hardwareDetails;
        }
    }
    const qint64 id = m_db.upsertDevice(device);
    emit devicesChanged();
    const QString mac = device.macAddress.trimmed();
    if (pair && isValidMac(mac) && !m_bluez.isBonded(mac)) {
        emit statusMessage(QStringLiteral("Pairing with %1…").arg(device.name));
        m_bluez.pair(mac, [this](bool ok, const QString &detail) { emit statusMessage(detail); });
    }
    return id;
}

void Coordinator::removeDevice(const Device &device)
{
    m_db.deleteDevice(device.id);
    emit devicesChanged();
    if (isValidMac(device.macAddress))
        m_bluez.removeDevice(device.macAddress);
}

void Coordinator::syncDevice(const Device &device, bool quiet)
{
    if (m_shuttingDown || m_session)
        return;
    if (m_scanning)
        stopScan();
    SyncRequest req;
    req.mac = device.macAddress.trimmed();
    req.profileId = m_profileId;
    req.deviceId = device.id;
    req.deviceName = device.name;
    req.deviceModel = device.model;
    req.deviceCategory = device.category.isEmpty() ? QStringLiteral("Blood Pressure Monitor") : device.category;
    req.quiet = quiet;
    auto *session = new SyncSession(m_bluez, req, this);
    m_session = session;
    connect(session, &SyncSession::status, this, [this, quiet](const QString &message) {
        if (!quiet)
            emit statusMessage(message);
    });
    connect(session, &SyncSession::finished, this, &Coordinator::onSessionFinished);
    emit syncStarted(device.id, quiet);
    session->start();
}

void Coordinator::onSessionFinished(const SyncOutcome &outcome)
{
    SyncSession *session = m_session;
    if (!session)
        return;
    const SyncRequest req = session->request();
    m_session = nullptr;
    session->deleteLater();
    int fresh = 0;
    if (!outcome.readings.empty()) {
        fresh = int(m_db.recordSyncedReadings(req.profileId, req.deviceId, outcome.readings).size());
        emit readingsSaved();
    }
    emit syncFinished(req.deviceId, fresh, outcome.error, req.quiet);
    if (m_queueActive)
        QTimer::singleShot(0, this, &Coordinator::nextQueued);
}

void Coordinator::runAutoSyncPass()
{
    if (m_shuttingDown || m_queueActive || m_session || m_scanning || !m_bluez.isPowered())
        return;
    std::vector<Device> eligible;
    for (const Device &d : m_db.listDevices(m_profileId)) {
        if (autoSyncEligible(d.macAddress, d.name, d.model))
            eligible.push_back(d);
    }
    if (eligible.empty())
        return;
    const int start = m_cursor % int(eligible.size());
    m_cursor = (start + 1) % int(eligible.size());
    m_queue.clear();
    for (size_t i = 0; i < eligible.size(); ++i)
        m_queue.push_back(eligible[(start + i) % eligible.size()]);
    m_queueActive = true;
    nextQueued();
}

void Coordinator::nextQueued()
{
    if (m_shuttingDown || m_session) {
        m_queue.clear();
        m_queueActive = false;
        return;
    }
    if (m_queue.empty()) {
        m_queueActive = false;
        if (!m_autoSoon.isActive()) {
            m_autoSoon.setInterval(2000);
            m_autoSoon.start();
        }
        return;
    }
    const Device next = m_queue.front();
    m_queue.pop_front();
    syncDevice(next, true);
}

void Coordinator::shutdown()
{
    if (m_shuttingDown)
        return;
    m_shuttingDown = true;
    m_autoTimer.stop();
    m_autoSoon.stop();
    m_queue.clear();
    stopScan();
    if (m_session)
        m_session->cancel();
}

} // namespace hv::ble
