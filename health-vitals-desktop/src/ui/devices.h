// Health & Vitals: meters and Bluetooth (review item O5).
#pragma once

#include "ble/coordinator.h"
#include "core/database.h"

#include <QDialog>
#include <QWidget>
#include <map>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;

namespace hv::ui {

class EmptyState;

// Add a device by hand (catalog or custom), or view and edit a saved one.
class DeviceDialog : public QDialog {
    Q_OBJECT
public:
    explicit DeviceDialog(const Device *existing, QWidget *parent = nullptr);
    Device device() const;

private:
    Device m_base;
    QComboBox *m_catalog = nullptr;
    QLineEdit *m_name;
    QLineEdit *m_model;
    QComboBox *m_category;
    QLineEdit *m_mac;
    QLineEdit *m_serial;
    QPlainTextEdit *m_details;
};

class DevicesView : public QWidget {
    Q_OBJECT
public:
    DevicesView(Database &db, ble::Coordinator &ble, QWidget *parent = nullptr);
    void refresh(qint64 profileId);

signals:
    void dataChanged();

private:
    void rebuildDevices();
    void rebuildDiscovered();
    void updatePower(bool powered);
    void showStatus(const QString &message, bool error = false);
    QWidget *deviceCard(const Device &device);

    Database &m_db;
    ble::Coordinator &m_ble;
    qint64 m_profileId = 0;
    QLabel *m_power;
    QPushButton *m_powerButton;
    QLabel *m_status;
    QWidget *m_deviceList;
    QVBoxLayout *m_deviceLayout;
    EmptyState *m_noDevices;
    QPushButton *m_scan;
    QLabel *m_scanHint;
    QWidget *m_found;
    QVBoxLayout *m_foundLayout;
    std::map<QString, ble::DiscoveredDevice> m_discovered;
    qint64 m_syncingId = 0;
};

} // namespace hv::ui
