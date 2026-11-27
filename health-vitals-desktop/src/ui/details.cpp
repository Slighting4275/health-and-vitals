#include "details.h"

#include "charts.h"
#include "core/vitals.h"
#include "theme.h"
#include "widgets.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace hv::ui {

ReadingDetailsDialog::ReadingDetailsDialog(Database &db, std::vector<Reading> readings, int index, QWidget *parent)
    : QDialog(parent), m_db(db), m_readings(std::move(readings)), m_index(index)
{
    setWindowTitle(QStringLiteral("Reading details"));
    setSizeGripEnabled(true);
    resize(640, 760);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(space::xl, space::lg, space::xl, space::lg);
    outer->setSpacing(space::md);

    // Header: navigation and actions.
    auto *top = new QHBoxLayout;
    m_newer = makeButton(QStringLiteral("◀ Newer"), nullptr, this);
    m_newer->setToolTip(QStringLiteral("Newer reading (Alt+Left)"));
    connect(m_newer, &QPushButton::clicked, this, [this] { step(-1); });
    top->addWidget(m_newer);
    m_when = makeLabel(QString(), "section", this);
    m_when->setAlignment(Qt::AlignCenter);
    top->addWidget(m_when, 1);
    m_older = makeButton(QStringLiteral("Older ▶"), nullptr, this);
    m_older->setToolTip(QStringLiteral("Older reading (Alt+Right)"));
    connect(m_older, &QPushButton::clicked, this, [this] { step(1); });
    top->addWidget(m_older);
    outer->addLayout(top);
    new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Left), this, [this] { step(-1); });
    new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Right), this, [this] { step(1); });

    m_mode = new QStackedWidget(this);

    // View mode.
    auto *scroll = new QScrollArea(m_mode);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *view = new QWidget(scroll);
    auto *v = new QVBoxLayout(view);
    v->setContentsMargins(0, 0, space::xs, 0);
    v->setSpacing(space::sm);

    auto *kindRow = new QHBoxLayout;
    kindRow->addStretch();
    m_icon = new QLabel(view);
    kindRow->addWidget(m_icon);
    m_kind = makeLabel(QString(), "secondary", view);
    kindRow->addWidget(m_kind);
    kindRow->addStretch();
    v->addLayout(kindRow);
    m_value = makeLabel(QString(), "title", view);
    QFont big = m_value->font();
    big.setPixelSize(44);
    big.setBold(true);
    m_value->setFont(big);
    m_value->setAlignment(Qt::AlignCenter);
    v->addWidget(m_value);
    m_unit = makeLabel(QString(), "secondary", view);
    m_unit->setAlignment(Qt::AlignCenter);
    v->addWidget(m_unit);
    auto *statusRow = new QHBoxLayout;
    statusRow->addStretch();
    m_status = new StatusPill(view);
    statusRow->addWidget(m_status);
    statusRow->addStretch();
    v->addLayout(statusRow);
    m_hint = makeLabel(QString(), "caption", view);
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setWordWrap(true);
    v->addWidget(m_hint);

    auto *info = new QFormLayout;
    info->setLabelAlignment(Qt::AlignLeft);
    info->setHorizontalSpacing(space::xl);
    m_context = new QLabel(view);
    m_context->setWordWrap(true);
    m_source = new QLabel(view);
    m_note = new QLabel(view);
    m_note->setWordWrap(true);
    m_note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    info->addRow(makeLabel(QStringLiteral("Context"), "secondary", view), m_context);
    info->addRow(makeLabel(QStringLiteral("Source"), "secondary", view), m_source);
    info->addRow(makeLabel(QStringLiteral("Note"), "secondary", view), m_note);
    v->addSpacing(space::sm);
    v->addLayout(info);

    m_stats = new QWidget(view);
    m_statsGrid = new QGridLayout(m_stats);
    m_statsGrid->setContentsMargins(0, space::sm, 0, 0);
    m_statsGrid->setSpacing(space::sm);
    m_sys = statCell(0, 0, QStringLiteral("Systolic"));
    m_dia = statCell(0, 1, QStringLiteral("Diastolic"));
    m_pulse = statCell(0, 2, QStringLiteral("Pulse"));
    m_map = statCell(1, 0, QStringLiteral("Mean arterial pressure"));
    m_pp = statCell(1, 1, QStringLiteral("Pulse pressure"));
    m_irregular = statCell(1, 2, QStringLiteral("Irregular heartbeat"));
    v->addWidget(m_stats);

    m_bpChart = new BpZoneChart(view);
    m_bpChart->setMinimumHeight(330);
    v->addWidget(m_bpChart);
    m_glucoseChart = new GlucoseTargetChart(view);
    m_glucoseChart->setMinimumHeight(320);
    v->addWidget(m_glucoseChart);
    v->addStretch();
    scroll->setWidget(view);
    m_mode->addWidget(scroll);

    // Edit mode.
    m_editPanel = new QWidget(m_mode);
    auto *e = new QVBoxLayout(m_editPanel);
    e->setContentsMargins(0, 0, 0, 0);
    m_editNotice = makeLabel(QString(), "caption", m_editPanel);
    m_editNotice->setWordWrap(true);
    e->addWidget(m_editNotice);
    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setVerticalSpacing(space::md);
    auto makeSpin = [this] {
        auto *s = new QDoubleSpinBox(m_editPanel);
        s->setRange(0, 200000);
        return s;
    };
    m_editV1 = makeSpin();
    m_editV2 = makeSpin();
    m_editV3 = makeSpin();
    m_editV1Label = new QLabel(m_editPanel);
    m_editV2Label = new QLabel(m_editPanel);
    m_editV3Label = new QLabel(m_editPanel);
    form->addRow(m_editV1Label, m_editV1);
    form->addRow(m_editV2Label, m_editV2);
    form->addRow(m_editV3Label, m_editV3);
    m_editTag = new QComboBox(m_editPanel);
    m_editTag->setEditable(true);
    form->addRow(QStringLiteral("Context"), m_editTag);
    m_editNote = new QLineEdit(m_editPanel);
    form->addRow(QStringLiteral("Note"), m_editNote);
    e->addLayout(form);
    e->addStretch();
    auto *editButtons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, m_editPanel);
    Theme::setRole(editButtons->button(QDialogButtonBox::Save), "primary");
    editButtons->button(QDialogButtonBox::Save)->setDefault(true);
    connect(editButtons, &QDialogButtonBox::accepted, this, &ReadingDetailsDialog::saveEdit);
    connect(editButtons, &QDialogButtonBox::rejected, this, &ReadingDetailsDialog::cancelEdit);
    e->addWidget(editButtons);
    m_mode->addWidget(m_editPanel);
    outer->addWidget(m_mode, 1);

    // Footer.
    auto *footer = new QHBoxLayout;
    m_delete = makeButton(QStringLiteral("Delete…"), "danger", this);
    m_delete->setAutoDefault(false);
    connect(m_delete, &QPushButton::clicked, this, &ReadingDetailsDialog::deleteCurrent);
    footer->addWidget(m_delete);
    footer->addStretch();
    m_edit = makeButton(QStringLiteral("Edit"), nullptr, this);
    m_edit->setAutoDefault(false);
    connect(m_edit, &QPushButton::clicked, this, &ReadingDetailsDialog::beginEdit);
    footer->addWidget(m_edit);
    auto *close = makeButton(QStringLiteral("Close"), "primary", this);
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(close);
    outer->addLayout(footer);

    render();
}

QLabel *ReadingDetailsDialog::statCell(int row, int column, const QString &title)
{
    auto *card = makeCard("panel", m_stats);
    auto *l = new QVBoxLayout(card);
    l->setContentsMargins(space::md, space::sm, space::md, space::sm);
    l->setSpacing(2);
    l->addWidget(makeLabel(title, "caption", card));
    auto *value = makeLabel(QString(), "section", card);
    l->addWidget(value);
    m_statsGrid->addWidget(card, row, column);
    return value;
}

void ReadingDetailsDialog::step(int delta)
{
    if (m_mode->currentWidget() == m_editPanel)
        return;
    const int next = m_index + delta;
    if (next < 0 || next >= int(m_readings.size()))
        return;
    m_index = next;
    render();
}

void ReadingDetailsDialog::render()
{
    m_mode->setCurrentIndex(0);
    m_newer->setEnabled(m_index > 0);
    m_older->setEnabled(m_index + 1 < int(m_readings.size()));
    if (m_index < 0 || m_index >= int(m_readings.size())) {
        m_value->setText(QStringLiteral("No reading"));
        m_edit->setEnabled(false);
        m_delete->setEnabled(false);
        return;
    }
    const Reading &r = m_readings[m_index];
    const VitalConfig *c = vitalConfig(r.type);
    m_when->setText(QLocale(QLocale::English).toString(r.timestamp.toLocalTime(),
                                                        QStringLiteral("ddd, MMM d, yyyy  ·  h:mm AP")));
    m_icon->setPixmap(vitalIcon(r.type).pixmap(22, 22));
    m_kind->setText(c ? c->title : r.type);
    const QString primary = r.primaryText();
    const QString unitText = r.unit.isEmpty() ? QString() : r.unit;
    QString valueOnly = primary;
    if (!unitText.isEmpty() && valueOnly.endsWith(u' ' + unitText))
        valueOnly.chop(unitText.size() + 1);
    m_value->setText(valueOnly);
    QStringList unitLine;
    if (!unitText.isEmpty() && valueOnly != primary)
        unitLine << unitText;
    if (!r.secondaryText().isEmpty())
        unitLine << r.secondaryText();
    m_unit->setText(unitLine.join(QStringLiteral("   ·   ")));
    const Status s = classify(r);
    m_status->setStatus(s.label, s.tone);
    m_hint->setText(s.hint);
    m_hint->setVisible(!s.hint.isEmpty());
    const bool missingMeal = r.type == u"glucose" && !hasMealContext(r.tag);
    m_context->setText(missingMeal ? QStringLiteral("No meal tag. Choose Edit to add one.")
                                   : (r.tag.isEmpty() ? QStringLiteral("—") : r.tag));
    m_source->setText(r.isManual() ? QStringLiteral("Logged by hand") : r.deviceSource);
    m_note->setText(r.note.isEmpty() ? QStringLiteral("—") : r.note);

    const bool bp = r.type == u"blood_pressure";
    m_stats->setVisible(bp);
    m_bpChart->setVisible(bp);
    m_glucoseChart->setVisible(r.type == u"glucose");
    if (bp) {
        const double sys = r.val1, dia = r.val2.value_or(0);
        m_sys->setText(QStringLiteral("%1 mmHg").arg(int(sys)));
        m_dia->setText(QStringLiteral("%1 mmHg").arg(int(dia)));
        m_pulse->setText(r.val3 ? QStringLiteral("%1 bpm").arg(int(*r.val3)) : QStringLiteral("—"));
        m_map->setText(QStringLiteral("%1 mmHg").arg(r.mapValue ? int(*r.mapValue) : meanArterialPressure(sys, dia)));
        m_pp->setText(QStringLiteral("%1 mmHg").arg(pulsePressure(sys, dia)));
        m_irregular->setText(!r.irregularPulse ? QStringLiteral("Not reported")
                                               : (*r.irregularPulse ? QStringLiteral("▲ Detected") : QStringLiteral("✓ Not detected")));
        std::vector<Reading> recent;
        for (const Reading &x : m_db.readingsBetween(r.profileId, r.type, r.timestamp.addDays(-30), r.timestamp))
            recent.push_back(x);
        m_bpChart->setReadings(r, recent);
    }
    if (r.type == u"glucose")
        m_glucoseChart->setReading(r);
    m_edit->setEnabled(true);
    m_delete->setEnabled(true);
    m_edit->setText(missingMeal ? QStringLiteral("Add meal tag") : QStringLiteral("Edit"));
}

void ReadingDetailsDialog::beginEdit()
{
    if (m_index < 0 || m_index >= int(m_readings.size()))
        return;
    const Reading &r = m_readings[m_index];
    const bool manual = r.isManual();
    m_editNotice->setText(manual ? QStringLiteral("Change the values, context or note.")
                                 : QStringLiteral("Numbers from %1 stay as the meter recorded them. You can change "
                                                  "the context (for example the meal tag) and the note.")
                                       .arg(r.deviceSource));
    auto setRow = [&](QLabel *label, QDoubleSpinBox *spin, const QString &title, std::optional<double> value,
                      int decimals, bool show) {
        label->setText(title);
        label->setVisible(show);
        spin->setVisible(show);
        spin->setDecimals(decimals);
        spin->setValue(value.value_or(0));
        spin->setEnabled(manual);
    };
    const bool note = r.type == u"note";
    const bool bp = r.type == u"blood_pressure";
    const bool ox = r.type == u"oxygen";
    const VitalConfig *c = vitalConfig(r.type);
    const int decimals = c ? c->decimals : 1;
    setRow(m_editV1Label, m_editV1, bp ? QStringLiteral("Systolic") : (c ? c->title : QStringLiteral("Value")),
           r.val1, r.type == u"glucose" && r.unit == u"mmol/L" ? 1 : decimals, !note);
    setRow(m_editV2Label, m_editV2, bp ? QStringLiteral("Diastolic") : QStringLiteral("Pulse"), r.val2, 0, bp || ox);
    setRow(m_editV3Label, m_editV3, QStringLiteral("Pulse"), r.val3, 0, bp);
    m_editTag->clear();
    m_editTag->addItems(tagsForVital(r.type));
    m_editTag->setCurrentText(r.tag);
    m_editTag->setEnabled(!note);
    m_editNote->setText(r.note);
    m_mode->setCurrentWidget(m_editPanel);
    m_edit->setEnabled(false);
    m_delete->setEnabled(false);
    (r.type == u"glucose" && !hasMealContext(r.tag)) ? m_editTag->setFocus() : m_editV1->setFocus();
}

void ReadingDetailsDialog::saveEdit()
{
    Reading &r = m_readings[m_index];
    const bool bp = r.type == u"blood_pressure";
    const bool ox = r.type == u"oxygen";
    applyReadingEdit(r, m_editV1->value(), (bp || ox) ? std::optional<double>(m_editV2->value()) : std::nullopt,
                     bp ? std::optional<double>(m_editV3->value()) : std::nullopt, m_editTag->currentText(),
                     m_editNote->text());
    m_db.updateReading(r);
    m_changed = true;
    render();
}

void ReadingDetailsDialog::cancelEdit()
{
    render();
}

void ReadingDetailsDialog::deleteCurrent()
{
    if (m_index < 0 || m_index >= int(m_readings.size()) || !m_readings[m_index].id)
        return;
    const Reading r = m_readings[m_index];
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Delete reading?"),
                    QStringLiteral("Delete %1 from %2? This cannot be undone here.")
                        .arg(r.displayText(), formatWhen(r.timestamp)),
                    QMessageBox::NoButton, this);
    QPushButton *del = box.addButton(QStringLiteral("Delete"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != del)
        return;
    m_db.deleteReading(*r.id);
    m_changed = true;
    m_readings.erase(m_readings.begin() + m_index);
    if (m_index >= int(m_readings.size()))
        m_index = int(m_readings.size()) - 1;
    if (m_readings.empty())
        accept();
    else
        render();
}

} // namespace hv::ui
