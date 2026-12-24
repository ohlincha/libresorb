// The window with the instrument menu: files only at the start (no port opened), the instruments are connected only with
// Connect, the simulator runs an analysis and a run in progress asks before the menu leaves it.
#include "faketristar.h"

#include "core/session.h"
#include "gui/instrumentmenu.h"
#include "gui/mainwindow.h"
#include "gui/theme.h"

#include <QAbstractButton>
#include <QDir>
#include <QMessageBox>
#include <QLabel>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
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
    // A station after its heating: gas off, then Clear, without Stop. LIBRESORB_PICTURES=folder keeps pictures
    void aSampleComesOffWhileTheStationCools() {
        Theme::apply(qobject_cast<QApplication*>(QCoreApplication::instance()), "light");
        std::unique_ptr<MainWindow> w(window());
        w->resize(1536, 864);
        menu(*w)->choose(InstrumentMenu::simulatorKey());
        Session* s = w->session();
        s->setSimSpeed(0);
        w->showView(0);
        w->selectStation(0);
        auto shown = [&](const char* name) -> QPushButton* {
            for (QPushButton* b : w->findChildren<QPushButton*>(name))
                if (b->isVisible()) return b;
            return nullptr;
        };
        auto picture = [&](const QString& name) {
            QTest::qWait(700);
            const QString dir = qEnvironmentVariable("LIBRESORB_PICTURES");
            if (!dir.isEmpty()) w->grab().save(dir + "/" + name + ".png");
        };
        Sample a = s->newSample("silica gel");
        a.massBefore = 0.1512;
        a.degas.stages = {{150, 20, 30}};
        QString e;
        QVERIFY2(s->startDegas(a, 1, &e), qPrintable(e));
        s->advanceSimulation(20 * 60);
        picture("0-soak");
        QVERIFY(shown("gasButton") && !shown("gasButton")->isEnabled());
        QVERIFY(shown("stop"));
        s->advanceSimulation(35 * 60);
        picture("1-cooling-gas-on");
        QVERIFY(!shown("stop"));
        QVERIFY(shown("gasButton")->isEnabled());
        QVERIFY(!shown("clearStation")->isEnabled());
        shown("gasButton")->click();
        picture("2-cooling-gas-off");
        QVERIFY(shown("clearStation")->isEnabled());
        s->advanceSimulation(60 * 60);
        picture("3-degassed");
        QCOMPARE(s->degasser()->state().stations[0].phase, StationPhase::Done);
        Sample b = s->newSample("alumina");
        b.massBefore = 0.2033;
        b.degas.stages = {{150, 20, 30}};
        QVERIFY2(s->startDegas(b, 2, &e), qPrintable(e));
        w->selectStation(1);
        s->advanceSimulation(20 * 60);
        QVERIFY(s->stopDegas(2, &e));
        picture("4-stopped-hot");
        shown("gasButton")->click();
        QTest::qWait(700);
        shown("clearStation")->click();
        picture("5-cleared-while-cooling");
        QCOMPARE(s->degasser()->state().stations[1].phase, StationPhase::Cool);
        QVERIFY(s->sampleOnStation(2).isEmpty());
        for (QPushButton* m : w->findChildren<QPushButton*>("measure"))
            if (m->isVisible()) QVERIFY(!m->isEnabled());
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

    // Whose points?: a run on the TriStar that was not started when the sample was. The dialog, clicked
    void whosePoints_data() {
        QTest::addColumn<QString>("click");
        QTest::newRow("cancel") << "Cancel";
        QTest::newRow("from it") << "Yes";
        QTest::newRow("not from it") << "No";
        QTest::newRow("the run changed meanwhile") << "changed";
    }
    void whosePoints() {
        QFETCH(QString, click);
        const QString socat = QStandardPaths::findExecutable("socat");
        if (socat.isEmpty()) QSKIP("socat not installed");
        const QString a = m_dir.filePath("a"), b = m_dir.filePath("b");
        QFile::remove(a);
        QFile::remove(b);
        QProcess cable;
        cable.start(socat, {"pty,raw,echo=0,link=" + a, "pty,raw,echo=0,link=" + b});
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(a) && QFile::exists(b), 5000);
        FakeTriStar tri(b);
        QVERIFY(tri.open());
        tri.run = 4;
        tri.state[0] = 4;
        tri.started = QDateTime::currentDateTime().addSecs(-3600);
        tri.pts[0] << FakeTriStar::Pt{75, 3, 40} << FakeTriStar::Pt{150, 3.5f, 55};
        Theme::apply(qApp, "dark");
        const QString f = ini(), data = m_dir.filePath(QStringLiteral("whose%1").arg(m_n));
        QSettings(f, QSettings::IniFormat).setValue("instruments/tristar", a);
        Sample s;
        s.id = "2612-001", s.name = "alumina 1", s.ownerSlug = "guest", s.massBefore = 0.2;
        s.method = AnalysisMethod::betSixPoint();
        s.method.table = {TablePoint{0.1, false, {}, 0}, TablePoint{0.2, false, {}, 0}};
        s.method.p0Mode = "entered", s.method.freeSpace = "entered";
        s.port = 1, s.status = Status::Analysing, s.instrument = "TriStar 3000", s.start = tri.started.addSecs(-300);
        QDir().mkpath(samplesDir(data, s.ownerSlug));
        s.path = samplesDir(data, s.ownerSlug) + "/" + s.id + ".json";
        QVERIFY(s.save());
        std::unique_ptr<MainWindow> w(window(f, data));
        w->resize(1520, 790);
        w->showView(1);
        auto* whose = w->findChild<QPushButton*>("whosePoints");
        QVERIFY(whose);
        const auto now = [&] {
            Sample x;
            w->session()->findSample(s.id, &x);
            return x;
        };
        QTRY_VERIFY_WITH_TIMEOUT(!w->session()->analyser()->state().ports[0].uncertain.isEmpty() && now().points.size() == 2, 15000);
        if (!whose->isVisible())   // the card of port 1
            for (QLabel* l : w->findChildren<QLabel*>())
                if (l->isVisible() && l->text().startsWith("1 · alumina 1")) QTest::mouseClick(l->parentWidget(), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(whose->isVisible() && whose->isEnabled(), 5000);
        const QString shots = qEnvironmentVariable("LIBRESORB_SHOTS");
        QString asked, warned;
        bool cut = false;   // a button narrower than its text
        QTimer::singleShot(300, qApp, [&] {
            auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!q) return;
            asked = q->text();
            if (!shots.isEmpty() && click == "Cancel") {
                w->grab().save(shots + "/libresorb-whose-window.png");
                q->grab().save(shots + "/libresorb-whose-dialog.png");
            }
            if (click == "changed") {   // the link lost and another run by the time the answer comes
                tri.started = tri.started.addSecs(1200);
                tri.answer = false;
                QTest::qWait(8000);
                tri.answer = true;
                QTRY_VERIFY_WITH_TIMEOUT(w->session()->analyser()->state().connected, 15000);
                QTest::qWait(2000);
                QTimer::singleShot(500, qApp, [&] {
                    if (auto* m = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) warned = m->text(), m->accept();
                });
            }
            for (QAbstractButton* x : q->buttons()) cut = cut || x->width() < x->sizeHint().width() || x->fontMetrics().horizontalAdvance(x->text()) + 30 > x->width();
            for (QAbstractButton* x : q->buttons())
                if (x->text().remove('&') == (click == "changed" ? QString("Yes") : click)) return QTest::mouseClick(x, Qt::LeftButton);
            q->reject();
        });
        QTest::mouseClick(whose, Qt::LeftButton);
        QVERIFY2(asked.contains("alumina 1") && asked.contains("Results"), qPrintable(asked));
        QVERIFY(!cut);
        const auto signedOff = [&] { return tri.received.contains(QByteArray(1, 0x11)); };
        if (click == "Yes") {
            QTRY_VERIFY_WITH_TIMEOUT(signedOff(), 8000);
            QTRY_COMPARE_WITH_TIMEOUT(now().status, Status::Complete, 5000);
            QCOMPARE(now().points.size(), 2);
            QVERIFY(now().uncertain.isEmpty());
        } else {
            QTest::qWait(2500);
            QVERIFY(!signedOff());
            const bool moved = click == "No";
            QCOMPARE(now().points.size(), moved ? 0 : 2);
            QCOMPARE(w->session()->samples(true).size(), moved ? 2 : 1);
            QCOMPARE(whose->isVisible(), !moved);
            if (click == "changed") QVERIFY2(warned.contains("changed"), qPrintable(warned));
            if (moved) {
                w->showView(2);
                bool listed = false;
                for (auto* list : w->findChildren<QListWidget*>())
                    for (int k = 0; k < list->count(); ++k)
                        if (list->item(k)->text().startsWith("Points not from alumina 1, port 1")) listed = true, list->setCurrentRow(k);
                QVERIFY(listed);
                QTest::qWait(300);
                if (!shots.isEmpty()) w->grab().save(shots + "/libresorb-points-not-from.png");
            }
        }
        w.reset();
        cable.kill();
        cable.waitForFinished();
    }
    // File > Open sample files: a report saved as an Excel file opens; one without an isotherm says what was expected
    void opensExcelReports() {
        QByteArray b("\x09\x00\x04\x00\x00\x00\x10\x00", 8);
        auto le = [&](quint64 v, int n) { for (int i = 0; i < n; ++i) b.append(char(v >> (8 * i))); };
        auto text = [&](int r, int c, const QString& t) {
            const QByteArray l = t.toLatin1();
            le(4, 2), le(8 + l.size(), 2), le(r, 2), le(c, 2), le(0, 3), le(l.size(), 1);
            b += l;
        };
        auto number = [&](int r, int c, double v) {
            quint64 u;
            memcpy(&u, &v, 8);
            le(3, 2), le(15, 2), le(r, 2), le(c, 2), le(0, 3), le(u, 8);
        };
        text(0, 0, "Sample:"), text(0, 1, "Synthetic report");
        const QByteArray noTable = b + QByteArray("\x0a\x00\x00\x00", 4);
        text(2, 0, "Isotherm Tabular Report");
        text(3, 0, "Relative Pressure (P/Po)"), text(3, 1, "Absolute Pressure (mmHg)"), text(3, 2, QStringLiteral("Quantity Adsorbed (cm³/g STP)"));
        for (int i = 0; i < 6; ++i) number(4 + i, 0, 0.05 * (i + 1)), number(4 + i, 1, 37.5 * (i + 1)), number(4 + i, 2, 1 + 0.1 * i);
        b += QByteArray("\x0a\x00\x00\x00", 4);
        auto file = [&](const QString& name, const QByteArray& d) {
            QFile f(m_dir.filePath(name));
            if (f.open(QIODevice::WriteOnly)) f.write(d);
            return f.fileName();
        };
        std::unique_ptr<MainWindow> w(window(ini(), m_dir.filePath("reports")));
        const int before = int(w->session()->samples(false).size());
        w->openSampleFile(file("good.XLS", b));
        const QVector<Sample> after = w->session()->samples(false);
        QCOMPARE(int(after.size()), before + 1);
        QCOMPARE(after[0].name, QString("Synthetic report"));
        QCOMPARE(int(after[0].points.size()), 6);
        QString said;
        QTimer::singleShot(200, qApp, [&said] {
            if (auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                said = q->text();
                q->accept();
            }
        });
        w->openSampleFile(file("other.XLS", noTable));
        QVERIFY2(said.contains("other.XLS: no isotherm found. Expected is"), qPrintable(said));
        QCOMPARE(int(w->session()->samples(false).size()), before + 1);
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
