#include "bluez.h"

#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDBusVariant>
#include <QTimer>

namespace hv::ble {

namespace {

const QString kService = QStringLiteral("org.bluez");
const QString kAdapter = QStringLiteral("org.bluez.Adapter1");
const QString kDevice = QStringLiteral("org.bluez.Device1");
const QString kGattChar = QStringLiteral("org.bluez.GattCharacteristic1");
const QString kProps = QStringLiteral("org.freedesktop.DBus.Properties");
const QString kObjectManager = QStringLiteral("org.freedesktop.DBus.ObjectManager");
const QString kAgentPath = QStringLiteral("/org/healthvitals/desktop/agent");

void registerTypes()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    qDBusRegisterMetaType<InterfaceMap>();
    qDBusRegisterMetaType<ManagedObjects>();
    qRegisterMetaType<SeenDevice>();
}

} // namespace

QString PairingAgent::RequestPinCode(const QDBusObjectPath &)
{
    sendErrorReply(QStringLiteral("org.bluez.Error.Rejected"),
                   QStringLiteral("This meter uses passkey confirmation, not a typed PIN"));
    return {};
}

void PairingAgent::DisplayPinCode(const QDBusObjectPath &, const QString &pincode)
{
    bool ok = false;
    const quint32 value = pincode.toUInt(&ok);
    if (ok)
        passkey = value;
}

quint32 PairingAgent::RequestPasskey(const QDBusObjectPath &)
{
    sendErrorReply(QStringLiteral("org.bluez.Error.Rejected"),
                   QStringLiteral("This meter uses passkey confirmation, not a typed code"));
    return 0;
}

void PairingAgent::DisplayPasskey(const QDBusObjectPath &, quint32 value, quint16)
{
    passkey = value;
}

void PairingAgent::RequestConfirmation(const QDBusObjectPath &, quint32 value)
{
    passkey = value;  // returning normally confirms, as the meter's Android app does
}

Bluez::Bluez(QObject *parent) : QObject(parent), m_bus(QDBusConnection::systemBus())
{
    registerTypes();
    if (!m_bus.isConnected())
        return;
    m_bus.connect(kService, QStringLiteral("/"), kObjectManager, QStringLiteral("InterfacesAdded"), this,
                  SLOT(onInterfacesAdded(QDBusObjectPath, hv::ble::InterfaceMap)));
    // Empty path: every BlueZ object, so device and characteristic changes both arrive.
    m_bus.connect(kService, QString(), kProps, QStringLiteral("PropertiesChanged"), this,
                  SLOT(onPropertiesChanged(QString, QVariantMap, QStringList)));
}

bool Bluez::available() const
{
    return m_bus.isConnected();
}

ManagedObjects Bluez::managedObjects()
{
    QDBusMessage call =
        QDBusMessage::createMethodCall(kService, QStringLiteral("/"), kObjectManager, QStringLiteral("GetManagedObjects"));
    QDBusReply<ManagedObjects> reply = m_bus.call(call, QDBus::Block, 5000);
    return reply.isValid() ? reply.value() : ManagedObjects();
}

QString Bluez::adapterPath()
{
    if (!m_adapter.isEmpty())
        return m_adapter;
    const ManagedObjects objects = managedObjects();
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        if (it.value().contains(kAdapter)) {
            m_adapter = it.key().path();
            break;
        }
    }
    return m_adapter;
}

bool Bluez::isPowered()
{
    const QString path = adapterPath();
    if (path.isEmpty())
        return false;
    QDBusInterface props(kService, path, kProps, m_bus);
    QDBusReply<QDBusVariant> reply = props.call(QStringLiteral("Get"), kAdapter, QStringLiteral("Powered"));
    return reply.isValid() && reply.value().variant().toBool();
}

void Bluez::setPowered(bool on)
{
    const QString path = adapterPath();
    if (path.isEmpty())
        return;
    QDBusInterface props(kService, path, kProps, m_bus);
    props.asyncCall(QStringLiteral("Set"), kAdapter, QStringLiteral("Powered"), QVariant::fromValue(QDBusVariant(on)));
}

QString Bluez::devicePath(const QString &mac)
{
    const ManagedObjects objects = managedObjects();
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        const QVariantMap dev = it.value().value(kDevice);
        if (!dev.isEmpty() && dev.value(QStringLiteral("Address")).toString().compare(mac, Qt::CaseInsensitive) == 0)
            return it.key().path();
    }
    return {};
}

QVariantMap Bluez::deviceProperties(const QString &mac)
{
    const ManagedObjects objects = managedObjects();
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        const QVariantMap dev = it.value().value(kDevice);
        if (!dev.isEmpty() && dev.value(QStringLiteral("Address")).toString().compare(mac, Qt::CaseInsensitive) == 0)
            return dev;
    }
    return {};
}

bool Bluez::isBonded(const QString &mac)
{
    const QVariantMap p = deviceProperties(mac);
    return p.value(QStringLiteral("Bonded")).toBool() || p.value(QStringLiteral("Paired")).toBool();
}

void Bluez::setTrusted(const QString &mac, bool trusted)
{
    const QString path = devicePath(mac);
    if (path.isEmpty())
        return;
    QDBusInterface props(kService, path, kProps, m_bus);
    props.call(QStringLiteral("Set"), kDevice, QStringLiteral("Trusted"), QVariant::fromValue(QDBusVariant(trusted)));
}

void Bluez::removeDevice(const QString &mac)
{
    const QString path = devicePath(mac);
    const QString adapter = adapterPath();
    if (path.isEmpty() || adapter.isEmpty())
        return;
    QDBusInterface iface(kService, adapter, kAdapter, m_bus);
    iface.asyncCall(QStringLiteral("RemoveDevice"), QVariant::fromValue(QDBusObjectPath(path)));
}

QString Bluez::characteristicPath(const QString &devicePath, const QString &uuid)
{
    const ManagedObjects objects = managedObjects();
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        if (!it.key().path().startsWith(devicePath + u'/'))
            continue;
        const QVariantMap ch = it.value().value(kGattChar);
        if (!ch.isEmpty() && ch.value(QStringLiteral("UUID")).toString().compare(uuid, Qt::CaseInsensitive) == 0)
            return it.key().path();
    }
    return {};
}

void Bluez::startDiscovery()
{
    const QString adapter = adapterPath();
    if (adapter.isEmpty() || m_discovering)
        return;
    QDBusInterface iface(kService, adapter, kAdapter, m_bus);
    iface.call(QStringLiteral("SetDiscoveryFilter"),
               QVariantMap{{QStringLiteral("Transport"), QStringLiteral("le")},
                           {QStringLiteral("DuplicateData"), true}});
    iface.asyncCall(QStringLiteral("StartDiscovery"));
    m_discovering = true;
    // Devices BlueZ already knows are reported once, so a scan lists them too.
    const ManagedObjects objects = managedObjects();
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        if (it.value().contains(kDevice))
            announce(it.key().path(), it.value().value(kDevice));
    }
}

void Bluez::stopDiscovery()
{
    if (!m_discovering)
        return;
    m_discovering = false;
    QDBusInterface iface(kService, adapterPath(), kAdapter, m_bus);
    iface.asyncCall(QStringLiteral("StopDiscovery"));
}

void Bluez::announce(const QString &path, const QVariantMap &props)
{
    SeenDevice d;
    d.path = path;
    d.mac = props.value(QStringLiteral("Address")).toString();
    if (d.mac.isEmpty()) {
        // dev_AA_BB_CC_DD_EE_FF
        const QString tail = path.section(u'/', -1);
        if (tail.startsWith(u"dev_"))
            d.mac = tail.mid(4).replace(u'_', u':');
    }
    d.name = props.value(QStringLiteral("Name"), props.value(QStringLiteral("Alias"))).toString();
    if (props.contains(QStringLiteral("RSSI")))
        d.rssi = props.value(QStringLiteral("RSSI")).toInt();
    d.paired = props.value(QStringLiteral("Paired")).toBool();
    emit deviceSeen(d);
}

void Bluez::onInterfacesAdded(const QDBusObjectPath &path, const InterfaceMap &interfaces)
{
    if (interfaces.contains(kDevice))
        announce(path.path(), interfaces.value(kDevice));
}

void Bluez::onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &)
{
    const QString path = message().path();
    if (interface == kGattChar && changed.contains(QStringLiteral("Value"))) {
        emit characteristicValue(path, changed.value(QStringLiteral("Value")).toByteArray());
        return;
    }
    if (interface == kDevice) {
        emit devicePropertyChanged(path, changed);
        if (m_discovering && (changed.contains(QStringLiteral("RSSI")) || changed.contains(QStringLiteral("Name")) ||
                              changed.contains(QStringLiteral("ManufacturerData")))) {
            QVariantMap props = changed;
            if (!props.contains(QStringLiteral("Name"))) {
                QDBusInterface p(kService, path, kProps, m_bus);
                QDBusReply<QVariantMap> all = p.call(QStringLiteral("GetAll"), kDevice);
                if (all.isValid())
                    props.insert(all.value());
                props.insert(changed);
            }
            announce(path, props);
        }
    }
}

void Bluez::pair(const QString &mac, std::function<void(bool, QString)> done)
{
    const QString path = devicePath(mac);
    if (path.isEmpty()) {
        done(false, QStringLiteral("Bluetooth does not know %1 yet. Put the meter in pairing mode and scan again.").arg(mac));
        return;
    }
    if (!m_agent) {
        m_agent = new PairingAgent(this);
        m_bus.registerObject(kAgentPath, m_agent, QDBusConnection::ExportScriptableSlots);
    }
    m_agent->passkey.reset();
    QDBusInterface manager(kService, QStringLiteral("/org/bluez"), QStringLiteral("org.bluez.AgentManager1"), m_bus);
    QDBusMessage reg = manager.call(QStringLiteral("RegisterAgent"), QVariant::fromValue(QDBusObjectPath(kAgentPath)),
                                    QStringLiteral("DisplayYesNo"));
    if (reg.type() == QDBusMessage::ErrorMessage && !reg.errorName().endsWith(u"AlreadyExists")) {
        done(false, QStringLiteral("Could not register the pairing agent: %1").arg(reg.errorMessage()));
        return;
    }
    manager.call(QStringLiteral("RequestDefaultAgent"), QVariant::fromValue(QDBusObjectPath(kAgentPath)));
    setTrusted(mac, true);

    QDBusMessage call = QDBusMessage::createMethodCall(kService, path, kDevice, QStringLiteral("Pair"));
    auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call, 30000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, done] {
        QDBusPendingReply<> reply = *watcher;
        watcher->deleteLater();
        QDBusInterface manager(kService, QStringLiteral("/org/bluez"), QStringLiteral("org.bluez.AgentManager1"), m_bus);
        manager.asyncCall(QStringLiteral("UnregisterAgent"), QVariant::fromValue(QDBusObjectPath(kAgentPath)));
        const QString shown = m_agent->passkey ? QStringLiteral("%1").arg(*m_agent->passkey, 6, 10, QLatin1Char('0'))
                                               : QString();
        if (!reply.isError()) {
            done(true, shown.isEmpty() ? QStringLiteral("Paired.") : QStringLiteral("Paired. Confirmed passkey %1.").arg(shown));
            return;
        }
        const QString error = reply.error().message();
        if (reply.error().name().endsWith(u"AlreadyExists")) {
            done(true, QStringLiteral("Already paired."));
        } else if (shown.isEmpty() && error.contains(u"Authentication")) {
            done(false, QStringLiteral("Authentication failed before a passkey appeared. Hold Up on the meter until "
                                       "the blue light flashes, then sync once."));
        } else if (!shown.isEmpty()) {
            done(false, QStringLiteral("Passkey %1 was shown, then pairing failed: %2").arg(shown, error));
        } else {
            done(false, QStringLiteral("Pairing failed: %1").arg(error));
        }
    });
}

} // namespace hv::ble
