// The window with the instrument menu: files only at the start (no port opened), the instruments are connected only with
// Connect, the simulator runs an analysis and a run in progress asks before the menu leaves it.
#include "core/session.h"
#include "gui/instrumentmenu.h"
#include "gui/mainwindow.h"

#include <QAbstractButton>
#include <QDir>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>
#include <memory>

using namespace sorb;

class TestWindow : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    int m_n = 0;
    QString ini() {
        const QString f = m_dir.filePath(QStringLiteral("s%1.ini").arg(++m_n));
        QSettings(f, QSettings::IniFormat).setValue("users/sign_in", false);
        return f;
    }
    MainWindow* window() { return window(ini(), m_dir.filePath("data")); }
    static MainWindow* window(const QString& ini, const QString& data) {
        auto* w = new MainWindow(ini, data);
        w->takeUpRuns();   // as main does
        w->show();
        return w;
    }
    static InstrumentMenu* menu(MainWindow& w) { return static_cast<InstrumentMenu*>(w.findChild<QComboBox*>("instrumentMenu")); }
    static QPushButton* connectButton(MainWindow& w) { return w.findChild<QPushButton*>("connectBtn"); }
    static void answerNextQuestion(QMessageBox::StandardButton b, int ms = 200) {
        QTimer::singleShot(ms, qApp, [b] {
            if (auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) q->button(b)->click();
        });
    }

private slots:
    void filesOnlyAtTheStart() {
        std::unique_ptr<MainWindow> w(window());
        QCOMPARE(menu(*w)->itemText(0), QString("Files only"));
        QCOMPARE(menu(*w)->itemText(menu(*w)->count() - 1), QString("Simulator"));
        QVERIFY(menu(*w)->filesOnly());
        QVERIFY(!connectButton(*w)->isVisible());
        QVERIFY(!w->session()->analyser() && !w->session()->degasser());
        w->showView(1);   // the analysis page's button follows when it is shown
        for (QPushButton* b : w->findChildren<QPushButton*>("measure"))
            if (b->text().startsWith("Start")) QVERIFY2(!b->isEnabled(), qPrintable(b->text()));
    }
    void theInstrumentsNeedConnect() {
        std::unique_ptr<MainWindow> w(window());
        menu(*w)->choose("tristar-smartprep");
        QVERIFY(connectButton(*w)->isVisible());
        QCOMPARE(connectButton(*w)->text(), QString("Connect"));
        QVERIFY(!w->session()->analyser() && !w->session()->degasser());
    }
    void theSimulatorRuns() {
        std::unique_ptr<MainWindow> w(window());
        menu(*w)->choose(InstrumentMenu::simulatorKey());
        QVERIFY(w->session()->simulated());
        QVERIFY(!connectButton(*w)->isVisible());
        Sample s = w->session()->newSample("SBA-15");
        s.massBefore = 0.1;
        QString e;
        QVERIFY2(w->session()->startDegas(s, 1, &e), qPrintable(e));
        QVERIFY(w->session()->degasser()->state().stations[0].busy());
        answerNextQuestion(QMessageBox::No);
        menu(*w)->choose(InstrumentMenu::filesKey());   // a run in progress: asked, refused
        QVERIFY(menu(*w)->simulator());
        QVERIFY(w->session()->simulated());
        answerNextQuestion(QMessageBox::Yes, 1300);   // (the window refreshes twice meanwhile)
        menu(*w)->choose("tristar-smartprep");
        QCOMPARE(menu(*w)->key(), QString("tristar-smartprep"));
        QVERIFY(connectButton(*w)->isVisible());
        QVERIFY(!w->session()->analyser() && !w->session()->degasser());
    }
    void theLastChoiceIsSelectedAgain() {
        const QString f = ini(), data = m_dir.filePath("data");
        std::unique_ptr<MainWindow> w(window(f, data));
        menu(*w)->choose("tristar-smartprep");
        w.reset(window(f, data));
        QCOMPARE(menu(*w)->key(), QString("tristar-smartprep"));
        QVERIFY(!w->session()->analyser() && !w->session()->degasser());   // selected, not connected
        menu(*w)->choose(InstrumentMenu::simulatorKey());
        QVERIFY(w->session()->simulated());
        w.reset(window(f, data));   // never the simulator
        QCOMPARE(menu(*w)->key(), QString("tristar-smartprep"));
        menu(*w)->choose(InstrumentMenu::filesKey());
        w.reset(window(f, data));
        QVERIFY(menu(*w)->filesOnly());
    }
    void runsLeftOnTheInstrumentsAreTakenUp_data() {
        QTest::addColumn<QString>("instrument");
        QTest::addColumn<bool>("ports");
        QTest::addColumn<bool>("degas");
        QTest::addColumn<bool>("connects");
        QTest::newRow("a real run") << "TriStar 3000" << true << false << true;
        QTest::newRow("a simulated run") << "simulator" << true << false << false;
        QTest::newRow("the port is not on this computer") << "gone" << true << false << false;
        QTest::newRow("no port known") << "TriStar 3000" << false << false << false;
        QTest::newRow("a degas, the SmartPrep's port not known") << "SmartPrep" << true << true << false;
    }
    void runsLeftOnTheInstrumentsAreTakenUp() {
        QFETCH(QString, instrument);
        QFETCH(bool, ports);
        QFETCH(bool, degas);
        QFETCH(bool, connects);
        const QString f = ini(), data = m_dir.filePath(QStringLiteral("runs%1").arg(m_n));
        // a file, not a serial port: the driver keeps trying to open it, nothing is sent
        const QString port = m_dir.filePath("port");
        QFile file(port);
        QVERIFY(file.open(QIODevice::WriteOnly));
        if (instrument == "gone") QVERIFY(file.remove());
        if (ports) QSettings(f, QSettings::IniFormat).setValue("instruments/tristar", port);
        QString id;
        {
            std::unique_ptr<MainWindow> w(window(f, data));
            QVERIFY(!w->session()->analyser());   // no run left: nothing connects
            Sample s = w->session()->newSample("SBA-15");
            s.status = degas ? Status::Degassing : Status::Analysing;
            (degas ? s.degasInstrument : s.instrument) = instrument;
            (degas ? s.station : s.port) = 2;
            s.id = id = newSampleId(data);
            s.path = samplesDir(data, s.ownerSlug) + "/" + s.id + ".json";
            QDir().mkpath(samplesDir(data, s.ownerSlug));
            QVERIFY(s.save());
        }
        std::unique_ptr<MainWindow> w(window(f, data));
        QCOMPARE(w->session()->analyser() != nullptr, connects);
        QCOMPARE(menu(*w)->key(), connects ? QString("tristar-smartprep") : InstrumentMenu::filesKey());
        if (!connects) return;
        QVERIFY(!w->session()->simulated());
        QCOMPARE(w->session()->sampleOnPort(2), id);
        QCOMPARE(connectButton(*w)->text(), QString("Disconnect"));
        QVERIFY(!QSettings(f, QSettings::IniFormat).contains("gui/instrument_menu"));   // the user's choice is as it was
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
