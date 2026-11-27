#include "sync.h"

#include "bluez.h"
#include "codec.h"
#include "devices.h"

#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>

namespace hv::ble {

namespace {

const QString kService = QStringLiteral("org.bluez");
const QString kDevice = QStringLiteral("org.bluez.Device1");
const QString kGattChar = QStringLiteral("org.bluez.GattCharacteristic1");
constexpr int kConnectTimeoutMs = 12000;
constexpr int kAdvertWaitMs = 8000;
constexpr int kSettleMs = 300;
constexpr int kFirstCommandDelayMs = 500;

} // namespace

Reading readingFromBloodPressure(const BloodPressureMeasurement &m, const SyncRequest &req)
{
    Reading r;
    r.profileId = req.profileId;
    r.timestamp = m.timestamp;
    r.type = QStringLiteral("blood_pressure");
    r.val1 = m.systolic;
    r.val2 = m.diastolic;
    r.val3 = m.pulse;
    r.unit = m.unit;
    r.mapValue = m.meanArterial;
    r.irregularPulse = m.irregularPulse;
    r.tag = m.userId ? QStringLiteral("Resting (User %1)").arg(*m.userId) : QStringLiteral("Resting");
    r.note = QStringLiteral("Synced over Bluetooth from %1").arg(req.deviceName);
    r.deviceSource = req.deviceName;
    return r;
}

Reading readingFromGlucose(const GlucoseMeasurement &m, const SyncRequest &req)
{
    Reading r;
    r.profileId = req.profileId;
    r.timestamp = m.timestamp;
    r.type = QStringLiteral("glucose");
    r.val1 = m.mgDl;
    r.unit = QStringLiteral("mg/dL");
    // P6: the meal context is unknown, so the tag stays empty and the meter's
    // sample details go in the note instead.
    r.tag = QString();
    r.note = QStringLiteral("%1 · %2 · Seq #%3 synced over Bluetooth from %4")
                 .arg(m.sampleLocation, m.sampleType)
                 .arg(m.sequenceNumber)
                 .arg(req.deviceName);
    r.deviceSource = req.deviceName;
    return r;
}

SyncSession::SyncSession(Bluez &bluez, SyncRequest request, QObject *parent)
    : QObject(parent), m_bluez(bluez), m_req(std::move(request))
{
    qRegisterMetaType<SyncOutcome>();
    m_glucose = isGlucoseDevice(m_req.deviceCategory, m_req.deviceName);
    m_contour = isContourMeter(m_req.deviceName, m_req.deviceModel);
    m_omron = isOmronMonitor(m_req.deviceName, m_req.deviceModel);
    m_timeout.setSingleShot(true);
    connect(&m_bluez, &Bluez::characteristicValue, this, &SyncSession::onValue);
}

void SyncSession::cancel()
{
    m_cancelled = true;
    if (!m_done)
        cleanup();
}

void SyncSession::start()
{
    if (!isValidMac(m_req.mac)) {
        fail(QStringLiteral("%1 has no valid Bluetooth address.").arg(m_req.deviceName));
        return;
    }
    if (m_omron)
        m_bluez.setTrusted(m_req.mac, false);  // keep the bond; stop the desktop auto-connecting and dropping it
    if (m_contour && !m_bluez.isBonded(m_req.mac)) {
        if (m_req.quiet) {
            finish();
            return;
        }
        m_bluez.pair(m_req.mac, [this, guard = QPointer<SyncSession>(this)](bool ok, const QString &detail) {
            if (!guard)
                return;
            emit status(detail);
            if (!ok) {
                fail(detail);
                return;
            }
            connectDevice();
        });
        return;
    }
    if (m_req.quiet && (m_contour || m_omron))
        awaitAdvertisement();
    else
        connectDevice();
}

void SyncSession::awaitAdvertisement()
{
    m_seenConnection = connect(&m_bluez, &Bluez::deviceSeen, this, [this](const SeenDevice &d) {
        if (d.mac.compare(m_req.mac, Qt::CaseInsensitive) != 0 || !d.rssi)
            return;
        disconnect(m_seenConnection);
        m_timeout.stop();
        m_bluez.stopDiscovery();
        QTimer::singleShot(kSettleMs, this, [this] {
            if (m_cancelled)
                finish();
            else
                connectDevice();
        });
    });
    disconnect(&m_timeout, nullptr, this, nullptr);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        disconnect(m_seenConnection);
        m_bluez.stopDiscovery();
        finish();  // not advertising: nothing to do this pass
    });
    m_timeout.start(kAdvertWaitMs);
    m_bluez.startDiscovery();
}

void SyncSession::callAsync(const QString &path, const QString &interface, const QString &method,
                            const QVariantList &args, int timeoutMs, std::function<void(const QDBusMessage &)> done)
{
    QDBusMessage call = QDBusMessage::createMethodCall(kService, path, interface, method);
    call.setArguments(args);
    QDBusConnection bus = QDBusConnection::systemBus();
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call, timeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, done] {
        const QDBusMessage reply = watcher->reply();
        watcher->deleteLater();
        done(reply);
    });
}

void SyncSession::connectDevice()
{
    if (m_cancelled) {
        finish();
        return;
    }
    emit status(QStringLiteral("Connecting to %1…").arg(m_req.deviceName));
    m_devicePath = m_bluez.devicePath(m_req.mac);
    if (m_devicePath.isEmpty()) {
        if (m_req.quiet) {
            finish();
            return;
        }
        // Not cached by BlueZ yet: discover briefly, then try once more.
        m_bluez.startDiscovery();
        QTimer::singleShot(4000, this, [this] {
            m_bluez.stopDiscovery();
            m_devicePath = m_bluez.devicePath(m_req.mac);
            if (m_devicePath.isEmpty())
                fail(QStringLiteral("%1 was not found. Turn it on so its Bluetooth light is on, then try again.")
                         .arg(m_req.deviceName));
            else
                connectDevice();
        });
        return;
    }
    callAsync(m_devicePath, kDevice, QStringLiteral("Connect"), {}, kConnectTimeoutMs, [this](const QDBusMessage &r) {
        if (m_cancelled) {
            finish();
            return;
        }
        if (r.type() == QDBusMessage::ErrorMessage &&
            !r.errorName().endsWith(u"AlreadyConnected") && !r.errorName().endsWith(u"InProgress")) {
            m_transferError = r.errorMessage();
            finish();
            return;
        }
        waitForServices();
    });
}

void SyncSession::waitForServices()
{
    const QVariantMap props = m_bluez.deviceProperties(m_req.mac);
    if (props.value(QStringLiteral("ServicesResolved")).toBool()) {
        subscribe();
        return;
    }
    m_propsConnection = connect(&m_bluez, &Bluez::devicePropertyChanged, this,
                                [this](const QString &path, const QVariantMap &changed) {
                                    if (path != m_devicePath)
                                        return;
                                    if (changed.value(QStringLiteral("ServicesResolved")).toBool()) {
                                        disconnect(m_propsConnection);
                                        m_timeout.stop();
                                        subscribe();
                                    } else if (changed.contains(QStringLiteral("Connected")) &&
                                               !changed.value(QStringLiteral("Connected")).toBool()) {
                                        disconnect(m_propsConnection);
                                        m_timeout.stop();
                                        m_transferError = QStringLiteral("The meter disconnected.");
                                        finish();
                                    }
                                });
    disconnect(&m_timeout, nullptr, this, nullptr);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        disconnect(m_propsConnection);
        m_transferError = QStringLiteral("Timed out waiting for the meter's services.");
        cleanup();
    });
    m_timeout.start(kConnectTimeoutMs);
}

void SyncSession::subscribe()
{
    if (m_cancelled) {
        cleanup();
        return;
    }
    // Build the ordered list of (characteristic, required) to subscribe to.
    struct Step {
        QString uuid;
        bool required;
        bool bp;
        bool glucose;
    };
    std::vector<Step> steps;
    if (m_glucose) {
        steps = {{kGlucoseMeasurementUuid, true, false, true},
                 {kGlucoseContextUuid, true, false, false},
                 {kGlucoseRacpUuid, true, false, false}};
    } else {
        // Set the monitor's clock first; failures are ignored.
        const QString timePath = m_bluez.characteristicPath(m_devicePath, kCurrentTimeUuid);
        if (!timePath.isEmpty())
            callAsync(timePath, kGattChar, QStringLiteral("WriteValue"),
                      {currentTimePayload(QDateTime::currentDateTime()),
                       QVariantMap{{QStringLiteral("type"), QStringLiteral("request")}}},
                      3000, [](const QDBusMessage &) {});
        steps = {{kBpMeasurementUuid, true, true, false},
                 {kOmronRecordUuid, false, true, false},
                 {kGlucoseRacpUuid, false, false, false}};
    }

    auto run = std::make_shared<std::function<void(size_t)>>();
    *run = [this, steps, run](size_t i) {
        if (m_cancelled) {
            cleanup();
            return;
        }
        if (i >= steps.size()) {
            QTimer::singleShot(kFirstCommandDelayMs, this, [this] {
                const QString racp = m_bluez.characteristicPath(m_devicePath, kGlucoseRacpUuid);
                if (!racp.isEmpty()) {
                    callAsync(racp, kGattChar, QStringLiteral("WriteValue"),
                              {racpReportAll(), QVariantMap{{QStringLiteral("type"), QStringLiteral("request")}}}, 5000,
                              [this](const QDBusMessage &r) {
                                  if (m_glucose && r.type() == QDBusMessage::ErrorMessage) {
                                      m_transferError = r.errorMessage();
                                      cleanup();
                                      return;
                                  }
                                  listen();
                              });
                } else {
                    listen();
                }
            });
            return;
        }
        const Step &step = steps[i];
        const QString path = m_bluez.characteristicPath(m_devicePath, step.uuid);
        if (path.isEmpty()) {
            if (step.required) {
                m_transferError = QStringLiteral("The meter does not offer characteristic %1.").arg(step.uuid);
                cleanup();
                return;
            }
            (*run)(i + 1);
            return;
        }
        if (step.bp)
            m_bpPaths << path;
        if (step.glucose)
            m_glucosePath = path;
        callAsync(path, kGattChar, QStringLiteral("StartNotify"), {}, 5000,
                  [this, run, i, path, required = step.required](const QDBusMessage &r) {
                      if (r.type() == QDBusMessage::ErrorMessage && !r.errorName().endsWith(u"InProgress")) {
                          if (required) {
                              m_transferError = r.errorMessage();
                              cleanup();
                              return;
                          }
                      } else {
                          m_notified << path;
                      }
                      (*run)(i + 1);
                  });
    };
    (*run)(0);
}

void SyncSession::onValue(const QString &path, const QByteArray &value)
{
    if (m_done)
        return;
    const QDateTime now = QDateTime::currentDateTime();
    if (m_bpPaths.contains(path)) {
        if (auto m = parseBloodPressure(value, now)) {
            m_readings.push_back(readingFromBloodPressure(*m, m_req));
            emit readingReceived(m_readings.back());
        }
    } else if (!m_glucosePath.isEmpty() && path == m_glucosePath) {
        if (auto m = parseGlucose(value, now)) {
            m_readings.push_back(readingFromGlucose(*m, m_req));
            emit readingReceived(m_readings.back());
        }
    }
}

void SyncSession::listen()
{
    const int maxTicks = m_glucose ? 60 : 150;
    m_ticks = 0;
    m_idleTicks = 0;
    m_lastCount = 0;
    disconnect(&m_tick, nullptr, this, nullptr);
    connect(&m_tick, &QTimer::timeout, this, [this, maxTicks] {
        ++m_ticks;
        if (m_readings.size() > m_lastCount) {
            m_lastCount = m_readings.size();
            m_idleTicks = 0;
        } else if (m_lastCount > 0 && ++m_idleTicks >= 20) {
            m_tick.stop();
            cleanup();
            return;
        }
        if (m_cancelled || m_ticks >= maxTicks) {
            m_tick.stop();
            cleanup();
        }
    });
    m_tick.start(m_req.listenSliceMs);
}

void SyncSession::cleanup()
{
    m_tick.stop();
    m_timeout.stop();
    if (!m_cancelled) {
        for (const QString &path : std::as_const(m_notified))
            callAsync(path, kGattChar, QStringLiteral("StopNotify"), {}, 300, [](const QDBusMessage &) {});
    }
    m_notified.clear();
    if (!m_devicePath.isEmpty())
        callAsync(m_devicePath, kDevice, QStringLiteral("Disconnect"), {}, 500, [](const QDBusMessage &) {});
    finish();
}

void SyncSession::fail(const QString &message)
{
    m_transferError = message;
    finish();
}

void SyncSession::finish()
{
    if (m_done)
        return;
    m_done = true;
    m_tick.stop();
    m_timeout.stop();
    SyncOutcome outcome;
    if (!m_readings.empty() && !m_cancelled) {
        outcome.readings = m_readings;
    } else if (!m_cancelled && !m_req.quiet) {
        outcome.error = formatError();
    }
    emit finished(outcome);
}

QString SyncSession::formatError() const
{
    if (!m_transferError.isEmpty()) {
        if (m_glucose)
            return QStringLiteral("Bluetooth communication with %1 (%2) timed out or disconnected:\n%3\n\n"
                                  "Make sure the Contour Next GEN is on, nearby, and its Bluetooth symbol is lit.")
                .arg(m_req.deviceName, m_req.mac, m_transferError);
        return QStringLiteral("Bluetooth communication with %1 (%2) timed out or disconnected:\n%3\n\n"
                              "Leave Health & Vitals open and take the reading again. The monitor turns Bluetooth "
                              "on by itself when the measurement finishes.")
            .arg(m_req.deviceName, m_req.mac, m_transferError);
    }
    if (m_glucose)
        return QStringLiteral("Connected to %1, but it sent no stored glucose records.\n\nTurn the meter on so the "
                              "display is lit, then sync again. The saved pairing is reused.")
            .arg(m_req.deviceName);
    return QStringLiteral("Connected to the monitor, but no new measurement came through.\n\nLeave Health & Vitals "
                          "open and take the reading again. The monitor turns Bluetooth on by itself when the "
                          "measurement finishes.");
}

} // namespace hv::ble
