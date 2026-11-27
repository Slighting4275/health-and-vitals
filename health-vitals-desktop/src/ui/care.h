// Health & Vitals: reminders and medications (review item P8 empty states).
#pragma once

#include "core/database.h"

#include <QWidget>

class QStackedWidget;
class QTableWidget;

namespace hv::ui {

class EmptyState;

class RemindersView : public QWidget {
    Q_OBJECT
public:
    RemindersView(Database &db, QWidget *parent = nullptr);
    void refresh(qint64 profileId);

signals:
    void changed();

private:
    void addReminder();

    Database &m_db;
    qint64 m_profileId = 0;
    QStackedWidget *m_stack;
    QTableWidget *m_table;
    EmptyState *m_empty;
};

class MedicationsView : public QWidget {
    Q_OBJECT
public:
    MedicationsView(Database &db, QWidget *parent = nullptr);
    void refresh(qint64 profileId);

signals:
    void changed();

private:
    void addMedication();

    Database &m_db;
    qint64 m_profileId = 0;
    QStackedWidget *m_stack;
    QTableWidget *m_meds;
    EmptyState *m_empty;
    QTableWidget *m_doses;
};

} // namespace hv::ui
