#include "devices.h"

#include "ble/devices.h"
#include "theme.h"
#include "widgets.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QVBoxLayout>

namespace hv::ui {

namespace {

const QStringList kCategories = {"Blood Pressure Monitor", "Blood Glucose Meter",   "Pulse Oximeter",
                                 "Smart Weight Scale",     "Thermometer",           "Fitness & Heart Tracker",
                                 "Generic Medical Device"};

QString signalBars(std::optional<int> rssi)
{
    if (!rssi)
        return QStringLiteral("signal unknown");
    const int bars = *rssi >= -60 ? 4 : *rssi >= -70 ? 3 : *rssi >= -80 ? 2 : 1;
    return QStringLiteral("%1%2  %3 dBm")
        .arg(QString(bars, QChar(0x2582)), QString(4 - bars, QChar(0x2581)))
        .arg(*rssi);
}

} // namespace

// -------------------------------------------------------------- DeviceDialog

DeviceDialog::DeviceDialog(const Device *existing, QWidget *parent) : QDialog(parent)
{
    if (existing)
        m_base = *existing;
    setWindowTitle(existing ? QStringLiteral("Device details") : QStringLiteral("Add a device by hand"));
    setMinimumWidth(480);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(space::xl, space::xl, space::xl, space::xl);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(space::md);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    if (!existing) {
        m_catalog = new QComboBox(this);
        m_catalog->addItem(QStringLiteral("Custom device"), -1);
        for (int i = 0; i < int(ble::catalog().size()); ++i) {
            const ble::CatalogEntry &e = ble::catalog()[i];
            m_catalog->addItem(QStringLiteral("%1 (%2)").arg(e.model, e.category), i);
        }
        form->addRow(QStringLiteral("Start from"), m_catalog);
    }
    m_name = new QLineEdit(m_base.name, this);
    form->addRow(QStringLiteral("Name"), m_name);
    m_model = new QLineEdit(m_base.model, this);
    form->addRow(QStringLiteral("Model"), m_model);
    m_category = new QComboBox(this);
    m_category->addItems(kCategories);
    if (!m_base.category.isEmpty())
        m_category->setCurrentText(m_base.category);
    form->addRow(QStringLiteral("Type"), m_category);
    m_mac = new QLineEdit(m_base.macAddress, this);
    m_mac->setPlaceholderText(QStringLiteral("AA:BB:CC:DD:EE:FF"));
    m_mac->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9A-Fa-f:]{0,17}")), m_mac));
    form->addRow(QStringLiteral("Bluetooth address"), m_mac);
    m_serial = new QLineEdit(m_base.serialNumber, this);
    form->addRow(QStringLiteral("Serial number"), m_serial);
    m_details = new QPlainTextEdit(m_base.hardwareDetails, this);
    m_details->setMaximumHeight(110);
    form->addRow(QStringLiteral("Notes"), m_details);
    if (existing) {
        auto *info = makeLabel(QStringLiteral("Added %1 · last synced %2")
                                   .arg(formatDate(m_base.pairedAt), relativeTime(m_base.lastSynced)),
                               "caption", this);
        form->addRow(QString(), info);
    }
    layout->addLayout(form);

    if (m_catalog) {
        connect(m_catalog, &QComboBox::currentIndexChanged, this, [this] {
            const int i = m_catalog->currentData().toInt();
            if (i < 0)
                return;
            const ble::CatalogEntry &e = ble::catalog()[i];
            m_name->setText(e.model);
            m_model->setText(e.catalogNumber.isEmpty() ? e.model : e.catalogNumber);
            m_category->setCurrentText(e.category);
            m_details->setPlainText(e.hardwareDetails);
        });
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    QPushButton *save = buttons->button(QDialogButtonBox::Save);
    Theme::setRole(save, "primary");
    save->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (m_name->text().trimmed().isEmpty()) {
            m_name->setFocus();
            m_name->setPlaceholderText(QStringLiteral("A name is required"));
            return;
        }
        const QString mac = m_mac->text().trimmed();
        if (!mac.isEmpty() && !ble::isValidMac(mac)) {
            QMessageBox::warning(this, QStringLiteral("Bluetooth address"),
                                 QStringLiteral("Use six pairs of hex digits, like AA:BB:CC:DD:EE:FF."));
            m_mac->setFocus();
            return;
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

Device DeviceDialog::device() const
{
    Device d = m_base;
    d.name = m_name->text().trimmed();
    d.model = m_model->text().trimmed();
    d.category = m_category->currentText();
    d.macAddress = m_mac->text().trimmed().toUpper();
    d.serialNumber = m_serial->text().trimmed();
    d.hardwareDetails = m_details->toPlainText().trimmed();
    if (d.connectionType.isEmpty())
        d.connectionType = QStringLiteral("Bluetooth LE");
    return d;
}

// --------------------------------------------------------------- DevicesView

DevicesView::DevicesView(Database &db, ble::Coordinator &ble, QWidget *parent) : QWidget(parent), m_db(db), m_ble(ble)
{
    Theme::setRole(this, "page");
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(space::xl, space::xl, space::xl, space::lg);
    outer->setSpacing(space::lg);

    auto *header = new PageHeader(QStringLiteral("Devices"),
                                  QStringLiteral("Meters that sync over Bluetooth. Supported meters are picked up "
                                                 "automatically while this app is open."),
                                  this);
    auto *addManual = makeButton(QStringLiteral("Add by hand…"), nullptr, this);
    header->addAction(addManual);
    outer->addWidget(header);

    auto *powerRow = new QHBoxLayout;
    m_power = new QLabel(this);
    m_power->setTextFormat(Qt::RichText);
    powerRow->addWidget(m_power);
    m_powerButton = makeButton(QStringLiteral("Turn Bluetooth on"), "primary", this);
    m_powerButton->hide();
    powerRow->addWidget(m_powerButton);
    powerRow->addStretch();
    outer->addLayout(powerRow);

    m_status = makeLabel(QString(), "secondary", this);
    m_status->setWordWrap(true);
    m_status->hide();
    outer->addWidget(m_status);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget(scroll);
    auto *b = new QVBoxLayout(body);
    b->setContentsMargins(0, 0, space::xs, 0);
    b->setSpacing(space::md);

    b->addWidget(makeLabel(QStringLiteral("MY DEVICES"), "overline", body));
    m_deviceList = new QWidget(body);
    m_deviceLayout = new QVBoxLayout(m_deviceList);
    m_deviceLayout->setContentsMargins(0, 0, 0, 0);
    m_deviceLayout->setSpacing(space::sm);
    b->addWidget(m_deviceList);
    m_noDevices = new EmptyState(QStringLiteral("No devices yet"),
                                 QStringLiteral("Turn your meter on, then scan below to find it."),
                                 QStringLiteral("Scan for devices"), body);
    b->addWidget(m_noDevices);

    b->addSpacing(space::md);
    auto *scanRow = new QHBoxLayout;
    scanRow->addWidget(makeLabel(QStringLiteral("FIND A NEW DEVICE"), "overline", body));
    scanRow->addStretch();
    m_scan = makeButton(QStringLiteral("Scan"), "primary", body);
    scanRow->addWidget(m_scan);
    b->addLayout(scanRow);
    m_scanHint = makeLabel(QStringLiteral("Put the meter in pairing mode (for the Contour, hold the Up button until the "
                                          "blue light flashes), then scan."),
                           "caption", body);
    m_scanHint->setWordWrap(true);
    b->addWidget(m_scanHint);
    m_found = new QWidget(body);
    m_foundLayout = new QVBoxLayout(m_found);
    m_foundLayout->setContentsMargins(0, 0, 0, 0);
    m_foundLayout->setSpacing(space::sm);
    b->addWidget(m_found);

    b->addSpacing(space::md);
    auto *helpToggle = makeButton(QStringLiteral("▸ How syncing works"), "quiet", body);
    helpToggle->setCheckable(true);
    b->addWidget(helpToggle, 0, Qt::AlignLeft);
    auto *help = new QLabel(
        QStringLiteral(
            "<p><b>Omron blood pressure monitors (BP7350 and similar).</b> While Health &amp; Vitals is open it "
            "watches for the monitor. Take a reading and leave the monitor where it is: it turns Bluetooth on by "
            "itself when the measurement finishes, and the result is saved. <i>Sync now</i> does the same on "
            "demand. The saved pairing is reused, the monitor's clock is set, and stored records are requested.</p>"
            "<p><b>Ascensia Contour Next GEN (7383 / 7902H).</b> Pair once: hold the Up button until the blue light "
            "flashes, then choose <i>Sync now</i> and confirm the code on the meter. After that, turning the meter "
            "on or taking a reading is enough. Results arrive through the standard Bluetooth Glucose Service "
            "(0x1808) and Record Access Control Point (0x2A52). The meter does not know whether you ate, so add a "
            "meal tag in History to compare against the right target. Support: Ascensia Diabetes Care, "
            "1-800-348-8100.</p>"),
        body);
    help->setWordWrap(true);
    help->setTextFormat(Qt::RichText);
    help->hide();
    b->addWidget(help);
    connect(helpToggle, &QPushButton::toggled, this, [help, helpToggle](bool open) {
        help->setVisible(open);
        helpToggle->setText(open ? QStringLiteral("▾ How syncing works") : QStringLiteral("▸ How syncing works"));
    });
    b->addStretch();
    scroll->setWidget(body);
    outer->addWidget(scroll, 1);

    connect(addManual, &QPushButton::clicked, this, [this] {
        DeviceDialog dialog(nullptr, this);
        if (dialog.exec() == QDialog::Accepted) {
            m_ble.saveDevice(dialog.device(), !dialog.device().macAddress.isEmpty());
            rebuildDevices();
        }
    });
    connect(m_powerButton, &QPushButton::clicked, &m_ble, &ble::Coordinator::powerOn);
    connect(m_scan, &QPushButton::clicked, this, [this] {
        m_discovered.clear();
        rebuildDiscovered();
        m_scan->setEnabled(false);
        m_scan->setText(QStringLiteral("Scanning…"));
        m_ble.startScan(10);
    });
    connect(m_noDevices, &EmptyState::actionTriggered, m_scan, &QPushButton::click);
    connect(&m_ble, &ble::Coordinator::deviceDiscovered, this, [this](const ble::DiscoveredDevice &d) {
        if (d.mac.isEmpty())
            return;
        m_discovered[d.mac] = d;
        rebuildDiscovered();
    });
    connect(&m_ble, &ble::Coordinator::scanFinished, this, [this] {
        m_scan->setEnabled(true);
        m_scan->setText(QStringLiteral("Scan again"));
        if (m_discovered.empty())
            showStatus(QStringLiteral("Nothing found. Make sure the meter is on and in pairing mode, then scan again."));
    });
    connect(&m_ble, &ble::Coordinator::powerChanged, this, &DevicesView::updatePower);
    connect(&m_ble, &ble::Coordinator::devicesChanged, this, &DevicesView::rebuildDevices);
    connect(&m_ble, &ble::Coordinator::statusMessage, this, [this](const QString &m) { showStatus(m); });
    connect(&m_ble, &ble::Coordinator::syncStarted, this, [this](qint64 id, bool quiet) {
        if (!quiet) {
            m_syncingId = id;
            rebuildDevices();
        }
    });
    connect(&m_ble, &ble::Coordinator::syncFinished, this,
            [this](qint64 id, int fresh, const QString &error, bool quiet) {
                m_syncingId = 0;
                rebuildDevices();
                if (quiet)
                    return;
                if (!error.isEmpty())
                    showStatus(error, true);
                else
                    showStatus(fresh == 0 ? QStringLiteral("Synced. No new readings.")
                                          : QStringLiteral("Synced %1 new reading%2.").arg(fresh).arg(fresh == 1 ? "" : "s"));
            });
    connect(&m_ble, &ble::Coordinator::readingsSaved, this, &DevicesView::dataChanged);
}

void DevicesView::showStatus(const QString &message, bool error)
{
    const ToneColors &tone = Theme::instance().palette().tone(error ? Tone::Danger : Tone::Info);
    m_status->setText(QStringLiteral("%1  %2").arg(tone.glyph, message));
    m_status->setVisible(!message.isEmpty());
}

void DevicesView::updatePower(bool powered)
{
    const Palette &pal = Theme::instance().palette();
    if (!m_ble.available()) {
        m_power->setText(QStringLiteral("<span style='color:%1'>‼</span>&nbsp; Bluetooth service not found. Is "
                                        "bluetoothd running?")
                             .arg(pal.danger.text.name()));
        m_powerButton->hide();
        m_scan->setEnabled(false);
        return;
    }
    const ToneColors &tone = powered ? pal.good : pal.warning;
    m_power->setText(QStringLiteral("<span style='color:%1'>%2</span>&nbsp; Bluetooth is %3")
                         .arg(tone.text.name(), tone.glyph, powered ? QStringLiteral("on") : QStringLiteral("off")));
    m_powerButton->setVisible(!powered);
    m_scan->setEnabled(powered);
}

void DevicesView::refresh(qint64 profileId)
{
    m_profileId = profileId;
    m_ble.setProfile(profileId);
    updatePower(m_ble.available() && m_ble.isPowered());
    rebuildDevices();
}

QWidget *DevicesView::deviceCard(const Device &device)
{
    auto *card = makeCard("panel", m_deviceList);
    auto *row = new QHBoxLayout(card);
    row->setContentsMargins(space::lg, space::md, space::md, space::md);
    row->setSpacing(space::md);
    auto *icon = new QLabel(card);
    icon->setPixmap(assetIcon(deviceIconFile(device.category)).pixmap(32, 32));
    row->addWidget(icon);
    auto *text = new QVBoxLayout;
    text->setSpacing(2);
    text->addWidget(makeLabel(device.name, "section", card));
    const bool auto_ = ble::autoSyncEligible(device.macAddress, device.name, device.model);
    QString line = device.category;
    if (m_syncingId == device.id)
        line += QStringLiteral("  ·  syncing now…");
    else
        line += QStringLiteral("  ·  synced %1").arg(relativeTime(device.lastSynced));
    auto *sub = makeLabel(line, "secondary", card);
    sub->setToolTip(device.lastSynced.isValid() ? formatWhen(device.lastSynced) : QString());
    text->addWidget(sub);
    if (auto_)
        text->addWidget(makeLabel(QStringLiteral("✓ Picks up new readings automatically"), "caption", card));
    else if (device.macAddress.isEmpty())
        text->addWidget(makeLabel(QStringLiteral("No Bluetooth address; readings are logged by hand"), "caption", card));
    row->addLayout(text, 1);

    auto *sync = makeButton(QStringLiteral("Sync now"), "primary", card);
    sync->setEnabled(!device.macAddress.isEmpty() && m_syncingId == 0 && m_ble.available());
    connect(sync, &QPushButton::clicked, this, [this, device] {
        showStatus(QStringLiteral("Syncing %1…").arg(device.name));
        m_ble.syncDevice(device, false);
    });
    row->addWidget(sync);
    auto *details = makeButton(QStringLiteral("Details…"), nullptr, card);
    connect(details, &QPushButton::clicked, this, [this, device] {
        DeviceDialog dialog(&device, this);
        if (dialog.exec() == QDialog::Accepted) {
            m_db.updateDevice(dialog.device());
            rebuildDevices();
        }
    });
    row->addWidget(details);
    auto *remove = makeButton(QStringLiteral("Remove…"), "quiet", card);
    connect(remove, &QPushButton::clicked, this, [this, device] {
        QMessageBox box(QMessageBox::Question, QStringLiteral("Remove device?"),
                        QStringLiteral("Remove %1? Its readings stay in your history. The Bluetooth pairing is "
                                       "forgotten, so you will pair again to sync it.")
                            .arg(device.name),
                        QMessageBox::NoButton, this);
        QPushButton *yes = box.addButton(QStringLiteral("Remove"), QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == yes)
            m_ble.removeDevice(device);
    });
    row->addWidget(remove);
    return card;
}

void DevicesView::rebuildDevices()
{
    while (QLayoutItem *item = m_deviceLayout->takeAt(0)) {
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }
    const std::vector<Device> devices = m_db.listDevices(m_profileId);
    for (const Device &d : devices)
        m_deviceLayout->addWidget(deviceCard(d));
    m_deviceList->setVisible(!devices.empty());
    m_noDevices->setVisible(devices.empty());
    rebuildDiscovered();
}

void DevicesView::rebuildDiscovered()
{
    while (QLayoutItem *item = m_foundLayout->takeAt(0)) {
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }
    QStringList saved;
    for (const Device &d : m_db.listDevices(m_profileId))
        saved << d.macAddress.toUpper();
    std::vector<ble::DiscoveredDevice> list;
    for (const auto &[mac, d] : m_discovered) {
        if (!saved.contains(mac.toUpper()))
            list.push_back(d);
    }
    std::sort(list.begin(), list.end(), [](const ble::DiscoveredDevice &a, const ble::DiscoveredDevice &b) {
        if (a.medical != b.medical)
            return a.medical;
        return a.rssi.value_or(-200) > b.rssi.value_or(-200);
    });
    int shown = 0;
    for (const ble::DiscoveredDevice &d : list) {
        if (!d.medical && shown >= 12)
            break;
        auto *card = makeCard("panel", m_found);
        auto *row = new QHBoxLayout(card);
        row->setContentsMargins(space::lg, space::sm, space::md, space::sm);
        auto *text = new QVBoxLayout;
        text->setSpacing(2);
        text->addWidget(makeLabel(d.name, d.medical ? "section" : nullptr, card));
        text->addWidget(makeLabel(QStringLiteral("%1  ·  %2").arg(d.kind, signalBars(d.rssi)), "caption", card));
        row->addLayout(text, 1);
        auto *add = makeButton(d.medical ? QStringLiteral("Add and pair") : QStringLiteral("Add"),
                               d.medical ? "primary" : nullptr, card);
        connect(add, &QPushButton::clicked, this, [this, d] {
            Device dev;
            dev.name = d.name;
            dev.model = d.model;
            dev.macAddress = d.mac.toUpper();
            dev.category = d.kind == u"Generic Bluetooth Device" ? QStringLiteral("Generic Medical Device") : d.kind;
            dev.connectionType = QStringLiteral("Bluetooth LE");
            m_ble.saveDevice(dev, true);
        });
        row->addWidget(add);
        m_foundLayout->addWidget(card);
        ++shown;
    }
    m_found->setVisible(shown > 0);
}

} // namespace hv::ui
