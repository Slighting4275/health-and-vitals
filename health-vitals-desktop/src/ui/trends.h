// Health & Vitals: trend chart and period statistics (review items P2, P5).
#pragma once

#include "core/database.h"

#include <QWidget>

class QButtonGroup;
class QComboBox;
class QGridLayout;
class QLabel;

namespace hv::ui {

class TrendChart;

class TrendsView : public QWidget {
    Q_OBJECT
public:
    TrendsView(Database &db, QWidget *parent = nullptr);
    void refresh(qint64 profileId);
    void selectVital(const QString &type);

private:
    QLabel *addStat(QGridLayout *grid, int column, const QString &title, const QString &help);

    Database &m_db;
    qint64 m_profileId = 0;
    int m_days = 30;
    QComboBox *m_vital;
    QButtonGroup *m_periods;
    TrendChart *m_chart;
    QLabel *m_avg, *m_min, *m_max, *m_inTarget, *m_count;
};

} // namespace hv::ui
