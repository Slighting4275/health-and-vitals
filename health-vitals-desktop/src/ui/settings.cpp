#include "settings.h"

#include "core/paths.h"
#include "theme.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

namespace hv::ui {

SettingsView::SettingsView(Database &db, cloud::HealthSync &sync, QWidget *parent)
    : QWidget(parent), m_db(db), m_sync(sync)
{
    Theme::setRole(this, "page");
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(space::xl, space::xl, space::xl, space::lg);
    outer->setSpacing(space::lg);
    outer->addWidget(new PageHeader(QStringLiteral("Settings"), QString(), this));

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget(scroll);
    auto *b = new QVBoxLayout(body);
    b->setContentsMargins(0, 0, space::xs, 0);
    b->setSpacing(space::lg);

    // Profiles
    QVBoxLayout *profiles = section(b, QStringLiteral("Profile"), QStringLiteral("Whose readings you are looking at."));
    auto *prow = new QHBoxLayout;
    m_profile = new QComboBox(body);
    m_profile->setAccessibleName(QStringLiteral("Profile"));
    m_profile->setMinimumWidth(220);
    prow->addWidget(m_profile);
    auto *newProfile = makeButton(QStringLiteral("+ New profile…"), nullptr, body);
    prow->addWidget(newProfile);
    prow->addStretch();
    profiles->addLayout(prow);
    m_profileInfo = makeLabel(QString(), "caption", body);
    profiles->addWidget(m_profileInfo);
    connect(m_profile, &QComboBox::activated, this, [this] { emit profileChanged(m_profile->currentData().toLongLong()); });
    connect(newProfile, &QPushButton::clicked, this, &SettingsView::addProfile);

    // Appearance (O6)
    QVBoxLayout *look = section(b, QStringLiteral("Appearance"), QStringLiteral("Light, dark, or follow the desktop."));
    m_theme = new QComboBox(body);
    m_theme->setAccessibleName(QStringLiteral("Theme"));
    m_theme->addItem(QStringLiteral("Match the system"), QStringLiteral("system"));
    m_theme->addItem(QStringLiteral("Light"), QStringLiteral("light"));
    m_theme->addItem(QStringLiteral("Dark"), QStringLiteral("dark"));
    m_theme->setMaximumWidth(240);
    look->addWidget(m_theme);
    connect(m_theme, &QComboBox::activated, this, [this] {
        const QString mode = m_theme->currentData().toString();
        m_db.setSetting(QStringLiteral("theme"), mode);
        Theme::instance().setMode(Theme::modeFromName(mode));
    });

    // Dashboard
    QVBoxLayout *dash = section(b, QStringLiteral("Dashboard"), QStringLiteral("Hidden vitals keep their readings."));
    m_hidden = makeLabel(QString(), "secondary", body);
    dash->addWidget(m_hidden);
    m_restoreHidden = makeButton(QStringLiteral("Show all hidden vitals"), nullptr, body);
    dash->addWidget(m_restoreHidden, 0, Qt::AlignLeft);
    connect(m_restoreHidden, &QPushButton::clicked, this, [this] {
        m_db.setSetting(QStringLiteral("dashboard.hidden.%1").arg(m_profileId), QString());
        refresh(m_profileId);
        emit dashboardChanged();
    });

    // Phone and cloud
    QVBoxLayout *cloud = section(b, QStringLiteral("Phone and cloud sync"),
                                 QStringLiteral("Send blood pressure and pulse to Android Health Connect through the "
                                                "Health & Vitals Bridge app (USB or Wi-Fi), or to Google Fit."));
    m_bridge = new QLabel(body);
    m_bridge->setTextFormat(Qt::RichText);
    cloud->addWidget(m_bridge);
    m_google = new QLabel(body);
    m_google->setTextFormat(Qt::RichText);
    m_google->setWordWrap(true);
    cloud->addWidget(m_google);
    auto *crow = new QHBoxLayout;
    m_syncNow = makeButton(QStringLiteral("Sync all now"), "primary", body);
    crow->addWidget(m_syncNow);
    auto *check = makeButton(QStringLiteral("Check phone"), nullptr, body);
    crow->addWidget(check);
    m_connect = makeButton(QStringLiteral("Connect Google account…"), nullptr, body);
    crow->addWidget(m_connect);
    m_disconnect = makeButton(QStringLiteral("Disconnect Google"), "quiet", body);
    crow->addWidget(m_disconnect);
    auto *credentials = makeButton(QStringLiteral("API credentials…"), "quiet", body);
    crow->addWidget(credentials);
    crow->addStretch();
    cloud->addLayout(crow);
    m_autoSync = new QCheckBox(QStringLiteral("Send new blood pressure readings automatically"), body);
    cloud->addWidget(m_autoSync);
    m_syncStatus = makeLabel(QString(), "caption", body);
    m_syncStatus->setWordWrap(true);
    cloud->addWidget(m_syncStatus);
    auto *fitNote = makeLabel(QStringLiteral("Google stopped new Google Fit API sign-ups in 2024 and is retiring the "
                                             "API; Health Connect through the bridge is the path that keeps working."),
                              "caption", body);
    fitNote->setWordWrap(true);
    cloud->addWidget(fitNote);

    connect(m_syncNow, &QPushButton::clicked, this, &SettingsView::syncAllRequested);
    connect(check, &QPushButton::clicked, this, [this] {
        m_bridge->setText(QStringLiteral("Checking the phone…"));
        m_sync.probeBridge([](bool, const QString &) {});
    });
    connect(&m_sync, &cloud::HealthSync::bridgeChecked, this, [this](bool online) {
        const ToneColors &t = Theme::instance().palette().tone(online ? Tone::Good : Tone::Neutral);
        m_bridge->setText(QStringLiteral("<span style='color:%1'>%2</span>&nbsp; Health Connect bridge: %3")
                              .arg(t.text.name(), t.glyph,
                                   online ? QStringLiteral("connected") : QStringLiteral("not found (plug in the phone "
                                                                                         "with USB debugging on)")));
    });
    connect(m_connect, &QPushButton::clicked, &m_sync, &cloud::HealthSync::startGoogleSignIn);
    connect(m_disconnect, &QPushButton::clicked, this, [this] {
        m_sync.signOut();
        refreshSync();
    });
    connect(credentials, &QPushButton::clicked, this, [this] {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("Google API credentials"));
        dialog.setMinimumWidth(520);
        auto *l = new QVBoxLayout(&dialog);
        l->setContentsMargins(space::xl, space::xl, space::xl, space::xl);
        auto *help = makeLabel(QStringLiteral("Create an OAuth client of type “Desktop app” in Google Cloud Console and "
                                              "paste its ID and secret, or import the downloaded client_secret JSON."),
                               "secondary", &dialog);
        help->setWordWrap(true);
        l->addWidget(help);
        auto *form = new QFormLayout;
        auto *id = new QLineEdit(m_sync.config().clientId, &dialog);
        auto *secret = new QLineEdit(m_sync.config().clientSecret, &dialog);
        secret->setEchoMode(QLineEdit::Password);
        form->addRow(QStringLiteral("Client ID"), id);
        form->addRow(QStringLiteral("Client secret"), secret);
        l->addLayout(form);
        auto *import = makeButton(QStringLiteral("Find downloaded JSON"), nullptr, &dialog);
        connect(import, &QPushButton::clicked, &dialog, [this, id, secret] {
            if (m_sync.config().discoverClient()) {
                id->setText(m_sync.config().clientId);
                secret->setText(m_sync.config().clientSecret);
            }
        });
        l->addWidget(import, 0, Qt::AlignLeft);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        Theme::setRole(buttons->button(QDialogButtonBox::Save), "primary");
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        l->addWidget(buttons);
        if (dialog.exec() == QDialog::Accepted) {
            m_sync.config().clientId = id->text().trimmed();
            m_sync.config().clientSecret = secret->text().trimmed();
            m_sync.saveConfig();
            refreshSync();
        }
    });
    connect(m_autoSync, &QCheckBox::toggled, this, [this](bool on) {
        m_sync.config().autoSync = on;
        m_sync.saveConfig();
    });
    connect(&m_sync, &cloud::HealthSync::status, m_syncStatus, &QLabel::setText);
    connect(&m_sync, &cloud::HealthSync::syncFinished, this, [this](int, int, const QString &summary) {
        m_syncStatus->setText(summary);
        refreshSync();
    });
    connect(&m_sync, &cloud::HealthSync::signInFinished, this, [this](bool, const QString &message) {
        m_syncStatus->setText(message);
        refreshSync();
    });

    // Data
    QVBoxLayout *data = section(b, QStringLiteral("Your data"),
                                QStringLiteral("Everything stays on this computer unless you sync it."));
    m_dataPath = makeLabel(QString(), "caption", body);
    m_dataPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_dataPath->setWordWrap(true);
    data->addWidget(m_dataPath);
    auto *drow = new QHBoxLayout;
    auto *backupButton = makeButton(QStringLiteral("Back up database…"), nullptr, body);
    connect(backupButton, &QPushButton::clicked, this, &SettingsView::backup);
    drow->addWidget(backupButton);
    auto *openFolder = makeButton(QStringLiteral("Open data folder"), "quiet", body);
    connect(openFolder, &QPushButton::clicked, this,
            [] { QDesktopServices::openUrl(QUrl::fromLocalFile(paths::dataDir())); });
    drow->addWidget(openFolder);
    drow->addStretch();
    data->addLayout(drow);

    // About
    QVBoxLayout *about = section(b, QStringLiteral("About"), QString());
#ifdef __FILC__
    const QString compiler = QStringLiteral("Built with Fil-C, so memory errors stop the app instead of corrupting data.");
#else
    const QString compiler = QStringLiteral("Development build (not Fil-C).");
#endif
    auto *aboutText = makeLabel(QStringLiteral("Health & Vitals %1 · Qt %2\n%3")
                                    .arg(QStringLiteral(HV_VERSION), QString::fromLatin1(qVersion()), compiler),
                                "secondary", body);
    aboutText->setWordWrap(true);
    about->addWidget(aboutText);

    b->addStretch();
    scroll->setWidget(body);
    outer->addWidget(scroll, 1);
}

QVBoxLayout *SettingsView::section(QVBoxLayout *parent, const QString &title, const QString &subtitle)
{
    auto *card = makeCard("panel", parent->parentWidget());
    auto *l = new QVBoxLayout(card);
    l->setContentsMargins(space::lg, space::lg, space::lg, space::lg);
    l->setSpacing(space::sm);
    l->addWidget(makeLabel(title, "section", card));
    if (!subtitle.isEmpty()) {
        auto *sub = makeLabel(subtitle, "secondary", card);
        sub->setWordWrap(true);
        l->addWidget(sub);
    }
    parent->addWidget(card);
    return l;
}

void SettingsView::refresh(qint64 profileId)
{
    m_profileId = profileId;
    m_profile->clear();
    for (const Profile &p : m_db.listProfiles()) {
        m_profile->addItem(p.name, p.id);
        if (p.id == profileId) {
            m_profile->setCurrentIndex(m_profile->count() - 1);
            QStringList info;
            if (!p.gender.isEmpty() && p.gender != u"Not specified")
                info << p.gender;
            if (!p.birthDate.isEmpty())
                info << QStringLiteral("born %1").arg(p.birthDate);
            info << QStringLiteral("height %1 cm").arg(p.heightCm, 0, 'f', 0);
            m_profileInfo->setText(info.join(QStringLiteral(" · ")));
        }
    }
    const int themeIndex = m_theme->findData(m_db.setting(QStringLiteral("theme"), QStringLiteral("system")));
    m_theme->setCurrentIndex(themeIndex >= 0 ? themeIndex : 0);
    const QStringList hidden =
        m_db.setting(QStringLiteral("dashboard.hidden.%1").arg(profileId)).split(u',', Qt::SkipEmptyParts);
    QStringList names;
    for (const QString &k : hidden) {
        if (const VitalConfig *c = vitalConfig(k))
            names << c->title;
    }
    m_hidden->setText(names.isEmpty() ? QStringLiteral("No vitals are hidden.")
                                      : QStringLiteral("Hidden: %1").arg(names.join(QStringLiteral(", "))));
    m_restoreHidden->setEnabled(!names.isEmpty());
    m_dataPath->setText(QStringLiteral("Database: %1").arg(m_db.path()));
    refreshSync();
}

void SettingsView::refreshSync()
{
    const cloud::HealthSyncConfig &c = m_sync.config();
    const Palette &pal = Theme::instance().palette();
    if (c.isAuthenticated()) {
        m_google->setText(QStringLiteral("<span style='color:%1'>%2</span>&nbsp; Google account: %3")
                              .arg(pal.good.text.name(), pal.good.glyph,
                                   c.userEmail.isEmpty() ? QStringLiteral("connected") : c.userEmail.toHtmlEscaped()));
    } else {
        m_google->setText(QStringLiteral("<span style='color:%1'>%2</span>&nbsp; Google account: not connected%3")
                              .arg(pal.neutral.text.name(), pal.neutral.glyph,
                                   c.hasClient() ? QString() : QStringLiteral(" (add API credentials first)")));
    }
    m_connect->setVisible(!c.isAuthenticated());
    m_disconnect->setVisible(c.isAuthenticated());
    m_autoSync->blockSignals(true);
    m_autoSync->setChecked(c.autoSync);
    m_autoSync->blockSignals(false);
    m_syncNow->setEnabled(!m_sync.isBusy());
    if (m_bridge->text().isEmpty())
        m_bridge->setText(QStringLiteral("Health Connect bridge: not checked yet"));
    if (m_syncStatus->text().isEmpty() && !c.lastSynced.isEmpty())
        m_syncStatus->setText(QStringLiteral("Last sent %1").arg(c.lastSynced));
}

void SettingsView::addProfile()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("New profile"));
    auto *l = new QVBoxLayout(&dialog);
    l->setContentsMargins(space::xl, space::xl, space::xl, space::xl);
    auto *form = new QFormLayout;
    auto *name = new QLineEdit(&dialog);
    form->addRow(QStringLiteral("Name"), name);
    auto *gender = new QComboBox(&dialog);
    gender->addItems({QStringLiteral("Not specified"), QStringLiteral("Male"), QStringLiteral("Female")});
    form->addRow(QStringLiteral("Sex"), gender);
    auto *birth = new QDateEdit(QDate(1980, 1, 1), &dialog);
    birth->setCalendarPopup(true);
    birth->setDisplayFormat(QStringLiteral("MMM d, yyyy"));
    form->addRow(QStringLiteral("Birth date"), birth);
    auto *height = new QDoubleSpinBox(&dialog);
    height->setRange(50, 250);
    height->setValue(175);
    height->setSuffix(QStringLiteral(" cm"));
    form->addRow(QStringLiteral("Height"), height);
    l->addLayout(form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    Theme::setRole(buttons->button(QDialogButtonBox::Save), "primary");
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (name->text().trimmed().isEmpty()) {
            name->setFocus();
            return;
        }
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    l->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const qint64 id = m_db.addProfile(name->text(), gender->currentText(), birth->date().toString(Qt::ISODate),
                                      height->value());
    if (id > 0)
        emit profileChanged(id);
}

void SettingsView::backup()
{
    const QString target = QFileDialog::getSaveFileName(
        this, QStringLiteral("Back up database"),
        QStringLiteral("health-vitals-backup-%1.db").arg(QDate::currentDate().toString(Qt::ISODate)),
        QStringLiteral("SQLite database (*.db)"));
    if (target.isEmpty())
        return;
    QFile::remove(target);
    if (QFile::copy(m_db.path(), target))
        QMessageBox::information(this, QStringLiteral("Backed up"), QStringLiteral("Saved a copy to\n%1").arg(target));
    else
        QMessageBox::warning(this, QStringLiteral("Backup failed"), QStringLiteral("Could not write %1").arg(target));
}

} // namespace hv::ui
