// Health & Vitals: BlueZ over D-Bus (org.bluez). No subprocesses, no bluetoothctl.
#pragma once

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusObjectPath>
#include <QMap>
#include <QObject>
#include <QVariantMap>
#include <functional>
#include <optional>

namespace hv::ble {

using InterfaceMap = QMap<QString, QVariantMap>;
using ManagedObjects = QMap<QDBusObjectPath, InterfaceMap>;

struct SeenDevice {
    QString mac;
    QString name;
    QString path;
    std::optional<int> rssi;
    bool paired = false;
};

// The pairing agent: accepts numeric-comparison (the meter shows a passkey),
// refuses typed PINs and passkeys. Registered only while a pairing runs.
class PairingAgent : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.bluez.Agent1")
public:
    explicit PairingAgent(QObject *parent = nullptr) : QObject(parent) {}
    std::optional<quint32> passkey;

public slots:
    Q_SCRIPTABLE void Release() {}
    Q_SCRIPTABLE QString RequestPinCode(const QDBusObjectPath &device);
    Q_SCRIPTABLE void DisplayPinCode(const QDBusObjectPath &device, const QString &pincode);
    Q_SCRIPTABLE quint32 RequestPasskey(const QDBusObjectPath &device);
    Q_SCRIPTABLE void DisplayPasskey(const QDBusObjectPath &device, quint32 passkey, quint16 entered);
    Q_SCRIPTABLE void RequestConfirmation(const QDBusObjectPath &device, quint32 passkey);
    Q_SCRIPTABLE void RequestAuthorization(const QDBusObjectPath &device) {}
    Q_SCRIPTABLE void AuthorizeService(const QDBusObjectPath &device, const QString &uuid) {}
    Q_SCRIPTABLE void Cancel() {}
};

class Bluez : public QObject, protected QDBusContext {
    Q_OBJECT
public:
    explicit Bluez(QObject *parent = nullptr);

    bool available() const;
    QString adapterPath();
    bool isPowered();
    void setPowered(bool on);

    ManagedObjects managedObjects();
    virtual QString devicePath(const QString &mac);
    QVariantMap deviceProperties(const QString &mac);
    virtual bool isBonded(const QString &mac);
    virtual void setTrusted(const QString &mac, bool trusted);
    void removeDevice(const QString &mac);
    // Characteristic object path for a UUID under a device, or empty.
    QString characteristicPath(const QString &devicePath, const QString &uuid);

    // Discovery (LE only). deviceSeen fires for every advertisement update.
    virtual void startDiscovery();
    virtual void stopDiscovery();

    // Pairs with the DisplayYesNo agent. The callback gets (ok, message).
    virtual void pair(const QString &mac, std::function<void(bool, QString)> done);

signals:
    void deviceSeen(const hv::ble::SeenDevice &device);
    void characteristicValue(const QString &path, const QByteArray &value);
    void devicePropertyChanged(const QString &path, const QVariantMap &changed);

private slots:
    void onInterfacesAdded(const QDBusObjectPath &path, const hv::ble::InterfaceMap &interfaces);
    void onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

private:
    void announce(const QString &path, const QVariantMap &props);

    QDBusConnection m_bus;
    QString m_adapter;
    bool m_discovering = false;
    PairingAgent *m_agent = nullptr;
};

} // namespace hv::ble

Q_DECLARE_METATYPE(hv::ble::InterfaceMap)
Q_DECLARE_METATYPE(hv::ble::ManagedObjects)
Q_DECLARE_METATYPE(hv::ble::SeenDevice)
