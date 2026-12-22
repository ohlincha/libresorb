// The window with the instrument menu: files only at the start (no port opened), the instruments are connected only with
// Connect, the simulator runs an analysis and a run in progress asks before the menu leaves it.
#include "core/session.h"
#include "gui/instrumentmenu.h"
#include "gui/mainwindow.h"

#include <QAbstractButton>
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
    MainWindow* window() {
        const QString ini = m_dir.filePath(QStringLiteral("s%1.ini").arg(++m_n));
        QSettings(ini, QSettings::IniFormat).setValue("users/sign_in", false);
        auto* w = new MainWindow(ini, m_dir.filePath("data"));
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
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
