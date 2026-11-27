// Health & Vitals: main window (review items P1, O4).
#pragma once

#include "ble/coordinator.h"
#include "cloud/healthsync.h"
#include "core/database.h"
#include "core/reminders.h"

#include <QMainWindow>
#include <vector>

class QButtonGroup;
class QComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTimer;

namespace hv::ui {

class DashboardView;
class HistoryView;
class TrendsView;
class DevicesView;
class SettingsView;
class RemindersView;
class MedicationsView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(Database &db, QWidget *parent = nullptr);
    ~MainWindow() override;

    // Renders every view into PNG files (used for visual checks).
    void saveScreenshots(const QString &directory);
    void showNotice(const QString &message);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    enum Page { Dashboard, History, Trends, Medications, Reminders, Devices, Settings, PageCount };
    void switchTo(int page);
    void logMeasurement(const QString &type);
    void setProfile(qint64 id);
    void refreshAll();
    void refreshProfiles();
    void checkReminders();
    void autoSync();

    Database &m_db;
    qint64 m_profileId = 1;
    ble::Coordinator *m_ble;
    cloud::HealthSync *m_sync;
    ReminderScheduler m_reminders;
    QComboBox *m_profileCombo;
    QButtonGroup *m_nav;
    std::vector<QPushButton *> m_navButtons;
    QStackedWidget *m_stack;
    QLabel *m_notice;
    DashboardView *m_dashboard;
    HistoryView *m_history;
    TrendsView *m_trends;
    DevicesView *m_devices;
    SettingsView *m_settings;
    RemindersView *m_remindersView;
    MedicationsView *m_medications;
    QTimer *m_reminderTimer;
    bool m_reminderOpen = false;
};

} // namespace hv::ui
