// Health & Vitals: small shared widgets and formatting helpers.
#pragma once

#include "core/vitals.h"

#include <QFrame>
#include <QIcon>
#include <QLabel>
#include <QLayout>
#include <QPushButton>

class QHBoxLayout;
class QVBoxLayout;

namespace hv::ui {

QString assetsDir();
QIcon vitalIcon(const QString &key);
QIcon assetIcon(const QString &file);
QString deviceIconFile(const QString &category);

// 12-hour local time, e.g. "Nov 27, 2:52 AM".
QString formatWhen(const QDateTime &moment);
QString formatDate(const QDateTime &moment);
// "just now", "5 min ago", "2 h ago", "3 days ago", or a date.
QString relativeTime(const QDateTime &moment, const QDateTime &now = QDateTime::currentDateTime());

// The icon recoloured to `color` (keeps its alpha), for monochrome UI icons.
QIcon tintedIcon(const QString &file, const QColor &color);

QPushButton *makeButton(const QString &text, const char *role = nullptr, QWidget *parent = nullptr);
QLabel *makeLabel(const QString &text, const char *role = nullptr, QWidget *parent = nullptr);
QFrame *makeCard(const char *role = "card", QWidget *parent = nullptr);

// Status badge: glyph + text on the tone's fill, so meaning never rests on colour alone.
class StatusPill : public QLabel {
    Q_OBJECT
public:
    explicit StatusPill(QWidget *parent = nullptr);
    void setStatus(const QString &label, Tone tone);
    void clearStatus(const QString &label = QStringLiteral("No data"));

private:
    void restyle();
    QString m_label;
    Tone m_tone = Tone::Neutral;
};

// Friendly empty state with one action (review item P8).
class EmptyState : public QFrame {
    Q_OBJECT
public:
    EmptyState(const QString &title, const QString &body, const QString &action, QWidget *parent = nullptr);
    QPushButton *actionButton() const { return m_action; }

signals:
    void actionTriggered();

private:
    QPushButton *m_action;
};

// Lays widgets out left to right and wraps to new rows, so a row of chips
// never forces the page wider than the window (review item P3).
class FlowLayout : public QLayout {
public:
    explicit FlowLayout(QWidget *parent = nullptr, int spacing = 8);
    ~FlowLayout() override;
    void addItem(QLayoutItem *item) override;
    int count() const override { return int(m_items.size()); }
    QLayoutItem *itemAt(int index) const override;
    QLayoutItem *takeAt(int index) override;
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return doLayout(QRect(0, 0, width, 0), true); }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override;
    void setGeometry(const QRect &rect) override;

private:
    int doLayout(const QRect &rect, bool testOnly) const;
    QList<QLayoutItem *> m_items;
    int m_spacing;
};

// Page header: title, optional subtitle, and a slot for actions on the right.
class PageHeader : public QWidget {
    Q_OBJECT
public:
    PageHeader(const QString &title, const QString &subtitle = QString(), QWidget *parent = nullptr);
    void setTitle(const QString &title);
    void addAction(QWidget *widget);

private:
    QLabel *m_title;
    QHBoxLayout *m_actions;
};

} // namespace hv::ui
