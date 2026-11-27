// Health & Vitals: send blood pressure readings to Android Health Connect
// (through the Health & Vitals Bridge app over USB or Wi-Fi) or, when an
// account is connected, to the Google Fit REST API.
#pragma once

#include "core/reading.h"

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <functional>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;
class QTcpServer;

namespace hv::cloud {

inline constexpr int kBridgePort = 8989;
inline constexpr int kOAuthPort = 8088;
inline constexpr const char *kBridgeComponent = "org.healthvitals.bridge/.BridgeService";

struct HealthSyncConfig {
    QString clientId;
    QString clientSecret;
    QString accessToken;
    QString refreshToken;
    double expiresAt = 0;
    QString userEmail;
    bool autoSync = true;
    QString lastSynced;
    QString watermark;  // newest reading time already sent automatically

    static QString path();
    static HealthSyncConfig load();
    void save() const;
    bool hasClient() const { return !clientId.isEmpty() && !clientSecret.isEmpty(); }
    bool isAuthenticated() const { return !accessToken.isEmpty() || !refreshToken.isEmpty(); }
    // Looks for a Google client_secret*.json in ~/Downloads and the config folder.
    bool discoverClient();
};

class HealthSync : public QObject {
    Q_OBJECT
public:
    explicit HealthSync(QObject *parent = nullptr);
    ~HealthSync() override;

    HealthSyncConfig &config() { return m_config; }
    void saveConfig() { m_config.save(); }
    bool isBusy() const { return m_busy; }

    // Finds the bridge: adb-forwarded USB device, localhost, then HEALTH_BRIDGE_LAN_IP.
    void probeBridge(std::function<void(bool online, QString url)> done);
    // Sends blood pressure readings. auto = only readings newer than the watermark.
    void sync(std::vector<Reading> readings, bool automatic);
    void startGoogleSignIn();
    void signOut();

signals:
    void status(const QString &message);
    void bridgeChecked(bool online);
    void syncFinished(int sent, int failed, const QString &summary);
    void signInFinished(bool ok, const QString &message);

protected:
    // The two outside contacts of bridge discovery; tests replace them.
    virtual void runAdb(const QStringList &args, int timeoutMs, std::function<void(int code, QString out)> done);
    virtual void httpProbe(const QString &url, std::function<void(bool)> done);

private:
    void sendNext();
    void sendToBridge(const Reading &r);
    void sendToFit(const Reading &r);
    void withToken(std::function<void(bool)> done);
    void ensureDataSource(const QString &type, const QString &stream, std::function<void(QString id)> done);
    void patchDataset(const QString &sourceId, const QJsonObject &point, qint64 startNs, qint64 endNs,
                      std::function<void(bool, QString)> done);
    void finishOne(bool ok, const QString &error);
    QNetworkReply *request(const QString &method, const QUrl &url, const QByteArray &body, const QByteArray &type,
                           bool authorized);
    void exchangeCode(const QString &code);

    HealthSyncConfig m_config;
    QNetworkAccessManager *m_net;
    QPointer<QTcpServer> m_oauthServer;
    bool m_busy = false;
    std::vector<Reading> m_queue;
    size_t m_index = 0;
    QString m_bridgeUrl;
    int m_sent = 0;
    int m_failed = 0;
    QString m_lastError;
    bool m_automatic = false;
    QString m_bpSource, m_hrSource;
};

} // namespace hv::cloud
