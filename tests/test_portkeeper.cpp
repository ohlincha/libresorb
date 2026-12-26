// The self-reconnecting serial port on a virtual cable (two pseudo-terminals, Linux/macOS):
// the cable "pulled" must give lost(), and "plugged back" opened() again.
#include "core/portkeeper.h"
#include "virtualcable.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace sorb;

class TestPortKeeper : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    VirtualCable* cable() { return new VirtualCable(m_dir.filePath("a"), m_dir.filePath("b")); }
    static void pull(VirtualCable* c) { delete c; }
private slots:
    void initTestCase() {
        if (!VirtualCable::available()) QSKIP("no pseudo-terminals on this system");
    }

    void reopensAfterPull() {
        VirtualCable* c = cable();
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
        VirtualCable* c = cable();
        QTRY_VERIFY_WITH_TIMEOUT(opened.count() == 1, 15000);
        pull(c);
        k.close();
    }
};

QTEST_MAIN(TestPortKeeper)
#include "test_portkeeper.moc"
