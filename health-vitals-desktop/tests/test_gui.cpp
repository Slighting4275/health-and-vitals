// Offscreen Qt Widgets integration tests for Health & Vitals.
#include "core/database.h"
#include "ui/charts.h"
#include "ui/details.h"
#include "ui/history.h"
#include "ui/logdialog.h"
#include "ui/mainwindow.h"

#include <QDir>
#include <QFileInfo>
#include <QLineEdit>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>

using namespace hv;
using namespace hv::ui;

class GuiTest : public QObject {
    Q_OBJECT
private:
    static Reading makeReading(qint64 profileId, const QString &type, double v1,
                               std::optional<double> v2 = std::nullopt,
                               std::optional<double> v3 = std::nullopt,
                               const QString &unit = QStringLiteral("mg/dL"),
                               const QString &tag = {}, const QString &note = {},
                               const QString &source = QStringLiteral("Manual"))
    {
        Reading r;
        r.profileId = profileId;
        r.timestamp = QDateTime(QDate(2026, 11, 27), QTime(10, 0), QTimeZone::UTC);
        r.type = type;
        r.val1 = v1;
        r.val2 = v2;
        r.val3 = v3;
        r.unit = unit;
        r.tag = tag;
        r.note = note;
        r.deviceSource = source;
        return r;
    }

private slots:
    void mainWindowLifecycleAndScreenshots()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Database db(dir.filePath(QStringLiteral("gui.db")));
        QVERIFY(db.isOpen());
        const qint64 pid = db.listProfiles().front().id;

        db.addReading(makeReading(pid, QStringLiteral("blood_pressure"), 119, 85, 70, QStringLiteral("mmHg"),
                                  QString(), QStringLiteral("arm"), QStringLiteral("Omron BP7350")));
        db.addReading(makeReading(pid, QStringLiteral("glucose"), 149, std::nullopt, std::nullopt,
                                  QStringLiteral("mg/dL"), QStringLiteral("Before meal"), QStringLiteral("meter"),
                                  QStringLiteral("Contour Next GEN")));

        MainWindow win(db);
        win.resize(1024, 700);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));

        const QString shotsDir = dir.filePath(QStringLiteral("shots"));
        win.saveScreenshots(shotsDir);
        const QStringList pngs = QDir(shotsDir).entryList({QStringLiteral("*.png")}, QDir::Files);
        QVERIFY2(pngs.size() >= 7, "Expected a screenshot for each main page");
        for (const QString &name : pngs)
            QVERIFY(QFileInfo(shotsDir + u'/' + name).size() > 0);

        win.close();
    }

    void chartsRenderEmptyAndPopulated()
    {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        TrendChart trend;
        trend.resize(600, 300);
        trend.setData(QStringLiteral("blood_pressure"), {}, now.addDays(-30), now);
        trend.repaint();

        std::vector<Reading> bp = {
            makeReading(1, QStringLiteral("blood_pressure"), 120, 80, 70, QStringLiteral("mmHg")),
            makeReading(1, QStringLiteral("blood_pressure"), 128, 84, 75, QStringLiteral("mmHg")),
        };
        bp[0].timestamp = now.addDays(-2);
        bp[1].timestamp = now;
        trend.setData(QStringLiteral("blood_pressure"), bp, now.addDays(-30), now);
        trend.repaint();

        Sparkline spark;
        spark.resize(160, 36);
        spark.setData(QStringLiteral("blood_pressure"), bp);
        spark.repaint();

        BpZoneChart bpZone;
        bpZone.resize(420, 340);
        bpZone.setReadings(bp[1], bp);
        bpZone.repaint();

        GlucoseTargetChart gChart;
        gChart.resize(420, 320);
        gChart.setReading(makeReading(1, QStringLiteral("glucose"), 149, std::nullopt, std::nullopt,
                                      QStringLiteral("mg/dL"), QStringLiteral("Before meal")));
        gChart.repaint();
    }

    void logDialogCreatesExpectedReadings()
    {
        {
            LogDialog dlg(1, QStringLiteral("blood_pressure"), 175.0);
            const Reading r = dlg.reading();
            QCOMPARE(r.type, QStringLiteral("blood_pressure"));
            QCOMPARE(r.unit, QStringLiteral("mmHg"));
            QVERIFY(r.val1 > 0);
            QVERIFY(r.val2.has_value());
        }
        {
            LogDialog dlg(1, QStringLiteral("glucose"), 175.0);
            const Reading r = dlg.reading();
            QCOMPARE(r.type, QStringLiteral("glucose"));
            QCOMPARE(r.unit, QStringLiteral("mg/dL"));
        }
        {
            LogDialog dlg(1, QStringLiteral("sleep"), 175.0);
            const Reading r = dlg.reading();
            QCOMPARE(r.type, QStringLiteral("sleep"));
            QVERIFY(r.val1 > 0);
        }
        {
            LogDialog dlg(1, QStringLiteral("water"), 175.0);
            const Reading r = dlg.reading();
            QCOMPARE(r.type, QStringLiteral("water"));
            QVERIFY(r.displayText().contains(QStringLiteral("mL")));
        }
    }

    void historyViewFiltersByTypeAndSearch()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Database db(dir.filePath(QStringLiteral("hist.db")));
        QVERIFY(db.isOpen());
        const qint64 pid = db.listProfiles().front().id;

        db.addReading(makeReading(pid, QStringLiteral("blood_pressure"), 119, 85, 70, QStringLiteral("mmHg"),
                                  QString(), QStringLiteral("arm")));
        db.addReading(makeReading(pid, QStringLiteral("glucose"), 149, std::nullopt, std::nullopt,
                                  QStringLiteral("mg/dL"), QStringLiteral("Before meal"), QStringLiteral("meter")));

        HistoryView view(db);
        view.refresh(pid);
        view.show();
        QApplication::processEvents();

        auto *table = view.findChild<QTableView *>();
        QVERIFY(table != nullptr);
        QCOMPARE(table->model()->rowCount(), 2);

        view.selectType(QStringLiteral("glucose"));
        QCOMPARE(table->model()->rowCount(), 1);

        view.selectType(QStringLiteral("blood_pressure"));
        QCOMPARE(table->model()->rowCount(), 1);

        view.selectType(QStringLiteral("weight"));
        QCOMPARE(table->model()->rowCount(), 0);

        view.selectType(QStringLiteral("all"));
        QCOMPARE(table->model()->rowCount(), 2);

        auto *search = view.findChild<QLineEdit *>();
        QVERIFY(search != nullptr);
        search->setText(QStringLiteral("meter"));
        QCOMPARE(table->model()->rowCount(), 1);
    }

    void readingDetailsOpensForGlucoseAndBp()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Database db(dir.filePath(QStringLiteral("details.db")));
        QVERIFY(db.isOpen());
        const qint64 pid = db.listProfiles().front().id;

        Reading g = makeReading(pid, QStringLiteral("glucose"), 149, std::nullopt, std::nullopt,
                                QStringLiteral("mg/dL"), QStringLiteral("Before meal"), QStringLiteral("Finger"),
                                QStringLiteral("Contour Next GEN"));
        db.addReading(g);
        Reading bp = makeReading(pid, QStringLiteral("blood_pressure"), 119, 85, 70, QStringLiteral("mmHg"),
                                 QString(), QString(), QStringLiteral("Omron BP7350"));
        db.addReading(bp);

        auto glucoseRows = db.allReadings(pid, QStringLiteral("glucose"));
        QCOMPARE(glucoseRows.size(), size_t(1));
        ReadingDetailsDialog gdlg(db, glucoseRows, 0);
        gdlg.show();
        QApplication::processEvents();
        gdlg.close();

        auto bpRows = db.allReadings(pid, QStringLiteral("blood_pressure"));
        QCOMPARE(bpRows.size(), size_t(1));
        ReadingDetailsDialog bpdlg(db, bpRows, 0);
        bpdlg.show();
        QApplication::processEvents();
        bpdlg.close();
    }
};

QTEST_MAIN(GuiTest)
#include "test_gui.moc"
