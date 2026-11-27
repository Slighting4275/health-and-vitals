// Health & Vitals: log a measurement (review item O3: opens on the last type
// logged, Device Source is tucked under "More", Enter saves).
#pragma once

#include "core/reading.h"

#include <QDialog>

class QComboBox;
class QDateTimeEdit;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QWidget;

namespace hv::ui {

class LogDialog : public QDialog {
    Q_OBJECT
public:
    LogDialog(qint64 profileId, const QString &initialType, double heightCm, QWidget *parent = nullptr);
    Reading reading() const;
    QString selectedType() const;

private:
    void rebuildFields();
    QSpinBox *addSpin(const QString &label, int lo, int hi, int value, const QString &suffix);
    QDoubleSpinBox *addDouble(const QString &label, double lo, double hi, double value, int decimals,
                              const QString &suffix);

    qint64 m_profileId;
    double m_heightCm;
    QLabel *m_icon;
    QComboBox *m_type;
    QDateTimeEdit *m_when;
    QWidget *m_fieldsHost;
    QFormLayout *m_fields;
    QComboBox *m_tag;
    QLineEdit *m_note;
    QPushButton *m_moreToggle;
    QWidget *m_more;
    QLineEdit *m_source;

    QSpinBox *m_sys = nullptr, *m_dia = nullptr, *m_pulse = nullptr, *m_spo2 = nullptr, *m_oxPulse = nullptr;
    QSpinBox *m_sleepH = nullptr, *m_sleepM = nullptr;
    QDoubleSpinBox *m_value = nullptr, *m_weight = nullptr, *m_height = nullptr;
};

} // namespace hv::ui
