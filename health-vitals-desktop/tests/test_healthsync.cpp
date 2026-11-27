// Health Connect bridge discovery, fallback rules, and config persistence,
// checked against fake ADB / HTTP probes and a local loopback HTTP server.
#include "cloud/healthsync.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <functional>

using namespace hv;
using namespace hv::cloud;

namespace {

class FakeHealthSync : public HealthSync {
public:
    using AdbHandler = std::function<std::pair<int, QString>(const QStringList &, int)>;
    using ProbeHandler = std::function<bool(const QString &)>;

    AdbHandler adbHandler;
    ProbeHandler probeHandler;
    QList<QStringList> adbCalls;
    QList<int> adbTimeouts;
    QStringList probeCalls;

protected:
    void runAdb(const QStringList &args, int timeoutMs, std::function<void(int, QString)> done) override
    {
        adbCalls << args;
        adbTimeouts << timeoutMs;
        if (adbHandler) {
            auto [code, out] = adbHandler(args, timeoutMs);
            done(code, out);
        } else {
            done(-1, QString());
        }
    }

    void httpProbe(const QString &url, std::function<void(bool)> done) override
    {
        probeCalls << url;
        done(probeHandler ? probeHandler(url) : false);
    }
};

Reading makeBp(double sys = 120, double dia = 80, double pulse = 72, int offsetSecs = 0)
{
    Reading r;
    r.id = 1;
    r.profileId = 1;
    r.timestamp = QDateTime(QDate(2026, 11, 27), QTime(10, 0, 0), QTimeZone::UTC).addSecs(offsetSecs);
    r.type = QStringLiteral("blood_pressure");
    r.val1 = sys;
    r.val2 = dia;
    r.val3 = pulse;
    r.unit = QStringLiteral("mmHg");
    return r;
}

} // namespace

class HealthSyncTest : public QObject {
    Q_OBJECT
private:
    QTemporaryDir m_configRoot;
    QByteArray m_prevXdgConfig;
    QByteArray m_prevLanIp;

private slots:
    void initTestCase()
    {
        QVERIFY(m_configRoot.isValid());
        m_prevXdgConfig = qgetenv("XDG_CONFIG_HOME");
        m_prevLanIp = qgetenv("HEALTH_BRIDGE_LAN_IP");
        qputenv("XDG_CONFIG_HOME", m_configRoot.path().toUtf8());
        qunsetenv("HEALTH_BRIDGE_LAN_IP");
    }

    void cleanupTestCase()
    {
        if (m_prevXdgConfig.isNull())
            qunsetenv("XDG_CONFIG_HOME");
        else
            qputenv("XDG_CONFIG_HOME", m_prevXdgConfig);
        if (m_prevLanIp.isNull())
            qunsetenv("HEALTH_BRIDGE_LAN_IP");
        else
            qputenv("HEALTH_BRIDGE_LAN_IP", m_prevLanIp);
    }

    void init()
    {
        QFile::remove(HealthSyncConfig::path());
        qunsetenv("HEALTH_BRIDGE_LAN_IP");
    }

    void configLifecycleAndSignOut()
    {
        HealthSyncConfig cfg = HealthSyncConfig::load();
        QVERIFY(!cfg.hasClient());
        QVERIFY(!cfg.isAuthenticated());
        QVERIFY(cfg.autoSync);

        cfg.clientId = QStringLiteral("test-client-id.apps.googleusercontent.com");
        cfg.clientSecret = QStringLiteral("test-secret-123");
        cfg.accessToken = QStringLiteral("mock-access-token");
        cfg.refreshToken = QStringLiteral("mock-refresh-token");
        cfg.userEmail = QStringLiteral("tester@example.com");
        cfg.save();

        QVERIFY(QFile::exists(HealthSyncConfig::path()));

        HealthSyncConfig loaded = HealthSyncConfig::load();
        QCOMPARE(loaded.clientId, cfg.clientId);
        QCOMPARE(loaded.clientSecret, cfg.clientSecret);
        QCOMPARE(loaded.accessToken, cfg.accessToken);
        QCOMPARE(loaded.userEmail, cfg.userEmail);
        QVERIFY(loaded.hasClient());
        QVERIFY(loaded.isAuthenticated());

        FakeHealthSync sync;
        sync.signOut();
        QVERIFY(!sync.config().isAuthenticated());
        QVERIFY(sync.config().hasClient());
        QVERIFY(sync.config().accessToken.isEmpty());
        QVERIFY(sync.config().refreshToken.isEmpty());
    }

    void configAutoDiscoversClientSecret()
    {
        const QString dir = QFileInfo(HealthSyncConfig::path()).absolutePath();
        QDir().mkpath(dir);
        const QString secretPath = dir + QStringLiteral("/client_secret_test.json");
        QFile f(secretPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(R"({"installed":{"client_id":"auto-found-id","client_secret":"auto-found-secret"}})");
        f.close();

        HealthSyncConfig cfg;
        QVERIFY(cfg.discoverClient());
        QCOMPARE(cfg.clientId, QStringLiteral("auto-found-id"));
        QCOMPARE(cfg.clientSecret, QStringLiteral("auto-found-secret"));
        QFile::remove(secretPath);
    }

    void probeAutostartsBridgeOverUsb()
    {
        FakeHealthSync sync;
        bool serviceStarted = false;
        sync.adbHandler = [&](const QStringList &args, int) -> std::pair<int, QString> {
            if (args == QStringList{QStringLiteral("devices")})
                return {0, QStringLiteral("List of devices attached\nTESTDEVICE0001\tdevice\n")};
            if (args.contains(QStringLiteral("start-foreground-service")))
                serviceStarted = true;
            return {0, QString()};
        };
        sync.probeHandler = [&](const QString &url) {
            return url.startsWith(QStringLiteral("http://127.0.0.1:")) && serviceStarted;
        };

        bool done = false;
        bool online = false;
        QString baseUrl;
        sync.probeBridge([&](bool ok, QString url) {
            done = true;
            online = ok;
            baseUrl = url;
        });

        QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
        QVERIFY(online);
        QCOMPARE(baseUrl, QStringLiteral("http://127.0.0.1:8989"));
        QVERIFY(sync.adbTimeouts.first() >= 5000);

        bool sawStart = false;
        bool sawForward = false;
        for (const QStringList &c : sync.adbCalls) {
            if (c.contains(QStringLiteral("start-foreground-service")) &&
                c.contains(QString::fromLatin1(kBridgeComponent)))
                sawStart = true;
            if (c.contains(QStringLiteral("forward")) && c.contains(QStringLiteral("TESTDEVICE0001")))
                sawForward = true;
        }
        QVERIFY(sawStart);
        QVERIFY(sawForward);
    }

    void probePrefersPhysicalUsbDeviceOverEmulator()
    {
        FakeHealthSync sync;
        QStringList forwarded;
        QString activeSerial;
        sync.adbHandler = [&](const QStringList &args, int) -> std::pair<int, QString> {
            if (args == QStringList{QStringLiteral("devices")})
                return {0, QStringLiteral("List of devices attached\nemulator-5554\tdevice\nTESTDEVICE0001\tdevice\n")};
            if (args.contains(QStringLiteral("forward"))) {
                const int idx = args.indexOf(QStringLiteral("-s"));
                if (idx >= 0 && idx + 1 < args.size()) {
                    forwarded << args[idx + 1];
                    activeSerial = args[idx + 1];
                }
            }
            return {0, QString()};
        };
        sync.probeHandler = [&](const QString &) { return activeSerial == QStringLiteral("TESTDEVICE0001"); };

        bool done = false;
        bool online = false;
        sync.probeBridge([&](bool ok, QString) {
            done = true;
            online = ok;
        });

        QTRY_VERIFY(done);
        QVERIFY(online);
        QCOMPARE(forwarded.first(), QStringLiteral("TESTDEVICE0001"));
    }

    void probeSkipsWhenAdbForwardFails()
    {
        FakeHealthSync sync;
        sync.adbHandler = [](const QStringList &args, int) -> std::pair<int, QString> {
            if (args == QStringList{QStringLiteral("devices")})
                return {0, QStringLiteral("List of devices attached\nTESTDEVICE0001\tdevice\n")};
            if (args.contains(QStringLiteral("forward")))
                return {1, QString()};
            return {0, QString()};
        };
        sync.probeHandler = [](const QString &) { return true; };

        bool done = false;
        bool online = true;
        QString baseUrl;
        sync.probeBridge([&](bool ok, QString url) {
            done = true;
            online = ok;
            baseUrl = url;
        });

        QTRY_VERIFY(done);
        QVERIFY(!online);
        QVERIFY(baseUrl.isEmpty());
        QVERIFY(sync.probeCalls.isEmpty());
        for (const QStringList &c : sync.adbCalls)
            QVERIFY(!c.contains(QStringLiteral("start-foreground-service")));
    }

    void probeAbortsPollingWhenServiceStartFails()
    {
        FakeHealthSync sync;
        sync.adbHandler = [](const QStringList &args, int) -> std::pair<int, QString> {
            if (args == QStringList{QStringLiteral("devices")})
                return {0, QStringLiteral("List of devices attached\nTESTDEVICE0001\tdevice\n")};
            if (args.contains(QStringLiteral("start-foreground-service")))
                return {1, QString()};
            return {0, QString()};
        };
        sync.probeHandler = [](const QString &) { return false; };

        bool done = false;
        bool online = true;
        sync.probeBridge([&](bool ok, QString) {
            done = true;
            online = ok;
        });

        QTRY_VERIFY(done);
        QVERIFY(!online);
        // Only the initial probe before starting the service, no retry polling.
        QCOMPARE(sync.probeCalls.size(), 1);
    }

    void syncRejectsNonBloodPressureReadings()
    {
        FakeHealthSync sync;
        QSignalSpy finished(&sync, &HealthSync::syncFinished);
        Reading weight;
        weight.id = 1;
        weight.profileId = 1;
        weight.timestamp = QDateTime::currentDateTimeUtc();
        weight.type = QStringLiteral("weight");
        weight.val1 = 75.0;
        weight.unit = QStringLiteral("kg");

        sync.sync({weight}, false);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first()[0].toInt(), 0);
        QCOMPARE(finished.first()[1].toInt(), 0);
        QVERIFY(finished.first()[2].toString().contains(QStringLiteral("No blood pressure")));
    }

    void syncOfflineReportsBridgeUnreachableWithoutOAuth()
    {
        FakeHealthSync sync;
        sync.adbHandler = [](const QStringList &, int) { return std::pair<int, QString>{-1, QString()}; };
        sync.probeHandler = [](const QString &) { return false; };

        QSignalSpy finished(&sync, &HealthSync::syncFinished);
        sync.sync({makeBp()}, false);
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(finished.first()[0].toInt(), 0);
        QCOMPARE(finished.first()[1].toInt(), 1);
        const QString msg = finished.first()[2].toString();
        QVERIFY(msg.contains(QStringLiteral("bridge"), Qt::CaseInsensitive));
        QVERIFY(!msg.contains(QStringLiteral("expired"), Qt::CaseInsensitive));
    }

    void syncBatchPostsToLocalBridgeOncePerBatch()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const int port = server.serverPort();
        int postCount = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (QTcpSocket *sock = server.nextPendingConnection()) {
                connect(sock, &QTcpSocket::readyRead, sock, [sock, &postCount] {
                    const QByteArray req = sock->readAll();
                    if (req.startsWith("POST /sync")) {
                        ++postCount;
                        const QByteArray body = R"({"success":true,"inserted_records":2})";
                        sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                                    "Content-Length: " +
                                    QByteArray::number(body.size()) + "\r\n\r\n" + body);
                    } else {
                        const QByteArray body = R"({"status":"ok"})";
                        sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                                    "Content-Length: " +
                                    QByteArray::number(body.size()) + "\r\n\r\n" + body);
                    }
                    sock->disconnectFromHost();
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });

        // Subclass that returns our ephemeral loopback server from probeBridge's LAN path.
        class LoopbackSync : public FakeHealthSync {
        public:
            int port = 0;
            int probeCount = 0;
        protected:
            void runAdb(const QStringList &, int, std::function<void(int, QString)> done) override
            {
                done(-1, QString());
            }
            void httpProbe(const QString &url, std::function<void(bool)> done) override
            {
                ++probeCount;
                // Pretend the local 8989 probe fails so sync uses our custom server?
                // Even simpler: succeed on local if port matches, else redirect not needed.
                Q_UNUSED(url);
                done(false);
            }
        };
        Q_UNUSED(LoopbackSync{});

        // Point HEALTH_BRIDGE_LAN_IP at 127.0.0.1? kBridgePort is 8989, so only test HTTP
        // against 127.0.0.1:8989 if we bind an actual server; otherwise verify the probe
        // count directly via a real QTcpServer on port 8989 if free, or skip HTTP bind.
        server.close();
        if (server.listen(QHostAddress::LocalHost, kBridgePort)) {
            postCount = 0;
            FakeHealthSync sync;
            sync.adbHandler = [](const QStringList &, int) { return std::pair<int, QString>{-1, QString()}; };
            sync.probeHandler = [](const QString &url) { return url == QStringLiteral("http://127.0.0.1:8989"); };

            QSignalSpy finished(&sync, &HealthSync::syncFinished);
            sync.sync({makeBp(120, 80, 72, 0), makeBp(122, 81, 70, 60), makeBp(118, 78, 68, 120)}, false);
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
            QCOMPARE(finished.first()[0].toInt(), 3);
            QCOMPARE(finished.first()[1].toInt(), 0);
            QCOMPARE(postCount, 3);
            QCOMPARE(sync.probeCalls.size(), 1);
            QVERIFY(!sync.config().lastSynced.isEmpty());
            QVERIFY(!sync.config().watermark.isEmpty());
        } else {
            Q_UNUSED(port);
            QSKIP("Local port 8989 already in use");
        }
    }
};

QTEST_GUILESS_MAIN(HealthSyncTest)
#include "test_healthsync.moc"
