// Health & Vitals desktop entry point.
//
//   health-vitals                     run the app
//   health-vitals --database FILE     use another database file
//   health-vitals --screenshot DIR    render every screen to DIR, then exit
//   health-vitals --theme light|dark  force a theme for this run

#include "core/database.h"
#include "core/paths.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include "ui/widgets.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFontDatabase>
#include <QMessageBox>
#include <QTimer>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Health & Vitals"));
    QApplication::setApplicationVersion(QStringLiteral(HV_VERSION));
    QApplication::setOrganizationName(QStringLiteral("Health & Vitals"));
    QApplication::setDesktopFileName(QStringLiteral("health-vitals"));
    QApplication::setStyle(QStringLiteral("Fusion"));

    QCommandLineParser args;
    args.setApplicationDescription(QStringLiteral("Personal health readings, meters and trends."));
    args.addHelpOption();
    args.addVersionOption();
    QCommandLineOption database({QStringLiteral("database")}, QStringLiteral("Database file."), QStringLiteral("file"));
    QCommandLineOption screenshot({QStringLiteral("screenshot")}, QStringLiteral("Render screens to a folder and exit."),
                                  QStringLiteral("dir"));
    QCommandLineOption theme({QStringLiteral("theme")}, QStringLiteral("system, light or dark."), QStringLiteral("mode"));
    QCommandLineOption size({QStringLiteral("size")}, QStringLiteral("Window size WxH (screenshots)."), QStringLiteral("WxH"));
    args.addOptions({database, screenshot, theme, size});
    args.process(app);

    QFont font = QApplication::font();
    if (QFontDatabase::families().contains(QStringLiteral("Inter")))
        font.setFamily(QStringLiteral("Inter"));
    font.setPixelSize(13);
    QApplication::setFont(font);
    QApplication::setWindowIcon(hv::ui::assetIcon(QStringLiteral("health_vitals_icon.png")));

    const QString migrated = args.isSet(database) ? QString() : hv::paths::migrateLegacyFiles();
    hv::Database db(args.value(database));
    if (!db.isOpen()) {
        QMessageBox::critical(nullptr, QStringLiteral("Health & Vitals"),
                              QStringLiteral("The database could not be opened:\n%1\n\n%2").arg(db.path(), db.lastError()));
        return 1;
    }

    auto &themeManager = hv::ui::Theme::instance();
    const QString mode = args.isSet(theme) ? args.value(theme) : db.setting(QStringLiteral("theme"), QStringLiteral("system"));
    themeManager.setMode(hv::ui::Theme::modeFromName(mode));
    themeManager.apply(app);

    hv::ui::MainWindow window(db);
    if (args.isSet(size)) {
        const QStringList wh = args.value(size).split(u'x');
        if (wh.size() == 2)
            window.resize(wh[0].toInt(), wh[1].toInt());
    }
    if (!migrated.isEmpty())
        window.showNotice(QStringLiteral("Copied your %1 from the previous version's folder. The originals were left in place.").arg(migrated));

    if (args.isSet(screenshot)) {
        window.show();
        QTimer::singleShot(300, &window, [&] {
            window.saveScreenshots(args.value(screenshot));
            app.quit();
        });
        return app.exec();
    }
    window.show();
    return app.exec();
}
