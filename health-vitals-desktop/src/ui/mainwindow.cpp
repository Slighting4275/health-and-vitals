#include "mainwindow.h"

#include "care.h"
#include "dashboard.h"
#include "devices.h"
#include "history.h"
#include "logdialog.h"
#include "settings.h"
#include "theme.h"
#include "trends.h"
#include "widgets.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace hv::ui {

MainWindow::MainWindow(Database &db, QWidget *parent)
    : QMainWindow(parent), m_db(db), m_reminders(db)
{
    setWindowTitle(QStringLiteral("Health & Vitals"));
    setWindowIcon(assetIcon(QStringLiteral("health_vitals_icon.png")));
    resize(1240, 800);
    setMinimumSize(900, 620);

    const std::vector<Profile> profiles = m_db.listProfiles();
    const qint64 saved = m_db.setting(QStringLiteral("active_profile"), QStringLiteral("0")).toLongLong();
    m_profileId = profiles.empty() ? 1 : profiles.front().id;
    for (const Profile &p : profiles) {
        if (p.id == saved)
            m_profileId = saved;
    }

    m_ble = new ble::Coordinator(m_db, this);
    m_ble->setProfile(m_profileId);
    m_sync = new cloud::HealthSync(this);

    auto *central = new QWidget(this);
    auto *row = new QHBoxLayout(central);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);

    // Sidebar
    auto *sidebar = makeCard("sidebar", central);
    sidebar->setFixedWidth(232);
    auto *side = new QVBoxLayout(sidebar);
    side->setContentsMargins(space::lg, space::xl, space::lg, space::lg);
    side->setSpacing(space::xs);
    auto *logo = new QLabel(sidebar);
    const QPixmap logoPix(assetsDir() + QStringLiteral("/health_vitals_logo.png"));
    if (!logoPix.isNull())
        logo->setPixmap(logoPix.scaled(196, 40, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    else
        logo->setText(QStringLiteral("Health & Vitals"));
    logo->setAccessibleName(QStringLiteral("Health & Vitals"));
    side->addWidget(logo);
    side->addSpacing(space::md);

    auto *profileBox = makeCard("profileBox", sidebar);
    auto *pb = new QVBoxLayout(profileBox);
    pb->setContentsMargins(space::md, space::sm, space::md, space::sm);
    pb->setSpacing(2);
    pb->addWidget(makeLabel(QStringLiteral("PROFILE"), "overline", profileBox));
    m_profileCombo = new QComboBox(profileBox);
    m_profileCombo->setAccessibleName(QStringLiteral("Active profile"));
    pb->addWidget(m_profileCombo);
    side->addWidget(profileBox);
    side->addSpacing(space::md);

    m_nav = new QButtonGroup(this);
    m_nav->setExclusive(true);
    struct Item {
        Page page;
        const char *text;
        const char *icon;
    };
    // O4: grouped by what people do; the text has no '&' (P1).
    const Item track[] = {{Dashboard, "Dashboard", "tab_icon_home.png"},
                          {History, "History", "tab_icon_history.png"},
                          {Trends, "Trends", "tab_icon_reports.png"},
                          {Medications, "Medications", "icon_medication.png"},
                          {Reminders, "Reminders", "icon_bell.png"}};
    const Item system[] = {{Devices, "Devices", "tab_icon_devices.png"}, {Settings, "Settings", "tab_icon_menu.png"}};
    m_navButtons.resize(PageCount);
    auto addNav = [&](const Item &item) {
        auto *b = makeButton(QString::fromLatin1(item.text), "nav", sidebar);
        b->setCheckable(true);
        b->setProperty("iconFile", QString::fromLatin1(item.icon));
        b->setIconSize(QSize(20, 20));
        b->setToolTip(QStringLiteral("%1 (Ctrl+%2)").arg(QString::fromLatin1(item.text)).arg(int(item.page) + 1));
        m_nav->addButton(b, item.page);
        m_navButtons[item.page] = b;
        side->addWidget(b);
        auto *shortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + int(item.page))), this);
        connect(shortcut, &QShortcut::activated, this, [this, page = item.page] { switchTo(page); });
    };
    side->addWidget(makeLabel(QStringLiteral("TRACK"), "overline", sidebar));
    for (const Item &i : track)
        addNav(i);
    side->addSpacing(space::md);
    side->addWidget(makeLabel(QStringLiteral("SYSTEM"), "overline", sidebar));
    for (const Item &i : system)
        addNav(i);
    side->addStretch();
    auto *quickLog = makeButton(QStringLiteral("+ Log measurement"), "primary", sidebar);
    quickLog->setToolTip(QStringLiteral("Log a measurement (Ctrl+N)"));
    side->addWidget(quickLog);
#ifdef __FILC__
    auto *version = makeLabel(QStringLiteral("v%1 · Fil-C build").arg(QStringLiteral(HV_VERSION)), "caption", sidebar);
#else
    auto *version = makeLabel(QStringLiteral("v%1").arg(QStringLiteral(HV_VERSION)), "caption", sidebar);
#endif
    version->setAlignment(Qt::AlignCenter);
    side->addWidget(version);
    row->addWidget(sidebar);

    // Content
    auto *content = new QWidget(central);
    auto *cl = new QVBoxLayout(content);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(0);
    m_notice = makeLabel(QString(), "secondary", content);
    m_notice->setContentsMargins(space::xl, space::sm, space::xl, 0);
    m_notice->setWordWrap(true);
    m_notice->hide();
    cl->addWidget(m_notice);
    m_stack = new QStackedWidget(content);
    m_dashboard = new DashboardView(m_db, m_stack);
    m_history = new HistoryView(m_db, m_stack);
    m_trends = new TrendsView(m_db, m_stack);
    m_medications = new MedicationsView(m_db, m_stack);
    m_remindersView = new RemindersView(m_db, m_stack);
    m_devices = new DevicesView(m_db, *m_ble, m_stack);
    m_settings = new SettingsView(m_db, *m_sync, m_stack);
    for (QWidget *w : std::initializer_list<QWidget *>{m_dashboard, m_history, m_trends, m_medications,
                                                       m_remindersView, m_devices, m_settings})
        m_stack->addWidget(w);
    cl->addWidget(m_stack, 1);
    row->addWidget(content, 1);
    setCentralWidget(central);

    // Wiring
    connect(m_nav, &QButtonGroup::idClicked, this, &MainWindow::switchTo);
    connect(quickLog, &QPushButton::clicked, this, [this] { logMeasurement(QString()); });
    new QShortcut(QKeySequence::New, this, [this] { logMeasurement(QString()); });
    connect(m_profileCombo, &QComboBox::activated, this,
            [this] { setProfile(m_profileCombo->currentData().toLongLong()); });
    connect(m_dashboard, &DashboardView::logRequested, this, &MainWindow::logMeasurement);
    connect(m_dashboard, &DashboardView::trendsRequested, this, [this](const QString &type) {
        m_trends->selectVital(type);
        switchTo(Trends);
    });
    connect(m_dashboard, &DashboardView::historyRequested, this, [this](const QString &type) {
        m_history->selectType(type);
        switchTo(History);
    });
    connect(m_dashboard, &DashboardView::remindersRequested, this, [this] { switchTo(Reminders); });
    connect(m_dashboard, &DashboardView::devicesRequested, this, [this] { switchTo(Devices); });
    connect(m_history, &HistoryView::logRequested, this, &MainWindow::logMeasurement);
    connect(m_history, &HistoryView::dataChanged, this, &MainWindow::refreshAll);
    connect(m_devices, &DevicesView::dataChanged, this, [this] {
        refreshAll();
        autoSync();
    });
    connect(m_settings, &SettingsView::profileChanged, this, &MainWindow::setProfile);
    connect(m_settings, &SettingsView::dashboardChanged, this, [this] { m_dashboard->refresh(m_profileId); });
    connect(m_settings, &SettingsView::syncAllRequested, this,
            [this] { m_sync->sync(m_db.allReadings(m_profileId, QStringLiteral("blood_pressure"), 100000), false); });
    connect(m_remindersView, &RemindersView::changed, this, [this] { m_dashboard->refresh(m_profileId); });
    connect(m_medications, &MedicationsView::changed, this, [this] { m_remindersView->refresh(m_profileId); });

    m_reminderTimer = new QTimer(this);
    m_reminderTimer->setInterval(30000);
    connect(m_reminderTimer, &QTimer::timeout, this, &MainWindow::checkReminders);
    m_reminderTimer->start();
    QTimer::singleShot(2000, this, &MainWindow::checkReminders);

    auto retintNav = [this] {
        const Palette &pal = Theme::instance().palette();
        for (QPushButton *button : m_navButtons) {
            const QString file = button->property("iconFile").toString();
            QIcon icon;
            icon.addPixmap(tintedIcon(file, pal.textSecondary).pixmap(40, 40), QIcon::Normal, QIcon::Off);
            icon.addPixmap(tintedIcon(file, pal.onAccent).pixmap(40, 40), QIcon::Normal, QIcon::On);
            button->setIcon(icon);
        }
    };
    retintNav();
    connect(&Theme::instance(), &Theme::changed, this, retintNav);

    refreshProfiles();
    refreshAll();
    switchTo(Dashboard);
}

MainWindow::~MainWindow() = default;

void MainWindow::showNotice(const QString &message)
{
    m_notice->setText(message);
    m_notice->setVisible(!message.isEmpty());
    if (!message.isEmpty())
        QTimer::singleShot(15000, m_notice, &QLabel::hide);
}

void MainWindow::switchTo(int page)
{
    if (page < 0 || page >= PageCount)
        return;
    m_stack->setCurrentIndex(page);
    m_navButtons[page]->setChecked(true);
    switch (page) {
    case Dashboard: m_dashboard->refresh(m_profileId); break;
    case History: m_history->refresh(m_profileId); break;
    case Trends: m_trends->refresh(m_profileId); break;
    case Medications: m_medications->refresh(m_profileId); break;
    case Reminders: m_remindersView->refresh(m_profileId); break;
    case Devices: m_devices->refresh(m_profileId); break;
    case Settings: m_settings->refresh(m_profileId); break;
    default: break;
    }
}

void MainWindow::logMeasurement(const QString &type)
{
    // O3: default to the type logged last.
    const QString initial = type.isEmpty()
                                ? m_db.setting(QStringLiteral("last_logged_type"), QStringLiteral("blood_pressure"))
                                : type;
    double height = 175.0;
    if (const auto p = m_db.profile(m_profileId))
        height = p->heightCm;
    LogDialog dialog(m_profileId, initial, height, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const Reading r = dialog.reading();
    m_db.addReading(r);
    m_db.setSetting(QStringLiteral("last_logged_type"), r.type);
    refreshAll();
    if (r.type == u"blood_pressure")
        autoSync();
}

void MainWindow::setProfile(qint64 id)
{
    m_profileId = id;
    m_db.setSetting(QStringLiteral("active_profile"), QString::number(id));
    m_ble->setProfile(id);
    refreshProfiles();
    refreshAll();
}

void MainWindow::refreshProfiles()
{
    m_profileCombo->clear();
    for (const Profile &p : m_db.listProfiles()) {
        m_profileCombo->addItem(p.name, p.id);
        if (p.id == m_profileId)
            m_profileCombo->setCurrentIndex(m_profileCombo->count() - 1);
    }
}

void MainWindow::refreshAll()
{
    m_dashboard->refresh(m_profileId);
    m_history->refresh(m_profileId);
    m_trends->refresh(m_profileId);
    m_medications->refresh(m_profileId);
    m_remindersView->refresh(m_profileId);
    m_devices->refresh(m_profileId);
    m_settings->refresh(m_profileId);
}

void MainWindow::autoSync()
{
    if (!m_sync->config().autoSync || m_sync->isBusy())
        return;
    m_sync->sync(m_db.allReadings(m_profileId, QStringLiteral("blood_pressure"), 200), true);
}

void MainWindow::checkReminders()
{
    if (m_reminderOpen)
        return;
    m_reminderOpen = true;
    const int processed = m_reminders.processDue(m_profileId, QDateTime::currentDateTime(), [this](const Reminder &r) {
        QMessageBox box(this);
        box.setWindowTitle(QStringLiteral("Reminder"));
        box.setIcon(QMessageBox::Information);
        const QTime t = QTime::fromString(r.timeHhmm, QStringLiteral("HH:mm"));
        box.setText(QStringLiteral("<b>%1</b>").arg(r.title.toHtmlEscaped()));
        box.setInformativeText(QStringLiteral("%1%2")
                                   .arg(QLocale(QLocale::English).toString(t, QStringLiteral("h:mm AP")),
                                        r.subject.isEmpty() ? QString() : QStringLiteral(" · ") + r.subject));
        QPushButton *done = box.addButton(QStringLiteral("Done"), QMessageBox::AcceptRole);
        QPushButton *snooze = box.addButton(QStringLiteral("Snooze 15 min"), QMessageBox::ActionRole);
        box.addButton(QStringLiteral("Dismiss"), QMessageBox::RejectRole);
        box.setDefaultButton(done);
        box.exec();
        if (box.clickedButton() == done)
            return ReminderChoice::Done;
        if (box.clickedButton() == snooze)
            return ReminderChoice::Snooze;
        return ReminderChoice::Dismiss;
    });
    m_reminderOpen = false;
    if (processed > 0) {
        m_remindersView->refresh(m_profileId);
        m_medications->refresh(m_profileId);
        m_dashboard->refresh(m_profileId);
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    m_reminderTimer->stop();
    m_ble->shutdown();
    QMainWindow::closeEvent(event);
}

void MainWindow::saveScreenshots(const QString &directory)
{
    QDir().mkpath(directory);
    static const char *names[] = {"dashboard", "history", "trends", "medications", "reminders", "devices", "settings"};
    for (int page = 0; page < PageCount; ++page) {
        switchTo(page);
        for (int i = 0; i < 5; ++i)
            QApplication::processEvents();
        grab().save(QStringLiteral("%1/%2_%3.png").arg(directory).arg(page).arg(QString::fromLatin1(names[page])));
    }
    switchTo(Dashboard);
}

} // namespace hv::ui
