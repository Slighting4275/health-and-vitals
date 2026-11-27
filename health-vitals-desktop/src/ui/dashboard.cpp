#include "dashboard.h"

#include "charts.h"
#include "core/reminders.h"
#include "core/vitals.h"
#include "theme.h"
#include "widgets.h"

#include <QContextMenuEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <cmath>
#include <functional>

namespace hv::ui {

namespace {

constexpr int kTileMinWidth = 300;
constexpr int kRailWidth = 300;
constexpr int kRecentDays = 14;

double average(const std::vector<Reading> &readings)
{
    double sum = 0;
    for (const Reading &r : readings)
        sum += r.val1;
    return readings.empty() ? 0 : sum / readings.size();
}

QString deltaText(const QString &type, const std::vector<Reading> &recent, const std::vector<Reading> &previous)
{
    if (recent.empty() || previous.empty() || type == u"note")
        return {};
    const double delta = average(recent) - average(previous);
    const bool decimal = type == u"weight" || type == u"temperature";
    const QString amount = QString::number(std::fabs(delta), 'f', decimal ? 1 : 0);
    if (amount.toDouble() == 0)
        return QStringLiteral("● same as the 14 days before");
    const VitalConfig *c = vitalConfig(type);
    const QString unit = c && type != u"blood_pressure" ? c->unit : (type == u"blood_pressure" ? QStringLiteral("mmHg systolic") : QString());
    return QStringLiteral("%1 %2 %3 vs the 14 days before")
        .arg(delta > 0 ? QStringLiteral("▲") : QStringLiteral("▼"), amount, unit);
}

} // namespace

// ----------------------------------------------------------------- VitalTile

VitalTile::VitalTile(const QString &key, QWidget *parent) : QFrame(parent), m_key(key)
{
    Theme::setRole(this, "card");
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setMinimumWidth(kTileMinWidth - 40);
    const VitalConfig *config = vitalConfig(key);
    const QString title = config ? config->title : key;
    setAccessibleName(QStringLiteral("%1 card. Press Enter for history.").arg(title));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(space::lg, space::lg, space::lg, space::md);
    layout->setSpacing(space::sm);

    auto *top = new QHBoxLayout;
    top->setSpacing(space::sm);
    auto *icon = new QLabel(this);
    icon->setPixmap(vitalIcon(key).pixmap(24, 24));
    top->addWidget(icon);
    top->addWidget(makeLabel(title, "section", this));
    top->addStretch();
    m_pill = new StatusPill(this);
    top->addWidget(m_pill);
    layout->addLayout(top);

    auto *valueRow = new QHBoxLayout;
    m_value = makeLabel(QStringLiteral("--"), "metric", this);
    valueRow->addWidget(m_value);
    m_secondary = makeLabel(QString(), "secondary", this);
    valueRow->addWidget(m_secondary, 0, Qt::AlignBottom);
    valueRow->addStretch();
    layout->addLayout(valueRow);

    m_hint = makeLabel(QString(), "caption", this);
    m_hint->setWordWrap(true);
    layout->addWidget(m_hint);

    m_spark = new Sparkline(this);
    layout->addWidget(m_spark);
    m_period = makeLabel(QString(), "caption", this);
    m_period->setWordWrap(true);
    layout->addWidget(m_period);

    auto *bottom = new QHBoxLayout;
    m_when = makeLabel(QString(), "caption", this);
    bottom->addWidget(m_when);
    bottom->addStretch();
    auto *trends = makeButton(QStringLiteral("Trends"), "quiet", this);
    trends->setToolTip(QStringLiteral("Open the %1 chart").arg(title));
    connect(trends, &QPushButton::clicked, this, [this] { emit openTrends(m_key); });
    bottom->addWidget(trends);
    auto *log = makeButton(QStringLiteral("+ Log"), "primary", this);
    log->setToolTip(QStringLiteral("Log a new %1 reading").arg(title.toLower()));
    connect(log, &QPushButton::clicked, this, [this] { emit logNew(m_key); });
    bottom->addWidget(log);
    layout->addLayout(bottom);

    for (QLabel *l : findChildren<QLabel *>())
        l->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_spark->setAttribute(Qt::WA_TransparentForMouseEvents);
}

void VitalTile::setData(const std::vector<Reading> &recent, const std::vector<Reading> &previous,
                        const Reading *latest)
{
    if (!latest) {
        m_pill->clearStatus();
        m_value->setText(QStringLiteral("--"));
        m_secondary->clear();
        m_hint->setText(QStringLiteral("No readings yet."));
        m_period->clear();
        m_when->clear();
        m_spark->setData(m_key, {});
        return;
    }
    const Status status = classify(*latest);
    m_pill->setStatus(status.label, status.tone);
    m_value->setText(latest->primaryText());
    m_secondary->setText(latest->secondaryText());
    QString hint = status.hint;
    if (latest->type == u"glucose" && !latest->tag.isEmpty())
        hint = latest->tag;
    m_hint->setText(hint);
    m_hint->setVisible(!hint.isEmpty());
    m_spark->setData(m_key, recent);
    if (recent.empty()) {
        m_period->setText(QStringLiteral("No readings in the last 14 days"));
    } else {
        int inTarget = 0;
        for (const Reading &r : recent)
            inTarget += classify(r).inTarget ? 1 : 0;
        QString text = QStringLiteral("14 days: %1 of %2 in target (%3%)")
                           .arg(inTarget)
                           .arg(recent.size())
                           .arg(qRound(100.0 * inTarget / recent.size()));
        const QString delta = deltaText(m_key, recent, previous);
        if (!delta.isEmpty())
            text += QStringLiteral("\n") + delta;
        m_period->setText(text);
    }
    m_when->setText(relativeTime(latest->timestamp));
    m_when->setToolTip(formatWhen(latest->timestamp));
}

void VitalTile::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
        emit openHistory(m_key);
    QFrame::mouseReleaseEvent(event);
}

void VitalTile::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space) {
        emit openHistory(m_key);
        return;
    }
    QFrame::keyPressEvent(event);
}

void VitalTile::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    menu.addAction(QStringLiteral("Show history"), this, [this] { emit openHistory(m_key); });
    menu.addAction(QStringLiteral("Show trends"), this, [this] { emit openTrends(m_key); });
    menu.addAction(QStringLiteral("Log a reading"), this, [this] { emit logNew(m_key); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Hide from dashboard"), this, [this] { emit hide(m_key); });
    menu.exec(event->globalPos());
}

// ------------------------------------------------------------- DashboardView

DashboardView::DashboardView(Database &db, QWidget *parent) : QWidget(parent), m_db(db)
{
    Theme::setRole(this, "page");
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(space::xl, space::xl, space::xl, space::lg);
    outer->setSpacing(space::lg);

    m_header = new PageHeader(QStringLiteral("Your health"),
                              QStringLiteral("Latest readings, 14-day trends and anything that needs a look."), this);
    auto *logButton = makeButton(QStringLiteral("+ Log measurement"), "primary", this);
    logButton->setToolTip(QStringLiteral("Log a measurement (Ctrl+N)"));
    connect(logButton, &QPushButton::clicked, this, [this] { emit logRequested(QString()); });
    m_header->addAction(logButton);
    outer->addWidget(m_header);

    auto *scroll = new QScrollArea(this);
    m_scroll = scroll;
    scroll->viewport()->installEventFilter(this);  // re-flow when the visible width changes (P3)
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);  // P3: re-flow instead of clipping
    scroll->setFrameShape(QFrame::NoFrame);
    m_body = new QWidget(scroll);
    m_bodyLayout = new QGridLayout(m_body);
    m_bodyLayout->setContentsMargins(0, 0, space::xs, 0);
    m_bodyLayout->setHorizontalSpacing(space::lg);
    m_bodyLayout->setVerticalSpacing(space::lg);

    m_firstRun = new EmptyState(QStringLiteral("Start tracking"),
                                QStringLiteral("Log your first reading, or connect a meter under Devices to sync "
                                               "readings automatically."),
                                QStringLiteral("+ Log your first reading"), m_body);
    connect(static_cast<EmptyState *>(m_firstRun), &EmptyState::actionTriggered, this,
            [this] { emit logRequested(QString()); });

    m_tilesHost = new QWidget(m_body);
    m_tiles = new QGridLayout(m_tilesHost);
    m_tiles->setContentsMargins(0, 0, 0, 0);
    m_tiles->setHorizontalSpacing(space::lg);
    m_tiles->setVerticalSpacing(space::lg);

    m_rail = makeCard("panel", m_body);
    m_railLayout = new QVBoxLayout(m_rail);
    m_railLayout->setContentsMargins(space::lg, space::lg, space::lg, space::lg);
    m_railLayout->setSpacing(space::sm);

    m_addRow = new QWidget(m_body);
    auto *addOuter = new QVBoxLayout(m_addRow);
    addOuter->setContentsMargins(0, 0, 0, 0);
    addOuter->setSpacing(space::sm);
    addOuter->addWidget(makeLabel(QStringLiteral("TRACK ANOTHER VITAL"), "overline", m_addRow));
    auto *chipsHost = new QWidget(m_addRow);
    m_addLayout = new FlowLayout(chipsHost, space::sm);
    addOuter->addWidget(chipsHost);

    scroll->setWidget(m_body);
    outer->addWidget(scroll, 1);
}

QStringList DashboardView::trackedVitals()
{
    const QStringList hidden =
        m_db.setting(QStringLiteral("dashboard.hidden.%1").arg(m_profileId)).split(u',', Qt::SkipEmptyParts);
    const QStringList pinned =
        m_db.setting(QStringLiteral("dashboard.pinned.%1").arg(m_profileId)).split(u',', Qt::SkipEmptyParts);
    QStringList tracked;
    const std::vector<Reading> latest = m_db.latestReadings(m_profileId);
    for (const VitalConfig &c : vitalConfigs()) {
        if (hidden.contains(c.key))
            continue;
        const bool hasData = std::any_of(latest.begin(), latest.end(), [&](const Reading &r) { return r.type == c.key; });
        if (hasData || pinned.contains(c.key))
            tracked << c.key;
    }
    return tracked;
}

void DashboardView::setHidden(const QString &key, bool hidden)
{
    const QString settingKey = QStringLiteral("dashboard.hidden.%1").arg(m_profileId);
    QStringList list = m_db.setting(settingKey).split(u',', Qt::SkipEmptyParts);
    list.removeAll(key);
    if (hidden)
        list << key;
    m_db.setSetting(settingKey, list.join(u','));
    refresh(m_profileId);
}

void DashboardView::refresh(qint64 profileId)
{
    m_profileId = profileId;
    if (const auto profile = m_db.profile(profileId))
        m_header->setTitle(profile->name == u"Primary User" ? QStringLiteral("Your health")
                                                            : QStringLiteral("%1's health").arg(profile->name));

    for (VitalTile *t : m_tileWidgets)
        t->deleteLater();
    m_tileWidgets.clear();

    const QStringList tracked = trackedVitals();
    const std::vector<Reading> latest = m_db.latestReadings(profileId);
    const QDateTime now = QDateTime::currentDateTime();
    for (const QString &key : tracked) {
        auto *tile = new VitalTile(key, m_tilesHost);
        const std::vector<Reading> recent = m_db.readingsBetween(profileId, key, now.addDays(-kRecentDays), now.addSecs(60));
        const std::vector<Reading> previous =
            m_db.readingsBetween(profileId, key, now.addDays(-2 * kRecentDays), now.addDays(-kRecentDays));
        const Reading *last = nullptr;
        for (const Reading &r : latest) {
            if (r.type == key)
                last = &r;
        }
        tile->setData(recent, previous, last);
        connect(tile, &VitalTile::openHistory, this, &DashboardView::historyRequested);
        connect(tile, &VitalTile::openTrends, this, &DashboardView::trendsRequested);
        connect(tile, &VitalTile::logNew, this, &DashboardView::logRequested);
        connect(tile, &VitalTile::hide, this, [this](const QString &k) { setHidden(k, true); });
        m_tileWidgets.push_back(tile);
    }

    // Chips for vitals not on the dashboard (P8). Hidden ones come back from here.
    while (QLayoutItem *item = m_addLayout->takeAt(0)) {
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }
    int chips = 0;
    for (const VitalConfig &c : vitalConfigs()) {
        if (tracked.contains(c.key))
            continue;
        auto *chip = makeButton(QStringLiteral("+ %1").arg(c.title), nullptr, m_addRow);
        chip->setIcon(vitalIcon(c.key));
        chip->setToolTip(QStringLiteral("Add %1 to the dashboard and log a reading").arg(c.title));
        connect(chip, &QPushButton::clicked, this, [this, key = c.key] {
            const QString pinKey = QStringLiteral("dashboard.pinned.%1").arg(m_profileId);
            QStringList pinned = m_db.setting(pinKey).split(u',', Qt::SkipEmptyParts);
            if (!pinned.contains(key))
                pinned << key;
            m_db.setSetting(pinKey, pinned.join(u','));
            setHidden(key, false);
            emit logRequested(key);
        });
        m_addLayout->addWidget(chip);
        ++chips;
    }
    m_addRow->setVisible(chips > 0);
    m_firstRun->setVisible(latest.empty());

    rebuildRail();
    m_columns = 0;  // force re-flow
    relayout();
}

void DashboardView::rebuildRail()
{
    while (QLayoutItem *item = m_railLayout->takeAt(0)) {
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }
    m_railLayout->addWidget(makeLabel(QStringLiteral("NEEDS ATTENTION"), "overline", m_rail));

    const QDateTime now = QDateTime::currentDateTime();
    int items = 0;
    auto addItem = [&](Tone tone, const QString &text, const QString &action, std::function<void()> onClick) {
        auto *row = new QWidget(m_rail);
        auto *l = new QVBoxLayout(row);
        l->setContentsMargins(0, space::xs, 0, space::xs);
        l->setSpacing(space::xs);
        const ToneColors &c = Theme::instance().palette().tone(tone);
        auto *label = new QLabel(QStringLiteral("<span style='color:%1'>%2</span>&nbsp; %3")
                                     .arg(c.text.name(), c.glyph, text.toHtmlEscaped()),
                                 row);
        label->setWordWrap(true);
        label->setTextFormat(Qt::RichText);
        l->addWidget(label);
        if (!action.isEmpty()) {
            auto *button = makeButton(action, "quiet", row);
            connect(button, &QPushButton::clicked, this, onClick);
            l->addWidget(button, 0, Qt::AlignLeft);
        }
        m_railLayout->addWidget(row);
        ++items;
    };

    for (const Reading &r : m_db.latestReadings(m_profileId)) {
        if (r.timestamp < now.addDays(-kRecentDays))
            continue;
        const Status s = classify(r);
        const VitalConfig *c = vitalConfig(r.type);
        if (s.tone == Tone::Warning || s.tone == Tone::Danger) {
            addItem(s.tone,
                    QStringLiteral("Latest %1 is %2: %3 (%4).")
                        .arg(c ? c->title.toLower() : r.type, s.label.toLower(), r.primaryText(), relativeTime(r.timestamp)),
                    QStringLiteral("See trend →"), [this, type = r.type] { emit trendsRequested(type); });
        }
    }

    int untagged = 0;
    for (const Reading &r : m_db.readingsBetween(m_profileId, QStringLiteral("glucose"), now.addDays(-kRecentDays), now.addSecs(60)))
        untagged += hasMealContext(r.tag) ? 0 : 1;
    if (untagged > 0) {
        addItem(Tone::Caution,
                QStringLiteral("%1 glucose reading%2 from the last 14 days %3 no meal tag, so %4 judged against the "
                               "after-meal target.")
                    .arg(untagged)
                    .arg(untagged == 1 ? QString() : QStringLiteral("s"))
                    .arg(untagged == 1 ? QStringLiteral("has") : QStringLiteral("have"))
                    .arg(untagged == 1 ? QStringLiteral("it is") : QStringLiteral("they are")),
                QStringLiteral("Add meal tags →"), [this] { emit historyRequested(QStringLiteral("glucose")); });
    }

    int dueReminders = 0;
    for (const Reminder &r : m_db.listReminders(m_profileId))
        dueReminders += reminderIsDue(r, now) ? 1 : 0;
    if (dueReminders > 0) {
        addItem(Tone::Info, QStringLiteral("%1 reminder%2 due.").arg(dueReminders).arg(dueReminders == 1 ? "" : "s"),
                QStringLiteral("Open reminders →"), [this] { emit remindersRequested(); });
    }

    for (const Device &d : m_db.listDevices(m_profileId)) {
        if (d.lastSynced.isValid() && d.lastSynced < now.addDays(-7)) {
            addItem(Tone::Neutral, QStringLiteral("%1 last synced %2.").arg(d.name, relativeTime(d.lastSynced)),
                    QStringLiteral("Open devices →"), [this] { emit devicesRequested(); });
        }
    }

    if (items == 0) {
        const ToneColors &c = Theme::instance().palette().good;
        auto *ok = new QLabel(QStringLiteral("<span style='color:%1'>%2</span>&nbsp; Nothing needs attention.")
                                  .arg(c.text.name(), c.glyph),
                              m_rail);
        ok->setTextFormat(Qt::RichText);
        m_railLayout->addWidget(ok);
    }
    m_railLayout->addStretch();
}

void DashboardView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    relayout();
}

bool DashboardView::eventFilter(QObject *watched, QEvent *event)
{
    if (m_scroll && watched == m_scroll->viewport() && event->type() == QEvent::Resize)
        relayout();
    return QWidget::eventFilter(watched, event);
}

void DashboardView::relayout()
{
    // The scroll viewport is the width the content really gets.
    const int available = (m_scroll ? m_scroll->viewport()->width() : width() - 2 * space::xl) - space::xs;
    const bool railBeside = available >= 2 * kTileMinWidth + kRailWidth + 2 * space::lg;
    const int tileArea = railBeside ? available - kRailWidth - space::lg : available;
    const int columns = std::max(1, (tileArea + space::lg) / (kTileMinWidth + space::lg));
    if (columns == m_columns && railBeside == m_railBeside && m_bodyLayout->count() > 0)
        return;
    m_columns = columns;
    m_railBeside = railBeside;

    while (m_tiles->count() > 0)
        delete m_tiles->takeAt(0);  // frees the layout item, not the widget
    for (int i = 0; i < int(m_tileWidgets.size()); ++i)
        m_tiles->addWidget(m_tileWidgets[i], i / columns, i % columns);
    for (int c = 0; c < 4; ++c)
        m_tiles->setColumnStretch(c, c < columns ? 1 : 0);

    while (m_bodyLayout->count() > 0)
        delete m_bodyLayout->takeAt(0);
    m_bodyLayout->addWidget(m_firstRun, 0, 0, 1, railBeside ? 2 : 1);
    if (railBeside) {
        m_rail->setFixedWidth(kRailWidth);
        m_bodyLayout->addWidget(m_tilesHost, 1, 0, Qt::AlignTop);
        m_bodyLayout->addWidget(m_rail, 1, 1, Qt::AlignTop);
        m_bodyLayout->addWidget(m_addRow, 2, 0, 1, 2);
        m_bodyLayout->setColumnStretch(0, 1);
        m_bodyLayout->setColumnStretch(1, 0);
    } else {
        m_rail->setMinimumWidth(0);
        m_rail->setMaximumWidth(QWIDGETSIZE_MAX);
        m_bodyLayout->addWidget(m_rail, 1, 0);
        m_bodyLayout->addWidget(m_tilesHost, 2, 0);
        m_bodyLayout->addWidget(m_addRow, 3, 0);
        m_bodyLayout->setColumnStretch(0, 1);
        m_bodyLayout->setColumnStretch(1, 0);
    }
    m_bodyLayout->setRowStretch(4, 1);
}

} // namespace hv::ui
