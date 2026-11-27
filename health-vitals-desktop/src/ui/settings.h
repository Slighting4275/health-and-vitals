// Health & Vitals: profiles, appearance, phone/cloud sync, data and about.
#pragma once

#include "cloud/healthsync.h"
#include "core/database.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace hv::ui {

class SettingsView : public QWidget {
    Q_OBJECT
public:
    SettingsView(Database &db, cloud::HealthSync &sync, QWidget *parent = nullptr);
    void refresh(qint64 profileId);

signals:
    void profileChanged(qint64 profileId);
    void dashboardChanged();
    void syncAllRequested();

private:
    QVBoxLayout *section(QVBoxLayout *parent, const QString &title, const QString &subtitle);
    void refreshSync();
    void addProfile();
    void backup();

    Database &m_db;
    cloud::HealthSync &m_sync;
    qint64 m_profileId = 0;
    QComboBox *m_profile;
    QLabel *m_profileInfo;
    QComboBox *m_theme;
    QLabel *m_hidden;
    QPushButton *m_restoreHidden;
    QLabel *m_bridge;
    QLabel *m_google;
    QPushButton *m_connect;
    QPushButton *m_disconnect;
    QCheckBox *m_autoSync;
    QPushButton *m_syncNow;
    QLabel *m_syncStatus;
    QLabel *m_dataPath;
};

} // namespace hv::ui
