// The self-reconnecting serial port on a virtual cable (socat pty pair, Linux/macOS; skipped without socat):
// the cable "pulled" (socat killed) must give lost(), and "plugged back" (socat restarted) opened() again.
#include "core/portkeeper.h"

#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace sorb;

class TestPortKeeper : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    QString m_socat;
    QProcess* cable() {
        auto* p = new QProcess(this);
        p->start(m_socat, {"pty,raw,echo=0,link=" + m_dir.filePath("a"), "pty,raw,echo=0,link=" + m_dir.filePath("b")});
        p->waitForStarted();
        for (int i = 0; i < 50 && !QFile::exists(m_dir.filePath("a")); ++i) QTest::qWait(50);
        return p;
    }
    static void pull(QProcess* p) {
        p->kill();
        p->waitForFinished();
        delete p;
    }
private slots:
    void initTestCase() {
        m_socat = QStandardPaths::findExecutable("socat");
        if (m_socat.isEmpty()) QSKIP("socat not installed");
    }

    void reopensAfterPull() {
        QProcess* c = cable();
        PortKeeper k(m_dir.filePath("a"), 19200);
        QSignalSpy opened(&k, &PortKeeper::opened), lost(&k, &PortKeeper::lost);
        QString e;
        QVERIFY2(k.open(&e), qPrintable(e));
        QCOMPARE(opened.count(), 1);
        pull(c);
        k.port()->write("x");   // the next access notices the missing device
        QTRY_VERIFY_WITH_TIMEOUT(lost.count() >= 1 || !k.isOpen(), 5000);
        c = cable();
        QTRY_VERIFY_WITH_TIMEOUT(opened.count() >= 2, 15000);
        QVERIFY(k.isOpen());
        pull(c);
        k.close();
    }

    void waitsForMissingPort() {
        PortKeeper k(m_dir.filePath("a"), 19200);
        QSignalSpy opened(&k, &PortKeeper::opened);
        QString e;
        QVERIFY(!k.open(&e));   // no cable yet
        QVERIFY(!e.isEmpty());
        QProcess* c = cable();
        QTRY_VERIFY_WITH_TIMEOUT(opened.count() == 1, 15000);
        pull(c);
        k.close();
    }
};

QTEST_MAIN(TestPortKeeper)
#include "test_portkeeper.moc"
