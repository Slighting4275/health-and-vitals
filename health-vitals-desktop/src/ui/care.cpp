#include "care.h"

#include "core/reminders.h"
#include "theme.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMessageBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimeEdit>
#include <QVBoxLayout>

namespace hv::ui {

namespace {

QTableWidget *makeTable(const QStringList &headers, QWidget *parent)
{
    auto *t = new QTableWidget(0, headers.size(), parent);
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->setVisible(false);
    t->verticalHeader()->setDefaultSectionSize(40);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setShowGrid(false);
    t->setAlternatingRowColors(true);
    t->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return t;
}

QDialogButtonBox *saveCancel(QDialog *dialog)
{
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
    Theme::setRole(buttons->button(QDialogButtonBox::Save), "primary");
    buttons->button(QDialogButtonBox::Save)->setDefault(true);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return buttons;
}

QWidget *cellButton(const QString &text, const char *role, QWidget *parent, std::function<void()> onClick)
{
    auto *host = new QWidget(parent);
    auto *l = new QHBoxLayout(host);
    l->setContentsMargins(4, 2, 4, 2);
    auto *b = makeButton(text, role, host);
    QObject::connect(b, &QPushButton::clicked, host, onClick);
    l->addWidget(b);
    l->addStretch();
    return host;
}

} // namespace

// ------------------------------------------------------------- RemindersView

RemindersView::RemindersView(Database &db, QWidget *parent) : QWidget(parent), m_db(db)
{
    Theme::setRole(this, "page");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(space::xl, space::xl, space::xl, space::lg);
    layout->setSpacing(space::lg);
    auto *header = new PageHeader(QStringLiteral("Reminders"),
                                  QStringLiteral("Reminders pop up while Health & Vitals is open. Done hides one for "
                                                 "the rest of the day; Done on a medication reminder logs the dose."),
                                  this);
    auto *add = makeButton(QStringLiteral("+ Add reminder"), "primary", this);
    connect(add, &QPushButton::clicked, this, &RemindersView::addReminder);
    header->addAction(add);
    layout->addWidget(header);

    m_stack = new QStackedWidget(this);
    m_table = makeTable({QStringLiteral("Time"), QStringLiteral("Reminder"), QStringLiteral("For"),
                         QStringLiteral("Today"), QStringLiteral("On"), QString()},
                        m_stack);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_stack->addWidget(m_table);
    m_empty = new EmptyState(QStringLiteral("No reminders yet"),
                             QStringLiteral("Add one for a daily blood pressure check, a fasting glucose test, or a "
                                            "medication."),
                             QStringLiteral("+ Add a reminder"), m_stack);
    connect(m_empty, &EmptyState::actionTriggered, this, &RemindersView::addReminder);
    m_stack->addWidget(m_empty);
    layout->addWidget(m_stack, 1);
}

void RemindersView::refresh(qint64 profileId)
{
    m_profileId = profileId;
    const std::vector<Reminder> reminders = m_db.listReminders(profileId);
    m_stack->setCurrentWidget(reminders.empty() ? static_cast<QWidget *>(m_empty) : m_table);
    m_table->setRowCount(int(reminders.size()));
    const QDateTime now = QDateTime::currentDateTime();
    const QString today = now.date().toString(Qt::ISODate);
    for (int row = 0; row < int(reminders.size()); ++row) {
        const Reminder &r = reminders[row];
        const QTime t = QTime::fromString(r.timeHhmm, QStringLiteral("HH:mm"));
        m_table->setItem(row, 0, new QTableWidgetItem(QLocale(QLocale::English).toString(t, QStringLiteral("h:mm AP"))));
        m_table->setItem(row, 1, new QTableWidgetItem(r.title));
        m_table->setItem(row, 2, new QTableWidgetItem(r.subject.isEmpty() ? QStringLiteral("—") : r.subject));
        QString state;
        if (!r.enabled)
            state = QStringLiteral("Off");
        else if (r.lastDone == today)
            state = QStringLiteral("✓ Done");
        else if (reminderIsDue(r, now))
            state = QStringLiteral("▲ Due now");
        else if (now.time() < t)
            state = QStringLiteral("Later today");
        else
            state = QStringLiteral("Shown");
        m_table->setItem(row, 3, new QTableWidgetItem(state));
        auto *onHost = new QWidget(m_table);
        auto *onLayout = new QHBoxLayout(onHost);
        onLayout->setContentsMargins(8, 0, 0, 0);
        auto *on = new QCheckBox(onHost);
        on->setChecked(r.enabled);
        on->setAccessibleName(QStringLiteral("Reminder %1 enabled").arg(r.title));
        connect(on, &QCheckBox::toggled, this, [this, id = r.id](bool enabled) {
            m_db.setReminderEnabled(id, enabled);
            refresh(m_profileId);
            emit changed();
        });
        onLayout->addWidget(on);
        m_table->setCellWidget(row, 4, onHost);
        m_table->setCellWidget(row, 5, cellButton(QStringLiteral("Delete"), "quiet", m_table, [this, r] {
                                   if (QMessageBox::question(this, QStringLiteral("Delete reminder?"),
                                                             QStringLiteral("Delete “%1”?").arg(r.title)) ==
                                       QMessageBox::Yes) {
                                       m_db.deleteReminder(r.id);
                                       refresh(m_profileId);
                                       emit changed();
                                   }
                               }));
    }
    m_table->resizeColumnToContents(0);
    m_table->resizeColumnToContents(3);
}

void RemindersView::addReminder()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Add a reminder"));
    dialog.setMinimumWidth(420);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(space::xl, space::xl, space::xl, space::xl);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(space::md);
    auto *kind = new QComboBox(&dialog);
    kind->addItem(QStringLiteral("Take a measurement"), QStringLiteral("measurement"));
    kind->addItem(QStringLiteral("Take a medication"), QStringLiteral("medication"));
    form->addRow(QStringLiteral("Type"), kind);
    auto *subject = new QComboBox(&dialog);
    subject->setEditable(true);
    form->addRow(QStringLiteral("For"), subject);
    auto *title = new QLineEdit(&dialog);
    title->setPlaceholderText(QStringLiteral("e.g. Morning blood pressure"));
    form->addRow(QStringLiteral("Title"), title);
    auto *time = new QTimeEdit(QTime(8, 0), &dialog);
    time->setDisplayFormat(QStringLiteral("h:mm AP"));
    form->addRow(QStringLiteral("Time"), time);
    layout->addLayout(form);
    auto fill = [this, kind, subject] {
        subject->clear();
        if (kind->currentData().toString() == u"medication") {
            for (const Medication &m : m_db.listMedications(m_profileId))
                subject->addItem(m.name);
        } else {
            for (const VitalConfig &c : vitalConfigs()) {
                if (c.key != u"note")
                    subject->addItem(vitalIcon(c.key), c.title);
            }
        }
    };
    fill();
    connect(kind, &QComboBox::currentIndexChanged, &dialog, fill);
    QDialogButtonBox *buttons = saveCancel(&dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (title->text().trimmed().isEmpty())
            title->setText(QStringLiteral("%1 reminder").arg(subject->currentText().isEmpty() ? QStringLiteral("Daily") : subject->currentText()));
        dialog.accept();
    });
    layout->addWidget(buttons);
    title->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_db.addReminder(m_profileId, title->text(), kind->currentData().toString(), subject->currentText(),
                     time->time().toString(QStringLiteral("HH:mm")));
    refresh(m_profileId);
    emit changed();
}

// ----------------------------------------------------------- MedicationsView

MedicationsView::MedicationsView(Database &db, QWidget *parent) : QWidget(parent), m_db(db)
{
    Theme::setRole(this, "page");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(space::xl, space::xl, space::xl, space::lg);
    layout->setSpacing(space::lg);
    auto *header = new PageHeader(QStringLiteral("Medications"),
                                  QStringLiteral("What you take, and when you took it."), this);
    auto *add = makeButton(QStringLiteral("+ Add medication"), "primary", this);
    connect(add, &QPushButton::clicked, this, &MedicationsView::addMedication);
    header->addAction(add);
    layout->addWidget(header);

    m_stack = new QStackedWidget(this);
    m_meds = makeTable({QStringLiteral("Medication"), QStringLiteral("Dose"), QStringLiteral("Category"), QString(),
                        QString()},
                       m_stack);
    m_meds->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_stack->addWidget(m_meds);
    m_empty = new EmptyState(QStringLiteral("No medications yet"),
                             QStringLiteral("Add what you take, then log each dose with one click or from a "
                                            "reminder."),
                             QStringLiteral("+ Add a medication"), m_stack);
    connect(m_empty, &EmptyState::actionTriggered, this, &MedicationsView::addMedication);
    m_stack->addWidget(m_empty);
    layout->addWidget(m_stack, 1);

    layout->addWidget(makeLabel(QStringLiteral("RECENT DOSES"), "overline", this));
    m_doses = makeTable({QStringLiteral("When"), QStringLiteral("Medication"), QStringLiteral("Dose")}, this);
    m_doses->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_doses->setMaximumHeight(240);
    layout->addWidget(m_doses);
}

void MedicationsView::refresh(qint64 profileId)
{
    m_profileId = profileId;
    const std::vector<Medication> meds = m_db.listMedications(profileId);
    m_stack->setCurrentWidget(meds.empty() ? static_cast<QWidget *>(m_empty) : m_meds);
    m_meds->setRowCount(int(meds.size()));
    for (int row = 0; row < int(meds.size()); ++row) {
        const Medication &m = meds[row];
        m_meds->setItem(row, 0, new QTableWidgetItem(m.name));
        m_meds->setItem(row, 1, new QTableWidgetItem(m.dose));
        m_meds->setItem(row, 2, new QTableWidgetItem(m.category));
        m_meds->setCellWidget(row, 3, cellButton(QStringLiteral("✓ Took it now"), "primary", m_meds, [this, m] {
                                  m_db.logMedicationDose(m.id, m_profileId, QDateTime::currentDateTime());
                                  refresh(m_profileId);
                                  emit changed();
                              }));
        m_meds->setCellWidget(row, 4, cellButton(QStringLiteral("Delete"), "quiet", m_meds, [this, m] {
                                  if (QMessageBox::question(this, QStringLiteral("Delete medication?"),
                                                            QStringLiteral("Delete %1 and its dose history?").arg(m.name)) ==
                                      QMessageBox::Yes) {
                                      m_db.deleteMedication(m.id);
                                      refresh(m_profileId);
                                      emit changed();
                                  }
                              }));
    }
    m_meds->resizeColumnsToContents();
    m_meds->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);

    const std::vector<MedicationDose> doses = m_db.listMedicationDoses(profileId, 50);
    m_doses->setRowCount(int(doses.size()));
    for (int row = 0; row < int(doses.size()); ++row) {
        m_doses->setItem(row, 0, new QTableWidgetItem(formatWhen(doses[row].takenAt)));
        m_doses->setItem(row, 1, new QTableWidgetItem(doses[row].medicationName));
        m_doses->setItem(row, 2, new QTableWidgetItem(doses[row].medicationDose));
    }
    m_doses->resizeColumnToContents(0);
}

void MedicationsView::addMedication()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Add a medication"));
    dialog.setMinimumWidth(420);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(space::xl, space::xl, space::xl, space::xl);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(space::md);
    auto *name = new QLineEdit(&dialog);
    form->addRow(QStringLiteral("Name"), name);
    auto *dose = new QLineEdit(&dialog);
    dose->setPlaceholderText(QStringLiteral("e.g. 500 mg"));
    form->addRow(QStringLiteral("Dose"), dose);
    auto *category = new QComboBox(&dialog);
    category->addItems(medicationCategories());
    category->setCurrentText(QStringLiteral("Other"));
    form->addRow(QStringLiteral("Category"), category);
    auto *note = new QLineEdit(&dialog);
    form->addRow(QStringLiteral("Note"), note);
    layout->addLayout(form);
    QDialogButtonBox *buttons = saveCancel(&dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (name->text().trimmed().isEmpty()) {
            name->setPlaceholderText(QStringLiteral("A name is required"));
            name->setFocus();
            return;
        }
        dialog.accept();
    });
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_db.addMedication(m_profileId, name->text(), dose->text(), category->currentText(), note->text());
    refresh(m_profileId);
    emit changed();
}

} // namespace hv::ui
