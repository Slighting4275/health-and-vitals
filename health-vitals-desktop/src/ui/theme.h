// Health & Vitals: the one place colours, spacing, radii and type sizes live
// (review items O1 and O6). Widgets pick a style with a "role" property;
// nothing else in the UI writes a colour or a stylesheet.
#pragma once

#include "core/vitals.h"

#include <QColor>
#include <QObject>
#include <QString>

class QApplication;
class QWidget;

namespace hv::ui {

enum class ThemeMode { System, Light, Dark };

struct ToneColors {
    QColor text;   // status text on a card, 4.5:1 or more
    QColor fill;   // strong badge fill
    QColor onFill; // text on the fill, 4.5:1 or more
    QString glyph; // shape that carries the meaning without colour
};

struct Palette {
    bool dark = true;
    QColor body, surface, card, cardHover, sunken, border, borderStrong;
    QColor textPrimary, textSecondary, textMuted;
    QColor accent, accentHover, onAccent, accentText, focus;
    QColor dangerAction, onDangerAction;
    ToneColors neutral, info, good, caution, warning, danger;

    const ToneColors &tone(Tone t) const;
};

// Spacing steps (px) and radii, shared by every layout.
namespace space {
inline constexpr int xs = 4;
inline constexpr int sm = 8;
inline constexpr int md = 12;
inline constexpr int lg = 16;
inline constexpr int xl = 24;
} // namespace space

namespace radius {
inline constexpr int control = 6;
inline constexpr int card = 10;
inline constexpr int pill = 10;
} // namespace radius

namespace typeScale {
inline constexpr int caption = 11;
inline constexpr int body = 13;
inline constexpr int subtitle = 14;
inline constexpr int title = 20;
inline constexpr int metric = 26;
} // namespace typeScale

class Theme : public QObject {
    Q_OBJECT
public:
    static Theme &instance();

    const Palette &palette() const { return m_palette; }
    ThemeMode mode() const { return m_mode; }
    void setMode(ThemeMode mode);
    void apply(QApplication &app);

    static Palette darkPalette();
    static Palette lightPalette();
    static double contrastRatio(const QColor &a, const QColor &b);
    static QString modeName(ThemeMode mode);
    static ThemeMode modeFromName(const QString &name);

    // Sets the role property and re-polishes so the stylesheet rule applies.
    static void setRole(QWidget *widget, const char *role);

signals:
    void changed();

private:
    Theme() = default;
    void rebuild();
    QString styleSheet() const;

    ThemeMode m_mode = ThemeMode::System;
    Palette m_palette = darkPalette();
    QApplication *m_app = nullptr;
};

} // namespace hv::ui
