// The SmartPrep driver against a fake degasser on a virtual cable (socat; skipped without it): it connects, notices
// silence, recovers when the degasser answers again, and reconnects after the cable is pulled and plugged back.
#include "core/smartprep.h"
#include "core/tristar.h"

#include <QProcess>
#include <QSerialPort>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace sorb;

class FakeSmartPrep : public QObject {
public:
    bool answer = true;
    int dropCan = 0, cans = 0;
    QByteArray station[6] = {" 25   0CIMA", " 25   0CIMA", " 25   0CIMA", " 25   0CIMA", " 25   0CIMA", " 25   0CIMA"};
    QSerialPort port;
    explicit FakeSmartPrep(const QString& path) {
        port.setPortName(path);
        port.setBaudRate(19200);
        connect(&port, &QSerialPort::readyRead, this, [this] {
            buf += port.readAll();
            int end;
            while ((end = buf.indexOf(';', 1)) >= 0) {
                const QByteArray c = buf.mid(buf.startsWith(';') ? 1 : 0, end - (buf.startsWith(';') ? 1 : 0));
                buf.remove(0, end + 1);
                if (!answer || c.isEmpty()) continue;
                QByteArray r;
                if (c.startsWith("0DEG") && c.size() > 4) {
                    station[c[4] - '0'] = "120 120CD0S100MA";
                    r = "0";
                } else if (c.startsWith("0CAN") && c.size() == 5) {
                    if (dropCan > 0) {               // lost on the line: no answer
                        --dropCan;
                        continue;
                    }
                    ++cans;
                    station[c[4] - '0'] = "100   0CCMA";
                    r = "0";
                }
                if (c == "0STT") {
                    r = "0";
                    for (const QByteArray& st : station) r += st + ":";
                }
                else if (c == "0GSN") r = "0263";
                else if (c == "0QRY") r = "0Boot=1.00:App=1.04";
                if (!r.isEmpty()) port.write(";" + r + ";");
            }
        });
    }
    bool open() { return port.open(QIODevice::ReadWrite); }
    QByteArray buf;
};


// a TriStar link layer: answers link resets, the version request and status polls; can go silent, restart (ask for
// a reset itself) or send corrupted frames
class FakeTriStar : public QObject {
public:
    bool answer = true;
    int step = 0;                    // the instrument's step number (0: no analysis)
    QSerialPort port;
    tristar::Deframer deframer;
    int ns = 0, nr = 30;
    explicit FakeTriStar(const QString& path) {
        port.setPortName(path);
        port.setBaudRate(19200);
        connect(&port, &QSerialPort::readyRead, this, [this] {
            for (const QByteArray& body : deframer.feed(port.readAll())) {
                const tristar::Frame f = tristar::parseBody(body);
                if (!f.crcOk || !answer) continue;
                if (f.ns == 31 && f.nr == 0) {   // reset request
                    ns = 0, nr = 30;
                    port.write(tristar::frame(0x03FF));
                    continue;
                }
                if (f.payload.isEmpty()) continue;
                nr = f.ns;
                if (f.channel == 0 && quint8(f.payload[0]) == 0x04) {
                    QByteArray info(1 + 81, 0);
                    info[0] = 0x05;
                    info[1] = 1;   // ready
                    info[2] = 1;   // application
                    info.replace(1 + 49, 5, "V6.06");
                    send(0, info);
                } else if (f.channel == 1 && quint8(f.payload[0]) == 0x00) {
                    tristar::Status st;
                    st.temperature = 27.5f, st.manifold = 0.01f;
                    for (float& p : st.port) p = 0.01f;
                    st.servo = 0;
                    st.step = step;
                    send(1, tristar::makeStatus(st));
                }
            }
        });
    }
    void send(int channel, const QByteArray& msg) {
        port.write(tristar::frame(tristar::word(channel, ns, nr), msg));
        ns = (ns + 1) % 31;
    }
    void restart() {   // power-cycled: asks the PC for a link reset
        ns = 0, nr = 30;
        port.write(tristar::frame(0x03E0));
    }
    void noise() {
        for (int i = 0; i < 6; ++i) {
            QByteArray f = tristar::frame(tristar::word(1, ns, nr), QByteArray(10, 'x'));
            f[3] = char(f[3] ^ 0x5a);   // CRC no longer matches
            port.write(f);
        }
    }
    bool open() { return port.open(QIODevice::ReadWrite); }
};

class TestReconnect : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    QString m_socat;
    QProcess* cable() {
        QFile::remove(m_dir.filePath("a"));
        auto* p = new QProcess(this);
        p->start(m_socat, {"pty,raw,echo=0,link=" + m_dir.filePath("a"), "pty,raw,echo=0,link=" + m_dir.filePath("b")});
        p->waitForStarted();
        for (int i = 0; i < 50 && !QFile::exists(m_dir.filePath("b")); ++i) QTest::qWait(50);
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

    void triStarRecovers() {
        QProcess* c = cable();
        auto* dev = new FakeTriStar(m_dir.filePath("b"));
        QVERIFY(dev->open());
        tristar::SerialAnalyser a(m_dir.filePath("a"));
        if (qEnvironmentVariableIsSet("TRAFFIC")) {
            connect(&a, &tristar::SerialAnalyser::traffic, this, [](bool out, const QByteArray& b) { qDebug() << (out ? ">" : "<") << b.toHex(); });
            connect(&a, &Analyser::message, this, [](const QString& t, bool) { qDebug() << t; });
        }
        QString e;
        QVERIFY2(a.open(&e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(a.state().connected, 8000);
        // silence: the link is reset after 6 s; the instrument answers again
        dev->answer = false;
        QTRY_VERIFY_WITH_TIMEOUT(!a.state().connected, 12000);
        dev->answer = true;
        QTRY_VERIFY_WITH_TIMEOUT(a.state().connected, 15000);
        // the instrument restarts and asks for a reset
        dev->restart();
        QTest::qWait(1500);
        QTRY_VERIFY_WITH_TIMEOUT(a.state().connected, 8000);
        // corrupted frames: the link starts afresh
        dev->noise();
        QTRY_VERIFY_WITH_TIMEOUT(a.state().connected, 15000);
        // the cable pulled and plugged back
        delete dev;
        pull(c);
        QTRY_VERIFY_WITH_TIMEOUT(!a.state().connected, 15000);
        c = cable();
        dev = new FakeTriStar(m_dir.filePath("b"));
        QVERIFY(dev->open());
        QTRY_VERIFY_WITH_TIMEOUT(a.state().connected, 40000);
        a.close();
        delete dev;
        pull(c);
    }

    void smartPrepRecovers() {
        QProcess* c = cable();
        auto* dev = new FakeSmartPrep(m_dir.filePath("b"));
        QVERIFY(dev->open());
        smartprep::SerialDegasser d(m_dir.filePath("a"));
        QString e;
        QVERIFY2(d.open(&e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(d.state().connected, 5000);
        QCOMPARE(d.state().serial, QString("263"));
        // silence: three missed answers (3 s each) mark it lost; answers again: back
        dev->answer = false;
        QTRY_VERIFY_WITH_TIMEOUT(!d.state().connected, 15000);
        dev->answer = true;
        QTRY_VERIFY_WITH_TIMEOUT(d.state().connected, 8000);
        // the cable pulled and plugged back
        delete dev;
        pull(c);
        QTRY_VERIFY_WITH_TIMEOUT(!d.state().connected, 15000);
        c = cable();
        dev = new FakeSmartPrep(m_dir.filePath("b"));
        QVERIFY(dev->open());
        QTRY_VERIFY_WITH_TIMEOUT(d.state().connected, 40000);
        d.close();
        delete dev;
        pull(c);
    }

    // An analysis running on the TriStar (started elsewhere): no start, and port commands only for a real port
    void triStarBusyRefusesStart() {
        QProcess* c = cable();
        auto* dev = new FakeTriStar(m_dir.filePath("b"));
        QVERIFY(dev->open());
        tristar::SerialAnalyser a(m_dir.filePath("a"));
        a.setControl(true);
        QString e;
        QVERIFY2(a.open(&e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(a.state().connected, 8000);
        QVERIFY(!a.skip(1, &e));                         // nothing running
        QVERIFY2(e.contains("Nothing is running"), qPrintable(e));
        dev->step = 12;
        QTest::qWait(1500);                              // a status with the step
        Sample s;
        s.id = "s1";
        s.name = "alumina";
        s.massBefore = 0.15;
        QVERIFY(!a.start(2, s, &e));
        QVERIFY2(e.contains("already running"), qPrintable(e));
        QVERIFY(!a.stop(4, &e));
        QVERIFY2(e.contains("no port 4"), qPrintable(e));
        a.close();
        delete dev;
        pull(c);
    }

    // Stop: the station is stopped only when the SmartPrep acknowledges CAN; a lost CAN is sent again; the
    // station shows cooling (busy) and then Stopped, until cleared
    void smartPrepStopAcknowledged() {
        QProcess* c = cable();
        auto* dev = new FakeSmartPrep(m_dir.filePath("b"));
        QVERIFY(dev->open());
        smartprep::SerialDegasser d(m_dir.filePath("a"));
        d.setControl(true);
        QString e;
        QVERIFY2(d.open(&e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(d.state().connected, 5000);
        QSignalSpy done(&d, &Degasser::finished);
        Sample s;
        s.id = "s1";
        s.name = "silica";
        QVERIFY2(d.start(2, s, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[1].phase, StationPhase::Soak, 5000);
        QVERIFY(!d.stop(3, &e));                        // nothing on station 3
        dev->dropCan = 1;
        QVERIFY2(d.stop(2, &e), qPrintable(e));
        QTest::qWait(1500);
        QCOMPARE(done.count(), 0);                      // not acknowledged yet
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        QCOMPARE(dev->cans, 1);
        QCOMPARE(done.at(0).at(1).toBool(), false);
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[1].phase, StationPhase::Cool, 5000);
        QVERIFY(!d.clear(2, &e));                       // still hot
        dev->station[1] = " 25   0CIMA";
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[1].phase, StationPhase::Stopped, 5000);
        QTest::qWait(1500);
        QCOMPARE(d.state().stations[1].phase, StationPhase::Stopped);   // stays until cleared
        QVERIFY(d.clear(2, &e));
        QCOMPARE(d.state().stations[1].phase, StationPhase::Free);
        d.close();
        delete dev;
        pull(c);
    }
};

QTEST_MAIN(TestReconnect)
#include "test_reconnect.moc"
