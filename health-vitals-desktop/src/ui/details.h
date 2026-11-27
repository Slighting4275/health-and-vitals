// Health & Vitals: one reading in detail, with newer/older navigation, edit and delete.
#pragma once

#include "core/database.h"

#include <QDialog>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;

namespace hv::ui {

class BpZoneChart;
class GlucoseTargetChart;
class StatusPill;

class ReadingDetailsDialog : public QDialog {
    Q_OBJECT
public:
    ReadingDetailsDialog(Database &db, std::vector<Reading> readings, int index, QWidget *parent = nullptr);
    bool changed() const { return m_changed; }

private:
    void render();
    void step(int delta);
    void beginEdit();
    void saveEdit();
    void cancelEdit();
    void deleteCurrent();
    QLabel *statCell(int row, int column, const QString &title);

    Database &m_db;
    std::vector<Reading> m_readings;
    int m_index;
    bool m_changed = false;

    QLabel *m_icon;
    QLabel *m_when;
    QPushButton *m_newer;
    QPushButton *m_older;
    QPushButton *m_edit;
    QPushButton *m_delete;
    QLabel *m_kind;
    QLabel *m_value;
    QLabel *m_unit;
    StatusPill *m_status;
    QLabel *m_hint;
    QLabel *m_context;
    QLabel *m_source;
    QLabel *m_note;
    QWidget *m_stats;
    QGridLayout *m_statsGrid;
    QLabel *m_sys, *m_dia, *m_pulse, *m_map, *m_pp, *m_irregular;
    BpZoneChart *m_bpChart;
    GlucoseTargetChart *m_glucoseChart;

    QStackedWidget *m_mode;
    QWidget *m_editPanel;
    QLabel *m_editNotice;
    QDoubleSpinBox *m_editV1;
    QDoubleSpinBox *m_editV2;
    QDoubleSpinBox *m_editV3;
    QLabel *m_editV1Label, *m_editV2Label, *m_editV3Label;
    QComboBox *m_editTag;
    QLineEdit *m_editNote;
};

} // namespace hv::ui
