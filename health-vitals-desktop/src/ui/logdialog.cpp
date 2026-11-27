#include "logdialog.h"

#include "core/vitals.h"
#include "theme.h"
#include "widgets.h"

#include <QComboBox>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace hv::ui {

LogDialog::LogDialog(qint64 profileId, const QString &initialType, double heightCm, QWidget *parent)
    : QDialog(parent), m_profileId(profileId), m_heightCm(heightCm > 0 ? heightCm : 175.0)
{
    setWindowTitle(QStringLiteral("Log a measurement"));
    setMinimumWidth(440);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(space::xl, space::xl, space::xl, space::xl);
    layout->setSpacing(space::lg);

    auto *header = new QHBoxLayout;
    m_icon = new QLabel(this);
    header->addWidget(m_icon);
    header->addWidget(makeLabel(QStringLiteral("Log a measurement"), "section", this));
    header->addStretch();
    layout->addLayout(header);

    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setHorizontalSpacing(space::md);
    form->setVerticalSpacing(space::md);

    m_type = new QComboBox(this);
    for (const VitalConfig &c : vitalConfigs())
        m_type->addItem(vitalIcon(c.key), c.title, c.key);
    const int initial = m_type->findData(initialType);
    m_type->setCurrentIndex(initial >= 0 ? initial : 0);
    form->addRow(QStringLiteral("Measurement"), m_type);

    m_when = new QDateTimeEdit(QDateTime::currentDateTime(), this);
    m_when->setCalendarPopup(true);
    m_when->setDisplayFormat(QStringLiteral("MMM d, yyyy  h:mm AP"));
    form->addRow(QStringLiteral("Date and time"), m_when);

    m_fieldsHost = new QWidget(this);
    m_fields = new QFormLayout(m_fieldsHost);
    m_fields->setContentsMargins(0, 0, 0, 0);
    m_fields->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_fields->setHorizontalSpacing(space::md);
    m_fields->setVerticalSpacing(space::md);
    form->addRow(m_fieldsHost);

    m_tag = new QComboBox(this);
    m_tag->setEditable(true);
    form->addRow(QStringLiteral("Context"), m_tag);

    m_note = new QLineEdit(this);
    m_note->setPlaceholderText(QStringLiteral("Optional: how you felt, what you ate..."));
    form->addRow(QStringLiteral("Note"), m_note);
    layout->addLayout(form);

    m_moreToggle = makeButton(QStringLiteral("▸ More options"), "quiet", this);
    m_moreToggle->setCheckable(true);
    m_moreToggle->setAutoDefault(false);
    layout->addWidget(m_moreToggle, 0, Qt::AlignLeft);
    m_more = new QWidget(this);
    auto *moreForm = new QFormLayout(m_more);
    moreForm->setContentsMargins(0, 0, 0, 0);
    moreForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_source = new QLineEdit(QStringLiteral("Manual"), this);
    moreForm->addRow(QStringLiteral("Device"), m_source);
    m_more->setVisible(false);
    layout->addWidget(m_more);
    connect(m_moreToggle, &QPushButton::toggled, this, [this](bool open) {
        m_more->setVisible(open);
        m_moreToggle->setText(open ? QStringLiteral("▾ Fewer options") : QStringLiteral("▸ More options"));
        adjustSize();
    });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    QPushButton *save = buttons->button(QDialogButtonBox::Save);
    Theme::setRole(save, "primary");
    save->setDefault(true);  // Enter saves
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(m_type, &QComboBox::currentIndexChanged, this, &LogDialog::rebuildFields);
    rebuildFields();
}

QString LogDialog::selectedType() const
{
    return m_type->currentData().toString();
}

QSpinBox *LogDialog::addSpin(const QString &label, int lo, int hi, int value, const QString &suffix)
{
    auto *spin = new QSpinBox(m_fieldsHost);
    spin->setRange(lo, hi);
    spin->setValue(value);
    spin->setSuffix(suffix);
    spin->setAccessibleName(label);
    m_fields->addRow(label, spin);
    return spin;
}

QDoubleSpinBox *LogDialog::addDouble(const QString &label, double lo, double hi, double value, int decimals,
                                     const QString &suffix)
{
    auto *spin = new QDoubleSpinBox(m_fieldsHost);
    spin->setRange(lo, hi);
    spin->setDecimals(decimals);
    spin->setValue(value);
    spin->setSuffix(suffix);
    spin->setAccessibleName(label);
    m_fields->addRow(label, spin);
    return spin;
}

void LogDialog::rebuildFields()
{
    while (m_fields->rowCount() > 0)
        m_fields->removeRow(0);
    m_sys = m_dia = m_pulse = m_spo2 = m_oxPulse = m_sleepH = m_sleepM = nullptr;
    m_value = m_weight = m_height = nullptr;

    const QString type = selectedType();
    const VitalConfig *c = vitalConfig(type);
    m_icon->setPixmap(vitalIcon(type).pixmap(28, 28));
    m_tag->clear();
    m_tag->addItems(tagsForVital(type));
    m_tag->setVisible(type != u"note");

    QWidget *first = nullptr;
    if (type == u"blood_pressure") {
        m_sys = addSpin(QStringLiteral("Systolic (top)"), 40, 260, 120, QStringLiteral(" mmHg"));
        m_dia = addSpin(QStringLiteral("Diastolic (bottom)"), 30, 180, 80, QStringLiteral(" mmHg"));
        m_pulse = addSpin(QStringLiteral("Pulse"), 30, 220, 72, QStringLiteral(" bpm"));
        first = m_sys;
    } else if (type == u"oxygen") {
        m_spo2 = addSpin(QStringLiteral("SpO2"), 60, 100, 98, QStringLiteral(" %"));
        m_oxPulse = addSpin(QStringLiteral("Pulse"), 30, 220, 72, QStringLiteral(" bpm"));
        first = m_spo2;
    } else if (type == u"weight") {
        m_weight = addDouble(QStringLiteral("Weight"), 10, 350, 75, 1, QStringLiteral(" kg"));
        m_height = addDouble(QStringLiteral("Height (for BMI)"), 50, 250, m_heightCm, 1, QStringLiteral(" cm"));
        first = m_weight;
    } else if (type == u"sleep") {
        m_sleepH = addSpin(QStringLiteral("Hours"), 0, 16, 7, QStringLiteral(" h"));
        m_sleepM = addSpin(QStringLiteral("Minutes"), 0, 59, 30, QStringLiteral(" min"));
        first = m_sleepH;
    } else if (type != u"note" && c) {
        const QString suffix = c->unit.isEmpty() ? QString() : u' ' + c->unit;
        m_value = addDouble(c->title, c->minValue, c->maxValue, c->defaultValue, c->decimals, suffix);
        first = m_value;
    }
    if (type == u"note")
        m_note->setPlaceholderText(QStringLiteral("Write your note"));
    else
        m_note->setPlaceholderText(QStringLiteral("Optional: how you felt, what you ate..."));
    if (first) {
        setTabOrder(m_when, first);
        first->setFocus();
        if (auto *spin = qobject_cast<QAbstractSpinBox *>(first))
            spin->selectAll();
    } else {
        m_note->setFocus();
    }
    adjustSize();
}

Reading LogDialog::reading() const
{
    Reading r;
    r.profileId = m_profileId;
    r.timestamp = m_when->dateTime();
    r.type = selectedType();
    const VitalConfig *c = vitalConfig(r.type);
    r.unit = c ? c->unit : QString();
    if (m_sys) {
        r.val1 = m_sys->value();
        r.val2 = m_dia->value();
        r.val3 = m_pulse->value();
    } else if (m_spo2) {
        r.val1 = m_spo2->value();
        r.val2 = m_oxPulse->value();
    } else if (m_weight) {
        r.val1 = m_weight->value();
        r.val2 = computeBmi(r.val1, m_height->value());
    } else if (m_sleepH) {
        r.val1 = m_sleepH->value() * 60 + m_sleepM->value();
    } else if (m_value) {
        r.val1 = m_value->value();
    }
    r.tag = r.type == u"note" ? QString() : m_tag->currentText().trimmed();
    r.note = m_note->text().trimmed();
    const QString source = m_source->text().trimmed();
    r.deviceSource = source.isEmpty() ? QStringLiteral("Manual") : source;
    return r;
}

} // namespace hv::ui
