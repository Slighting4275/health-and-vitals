#include "history.h"

#include "core/vitals.h"
#include "details.h"
#include "theme.h"
#include "widgets.h"

#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace hv::ui {

// -------------------------------------------------------------- HistoryModel

void HistoryModel::setReadings(std::vector<Reading> readings)
{
    beginResetModel();
    m_readings = std::move(readings);
    endResetModel();
}

int HistoryModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_readings.size());
}

int HistoryModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant HistoryModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    static const char *names[] = {"Date and time", "Measurement", "Value", "Pulse / extra", "Status",
                                  "Context",       "Source",      "Note"};
    return QString::fromLatin1(names[section]);
}

QVariant HistoryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_readings.size()))
        return {};
    const Reading &r = m_readings[index.row()];
    const Palette &pal = Theme::instance().palette();
    const VitalConfig *config = vitalConfig(r.type);
    const bool missingMeal = r.type == u"glucose" && !hasMealContext(r.tag);

    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        switch (index.column()) {
        case When: return formatWhen(r.timestamp);
        case Measurement: return config ? config->title : r.type;
        case Value: return r.primaryText();
        case Extra: return r.secondaryText();
        case Status: {
            const hv::Status s = classify(r);
            const QString glyph = pal.tone(s.tone).glyph;
            if (role == Qt::ToolTipRole && !s.hint.isEmpty())
                return s.label + QStringLiteral("\n") + s.hint;
            return QStringLiteral("%1  %2").arg(glyph, s.label);
        }
        case Context:
            if (missingMeal)
                return role == Qt::ToolTipRole ? QStringLiteral("No meal tag. Double-click to add one.")
                                               : QStringLiteral("Add meal tag…");
            return r.tag;
        case Source: return r.isManual() ? QStringLiteral("Manual") : r.deviceSource;
        case Note: return r.note;
        default: break;
        }
    }
    if (role == Qt::DecorationRole && index.column() == Measurement)
        return vitalIcon(r.type);
    if (role == Qt::ForegroundRole) {
        if (index.column() == Status)
            return pal.tone(classify(r).tone).text;
        if (index.column() == Context && missingMeal)
            return pal.textMuted;
        if (index.column() == Source || index.column() == Extra)
            return pal.textSecondary;
    }
    if (role == Qt::FontRole && (index.column() == Value || index.column() == Status)) {
        QFont f;
        f.setBold(true);
        return f;
    }
    if (role == Qt::FontRole && index.column() == Context && missingMeal) {
        QFont f;
        f.setItalic(true);
        return f;
    }
    if (role == Qt::AccessibleTextRole)
        return QStringLiteral("%1, %2, %3, %4").arg(formatWhen(r.timestamp), config ? config->title : r.type,
                                                     r.displayText(), classify(r).label);
    return {};
}

// --------------------------------------------------------------- HistoryView

HistoryView::HistoryView(Database &db, QWidget *parent) : QWidget(parent), m_db(db)
{
    Theme::setRole(this, "page");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(space::xl, space::xl, space::xl, space::lg);
    layout->setSpacing(space::lg);

    auto *header = new PageHeader(QStringLiteral("History"),
                                  QStringLiteral("Every reading. Double-click or press Enter for details; right-click "
                                                 "for more."),
                                  this);
    auto *add = makeButton(QStringLiteral("+ Log measurement"), "primary", this);
    connect(add, &QPushButton::clicked, this, [this] {
        const QString type = m_type->currentData().toString();
        emit logRequested(type == u"all" ? QString() : type);
    });
    header->addAction(add);
    layout->addWidget(header);

    auto *filters = new QHBoxLayout;
    filters->setSpacing(space::sm);
    m_type = new QComboBox(this);
    m_type->setAccessibleName(QStringLiteral("Measurement filter"));
    m_type->addItem(QStringLiteral("All measurements"), QStringLiteral("all"));
    for (const VitalConfig &c : vitalConfigs())
        m_type->addItem(vitalIcon(c.key), c.title, c.key);
    m_type->setMinimumWidth(190);
    filters->addWidget(m_type);
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(QStringLiteral("Search notes, context or device"));
    m_search->setClearButtonEnabled(true);
    m_search->setAccessibleName(QStringLiteral("Search"));
    filters->addWidget(m_search, 1);
    layout->addLayout(filters);

    m_undoBar = makeCard("banner", this);
    auto *undoLayout = new QHBoxLayout(m_undoBar);
    undoLayout->setContentsMargins(space::md, space::sm, space::md, space::sm);
    m_undoText = new QLabel(m_undoBar);
    undoLayout->addWidget(m_undoText, 1);
    auto *undo = makeButton(QStringLiteral("Undo"), "primary", m_undoBar);
    connect(undo, &QPushButton::clicked, this, &HistoryView::undoDelete);
    undoLayout->addWidget(undo);
    m_undoBar->hide();
    layout->addWidget(m_undoBar);
    m_undoTimer = new QTimer(this);
    m_undoTimer->setSingleShot(true);
    m_undoTimer->setInterval(10000);
    connect(m_undoTimer, &QTimer::timeout, this, [this] {
        m_undoBar->hide();
        m_lastDeleted.reset();
    });

    m_stack = new QStackedWidget(this);
    m_model = new HistoryModel(this);
    m_table = new QTableView(m_stack);
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setTextElideMode(Qt::ElideRight);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(36);
    m_table->setIconSize(QSize(20, 20));
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->setAccessibleName(QStringLiteral("Readings"));
    QHeaderView *h = m_table->horizontalHeader();
    h->setSectionResizeMode(QHeaderView::Interactive);
    for (int c : {HistoryModel::When, HistoryModel::Measurement, HistoryModel::Value, HistoryModel::Extra,
                  HistoryModel::Status})
        h->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    h->setSectionResizeMode(HistoryModel::Context, QHeaderView::Interactive);
    h->setSectionResizeMode(HistoryModel::Source, QHeaderView::Interactive);
    h->setSectionResizeMode(HistoryModel::Note, QHeaderView::Stretch);
    h->resizeSection(HistoryModel::Context, 150);
    h->resizeSection(HistoryModel::Source, 170);
    m_table->installEventFilter(this);
    connect(m_table, &QTableView::activated, this, [this](const QModelIndex &i) { openDetails(i.row()); });
    connect(m_table, &QTableView::doubleClicked, this, [this](const QModelIndex &i) { openDetails(i.row()); });
    connect(m_table, &QTableView::customContextMenuRequested, this, &HistoryView::showMenu);
    m_stack->addWidget(m_table);

    m_empty = new EmptyState(QStringLiteral("No readings here yet"),
                             QStringLiteral("Log a measurement, sync a meter from Devices, or clear the filters."),
                             QStringLiteral("+ Log measurement"), m_stack);
    connect(m_empty, &EmptyState::actionTriggered, this, [this] {
        const QString type = m_type->currentData().toString();
        emit logRequested(type == u"all" ? QString() : type);
    });
    m_stack->addWidget(m_empty);
    layout->addWidget(m_stack, 1);

    auto *bottom = new QHBoxLayout;
    m_count = makeLabel(QString(), "caption", this);
    bottom->addWidget(m_count);
    bottom->addStretch();
    auto *csv = makeButton(QStringLiteral("Export CSV…"), nullptr, this);
    connect(csv, &QPushButton::clicked, this, [this] { exportTo(false); });
    bottom->addWidget(csv);
    auto *json = makeButton(QStringLiteral("Export JSON…"), nullptr, this);
    connect(json, &QPushButton::clicked, this, [this] { exportTo(true); });
    bottom->addWidget(json);
    layout->addLayout(bottom);

    connect(m_type, &QComboBox::currentIndexChanged, this, &HistoryView::reload);
    connect(m_search, &QLineEdit::textChanged, this, &HistoryView::reload);
    connect(&Theme::instance(), &Theme::changed, this, [this] { m_table->viewport()->update(); });
}

void HistoryView::refresh(qint64 profileId)
{
    m_profileId = profileId;
    reload();
}

void HistoryView::selectType(const QString &type)
{
    const int index = m_type->findData(type);
    if (index < 0)
        return;
    m_search->blockSignals(true);
    m_search->clear();
    m_search->blockSignals(false);
    if (m_type->currentIndex() != index)
        m_type->setCurrentIndex(index);
    else
        reload();
}

void HistoryView::reload()
{
    const QString type = m_type->currentData().toString();
    const QString needle = m_search->text().trimmed().toLower();
    std::vector<Reading> rows;
    for (Reading &r : m_db.allReadings(m_profileId, type, 2000)) {
        if (!needle.isEmpty() && !r.note.toLower().contains(needle) && !r.tag.toLower().contains(needle) &&
            !r.deviceSource.toLower().contains(needle))
            continue;
        rows.push_back(std::move(r));
    }
    m_model->setReadings(std::move(rows));
    const int n = m_model->rowCount();
    m_count->setText(n == 1 ? QStringLiteral("1 reading") : QStringLiteral("%1 readings").arg(n));
    m_stack->setCurrentWidget(n == 0 ? static_cast<QWidget *>(m_empty) : m_table);
}

bool HistoryView::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_table && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Delete && m_table->currentIndex().isValid()) {
            deleteRow(m_table->currentIndex().row());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void HistoryView::showMenu(const QPoint &pos)
{
    const QModelIndex index = m_table->indexAt(pos);
    if (!index.isValid())
        return;
    const int row = index.row();
    QMenu menu(this);
    menu.addAction(QStringLiteral("Details and edit…"), this, [this, row] { openDetails(row); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Delete reading"), this, [this, row] { deleteRow(row); });
    menu.exec(m_table->viewport()->mapToGlobal(pos));
}

void HistoryView::openDetails(int row)
{
    if (row < 0 || row >= m_model->rowCount())
        return;
    ReadingDetailsDialog dialog(m_db, m_model->readings(), row, this);
    dialog.exec();
    if (dialog.changed())
        emit dataChanged();
    reload();
}

void HistoryView::deleteRow(int row)
{
    if (row < 0 || row >= m_model->rowCount())
        return;
    const Reading r = m_model->readings()[row];
    if (!r.id)
        return;
    m_db.deleteReading(*r.id);
    m_lastDeleted = r;
    const VitalConfig *c = vitalConfig(r.type);
    m_undoText->setText(QStringLiteral("Deleted %1 %2 from %3.")
                            .arg(c ? c->title.toLower() : r.type, r.primaryText(), formatWhen(r.timestamp)));
    m_undoBar->show();
    m_undoTimer->start();
    reload();
    emit dataChanged();
}

void HistoryView::undoDelete()
{
    if (!m_lastDeleted)
        return;
    Reading restored = *m_lastDeleted;
    restored.id.reset();
    m_db.addReading(restored);
    m_lastDeleted.reset();
    m_undoBar->hide();
    m_undoTimer->stop();
    reload();
    emit dataChanged();
}

void HistoryView::exportTo(bool json)
{
    const QString suffix = json ? QStringLiteral("json") : QStringLiteral("csv");
    const QString path = QFileDialog::getSaveFileName(
        this, json ? QStringLiteral("Export JSON") : QStringLiteral("Export CSV"),
        QStringLiteral("health-vitals-export.%1").arg(suffix),
        json ? QStringLiteral("JSON files (*.json)") : QStringLiteral("CSV files (*.csv)"));
    if (path.isEmpty())
        return;
    const int count = json ? m_db.exportJson(m_profileId, path) : m_db.exportCsv(m_profileId, path);
    if (count < 0)
        QMessageBox::warning(this, QStringLiteral("Export failed"), QStringLiteral("Could not write %1.").arg(path));
    else
        QMessageBox::information(this, QStringLiteral("Exported"),
                                 QStringLiteral("Saved %1 readings to\n%2").arg(count).arg(path));
}

} // namespace hv::ui
