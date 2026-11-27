#include "healthsync.h"

#include "core/paths.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>

namespace hv::cloud {

namespace {

const QString kAuthUrl = QStringLiteral("https://accounts.google.com/o/oauth2/v2/auth");
const QString kTokenUrl = QStringLiteral("https://oauth2.googleapis.com/token");
const QString kUserInfoUrl = QStringLiteral("https://www.googleapis.com/oauth2/v3/userinfo");
const QString kFitBase = QStringLiteral("https://www.googleapis.com/fitness/v1/users/me");
const QStringList kScopes = {
    "https://www.googleapis.com/auth/fitness.blood_pressure.write",
    "https://www.googleapis.com/auth/fitness.blood_pressure.read",
    "https://www.googleapis.com/auth/fitness.heart_rate.write",
    "https://www.googleapis.com/auth/fitness.heart_rate.read",
    "https://www.googleapis.com/auth/userinfo.email",
};
const QString kUnreachable = QStringLiteral(
    "The Health Connect bridge is not reachable. Connect your Android phone by USB (with USB debugging on) or "
    "Wi-Fi, or connect a Google account.");

QString redirectUri()
{
    return QStringLiteral("http://127.0.0.1:%1/callback").arg(kOAuthPort);
}

QByteArray callbackPage(bool ok, const QString &error)
{
    const QString body = ok ? QStringLiteral("<h2>✓ Google account connected</h2><p>You can close this tab and go back "
                                             "to Health &amp; Vitals.</p>")
                            : QStringLiteral("<h2>Sign-in failed</h2><p>%1</p>").arg(error.toHtmlEscaped());
    const QByteArray html = QStringLiteral("<!DOCTYPE html><html><head><meta charset='utf-8'><title>Health &amp; "
                                           "Vitals</title></head><body style='font-family:sans-serif;text-align:center;"
                                           "padding:60px'>%1</body></html>")
                                .arg(body)
                                .toUtf8();
    return "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: " +
           QByteArray::number(html.size()) + "\r\n\r\n" + html;
}

} // namespace

// ---------------------------------------------------------------- config

QString HealthSyncConfig::path()
{
    return paths::configDir() + QStringLiteral("/google_health.json");
}

HealthSyncConfig HealthSyncConfig::load()
{
    HealthSyncConfig c;
    QFile f(path());
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        c.clientId = o.value(QStringLiteral("client_id")).toString();
        c.clientSecret = o.value(QStringLiteral("client_secret")).toString();
        c.accessToken = o.value(QStringLiteral("access_token")).toString();
        c.refreshToken = o.value(QStringLiteral("refresh_token")).toString();
        c.expiresAt = o.value(QStringLiteral("expires_at")).toDouble();
        c.userEmail = o.value(QStringLiteral("user_email")).toString();
        c.autoSync = o.value(QStringLiteral("auto_sync_enabled")).toBool(true);
        c.lastSynced = o.value(QStringLiteral("last_synced")).toString();
        c.watermark = o.value(QStringLiteral("auto_sync_watermark")).toString();
    }
    if (!c.hasClient())
        c.discoverClient();
    return c;
}

void HealthSyncConfig::save() const
{
    QDir().mkpath(QFileInfo(path()).absolutePath());
    QJsonObject o;
    o[QStringLiteral("client_id")] = clientId;
    o[QStringLiteral("client_secret")] = clientSecret;
    o[QStringLiteral("access_token")] = accessToken;
    o[QStringLiteral("refresh_token")] = refreshToken;
    o[QStringLiteral("expires_at")] = expiresAt;
    o[QStringLiteral("user_email")] = userEmail;
    o[QStringLiteral("auto_sync_enabled")] = autoSync;
    o[QStringLiteral("last_synced")] = lastSynced;
    o[QStringLiteral("auto_sync_watermark")] = watermark;
    QFile f(path());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
        f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);  // holds OAuth tokens
    }
}

bool HealthSyncConfig::discoverClient()
{
    const QStringList dirs = {QDir::homePath() + QStringLiteral("/Downloads"), QFileInfo(path()).absolutePath()};
    for (const QString &dir : dirs) {
        QFileInfoList files = QDir(dir).entryInfoList({QStringLiteral("*client_secret*.json")}, QDir::Files, QDir::Time);
        for (const QFileInfo &fi : files) {
            QFile f(fi.absoluteFilePath());
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
            QJsonObject info = root.value(QStringLiteral("installed")).toObject();
            if (info.isEmpty())
                info = root.value(QStringLiteral("web")).toObject();
            const QString id = info.value(QStringLiteral("client_id")).toString();
            const QString secret = info.value(QStringLiteral("client_secret")).toString();
            if (!id.isEmpty() && !secret.isEmpty()) {
                clientId = id;
                clientSecret = secret;
                save();
                return true;
            }
        }
    }
    return false;
}

// ------------------------------------------------------------ HealthSync

HealthSync::HealthSync(QObject *parent)
    : QObject(parent), m_config(HealthSyncConfig::load()), m_net(new QNetworkAccessManager(this))
{
}

HealthSync::~HealthSync()
{
    if (m_oauthServer)
        m_oauthServer->close();
}

void HealthSync::runAdb(const QStringList &args, int timeoutMs, std::function<void(int, QString)> done)
{
    const QString adb = QStandardPaths::findExecutable(QStringLiteral("adb"));
    if (adb.isEmpty()) {
        done(-1, QString());
        return;
    }
    auto *proc = new QProcess(this);
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, proc, [proc] { proc->kill(); });
    connect(proc, &QProcess::finished, this, [proc, done](int code, QProcess::ExitStatus status) {
        const QString out = QString::fromUtf8(proc->readAllStandardOutput());
        proc->deleteLater();
        done(status == QProcess::NormalExit ? code : -1, out);
    });
    connect(proc, &QProcess::errorOccurred, this, [proc, done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            proc->deleteLater();
            done(-1, QString());
        }
    });
    proc->start(adb, args);
    timer->start(timeoutMs);
}

void HealthSync::httpProbe(const QString &url, std::function<void(bool)> done)
{
    QNetworkRequest req{QUrl(url + u'/')};
    req.setTransferTimeout(1500);
    req.setHeader(QNetworkRequest::UserAgentHeader, QByteArrayLiteral("HealthVitalsDesktop"));
    QNetworkReply *reply = m_net->get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            done(false);
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        done(o.value(QStringLiteral("status")).toString() == u"ok");
    });
}

void HealthSync::probeBridge(std::function<void(bool, QString)> done)
{
    const QString local = QStringLiteral("http://127.0.0.1:%1").arg(kBridgePort);
    auto finish = [this, done](bool ok, const QString &url) {
        emit bridgeChecked(ok);
        done(ok, url);
    };
    auto tryLan = [this, finish] {
        const QString lan = qEnvironmentVariable("HEALTH_BRIDGE_LAN_IP");
        if (lan.isEmpty()) {
            finish(false, QString());
            return;
        }
        const QString url = QStringLiteral("http://%1:%2").arg(lan).arg(kBridgePort);
        httpProbe(url, [finish, url](bool ok) { finish(ok, ok ? url : QString()); });
    };
    runAdb({QStringLiteral("devices")}, 5000, [this, local, finish, tryLan](int code, const QString &out) {
        QStringList serials;
        for (const QString &line : out.split(u'\n')) {
            const QStringList parts = line.split(u'\t');
            if (parts.size() == 2 && parts[1].trimmed() == u"device")
                serials << parts[0].trimmed();
        }
        std::stable_sort(serials.begin(), serials.end(), [](const QString &a, const QString &b) {
            return !a.startsWith(u"emulator-") && b.startsWith(u"emulator-");
        });
        if (code != 0 || serials.isEmpty()) {
            httpProbe(local, [local, finish, tryLan](bool ok) {
                if (ok)
                    finish(true, local);
                else
                    tryLan();
            });
            return;
        }
        const QString serial = serials.first();
        const QString port = QStringLiteral("tcp:%1").arg(kBridgePort);
        runAdb({QStringLiteral("-s"), serial, QStringLiteral("forward"), port, port}, 3000,
               [this, serial, local, finish, tryLan](int fwd, const QString &) {
                   if (fwd != 0) {
                       tryLan();
                       return;
                   }
                   httpProbe(local, [this, serial, local, finish, tryLan](bool ok) {
                       if (ok) {
                           finish(true, local);
                           return;
                       }
                       // Start the bridge service on the phone, then poll a few times.
                       runAdb({QStringLiteral("-s"), serial, QStringLiteral("shell"), QStringLiteral("am"),
                               QStringLiteral("start-foreground-service"), QStringLiteral("-n"),
                               QString::fromLatin1(kBridgeComponent)},
                              5000, [this, local, finish, tryLan](int started, const QString &) {
                                  if (started != 0) {
                                      tryLan();
                                      return;
                                  }
                                  auto attempts = std::make_shared<int>(0);
                                  auto poll = std::make_shared<std::function<void()>>();
                                  *poll = [this, local, finish, tryLan, attempts, poll] {
                                      httpProbe(local, [local, finish, tryLan, attempts, poll](bool ok) {
                                          if (ok) {
                                              finish(true, local);
                                          } else if (++*attempts < 5) {
                                              QTimer::singleShot(300, *poll);
                                          } else {
                                              tryLan();
                                          }
                                      });
                                  };
                                  QTimer::singleShot(300, *poll);
                              });
                   });
               });
    });
}

void HealthSync::sync(std::vector<Reading> readings, bool automatic)
{
    if (m_busy)
        return;
    std::vector<Reading> bp;
    const QDateTime mark = m_config.watermark.isEmpty() ? QDateTime() : fromStoredTimestamp(m_config.watermark);
    for (Reading &r : readings) {
        if (r.type != u"blood_pressure")
            continue;
        if (automatic && mark.isValid() && r.timestamp <= mark)
            continue;
        bp.push_back(std::move(r));
    }
    std::sort(bp.begin(), bp.end(), [](const Reading &a, const Reading &b) { return a.timestamp < b.timestamp; });
    if (bp.empty()) {
        if (!automatic)
            emit syncFinished(0, 0, QStringLiteral("No blood pressure readings to send."));
        return;
    }
    m_busy = true;
    m_automatic = automatic;
    m_queue = std::move(bp);
    m_index = 0;
    m_sent = m_failed = 0;
    m_lastError.clear();
    probeBridge([this](bool online, const QString &url) {
        m_bridgeUrl = online ? url : QString();
        if (!online && !m_config.isAuthenticated()) {
            m_busy = false;
            if (!m_automatic)
                emit syncFinished(0, int(m_queue.size()), kUnreachable);
            return;
        }
        emit status(QStringLiteral("Sending %1 reading%2…").arg(m_queue.size()).arg(m_queue.size() == 1 ? "" : "s"));
        sendNext();
    });
}

void HealthSync::sendNext()
{
    if (m_index >= m_queue.size()) {
        m_busy = false;
        if (m_sent > 0) {
            m_config.lastSynced = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
            m_config.save();
        }
        QString summary = QStringLiteral("Sent %1 reading%2 to %3.")
                              .arg(m_sent)
                              .arg(m_sent == 1 ? "" : "s")
                              .arg(m_bridgeUrl.isEmpty() ? QStringLiteral("Google Fit") : QStringLiteral("Health Connect"));
        if (m_failed > 0)
            summary += QStringLiteral(" %1 failed: %2").arg(m_failed).arg(m_lastError);
        emit syncFinished(m_sent, m_failed, summary);
        return;
    }
    const Reading &r = m_queue[m_index];
    if (!m_bridgeUrl.isEmpty())
        sendToBridge(r);
    else
        sendToFit(r);
}

void HealthSync::finishOne(bool ok, const QString &error)
{
    if (ok) {
        ++m_sent;
        const QString stamp = toStoredTimestamp(m_queue[m_index].timestamp);
        const QDateTime mark = fromStoredTimestamp(m_config.watermark);
        if (!mark.isValid() || m_queue[m_index].timestamp > mark)
            m_config.watermark = stamp;
    } else {
        ++m_failed;
        m_lastError = error;
    }
    ++m_index;
    QTimer::singleShot(0, this, &HealthSync::sendNext);
}

QNetworkReply *HealthSync::request(const QString &method, const QUrl &url, const QByteArray &body,
                                   const QByteArray &type, bool authorized)
{
    QNetworkRequest req(url);
    req.setTransferTimeout(12000);
    if (!type.isEmpty())
        req.setHeader(QNetworkRequest::ContentTypeHeader, type);
    if (authorized)
        req.setRawHeader("Authorization", "Bearer " + m_config.accessToken.toUtf8());
    return m_net->sendCustomRequest(req, method.toUtf8(), body);
}

void HealthSync::sendToBridge(const Reading &r)
{
    QJsonObject payload;
    payload[QStringLiteral("systolic")] = r.val1;
    payload[QStringLiteral("diastolic")] = r.val2.value_or(0);
    payload[QStringLiteral("pulse")] = r.val3.value_or(0);
    payload[QStringLiteral("timestamp")] = toStoredTimestamp(r.timestamp);
    QNetworkReply *reply = request(QStringLiteral("POST"), QUrl(m_bridgeUrl + QStringLiteral("/sync")),
                                   QJsonDocument(payload).toJson(QJsonDocument::Compact), "application/json", false);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        if (reply->error() == QNetworkReply::NoError && o.value(QStringLiteral("success")).toBool())
            finishOne(true, QString());
        else
            finishOne(false, o.value(QStringLiteral("error")).toString(reply->errorString()));
    });
}

void HealthSync::withToken(std::function<void(bool)> done)
{
    if (!m_config.accessToken.isEmpty() && QDateTime::currentSecsSinceEpoch() < m_config.expiresAt - 60) {
        done(true);
        return;
    }
    if (m_config.refreshToken.isEmpty() || !m_config.hasClient()) {
        done(false);
        return;
    }
    QUrlQuery form;
    form.addQueryItem(QStringLiteral("client_id"), m_config.clientId);
    form.addQueryItem(QStringLiteral("client_secret"), m_config.clientSecret);
    form.addQueryItem(QStringLiteral("refresh_token"), m_config.refreshToken);
    form.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("refresh_token"));
    QNetworkReply *reply = request(QStringLiteral("POST"), QUrl(kTokenUrl), form.toString(QUrl::FullyEncoded).toUtf8(),
                                   "application/x-www-form-urlencoded", false);
    connect(reply, &QNetworkReply::finished, this, [this, reply, done] {
        reply->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        if (reply->error() != QNetworkReply::NoError || o.value(QStringLiteral("access_token")).toString().isEmpty()) {
            done(false);
            return;
        }
        m_config.accessToken = o.value(QStringLiteral("access_token")).toString();
        m_config.expiresAt = QDateTime::currentSecsSinceEpoch() + o.value(QStringLiteral("expires_in")).toInt(3600);
        m_config.save();
        done(true);
    });
}

void HealthSync::ensureDataSource(const QString &type, const QString &stream, std::function<void(QString)> done)
{
    QJsonArray fields;
    if (type == u"com.google.blood_pressure") {
        fields = QJsonArray{QJsonObject{{"name", "systolic"}, {"format", "floatPoint"}},
                            QJsonObject{{"name", "diastolic"}, {"format", "floatPoint"}},
                            QJsonObject{{"name", "body_position"}, {"format", "integer"}, {"optional", true}},
                            QJsonObject{{"name", "blood_pressure_measurement_location"}, {"format", "integer"}, {"optional", true}}};
    } else {
        fields = QJsonArray{QJsonObject{{"name", "bpm"}, {"format", "floatPoint"}}};
    }
    const QJsonObject payload{
        {"dataStreamName", stream},
        {"type", "raw"},
        {"application", QJsonObject{{"name", "Health & Vitals"}, {"version", "4.0.0"}}},
        {"dataType", QJsonObject{{"name", type}, {"field", fields}}},
        {"device", QJsonObject{{"manufacturer", "Omron"}, {"model", "BP7350"}, {"type", "bloodPressureMonitor"},
                               {"uid", "health-vitals-bp"}, {"version", "1.0"}}},
    };
    QNetworkReply *reply = request(QStringLiteral("POST"), QUrl(kFitBase + QStringLiteral("/dataSources")),
                                   QJsonDocument(payload).toJson(QJsonDocument::Compact),
                                   "application/json;encoding=utf-8", true);
    connect(reply, &QNetworkReply::finished, this, [this, reply, type, stream, done] {
        reply->deleteLater();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        if (code == 200 || code == 201) {
            done(o.value(QStringLiteral("dataStreamId")).toString());
            return;
        }
        if (code != 409) {
            done(QString());
            return;
        }
        QNetworkReply *list = request(QStringLiteral("GET"),
                                      QUrl(kFitBase + QStringLiteral("/dataSources?dataTypeName=") + type), {}, {}, true);
        connect(list, &QNetworkReply::finished, this, [list, type, stream, done] {
            list->deleteLater();
            for (const QJsonValue &v : QJsonDocument::fromJson(list->readAll()).object().value(QStringLiteral("dataSource")).toArray()) {
                const QJsonObject src = v.toObject();
                if (src.value(QStringLiteral("dataStreamName")).toString() == stream ||
                    src.value(QStringLiteral("dataType")).toObject().value(QStringLiteral("name")).toString() == type) {
                    done(src.value(QStringLiteral("dataStreamId")).toString());
                    return;
                }
            }
            done(QString());
        });
    });
}

void HealthSync::patchDataset(const QString &sourceId, const QJsonObject &point, qint64 startNs, qint64 endNs,
                              std::function<void(bool, QString)> done)
{
    const QJsonObject dataset{{"dataSourceId", sourceId},
                              {"minStartTimeNs", QString::number(startNs)},
                              {"maxEndTimeNs", QString::number(endNs)},
                              {"point", QJsonArray{point}}};
    const QString url = QStringLiteral("%1/dataSources/%2/datasets/%3-%4")
                            .arg(kFitBase, QString::fromLatin1(QUrl::toPercentEncoding(sourceId)))
                            .arg(startNs)
                            .arg(endNs);
    QNetworkReply *reply = request(QStringLiteral("PATCH"), QUrl(url), QJsonDocument(dataset).toJson(QJsonDocument::Compact),
                                   "application/json;encoding=utf-8", true);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        done(code == 200 || code == 204, QStringLiteral("Google Fit returned %1").arg(code));
    });
}

void HealthSync::sendToFit(const Reading &r)
{
    withToken([this, r](bool ok) {
        if (!ok) {
            finishOne(false, QStringLiteral("The Google sign-in expired. Connect the account again."));
            return;
        }
        auto upload = [this, r] {
            const qint64 startNs = r.timestamp.toMSecsSinceEpoch() * 1000000LL;
            const qint64 endNs = startNs + 1000000000LL;
            const QJsonObject point{{"startTimeNanos", QString::number(startNs)},
                                    {"endTimeNanos", QString::number(endNs)},
                                    {"dataTypeName", "com.google.blood_pressure"},
                                    {"value", QJsonArray{QJsonObject{{"fpVal", r.val1}},
                                                         QJsonObject{{"fpVal", r.val2.value_or(0)}},
                                                         QJsonObject{{"intVal", 2}},
                                                         QJsonObject{{"intVal", 3}}}}};
            patchDataset(m_bpSource, point, startNs, endNs, [this, r, startNs, endNs](bool ok, const QString &err) {
                if (!ok) {
                    finishOne(false, err);
                    return;
                }
                if (!r.val3 || *r.val3 <= 0) {
                    finishOne(true, QString());
                    return;
                }
                auto pulse = [this, r, startNs, endNs] {
                    const QJsonObject hr{{"startTimeNanos", QString::number(startNs)},
                                         {"endTimeNanos", QString::number(endNs)},
                                         {"dataTypeName", "com.google.heart_rate.bpm"},
                                         {"value", QJsonArray{QJsonObject{{"fpVal", *r.val3}}}}};
                    patchDataset(m_hrSource, hr, startNs, endNs, [this](bool, const QString &) { finishOne(true, QString()); });
                };
                if (!m_hrSource.isEmpty()) {
                    pulse();
                } else {
                    ensureDataSource(QStringLiteral("com.google.heart_rate.bpm"), QStringLiteral("Health & Vitals Heart Rate"),
                                     [this, pulse](const QString &id) {
                                         m_hrSource = id;
                                         if (id.isEmpty())
                                             finishOne(true, QString());
                                         else
                                             pulse();
                                     });
                }
            });
        };
        if (!m_bpSource.isEmpty()) {
            upload();
            return;
        }
        ensureDataSource(QStringLiteral("com.google.blood_pressure"), QStringLiteral("Health & Vitals Blood Pressure"),
                         [this, upload](const QString &id) {
                             m_bpSource = id;
                             if (id.isEmpty())
                                 finishOne(false, QStringLiteral("Could not register the Google Fit data source."));
                             else
                                 upload();
                         });
    });
}

void HealthSync::startGoogleSignIn()
{
    if (!m_config.hasClient() && !m_config.discoverClient()) {
        emit signInFinished(false, QStringLiteral("Add your Google OAuth client first (API credentials)."));
        return;
    }
    if (m_oauthServer)
        m_oauthServer->close();
    auto *server = new QTcpServer(this);
    m_oauthServer = server;
    if (!server->listen(QHostAddress::LocalHost, kOAuthPort)) {
        emit signInFinished(false, QStringLiteral("Port %1 is busy, so the sign-in callback cannot be received.").arg(kOAuthPort));
        server->deleteLater();
        return;
    }
    connect(server, &QTcpServer::newConnection, this, [this, server] {
        while (QTcpSocket *socket = server->nextPendingConnection()) {
            connect(socket, &QTcpSocket::readyRead, this, [this, socket, server] {
                const QByteArray head = socket->readAll();
                const QList<QByteArray> parts = head.split(' ');
                if (parts.size() < 2 || !parts[1].startsWith("/callback")) {
                    socket->write("HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
                const QUrlQuery query(QUrl(QString::fromUtf8(parts[1])).query());
                const QString code = query.queryItemValue(QStringLiteral("code"));
                const QString error = query.queryItemValue(QStringLiteral("error"));
                socket->write(callbackPage(!code.isEmpty(), error.isEmpty() ? QStringLiteral("No authorization code.") : error));
                socket->disconnectFromHost();
                server->close();
                server->deleteLater();
                if (code.isEmpty())
                    emit signInFinished(false, error.isEmpty() ? QStringLiteral("Sign-in was cancelled.") : error);
                else
                    exchangeCode(code);
            });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    });
    QUrl url(kAuthUrl);
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("client_id"), m_config.clientId);
    q.addQueryItem(QStringLiteral("redirect_uri"), redirectUri());
    q.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
    q.addQueryItem(QStringLiteral("scope"), kScopes.join(u' '));
    q.addQueryItem(QStringLiteral("access_type"), QStringLiteral("offline"));
    q.addQueryItem(QStringLiteral("prompt"), QStringLiteral("consent"));
    url.setQuery(q);
    emit status(QStringLiteral("Finish signing in to Google in your browser…"));
    QDesktopServices::openUrl(url);
}

void HealthSync::exchangeCode(const QString &code)
{
    QUrlQuery form;
    form.addQueryItem(QStringLiteral("code"), code);
    form.addQueryItem(QStringLiteral("client_id"), m_config.clientId);
    form.addQueryItem(QStringLiteral("client_secret"), m_config.clientSecret);
    form.addQueryItem(QStringLiteral("redirect_uri"), redirectUri());
    form.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("authorization_code"));
    QNetworkReply *reply = request(QStringLiteral("POST"), QUrl(kTokenUrl), form.toString(QUrl::FullyEncoded).toUtf8(),
                                   "application/x-www-form-urlencoded", false);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        if (reply->error() != QNetworkReply::NoError || o.value(QStringLiteral("access_token")).toString().isEmpty()) {
            emit signInFinished(false, QStringLiteral("Google did not accept the sign-in: %1").arg(reply->errorString()));
            return;
        }
        m_config.accessToken = o.value(QStringLiteral("access_token")).toString();
        if (o.contains(QStringLiteral("refresh_token")))
            m_config.refreshToken = o.value(QStringLiteral("refresh_token")).toString();
        m_config.expiresAt = QDateTime::currentSecsSinceEpoch() + o.value(QStringLiteral("expires_in")).toInt(3600);
        m_config.save();
        QNetworkReply *info = request(QStringLiteral("GET"), QUrl(kUserInfoUrl), {}, {}, true);
        connect(info, &QNetworkReply::finished, this, [this, info] {
            info->deleteLater();
            m_config.userEmail = QJsonDocument::fromJson(info->readAll()).object().value(QStringLiteral("email")).toString();
            m_config.save();
            emit signInFinished(true, QStringLiteral("Google account connected."));
        });
    });
}

void HealthSync::signOut()
{
    m_config.accessToken.clear();
    m_config.refreshToken.clear();
    m_config.expiresAt = 0;
    m_config.userEmail.clear();
    m_bpSource.clear();
    m_hrSource.clear();
    m_config.save();
}

} // namespace hv::cloud
