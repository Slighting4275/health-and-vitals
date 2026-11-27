#include "trends.h"

#include "charts.h"
#include "core/vitals.h"
#include "theme.h"
#include "widgets.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace hv::ui {

TrendsView::TrendsView(Database &db, QWidget *parent) : QWidget(parent), m_db(db)
{
    Theme::setRole(this, "page");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(space::xl, space::xl, space::xl, space::lg);
    layout->setSpacing(space::lg);

    auto *header = new PageHeader(QStringLiteral("Trends"),
                                  QStringLiteral("How a vital changes over time. The shaded band is the target range."),
                                  this);
    m_vital = new QComboBox(this);
    m_vital->setAccessibleName(QStringLiteral("Vital"));
    for (const VitalConfig &c : vitalConfigs()) {
        if (c.key != u"note")
            m_vital->addItem(vitalIcon(c.key), c.title, c.key);
    }
    m_vital->setMinimumWidth(180);
    header->addAction(m_vital);
    m_periods = new QButtonGroup(this);
    m_periods->setExclusive(true);
    const std::pair<const char *, int> periods[] = {{"7 days", 7}, {"30 days", 30}, {"90 days", 90}, {"1 year", 365}, {"All", 0}};
    for (const auto &[label, days] : periods) {
        auto *b = makeButton(QString::fromLatin1(label), "segment", this);
        b->setCheckable(true);
        b->setChecked(days == m_days);
        m_periods->addButton(b, days);
        header->addAction(b);
    }
    layout->addWidget(header);

    auto *panel = makeCard("panel", this);
    auto *pl = new QVBoxLayout(panel);
    pl->setContentsMargins(space::md, space::md, space::md, space::md);
    m_chart = new TrendChart(panel);
    pl->addWidget(m_chart);
    layout->addWidget(panel, 1);

    auto *grid = new QGridLayout;
    grid->setSpacing(space::md);
    m_avg = addStat(grid, 0, QStringLiteral("Average"), QStringLiteral("Mean of the readings in this period"));
    m_min = addStat(grid, 1, QStringLiteral("Lowest"), QString());
    m_max = addStat(grid, 2, QStringLiteral("Highest"), QString());
    m_inTarget = addStat(grid, 3, QStringLiteral("In target"), QStringLiteral("Share of readings in the target range"));
    m_count = addStat(grid, 4, QStringLiteral("Readings"), QString());
    layout->addLayout(grid);

    connect(m_vital, &QComboBox::currentIndexChanged, this, [this] { refresh(m_profileId); });
    connect(m_periods, &QButtonGroup::idClicked, this, [this](int days) {
        m_days = days;
        refresh(m_profileId);
    });
}

QLabel *TrendsView::addStat(QGridLayout *grid, int column, const QString &title, const QString &help)
{
    // P2: one card; the labels inside get no frame of their own.
    auto *card = makeCard("panel", this);
    card->setToolTip(help);
    auto *l = new QVBoxLayout(card);
    l->setContentsMargins(space::lg, space::md, space::lg, space::md);
    l->setSpacing(space::xs);
    l->addWidget(makeLabel(title.toUpper(), "overline", card));
    auto *value = makeLabel(QStringLiteral("--"), "section", card);
    QFont f = value->font();
    f.setPixelSize(18);
    value->setFont(f);
    l->addWidget(value);
    grid->addWidget(card, 0, column);
    return value;
}

void TrendsView::selectVital(const QString &type)
{
    const int i = m_vital->findData(type);
    if (i >= 0)
        m_vital->setCurrentIndex(i);
}

void TrendsView::refresh(qint64 profileId)
{
    m_profileId = profileId;
    const QString type = m_vital->currentData().toString();
    const QDateTime now = QDateTime::currentDateTime();
    std::vector<Reading> readings =
        m_days > 0 ? m_db.readingsBetween(profileId, type, now.addDays(-m_days), now.addSecs(60))
                   : m_db.readingsByType(profileId, type, 0, std::nullopt);
    const QDateTime from = m_days > 0 ? now.addDays(-m_days) : QDateTime();
    m_chart->setData(type, readings, from, now);
    const PeriodSummary s = summarize(type, readings);
    m_avg->setText(s.average);
    m_min->setText(s.minimum);
    m_max->setText(s.maximum);
    m_inTarget->setText(s.inTarget);
    m_count->setText(QString::number(s.count));
}

} // namespace hv::ui
