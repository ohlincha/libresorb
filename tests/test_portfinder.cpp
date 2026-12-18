// Finding the instruments by themselves on virtual cables (socat pty pairs, Linux/macOS; skipped without socat):
// one end answers as the TriStar 3000 (reset acknowledgement), one as the SmartPrep (serial number), one is silent.
#include "core/portfinder.h"
#include "core/tristar.h"

#include <QFile>
#include <QProcess>
#include <QSerialPort>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <atomic>
#include <thread>

using namespace sorb;

class TestPortFinder : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    QString m_socat;
    QList<QProcess*> m_cables;
    QString cable(const QString& name) {
        auto* p = new QProcess(this);
        p->start(m_socat, {"pty,raw,echo=0,link=" + m_dir.filePath(name + "-pc"), "pty,raw,echo=0,link=" + m_dir.filePath(name + "-dev")});
        p->waitForStarted();
        for (int i = 0; i < 50 && !QFile::exists(m_dir.filePath(name + "-dev")); ++i) QTest::qWait(50);
        m_cables << p;
        return m_dir.filePath(name + "-pc");
    }
    // a device on the other end: answers whatever arrives with `reply` until stopped
    static void device(const QString& path, const QByteArray& reply, std::atomic_bool* stop) {
        QSerialPort p;
        p.setPortName(path);
        p.setBaudRate(19200);
        if (!p.open(QIODevice::ReadWrite)) return;
        while (!*stop)
            if (p.waitForReadyRead(50)) {
                p.readAll();
                if (!reply.isEmpty()) {
                    p.write(reply);
                    p.waitForBytesWritten(200);
                }
            }
    }
private slots:
    void initTestCase() {
        m_socat = QStandardPaths::findExecutable("socat");
        if (m_socat.isEmpty()) QSKIP("socat not installed");
    }
    void cleanupTestCase() {
        for (QProcess* p : m_cables) {
            p->kill();
            p->waitForFinished();
        }
    }

    void findsBoth() {
        const QString silent = cable("silent"), sp = cable("smartprep"), ts = cable("tristar");
        std::atomic_bool stop{false};
        std::thread a(device, m_dir.filePath("tristar-dev"), tristar::frame(0x03FF), &stop);   // reset acknowledged
        std::thread b(device, m_dir.filePath("smartprep-dev"), QByteArray("0SP1234;"), &stop);
        std::thread c(device, m_dir.filePath("silent-dev"), QByteArray(), &stop);
        QTest::qWait(200);
        const FoundPorts f = findInstrumentPorts({silent, sp, ts}, 600);
        stop = true;
        a.join(), b.join(), c.join();
        QCOMPARE(f.tristar, ts);
        QCOMPARE(f.smartprep, sp);
        QCOMPARE(f.checked.size(), 3);
    }

    void findsNothingOnSilentPorts() {
        const QString x = cable("x");
        std::atomic_bool stop{false};
        std::thread c(device, m_dir.filePath("x-dev"), QByteArray("garbage\x10\x02\x10\x03"), &stop);
        QTest::qWait(200);
        const FoundPorts f = findInstrumentPorts({x, m_dir.filePath("absent")}, 400);
        stop = true;
        c.join();
        QVERIFY(f.tristar.isEmpty() && f.smartprep.isEmpty());
        QCOMPARE(f.checked, QStringList{x});
    }

    void calibrationFound() {
        QTemporaryDir d;
        QFile f(d.filePath("cal1234.dat"));   // a file that is no calibration is passed over
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not a calibration");
        f.close();
        QVERIFY(findCalibrationFile({}, {d.path()}).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPortFinder)
#include "test_portfinder.moc"
