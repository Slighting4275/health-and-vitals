// Health & Vitals: the dashboard (review items O2, P3, P8, P9).
#pragma once

#include "core/database.h"

#include <QFrame>
#include <QWidget>
#include <vector>

class QGridLayout;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace hv::ui {

class PageHeader;
class Sparkline;
class StatusPill;

class VitalTile : public QFrame {
    Q_OBJECT
public:
    VitalTile(const QString &key, QWidget *parent = nullptr);
    QString key() const { return m_key; }
    void setData(const std::vector<Reading> &recent, const std::vector<Reading> &previous, const Reading *latest);

signals:
    void openHistory(const QString &key);
    void openTrends(const QString &key);
    void logNew(const QString &key);
    void hide(const QString &key);

protected:
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    QString m_key;
    StatusPill *m_pill;
    QLabel *m_value;
    QLabel *m_secondary;
    QLabel *m_hint;
    Sparkline *m_spark;
    QLabel *m_period;
    QLabel *m_when;
};

class DashboardView : public QWidget {
    Q_OBJECT
public:
    DashboardView(Database &db, QWidget *parent = nullptr);
    void refresh(qint64 profileId);

signals:
    void logRequested(const QString &type);
    void trendsRequested(const QString &type);
    void historyRequested(const QString &type);
    void remindersRequested();
    void devicesRequested();

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void relayout();
    void rebuildRail();
    QStringList trackedVitals();
    void setHidden(const QString &key, bool hidden);

    Database &m_db;
    qint64 m_profileId = 0;
    PageHeader *m_header;
    QWidget *m_tilesHost;
    QGridLayout *m_tiles;
    QFrame *m_rail;
    QVBoxLayout *m_railLayout;
    QWidget *m_body;
    QScrollArea *m_scroll = nullptr;
    QGridLayout *m_bodyLayout;
    QWidget *m_addRow;
    QLayout *m_addLayout;
    QWidget *m_firstRun;
    std::vector<VitalTile *> m_tileWidgets;
    int m_columns = 0;
    bool m_railBeside = true;
};

} // namespace hv::ui
