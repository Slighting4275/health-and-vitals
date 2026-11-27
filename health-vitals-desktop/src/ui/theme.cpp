#include "theme.h"

#include <QApplication>
#include <QGuiApplication>
#include <QPalette>
#include <QStyle>
#include <QStyleHints>
#include <QWidget>
#include <cmath>

namespace hv::ui {

namespace {

QString css(const QColor &c)
{
    if (c.alpha() == 255)
        return c.name(QColor::HexRgb);
    return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alphaF(), 0, 'f', 3);
}

double channel(double v)
{
    v /= 255.0;
    return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

double luminance(const QColor &c)
{
    return 0.2126 * channel(c.red()) + 0.7152 * channel(c.green()) + 0.0722 * channel(c.blue());
}

} // namespace

const ToneColors &Palette::tone(Tone t) const
{
    switch (t) {
    case Tone::Info: return info;
    case Tone::Good: return good;
    case Tone::Caution: return caution;
    case Tone::Warning: return warning;
    case Tone::Danger: return danger;
    case Tone::Neutral: break;
    }
    return neutral;
}

Palette Theme::darkPalette()
{
    Palette p;
    p.dark = true;
    p.body = QColor("#111417");
    p.surface = QColor("#171B20");
    p.card = QColor("#1E232A");
    p.cardHover = QColor("#242A32");
    p.sunken = QColor("#14181C");
    p.border = QColor("#2C333D");
    p.borderStrong = QColor("#3D4652");
    p.textPrimary = QColor("#E8ECEF");
    p.textSecondary = QColor("#B3BCC5");
    p.textMuted = QColor("#8E99A4");
    p.accent = QColor("#00796B");  // white on it is 5.3:1 (the old #009688 was 3.7:1)
    p.accentHover = QColor("#00695C");
    p.onAccent = QColor("#FFFFFF");
    p.accentText = QColor("#4DD0C1");
    p.focus = QColor("#7FDBFF");
    p.dangerAction = QColor("#C62828");
    p.onDangerAction = QColor("#FFFFFF");
    p.neutral = {QColor("#B3BCC5"), QColor("#3A434E"), QColor("#E8ECEF"), QStringLiteral("•")};
    p.info = {QColor("#7CB8FF"), QColor("#1E5AA8"), QColor("#FFFFFF"), QStringLiteral("▼")};
    p.good = {QColor("#6BD48A"), QColor("#1F7A3A"), QColor("#FFFFFF"), QStringLiteral("✓")};
    p.caution = {QColor("#F2CC5B"), QColor("#8A6A00"), QColor("#FFFFFF"), QStringLiteral("◆")};
    p.warning = {QColor("#FFAB5E"), QColor("#A04A00"), QColor("#FFFFFF"), QStringLiteral("▲")};
    p.danger = {QColor("#FF8A80"), QColor("#B3261E"), QColor("#FFFFFF"), QStringLiteral("‼")};
    return p;
}

Palette Theme::lightPalette()
{
    Palette p;
    p.dark = false;
    p.body = QColor("#F1F4F7");
    p.surface = QColor("#F8FAFB");
    p.card = QColor("#FFFFFF");
    p.cardHover = QColor("#F4F8F8");
    p.sunken = QColor("#EEF2F5");
    p.border = QColor("#D5DCE3");
    p.borderStrong = QColor("#B6C1CC");
    p.textPrimary = QColor("#0F1A20");
    p.textSecondary = QColor("#3E4C58");
    p.textMuted = QColor("#5B6874");
    p.accent = QColor("#00796B");
    p.accentHover = QColor("#00695C");
    p.onAccent = QColor("#FFFFFF");
    p.accentText = QColor("#00695C");
    p.focus = QColor("#0B57D0");
    p.dangerAction = QColor("#B3261E");
    p.onDangerAction = QColor("#FFFFFF");
    p.neutral = {QColor("#3E4C58"), QColor("#E3E8ED"), QColor("#1B2730"), QStringLiteral("•")};
    p.info = {QColor("#1A56B0"), QColor("#1A56B0"), QColor("#FFFFFF"), QStringLiteral("▼")};
    p.good = {QColor("#1B6E34"), QColor("#1B6E34"), QColor("#FFFFFF"), QStringLiteral("✓")};
    p.caution = {QColor("#7A5B00"), QColor("#7A5B00"), QColor("#FFFFFF"), QStringLiteral("◆")};
    p.warning = {QColor("#9A4300"), QColor("#9A4300"), QColor("#FFFFFF"), QStringLiteral("▲")};
    p.danger = {QColor("#B3261E"), QColor("#B3261E"), QColor("#FFFFFF"), QStringLiteral("‼")};
    return p;
}

double Theme::contrastRatio(const QColor &a, const QColor &b)
{
    const double la = luminance(a);
    const double lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

QString Theme::modeName(ThemeMode mode)
{
    switch (mode) {
    case ThemeMode::Light: return QStringLiteral("light");
    case ThemeMode::Dark: return QStringLiteral("dark");
    case ThemeMode::System: break;
    }
    return QStringLiteral("system");
}

ThemeMode Theme::modeFromName(const QString &name)
{
    if (name == u"light")
        return ThemeMode::Light;
    if (name == u"dark")
        return ThemeMode::Dark;
    return ThemeMode::System;
}

Theme &Theme::instance()
{
    static Theme theme;
    return theme;
}

void Theme::setMode(ThemeMode mode)
{
    m_mode = mode;
    rebuild();
}

void Theme::apply(QApplication &app)
{
    m_app = &app;
    connect(app.styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (m_mode == ThemeMode::System)
            rebuild();
    });
    rebuild();
}

void Theme::setRole(QWidget *widget, const char *role)
{
    widget->setProperty("role", QString::fromLatin1(role));
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

void Theme::rebuild()
{
    bool dark = true;
    if (m_mode == ThemeMode::Light) {
        dark = false;
    } else if (m_mode == ThemeMode::System) {
        // Linux desktops that report nothing get the dark theme, as before.
        dark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    }
    m_palette = dark ? darkPalette() : lightPalette();
    if (m_app) {
        QPalette pal;
        pal.setColor(QPalette::Window, m_palette.body);
        pal.setColor(QPalette::WindowText, m_palette.textPrimary);
        pal.setColor(QPalette::Base, m_palette.card);
        pal.setColor(QPalette::AlternateBase, m_palette.surface);
        pal.setColor(QPalette::Text, m_palette.textPrimary);
        pal.setColor(QPalette::PlaceholderText, m_palette.textMuted);
        pal.setColor(QPalette::Button, m_palette.card);
        pal.setColor(QPalette::ButtonText, m_palette.textPrimary);
        pal.setColor(QPalette::Highlight, m_palette.accent);
        pal.setColor(QPalette::HighlightedText, m_palette.onAccent);
        pal.setColor(QPalette::ToolTipBase, m_palette.card);
        pal.setColor(QPalette::ToolTipText, m_palette.textPrimary);
        pal.setColor(QPalette::Link, m_palette.accentText);
        m_app->setPalette(pal);
        m_app->setStyleSheet(styleSheet());
    }
    emit changed();
}

QString Theme::styleSheet() const
{
    const Palette &p = m_palette;
    QString s;
    s += QStringLiteral(R"(
QWidget { color: %1; font-size: %2px; }
QMainWindow, QDialog { background: %3; }
QToolTip { color: %1; background: %4; border: 1px solid %5; padding: 6px; }
QLabel { background: transparent; }
QLabel[role="title"] { font-size: %6px; font-weight: 700; }
QLabel[role="subtitle"] { color: %7; font-size: %2px; }
QLabel[role="section"] { font-size: %8px; font-weight: 700; }
QLabel[role="caption"] { color: %9; font-size: %10px; }
QLabel[role="overline"] { color: %11; font-size: %10px; font-weight: 700; letter-spacing: 1px; }
QLabel[role="metric"] { font-size: %12px; font-weight: 700; }
QLabel[role="secondary"] { color: %7; }
QLabel[role="emptyTitle"] { font-size: %8px; font-weight: 700; }
)")
             .arg(css(p.textPrimary))
             .arg(typeScale::body)
             .arg(css(p.body), css(p.card), css(p.borderStrong))
             .arg(typeScale::title)
             .arg(css(p.textSecondary))
             .arg(typeScale::subtitle)
             .arg(css(p.textMuted))
             .arg(typeScale::caption)
             .arg(css(p.accentText))
             .arg(typeScale::metric);

    s += QStringLiteral(R"(
QFrame[role="sidebar"] { background: %1; border: none; border-right: 1px solid %2; }
QFrame[role="card"] { background: %3; border: 1px solid %2; border-radius: %4px; }
QFrame[role="card"]:hover { background: %5; }
QFrame[role="panel"] { background: %3; border: 1px solid %2; border-radius: %4px; }
QFrame[role="profileBox"] { background: %6; border: 1px solid %2; border-radius: 8px; }
QFrame[role="banner"] { background: %6; border: 1px solid %7; border-radius: 8px; }
QFrame[role="divider"] { background: %2; border: none; max-height: 1px; min-height: 1px; }
QWidget[role="page"] { background: %8; }
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget { background: transparent; }
)")
             .arg(css(p.surface), css(p.border), css(p.card))
             .arg(radius::card)
             .arg(css(p.cardHover), css(p.sunken), css(p.borderStrong), css(p.body));

    // Buttons. Every button shows a visible focus ring for keyboard users (P9).
    s += QStringLiteral(R"(
QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: %4px; padding: 7px 14px; font-weight: 600; min-height: 20px; }
QPushButton:hover { background: %5; }
QPushButton:focus { border: 2px solid %6; padding: 6px 13px; }
QPushButton:disabled { color: %7; }
QPushButton[role="primary"] { background: %8; color: %9; border: 1px solid %8; }
QPushButton[role="primary"]:hover { background: %10; }
QPushButton[role="primary"]:focus { border: 2px solid %6; }
QPushButton[role="danger"] { background: %11; color: %12; border: 1px solid %11; }
QPushButton[role="quiet"] { background: transparent; border: 1px solid transparent; color: %13; }
QPushButton[role="quiet"]:hover { background: %5; }
QPushButton[role="quiet"]:focus { border: 2px solid %6; }
QPushButton[role="nav"] { background: transparent; border: 2px solid transparent; color: %14; text-align: left; padding: 9px 12px; font-weight: 500; }
QPushButton[role="nav"]:hover { background: %5; color: %2; }
QPushButton[role="nav"]:checked { background: %8; color: %9; font-weight: 700; }
QPushButton[role="nav"]:focus { border: 2px solid %6; }
QPushButton[role="segment"] { padding: 6px 12px; }
QPushButton[role="segment"]:checked { background: %8; color: %9; border: 1px solid %8; }
)")
             .arg(css(p.card), css(p.textPrimary), css(p.borderStrong))
             .arg(radius::control)
             .arg(css(p.cardHover), css(p.focus), css(p.textMuted), css(p.accent), css(p.onAccent),
                  css(p.accentHover), css(p.dangerAction), css(p.onDangerAction), css(p.accentText))
             .arg(css(p.textSecondary));

    s += QStringLiteral(R"(
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QDateTimeEdit, QTimeEdit, QTextEdit, QPlainTextEdit {
  background: %1; color: %2; border: 1px solid %3; border-radius: %4px; padding: 5px 8px; min-height: 22px; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QDateTimeEdit:focus, QTimeEdit:focus, QTextEdit:focus, QPlainTextEdit:focus {
  border: 2px solid %5; padding: 4px 7px; }
QComboBox QAbstractItemView { background: %6; color: %2; selection-background-color: %7; selection-color: %8; }
QCheckBox { spacing: 8px; }
QCheckBox:focus { color: %9; }
QTableView, QTableWidget { background: %6; alternate-background-color: %10; color: %2; gridline-color: %11; border: 1px solid %11; border-radius: 8px; selection-background-color: %7; selection-color: %8; }
QTableView:focus { border: 2px solid %5; }
QHeaderView::section { background: %10; color: %12; padding: 8px; border: none; border-bottom: 2px solid %7; font-weight: 700; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: %3; min-height: 24px; border-radius: 5px; }
QScrollBar::handle:vertical:hover { background: %7; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: %3; min-width: 24px; border-radius: 5px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QMenu { background: %6; border: 1px solid %3; padding: 4px; }
QMenu::item { padding: 6px 18px; border-radius: 4px; }
QMenu::item:selected { background: %7; color: %8; }
)")
             .arg(css(p.sunken), css(p.textPrimary), css(p.borderStrong))
             .arg(radius::control)
             .arg(css(p.focus), css(p.card), css(p.accent), css(p.onAccent), css(p.focus), css(p.surface),
                  css(p.border), css(p.textSecondary));
    return s;
}

} // namespace hv::ui
