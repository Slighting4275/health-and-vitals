// Contrast checks for both palettes (review items P9, O1, O6): text and
// status colours meet WCAG AA (4.5:1) on the surfaces they are drawn on.
#include "ui/theme.h"

#include <QTest>

using namespace hv;
using namespace hv::ui;

class ThemeTest : public QObject {
    Q_OBJECT
private:
    static void checkPalette(const Palette &p, const char *name)
    {
        auto aa = [&](const QColor &fg, const QColor &bg, const char *what) {
            const double ratio = Theme::contrastRatio(fg, bg);
            if (ratio < 4.5)
                QFAIL(qPrintable(QStringLiteral("%1: %2 contrast %3 < 4.5").arg(name, what).arg(ratio, 0, 'f', 2)));
        };
        aa(p.textPrimary, p.body, "primary text on body");
        aa(p.textPrimary, p.card, "primary text on card");
        aa(p.textSecondary, p.card, "secondary text on card");
        aa(p.textMuted, p.card, "muted text on card");
        aa(p.textMuted, p.body, "muted text on body");
        aa(p.onAccent, p.accent, "button text on accent");
        aa(p.onDangerAction, p.dangerAction, "danger button text");
        aa(p.accentText, p.card, "accent text on card");
        for (Tone t : {Tone::Neutral, Tone::Info, Tone::Good, Tone::Caution, Tone::Warning, Tone::Danger}) {
            const ToneColors &c = p.tone(t);
            aa(c.text, p.card, "status text on card");
            aa(c.onFill, c.fill, "badge text on badge");
            QVERIFY2(!c.glyph.isEmpty(), "every status has a non-colour glyph");
        }
    }

private slots:
    void darkPaletteMeetsAa() { checkPalette(Theme::darkPalette(), "dark"); }
    void lightPaletteMeetsAa() { checkPalette(Theme::lightPalette(), "light"); }

    void glyphsAreDistinct()
    {
        const Palette p = Theme::darkPalette();
        QStringList glyphs;
        for (Tone t : {Tone::Info, Tone::Good, Tone::Caution, Tone::Warning, Tone::Danger})
            glyphs << p.tone(t).glyph;
        glyphs.removeDuplicates();
        QCOMPARE(glyphs.size(), 5);
    }

    void modeNamesRoundTrip()
    {
        for (ThemeMode m : {ThemeMode::System, ThemeMode::Light, ThemeMode::Dark})
            QCOMPARE(Theme::modeFromName(Theme::modeName(m)), m);
        QCOMPARE(Theme::modeFromName(QStringLiteral("bogus")), ThemeMode::System);
    }
};

QTEST_MAIN(ThemeTest)
#include "test_theme.moc"
