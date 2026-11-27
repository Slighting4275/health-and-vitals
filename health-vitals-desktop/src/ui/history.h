// Health & Vitals: measurement history (review item P7).
#pragma once

#include "core/database.h"

#include <QAbstractTableModel>
#include <QWidget>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTableView;
class QTimer;

namespace hv::ui {

class EmptyState;

class HistoryModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { When, Measurement, Value, Extra, Status, Context, Source, Note, ColumnCount };
    using QAbstractTableModel::QAbstractTableModel;
    void setReadings(std::vector<Reading> readings);
    const std::vector<Reading> &readings() const { return m_readings; }
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    std::vector<Reading> m_readings;
};

class HistoryView : public QWidget {
    Q_OBJECT
public:
    HistoryView(Database &db, QWidget *parent = nullptr);
    void refresh(qint64 profileId);
    void selectType(const QString &type);

signals:
    void logRequested(const QString &type);
    void dataChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void openDetails(int row);
    void deleteRow(int row);
    void undoDelete();
    void showMenu(const QPoint &pos);
    void exportTo(bool json);
    void reload();

    Database &m_db;
    qint64 m_profileId = 0;
    QComboBox *m_type;
    QLineEdit *m_search;
    QTableView *m_table;
    HistoryModel *m_model;
    QLabel *m_count;
    QStackedWidget *m_stack;
    EmptyState *m_empty;
    QWidget *m_undoBar;
    QLabel *m_undoText;
    QTimer *m_undoTimer;
    std::optional<Reading> m_lastDeleted;
};

} // namespace hv::ui
