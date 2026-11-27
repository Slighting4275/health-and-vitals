#include "widgets.h"

#include "theme.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHash>
#include <QLocale>
#include <QPainter>
#include <QVBoxLayout>

namespace hv::ui {

QString assetsDir()
{
    static const QString dir = [] {
        const QString exe = QCoreApplication::applicationDirPath();
        const QStringList candidates = {
            exe + QStringLiteral("/assets"),
            exe + QStringLiteral("/../share/health-vitals/assets"),
            exe + QStringLiteral("/../assets"),
            exe + QStringLiteral("/../../health-vitals-desktop/assets"),
            QStringLiteral(HV_SOURCE_ASSETS_DIR),
        };
        for (const QString &c : candidates) {
            if (QFileInfo::exists(c + QStringLiteral("/health_vitals_icon.png")))
                return QDir(c).absolutePath();
        }
        return candidates.last();
    }();
    return dir;
}

QIcon assetIcon(const QString &file)
{
    static QHash<QString, QIcon> cache;
    auto it = cache.find(file);
    if (it != cache.end())
        return *it;
    const QString path = assetsDir() + u'/' + file;
    QIcon icon = QFileInfo::exists(path) ? QIcon(path) : QIcon();
    cache.insert(file, icon);
    return icon;
}

QIcon tintedIcon(const QString &file, const QColor &color)
{
    const QPixmap source(assetsDir() + u'/' + file);
    if (source.isNull())
        return {};
    QPixmap tinted(source.size());
    tinted.fill(Qt::transparent);
    QPainter p(&tinted);
    p.drawPixmap(0, 0, source);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(tinted.rect(), color);
    p.end();
    return QIcon(tinted);
}

FlowLayout::FlowLayout(QWidget *parent, int spacing) : QLayout(parent), m_spacing(spacing)
{
    setContentsMargins(0, 0, 0, 0);
}

FlowLayout::~FlowLayout()
{
    while (QLayoutItem *item = takeAt(0))
        delete item;
}

void FlowLayout::addItem(QLayoutItem *item)
{
    m_items.append(item);
}

QLayoutItem *FlowLayout::itemAt(int index) const
{
    return index >= 0 && index < m_items.size() ? m_items.at(index) : nullptr;
}

QLayoutItem *FlowLayout::takeAt(int index)
{
    return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
}

QSize FlowLayout::minimumSize() const
{
    QSize size;
    for (const QLayoutItem *item : m_items)
        size = size.expandedTo(item->minimumSize());
    return size;
}

void FlowLayout::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);
    doLayout(rect, false);
}

int FlowLayout::doLayout(const QRect &rect, bool testOnly) const
{
    int x = rect.x();
    int y = rect.y();
    int lineHeight = 0;
    for (QLayoutItem *item : m_items) {
        if (item->isEmpty())
            continue;
        const QSize hint = item->sizeHint();
        int nextX = x + hint.width() + m_spacing;
        if (nextX - m_spacing > rect.right() + 1 && lineHeight > 0) {
            x = rect.x();
            y += lineHeight + m_spacing;
            nextX = x + hint.width() + m_spacing;
            lineHeight = 0;
        }
        if (!testOnly)
            item->setGeometry(QRect(QPoint(x, y), hint));
        x = nextX;
        lineHeight = std::max(lineHeight, hint.height());
    }
    return y + lineHeight - rect.y();
}

QIcon vitalIcon(const QString &key)
{
    const VitalConfig *config = vitalConfig(key);
    return assetIcon(config ? config->icon : QStringLiteral("icon_health.png"));
}

QString deviceIconFile(const QString &category)
{
    static const QHash<QString, QString> icons = {
        {QStringLiteral("Blood Pressure Monitor"), QStringLiteral("history_bloodpressure.png")},
        {QStringLiteral("Blood Glucose Meter"), QStringLiteral("history_glucose.png")},
        {QStringLiteral("Pulse Oximeter"), QStringLiteral("Generic_Oxygen.png")},
        {QStringLiteral("Smart Weight Scale"), QStringLiteral("history_weight.png")},
        {QStringLiteral("Thermometer"), QStringLiteral("history_temperature.png")},
        {QStringLiteral("Fitness & Heart Tracker"), QStringLiteral("Generic_Activity_Tracker.png")},
    };
    return icons.value(category, QStringLiteral("icon_health.png"));
}

QString formatWhen(const QDateTime &moment)
{
    if (!moment.isValid())
        return {};
    return QLocale(QLocale::English).toString(moment.toLocalTime(), QStringLiteral("MMM d, h:mm AP"));
}

QString formatDate(const QDateTime &moment)
{
    if (!moment.isValid())
        return {};
    return QLocale(QLocale::English).toString(moment.toLocalTime(), QStringLiteral("MMM d, yyyy"));
}

QString relativeTime(const QDateTime &moment, const QDateTime &now)
{
    if (!moment.isValid())
        return QStringLiteral("never");
    const qint64 secs = moment.secsTo(now);
    if (secs < 0)
        return formatWhen(moment);
    if (secs < 60)
        return QStringLiteral("just now");
    if (secs < 3600)
        return QStringLiteral("%1 min ago").arg(secs / 60);
    if (secs < 86400)
        return QStringLiteral("%1 h ago").arg(secs / 3600);
    const qint64 days = moment.date().daysTo(now.date());
    if (days == 1)
        return QStringLiteral("yesterday");
    if (days < 14)
        return QStringLiteral("%1 days ago").arg(days);
    return formatDate(moment);
}

QPushButton *makeButton(const QString &text, const char *role, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    if (role)
        Theme::setRole(button, role);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

QLabel *makeLabel(const QString &text, const char *role, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    if (role)
        Theme::setRole(label, role);
    return label;
}

QFrame *makeCard(const char *role, QWidget *parent)
{
    auto *frame = new QFrame(parent);
    Theme::setRole(frame, role);
    return frame;
}

StatusPill::StatusPill(QWidget *parent) : QLabel(parent)
{
    setAlignment(Qt::AlignCenter);
    connect(&Theme::instance(), &Theme::changed, this, &StatusPill::restyle);
    clearStatus();
}

void StatusPill::setStatus(const QString &label, Tone tone)
{
    m_label = label;
    m_tone = tone;
    restyle();
}

void StatusPill::clearStatus(const QString &label)
{
    setStatus(label, Tone::Neutral);
}

void StatusPill::restyle()
{
    const ToneColors &c = Theme::instance().palette().tone(m_tone);
    setText(QStringLiteral("%1  %2").arg(c.glyph, m_label));
    setAccessibleName(QStringLiteral("Status: %1").arg(m_label));
    setStyleSheet(QStringLiteral("QLabel { background: %1; color: %2; font-size: %3px; font-weight: 700; "
                                 "padding: 3px 10px; border-radius: %4px; }")
                      .arg(c.fill.name(), c.onFill.name())
                      .arg(typeScale::caption)
                      .arg(radius::pill));
}

EmptyState::EmptyState(const QString &title, const QString &body, const QString &action, QWidget *parent)
    : QFrame(parent)
{
    Theme::setRole(this, "panel");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(space::xl, space::xl * 2, space::xl, space::xl * 2);
    layout->setSpacing(space::sm);
    layout->addStretch();
    auto *titleLabel = makeLabel(title, "emptyTitle", this);
    titleLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(titleLabel);
    auto *bodyLabel = makeLabel(body, "secondary", this);
    bodyLabel->setAlignment(Qt::AlignCenter);
    bodyLabel->setWordWrap(true);
    layout->addWidget(bodyLabel);
    m_action = makeButton(action, "primary", this);
    auto *row = new QHBoxLayout;
    row->addStretch();
    row->addWidget(m_action);
    row->addStretch();
    layout->addSpacing(space::sm);
    layout->addLayout(row);
    layout->addStretch();
    connect(m_action, &QPushButton::clicked, this, &EmptyState::actionTriggered);
}

PageHeader::PageHeader(const QString &title, const QString &subtitle, QWidget *parent) : QWidget(parent)
{
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(space::md);
    auto *text = new QVBoxLayout;
    text->setSpacing(2);
    m_title = makeLabel(title, "title", this);
    m_title->setAccessibleName(title);
    text->addWidget(m_title);
    if (!subtitle.isEmpty()) {
        auto *sub = makeLabel(subtitle, "subtitle", this);
        sub->setWordWrap(true);
        text->addWidget(sub);
    }
    row->addLayout(text, 1);
    m_actions = new QHBoxLayout;
    m_actions->setSpacing(space::sm);
    row->addLayout(m_actions);
}

void PageHeader::setTitle(const QString &title)
{
    m_title->setText(title);
}

void PageHeader::addAction(QWidget *widget)
{
    m_actions->addWidget(widget);
}

} // namespace hv::ui
