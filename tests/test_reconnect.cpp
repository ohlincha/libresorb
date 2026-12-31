// The SmartPrep driver against a fake degasser on a virtual cable (virtualcable.h): it connects, notices
// silence, recovers when the degasser answers again, and reconnects after the cable is pulled and plugged back.
#include "faketristar.h"
#include "virtualcable.h"

#include "core/smartprep.h"
#include "core/tristar.h"
#include "core/commands.h"
#include "core/report.h"
#include "core/session.h"
#include "core/smp.h"

#ifdef __linux__
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#endif
#include <QtEndian>
#include <cstring>

#include <QSerialPort>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace sorb;

// The clock of this program can be moved, to test at any time of day: these replace the C library's functions, also for
// Qt. Only the date and time move, not the timers.
static qint64 g_clockShift = 0;                          // s
#ifdef __GLIBC__
extern "C" int clock_gettime(clockid_t id, struct timespec* t) __THROW {
    const int r = int(syscall(SYS_clock_gettime, id, t));
    if (r == 0 && (id == CLOCK_REALTIME || id == CLOCK_REALTIME_COARSE)) t->tv_sec += g_clockShift;
    return r;
}
extern "C" int gettimeofday(struct timeval* __restrict t, void* __restrict) __THROW {
    struct timespec s;
    const int r = clock_gettime(CLOCK_REALTIME, &s);
    t->tv_sec = s.tv_sec;
    t->tv_usec = s.tv_nsec / 1000;
    return r;
}
#endif

class FakeSmartPrep : public QObject {
public:
    bool answer = true;
    bool app = true;                 // false: just switched on, its program not started (QRY: "App=" empty)
    QVector<QByteArray> commands;    // everything but STT
    int dropCan = 0, cans = 0;
    int dropDeg = 0;                 // DEG lost on the line: no answer, nothing starts
    bool silentAfterSkip = false;    // the link is lost right after SKP is acknowledged
    bool garbledQry = false;         // QRY answered with neither Boot= nor App=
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
                if (c != "0STT") commands << c.mid(1);
                QByteArray r;
                if (c == "0EXE") {
                    app = true;
                    r = "0";
                } else if (c.startsWith("0CLR") && c.size() == 5) {
                    QByteArray& st = station[c[4] - '0'];
                    const int m = st.lastIndexOf('M');
                    if (m >= 0) st = st.left(m) + "M0";
                    r = "0";
                }
                if (c.startsWith("0DEG") && c.size() > 4 && dropDeg > 0) {
                    --dropDeg;
                    continue;
                }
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
                if (c.startsWith("0SKP") && c.size() == 5) {   // answered; the test sets the station
                    r = "0";
                    if (silentAfterSkip) answer = false;
                }
                if (c.startsWith("0VAL") && c.size() == 6) {   // the valve: the O or C after the set-point
                    QByteArray& st = station[c[4] - '0'];
                    for (int i = 0; i < st.size(); ++i)
                        if (st[i] == 'O' || st[i] == 'C') {
                            st[i] = c[5];
                            break;
                        }
                    r = "0";
                }
                if (c == "0STT") {
                    r = "0";
                    for (const QByteArray& st : station) r += st + ":";
                }
                else if (c == "0GSN") r = "0263";
                else if (c == "0QRY" && garbledQry) r = "0xq#";
                else if (c == "0QRY") r = app ? "0Boot=1.00:App=1.04" : "0Boot=1.00:App=";
                if (!r.isEmpty()) port.write(";" + r + ";");
            }
        });
    }
    bool open() { return port.open(QIODevice::ReadWrite); }
    QByteArray buf;
};


// the packages are built and tested as root, for whom no folder is locked
static bool writesEverywhere() {
#ifdef Q_OS_UNIX
    return ::geteuid() == 0;
#else
    return false;
#endif
}

class TestReconnect : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    VirtualCable* cable() { return new VirtualCable(m_dir.filePath("a"), m_dir.filePath("b")); }
    static void pull(VirtualCable* c) { delete c; }
    static QByteArray testCalibration() {
        QByteArray cal(67, 0);
        for (int i = 0; i < 67; ++i) cal[i] = char(i * 7);
        return cal;
    }
    static AnalysisMethod twoPoints(const QString& fs = "entered") {
        AnalysisMethod m = AnalysisMethod::betSixPoint();
        m.table = {TablePoint{0.1, false, {}, 0}, TablePoint{0.2, false, {}, 0}};
        m.p0Mode = "entered";
        m.p0 = 750;
        m.freeSpace = fs;
        m.warmFs = 7, m.coldFs = 22;
        return m;
    }
    // a driver with control and a calibration, connected to a fresh fake instrument
    struct Rig {
        VirtualCable* cable;
        FakeTriStar* dev;
        tristar::SerialAnalyser* a;
    };
    Rig rig(bool control = true) {
        Rig r;
        r.cable = cable();
        r.dev = new FakeTriStar(m_dir.filePath("b"));
        r.dev->open();
        r.a = new tristar::SerialAnalyser(m_dir.filePath("a"));
        r.a->setControl(control);
        r.a->setCalibration(testCalibration());
        m_rigs << r;
        return r;
    }
    void done(Rig& r) {
        for (int i = 0; i < m_rigs.size(); ++i)
            if (m_rigs[i].a == r.a) m_rigs.remove(i);
        r.a->close();
        delete r.a;
        delete r.dev;
        pull(r.cable);
    }
    QVector<Rig> m_rigs;   // not yet torn down (a failed check leaves the test early)
    static int count(const QVector<QByteArray>& v, const QByteArray& m) { return int(std::count(v.begin(), v.end(), m)); }
    // A record of a run left by a closed LibreSorb, in a data folder of its own, and LibreSorb opened again
    struct Left {
        QTemporaryDir root;
        QVector<Sample> s;
        QScopedPointer<Session> ses;
        QScopedPointer<QSignalSpy> said;
        Sample now(int i = 0) const {
            Sample x;
            ses->findSample(s[i].id, &x);
            return x;
        }
    };
    void left(Left& l, const QDateTime& start, int points = 0, const QVector<int>& ports = {1}) {
        for (int port : ports) {
            Sample s;
            s.id = QStringLiteral("2612-%1").arg(port, 3, 10, QChar('0')), s.name = QStringLiteral("alumina %1").arg(port);
            s.ownerSlug = "guest", s.massBefore = 0.2, s.method = twoPoints();
            s.port = port, s.status = Status::Analysing, s.instrument = "TriStar 3000", s.start = start;
            for (int k = 0; k < points; ++k) {
                Point p;
                p.p = 75.123f + 75 * k, p.x = p.p / 750, p.dosed = 3.1f + 0.5f * k, p.t = 40 + 15 * k;
                s.points << p;
            }
            const QString dir = samplesDir(l.root.path(), s.ownerSlug);
            QDir().mkpath(dir);
            s.path = dir + "/" + s.id + ".json";
            QVERIFY(s.save());
            l.s << s;
        }
    }
    void reopen(Left& l) {
        l.said.reset();
        l.ses.reset();   // closed
        l.ses.reset(new Session(l.root.path()));
        l.ses->setControl(true);
        l.said.reset(new QSignalSpy(l.ses.data(), &Session::message));
        QString e;
        l.ses->connectInstruments(m_dir.filePath("a"), "", &e);
    }
    static bool said(const Left& l, const QString& text) {
        for (const auto& m : *l.said)
            if (m.at(0).toString().contains(text)) return true;
        return false;
    }
    struct Dev {   // the fake instrument on its cable, for a Session
        TestReconnect* t;
        VirtualCable* cable;
        FakeTriStar tri;
        explicit Dev(TestReconnect* t) : t(t), cable(t->cable()), tri(t->m_dir.filePath("b")) { tri.open(); }
        ~Dev() {
            tri.port.close();
            pull(cable);
        }
        void measured(int port, int n) {   // the points as left() records them
            for (int k = int(tri.pts[port - 1].size()); k < n; ++k) tri.pts[port - 1] << FakeTriStar::Pt{75.123f + 75 * k, 3.1f + 0.5f * k, quint32(40 + 15 * k)};
        }
        bool signedOff() const { return tri.received.contains(QByteArray(1, 0x11)); }
    };

private slots:
    void cleanup() {
        while (!m_rigs.isEmpty()) {
            Rig r = m_rigs.first();
            done(r);
        }
    }
    void initTestCase() {
        if (!VirtualCable::available()) QSKIP("no pseudo-terminals on this system");
    }

    void triStarRecovers() {
        VirtualCable* c = cable();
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
        VirtualCable* c = cable();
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
        VirtualCable* c = cable();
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
        dev->run = 1;
        dev->state[0] = 3;
        QTest::qWait(1500);                              // a status with a run
        Sample s;
        s.id = "s1";
        s.name = "alumina";
        s.massBefore = 0.15;
        s.method = AnalysisMethod::betSixPoint();
        QVERIFY(!a.start(2, s, &e));
        QVERIFY2(e.contains("already running"), qPrintable(e));
        QVERIFY(!a.stop(4, &e));
        QVERIFY2(e.contains("no port 4"), qPrintable(e));
        a.close();
        delete dev;
        pull(c);
    }

    // A run on ports 1 and 3 started together, as the manufacturer's software does it: calibration on connecting, one
    // start message, the free space and points read back as their counts grow, port 3 cancelled (bit mask 04) while
    // port 1 goes on, the sign-off (11) once the instrument reports the end, and the quantity adsorbed computed here
    void triStarRun() {
        VirtualCable* c = cable();
        auto* dev = new FakeTriStar(m_dir.filePath("b"));
        QVERIFY(dev->open());
        tristar::SerialAnalyser a(m_dir.filePath("a"));
        a.setControl(true);
        QByteArray cal(67, 0);
        for (int i = 0; i < 67; ++i) cal[i] = char(i * 7);
        a.setCalibration(cal);
        QString e;
        QVERIFY2(a.open(&e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(a.state().connected, 8000);
        QTRY_COMPARE_WITH_TIMEOUT(dev->calibration, cal, 5000);
        QTest::qWait(1200);
        Sample s1, s3;
        s1.id = "s1", s1.name = "alumina", s1.massBefore = 0.2;
        s3.id = "s3", s3.name = "silica", s3.massBefore = 0.1;
        AnalysisMethod m = AnalysisMethod::betSixPoint();
        m.table = {TablePoint{0.1, false, {}, 0}, TablePoint{0.2, false, {}, 0}};
        m.p0Mode = "entered";
        m.p0 = 750;
        s1.method = s3.method = m;
        QSignalSpy points(&a, &Analyser::pointMeasured), ended(&a, &Analyser::finished);
        QVERIFY2(a.startPorts({{1, s1}, {3, s3}}, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(dev->run, 1, 5000);
        QCOMPARE(cmd::scriptPorts(dev->conditions), (QVector<int>{1, 3}));
        QCOMPARE(dev->conditions, cmd::conditionsMessage({cmd::PortRun{1, m, 0.2}, cmd::PortRun{3, m, 0.1}}));
        QVERIFY(!a.start(2, s1, &e));                   // no port can be added to a running analysis
        QVERIFY2(e.contains("already running"), qPrintable(e));
        // free space measured, then a point on each port
        dev->log << FakeTriStar::Log{1, 0x0F, {1, 0, 0, 0}};
        dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40};
        dev->pts[2] << FakeTriStar::Pt{76.0f, 2.0f, 41};
        QTRY_COMPARE_WITH_TIMEOUT(points.count(), 2, 8000);
        for (const QList<QVariant>& p : points) {
            const int port = p.at(0).toInt();
            const Point pt = p.at(1).value<Point>();
            const int i = port - 1;
            const double expect = smp::quantityAdsorbed(pt.p, pt.dosed, dev->warm[i], dev->cold[i], m.gas.bathK, m.gas.nonideality,
                                                         port == 1 ? 0.2 : 0.1);
            QVERIFY(qAbs(pt.n - expect) < 1e-9);
            QVERIFY(qAbs(pt.x - pt.p / 750.0) < 1e-9);
        }
        // stop port 3: 22 04, the port goes idle while port 1 continues
        QVERIFY2(a.stop(3, &e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(dev->received.contains(QByteArray::fromHex("220400")), 3000);
        QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 1, 5000);
        QCOMPARE(ended.at(0).at(0).toInt(), 3);
        QCOMPARE(ended.at(0).at(1).toBool(), false);
        // port 1's second point, then the instrument finishes: the point is fetched before the sign-off
        dev->pts[0] << FakeTriStar::Pt{150.0f, 3.5f, 55};
        dev->finishAll();
        QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 2, 8000);
        QCOMPARE(points.count(), 3);
        QCOMPARE(ended.at(1).at(0).toInt(), 1);
        QCOMPARE(ended.at(1).at(1).toBool(), true);     // all points of the table
        QTRY_COMPARE_WITH_TIMEOUT(dev->run, 0, 3000);   // signed off
        QVERIFY(dev->received.contains(QByteArray(1, 0x11)));
        QVERIFY(!dev->received.contains(QByteArray::fromHex("01ff3f0000")));   // no valve commands
        a.close();
        delete dev;
        pull(c);
    }

    // Switched on: EXE starts the degasser's program (as the manufacturer's software); the start and end flags are
    // cleared with CLR, and a finished programme (flag F) is complete at once
    void smartPrepStartUpAndFlags() {
        VirtualCable* c = cable();
        auto* dev = new FakeSmartPrep(m_dir.filePath("b"));
        dev->app = false;
        QVERIFY(dev->open());
        smartprep::SerialDegasser d(m_dir.filePath("a"));
        d.setControl(true);
        QString e;
        QVERIFY2(d.open(&e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(dev->commands.contains("EXE"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(d.state().firmware, QString("1.04"), 10000);
        QSignalSpy done(&d, &Degasser::finished);
        Sample s;
        s.id = "s1";
        s.name = "silica";
        QVERIFY2(d.start(1, s, &e), qPrintable(e));
        QVERIFY(d.state().stations[0].pending && !d.state().stations[0].heating());   // started, not heating yet: a run
        QVERIFY(!d.state().stations[1].pending);
        QTRY_VERIFY_WITH_TIMEOUT(dev->commands.contains("DEG0" + QByteArray::number(s.degas.stages.size())) ||
                                     std::any_of(dev->commands.begin(), dev->commands.end(), [](const QByteArray& x) { return x.startsWith("DEG0"); }),
                                 5000);
        dev->station[0] = "120 120OD0S100MS0 0";      // the start flag
        QTRY_VERIFY_WITH_TIMEOUT(dev->commands.contains("CLR0"), 5000);
        dev->station[0] = " 60  20OCMF1";             // the end flag
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        QVERIFY(!d.state().stations[0].pending);      // ended: no run any more
        QCOMPARE(done.at(0).at(1).toBool(), true);
        QCOMPARE(d.state().stations[0].phase, StationPhase::Cool);   // complete, still cooling
        QCOMPARE(done.at(0).at(2).toString(), QString("Heating finished, cooling"));
        QTRY_COMPARE_WITH_TIMEOUT(int(dev->commands.count("CLR0")), 2, 5000);
        QVERIFY(d.setGas(2, true, &e));
        QVERIFY(d.setTemperature(3, 35, &e));
        QTRY_VERIFY_WITH_TIMEOUT(dev->commands.contains("VAL1O") && dev->commands.contains("TMP235"), 5000);
        d.close();
        delete dev;
        pull(c);
    }

    // Stop: the station is stopped only when the SmartPrep acknowledges CAN; a lost CAN is sent again; the
    // station shows cooling (busy) and then Stopped, until cleared
    void smartPrepStopAcknowledged() {
        VirtualCable* c = cable();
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
        QCOMPARE(d.state().stations[1].ended, StationPhase::Stopped);
        QVERIFY(!d.stop(3, &e) && d.stop(2, &e));       // stopped already: nothing more is sent
        QTest::qWait(1200);
        QCOMPARE(dev->cans, 1);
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

    // review 2026-12-10: a status asked for before the start was sent shows the instrument idle; the instrument may
    // also take a while to show the run. Neither ends the run that was just started.
    void triStarStartTakesTime() {
        Rig r = rig();
        r.dev->startDelay = 2500;
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->calibration, testCalibration(), 8000);
        QTest::qWait(1200);
        Sample s;
        s.id = "s1", s.name = "alumina", s.massBefore = 0.2, s.method = twoPoints();
        QSignalSpy points(r.a, &Analyser::pointMeasured), ended(r.a, &Analyser::finished);
        QVERIFY2(r.a->startPorts({{1, s}}, &e), qPrintable(e));
        QTest::qWait(3500);
        QCOMPARE(ended.count(), 0);
        QCOMPARE(r.dev->run, 1);
        r.dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40};
        QTRY_COMPARE_WITH_TIMEOUT(points.count(), 1, 5000);
        done(r);
    }

    // A run finished on the instrument that LibreSorb neither started nor took up: its points are not signed off
    // (11 would free them before their owner fetched them)
    void triStarForeignRunNotSignedOff() {
        Rig r = rig();
        r.dev->run = 4;
        r.dev->state[0] = 4;
        r.dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40} << FakeTriStar::Pt{150.0f, 3.5f, 55};
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(r.a->state().connected, 8000);
        QTest::qWait(3000);
        QVERIFY(!r.dev->received.contains(QByteArray(1, 0x11)));
        QCOMPARE(r.dev->run, 4);
        QCOMPARE(r.dev->pts[0].size(), 2);
        QVERIFY(r.a->state().ports[0].elsewhere);
        done(r);
    }

    // Control switched on during a run (or a new calibration file): the calibration waits until the instrument is idle
    void triStarCalibrationWaitsForIdle() {
        Rig r = rig(false);
        r.dev->run = 1;
        r.dev->state[0] = 3;
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(r.a->state().connected, 8000);
        QTest::qWait(1200);
        r.a->setControl(true);
        QTest::qWait(2000);
        QVERIFY(r.dev->calibration.isEmpty());
        r.dev->run = 0;
        r.dev->state[0] = 0;
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->calibration, testCalibration(), 5000);
        done(r);
    }

    // Connected while an analysis started elsewhere runs: no calibration is written into it
    void triStarNoCalibrationIntoAForeignRun() {
        Rig r = rig();
        r.dev->run = 1;
        r.dev->state[0] = 3;
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(r.a->state().connected, 8000);
        QTest::qWait(2500);
        QVERIFY(r.dev->calibration.isEmpty());
        r.dev->run = 0;
        r.dev->state[0] = 0;
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->calibration, testCalibration(), 8000);
        done(r);
    }

    // A run taken up again at the start: no calibration is written during it, only once the instrument is idle
    void triStarTakenUpWithoutCalibration() {
        Rig r = rig();
        r.dev->run = 1;
        r.dev->state[0] = 3;
        r.dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40};
        Sample s;
        s.id = "s1", s.name = "alumina", s.massBefore = 0.2, s.method = twoPoints();
        s.start = r.dev->started;
        QSignalSpy points(r.a, &Analyser::pointMeasured);
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        r.a->adopt(1, s);
        QTRY_COMPARE_WITH_TIMEOUT(points.count(), 1, 8000);   // measured while LibreSorb was closed
        QVERIFY(r.dev->calibration.isEmpty());
        QVERIFY(r.a->pause(1, &e));                           // the run can still be controlled
        r.dev->run = 0;
        r.dev->state[0] = 0;
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->calibration, testCalibration(), 8000);
        done(r);
    }

    // Taken up again after a reconnection: a port with fewer points than the sample has runs someone else's analysis
    // (nothing fetched into the sample, no sign-off); a port cancelled while LibreSorb was away ends at once; a run
    // paused from LibreSorb comes back paused
    void triStarTakenUpAgain() {
        Rig r = rig();
        r.dev->run = 1;
        r.dev->state[0] = 3;
        r.dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40} << FakeTriStar::Pt{150.0f, 3.5f, 55};
        Sample s;
        s.id = "s1", s.name = "alumina", s.massBefore = 0.2, s.method = twoPoints();
        s.method.table << TablePoint{0.3, false, {}, 0} << TablePoint{0.4, false, {}, 0} << TablePoint{0.5, false, {}, 0}
                       << TablePoint{0.6, false, {}, 0};
        for (int i = 0; i < 5; ++i) s.points << Point();
        QSignalSpy ended(r.a, &Analyser::finished);
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        r.a->adopt(1, s);
        QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 1, 8000);
        QCOMPARE(ended.at(0).at(1).toBool(), false);
        QTest::qWait(1000);
        r.dev->finishAll();
        QTest::qWait(2500);
        QCOMPARE(r.dev->run, 4);   // not signed off
        for (const QByteArray& m : r.dev->received) QVERIFY(quint8(m[0]) != 0x1E && quint8(m[0]) != 0x11);
        done(r);

        Rig q = rig();
        q.dev->run = 1;
        q.dev->state[0] = 0;   // port 1 cancelled while away, port 2 goes on
        q.dev->state[1] = 3;
        Sample s1, s2;
        s1.id = "s1", s1.name = "one", s1.massBefore = 0.2, s1.method = twoPoints();
        s1.start = q.dev->started;
        s2 = s1;
        s2.id = "s2", s2.name = "two";
        s2.note("Paused");
        QSignalSpy ended2(q.a, &Analyser::finished);
        QVERIFY2(q.a->open(&e), qPrintable(e));
        q.a->adopt(1, s1);
        q.a->adopt(2, s2);
        QVERIFY(q.a->state().ports[1].paused);
        QTRY_COMPARE_WITH_TIMEOUT(ended2.count(), 1, 8000);
        QCOMPARE(ended2.at(0).at(0).toInt(), 1);
        QTest::qWait(1500);
        QCOMPARE(ended2.count(), 1);
        done(q);
    }

    // LibreSorb closed before the first point; the run goes on (also finished meanwhile): taken up by its start time,
    // all points fetched, signed off
    void ownRunTakenUp_data() {
        QTest::addColumn<int>("run");
        QTest::addColumn<int>("held");
        QTest::addColumn<int>("clock");   // s: the PC's clock moved meanwhile
        QTest::newRow("running, no point held") << 1 << 0 << 0;
        QTest::newRow("finished, no point held") << 4 << 0 << 0;
        QTest::newRow("a point held") << 1 << 1 << 0;
        QTest::newRow("the clocks 20 s apart after 10 h") << 4 << 0 << 20;
        QTest::newRow("the PC's clock put right by 13 min, a point held") << 1 << 1 << 780;
        QTest::newRow("the PC's clock put back an hour, all points held") << 4 << 2 << -3600;
    }
    void ownRunTakenUp() {
        QFETCH(int, run);
        QFETCH(int, held);
        QFETCH(int, clock);
        Dev d(this);
        d.tri.run = run;
        d.tri.state[0] = run == 4 ? 4 : 3;
        d.tri.started = QDateTime::currentDateTime().addSecs(-36000);
        d.measured(1, 2);
        Left l;
        left(l, d.tri.started.addSecs(-clock), held);
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now().points.size()), 2, 10000);
        if (run == 1) {
            QTest::qWait(1200);
            QVERIFY(l.ses->analyser()->state().ports[0].busy());
            QVERIFY(!d.signedOff());
            d.tri.finishAll();
        }
        QTRY_COMPARE_WITH_TIMEOUT(d.tri.run, 0, 8000);
        QVERIFY(d.signedOff());
        QCOMPARE(l.now().status, Status::Complete);
        QVERIFY(l.now().uncertain.isEmpty());
        QCOMPARE(l.now().points.size(), 2);
        QCOMPARE(l.now().points[0].t, 40.0);
        QCOMPARE(l.now().points[1].t, 55.0);
    }

    // The reported fault: closed before the first point, another program ended the run and started its own. Its points
    // are kept but marked, never signed off by itself (also after LibreSorb is opened once more), the user is told
    void foreignRunIsNotTakenForOurs_data() {
        QTest::addColumn<int>("run");
        QTest::addColumn<QString>("then");
        for (int run : {1, 4})
            for (const char* then : {"own", "other", "ended"}) QTest::addRow("%d %s", run, then) << run << QString(then);
    }
    void foreignRunIsNotTakenForOurs() {
        QFETCH(int, run);
        QFETCH(QString, then);
        Dev d(this);
        d.tri.run = run;
        d.tri.state[0] = run == 4 ? 4 : 3;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.measured(1, 1);
        Left l;
        left(l, d.tri.started.addSecs(-300));   // five minutes before the other
        for (int k = 0; k < 2; ++k) {
            reopen(l);
            QTRY_COMPARE_WITH_TIMEOUT(int(l.now().points.size()), 1, 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!l.ses->analyser()->state().ports[0].uncertain.isEmpty(), 5000);
            QTRY_VERIFY(said(l, "Choose Whose points?"));
        }
        // the link lost and back: the uncertain point is the same one, which proves nothing
        d.tri.answer = false;
        QTRY_VERIFY_WITH_TIMEOUT(!l.ses->analyser()->state().connected, 12000);
        d.tri.answer = true;
        QTRY_VERIFY_WITH_TIMEOUT(l.ses->analyser()->state().connected, 15000);
        QTest::qWait(2500);
        QVERIFY(!l.ses->analyser()->state().ports[0].uncertain.isEmpty());
        d.measured(1, 2);
        d.tri.finishAll();
        d.tri.state[0] = 4;
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now().points.size()), 2, 8000);
        QTest::qWait(2500);
        QVERIFY(!d.signedOff());
        QCOMPARE(d.tri.run, 4);
        QVERIFY(l.now().uncertain.contains("alumina 1"));
        QVERIFY(computeReport(l.now()).assessment.value(0).text.contains("Do not report these points"));
        QString e;
        Sample next = l.ses->newSample("silica");
        next.massBefore = 0.1, next.method = twoPoints();
        QVERIFY(!l.ses->startAnalysis(next, 2, &e));   // the instrument still holds the other's points
        if (then == "own") {
            QVERIFY2(l.ses->confirmRun(1, true, &e), qPrintable(e));
            QTRY_COMPARE_WITH_TIMEOUT(d.tri.run, 0, 8000);
            QVERIFY(d.signedOff());
            QCOMPARE(l.now().status, Status::Complete);
            QVERIFY(l.now().uncertain.isEmpty());
            QCOMPARE(l.now().points.size(), 2);
        } else if (then == "other") {
            QVERIFY2(l.ses->confirmRun(1, false, &e), qPrintable(e));
            QTest::qWait(2500);
            QVERIFY(!d.signedOff());
            QCOMPARE(l.now().status, Status::Stopped);
            QCOMPARE(l.now().points.size(), 0);   // can be measured again
            const QVector<Sample> all = l.ses->samples(true);   // the points kept in a record of their own
            const auto kept = std::find_if(all.begin(), all.end(), [&](const Sample& x) { return x.id != l.s[0].id; });
            QVERIFY(kept != all.end() && all.size() == 2);
            QVERIFY2(kept->name.startsWith("Points not from alumina 1, port 1, "), qPrintable(kept->name));
            QCOMPARE(kept->points.size(), 2);
            QCOMPARE(kept->points[1].dosed, double(3.6f));
            QCOMPARE(kept->mass(), 0.2);
            QCOMPARE(kept->method.table.size(), 2);
            QVERIFY(!kept->uncertain.isEmpty());
            Sample opened;
            QVERIFY(Sample::load(kept->path, &opened));
            QCOMPARE(opened.points.size(), 2);
            QVERIFY(computeReport(opened).assessment.value(0).text.contains("alumina 1"));
            QVERIFY(l.now().uncertain.isEmpty());
            QVERIFY(!l.ses->confirmRun(1, false, &e));
        } else {   // signed off by the program that started it
            d.tri.run = 0, d.tri.state[0] = 0, d.tri.pts[0].clear();
            QTRY_COMPARE_WITH_TIMEOUT(l.now().status, Status::Stopped, 8000);
            QCOMPARE(l.now().points.size(), 2);
            QVERIFY(!l.now().uncertain.isEmpty());
            QVERIFY(!d.signedOff());
        }
    }

    // The points cannot be put aside (a full or read-only disk): nothing is removed, and the answer can be given again
    void notOursButDiskFull() {
        if (writesEverywhere()) QSKIP("an administrator can write to a locked folder");
        Dev d(this);
        d.tri.run = 4;
        d.tri.state[0] = 4;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.measured(1, 2);
        Left l;
        left(l, d.tri.started.addSecs(-300));
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now().points.size()), 2, 10000);
        const QString dir = QFileInfo(l.s[0].path).absolutePath();
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        QString e;
        QVERIFY(!l.ses->confirmRun(1, false, &e));
        QVERIFY(!e.isEmpty());
        QCOMPARE(l.now().points.size(), 2);
        QVERIFY(!l.ses->analyser()->state().ports[0].uncertain.isEmpty());
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QVERIFY2(l.ses->confirmRun(1, false, &e), qPrintable(e));
        QCOMPARE(l.ses->samples(true).size(), 2);
        QCOMPARE(l.now().points.size(), 0);
        QVERIFY(!d.signedOff());
    }

    // Points held from the own run, and the other run already has more: the last one held is read again and differs, so
    // nothing of the other run is taken and it is not signed off
    void foreignRunWithMorePoints() {
        Dev d(this);
        d.tri.run = 4;
        d.tri.state[0] = 4;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.tri.pts[0] << FakeTriStar::Pt{75.4f, 3.0f, 41} << FakeTriStar::Pt{149.9f, 3.6f, 55};
        Left l;
        left(l, d.tri.started.addSecs(-7200), 1);
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(l.now().status, Status::Stopped, 10000);
        QTest::qWait(2000);
        QCOMPARE(l.now().points.size(), 1);
        QVERIFY(l.now().uncertain.isEmpty());
        QVERIFY(!d.signedOff());
        QVERIFY(l.ses->analyser()->state().ports[0].elsewhere);
    }

    // The start says ours, the point held says not (the PC's clock was moved just so): another run, closed with its own
    // point only. One port's point says ours and the other's not: that one is closed, the operator is asked about the
    // first. Nothing is signed off
    void contradictingEvidence_data() {
        QTest::addColumn<bool>("twoPorts");
        QTest::newRow("start and point") << false;
        QTest::newRow("two ports") << true;
    }
    void contradictingEvidence() {
        QFETCH(bool, twoPorts);
        Dev d(this);
        d.tri.run = 4;
        d.tri.state[0] = 4;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.tri.pts[0] << FakeTriStar::Pt{75.4f, 3.0f, 41} << FakeTriStar::Pt{149.9f, 3.6f, 55};
        if (twoPorts) {
            d.tri.state[1] = 4;
            d.measured(2, 2);
        }
        Left l;
        left(l, twoPorts ? d.tri.started.addSecs(-900) : d.tri.started, 1, twoPorts ? QVector<int>{1, 2} : QVector<int>{1});
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(l.now().status, Status::Stopped, 10000);
        QTest::qWait(3000);
        QVERIFY(!d.signedOff());
        QCOMPARE(l.now().points.size(), 1);
        QCOMPARE(l.now().points[0].p, double(75.123f));   // its own
        QVERIFY(l.now().uncertain.isEmpty());
        if (twoPorts) {
            QVERIFY(!l.now(1).uncertain.isEmpty());
            QCOMPARE(l.now(1).points.size(), 2);
        }
    }

    // No, before the first point: the P0 read is in the log, not in the sample, which can be measured
    void notOursBeforeTheFirstPoint() {
        Dev d(this);
        d.tri.run = 1;
        d.tri.state[0] = 3;
        d.tri.p0[0] = 769.5f;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        Left l;
        left(l, d.tri.started.addSecs(-900));
        l.s[0].method.p0Mode = "intervals";
        QVERIFY(l.s[0].save());
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now().p0Readings.size()), 1, 10000);
        QString e;
        QVERIFY2(l.ses->confirmRun(1, false, &e), qPrintable(e));
        QCOMPARE(l.ses->samples(true).size(), 1);
        QVERIFY(l.now().p0Readings.isEmpty() && l.now().uncertain.isEmpty());
        const QVector<LogEntry> logged = l.now().log;
        QVERIFY(std::any_of(logged.begin(), logged.end(), [](const LogEntry& x) { return x.text.contains("P₀ 769.5 mmHg"); }));
    }

    // Disconnected and connected again with an ended port's points not saved: they are not forgotten
    void unsavedPointsOutliveADisconnection() {
        if (writesEverywhere()) QSKIP("an administrator can write to a locked folder");
        Dev d(this);
        d.tri.run = 1;
        d.tri.state[0] = d.tri.state[1] = 3;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.measured(1, 1);
        Left l;
        left(l, d.tri.started, 0, {1, 2});
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now(0).points.size()), 1, 10000);
        const QString dir = QFileInfo(l.s[0].path).absolutePath();
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        d.measured(1, 2);
        d.tri.state[0] = 0;
        d.tri.phase[0] = 0x1C;
        QTRY_VERIFY_WITH_TIMEOUT(!l.ses->analyser()->state().ports[0].busy(), 8000);
        d.measured(2, 1);   // the running one's point is not saved either
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now(1).points.size()), 1, 8000);
        QString e;
        l.ses->disconnectInstruments();
        QCOMPARE(l.now(1).points.size(), 1);
        l.ses->connectInstruments(m_dir.filePath("a"), "", &e);
        QCOMPARE(l.now(0).points.size(), 2);
        QCOMPARE(l.now(1).status, Status::Analysing);
        QCOMPARE(l.now(1).points.size(), 1);
        d.measured(2, 2);
        d.tri.finishAll();
        QTest::qWait(4000);
        QVERIFY(!d.signedOff());
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QTRY_VERIFY_WITH_TIMEOUT(d.signedOff(), 10000);
        for (const Sample& s : l.s) {
            Sample saved;
            QVERIFY(Sample::load(s.path, &saved));
            QCOMPARE(saved.points.size(), 2);
        }
    }

    // Ports that ended with fewer points than targets, as in the real run of 2026-12-21: the instrument passed over targets
    // the pressure was already beyond. Complete whether the port ends first or with the run; a cancelled port, or one that
    // ended before its last target, is not
    void fewerPointsThanTargets_data() {
        QTest::addColumn<bool>("last");       // the port ends with the whole run, not while another goes on
        QTest::addColumn<QVector<double>>("x");
        QTest::addColumn<int>("phase");
        QTest::addColumn<bool>("complete");
        const QVector<double> all{0.1, 0.5, 0.95, 0.9, 0.5, 0.1}, passed{0.1, 0.5, 0.94, 0.89, 0.105}, early{0.1, 0.5, 0.95, 0.9, 0.5};
        for (bool last : {false, true}) {
            const char* w = last ? "with the run" : "before another port";
            QTest::addRow("all, %s", w) << last << all << 0x1C << true;
            QTest::addRow("one passed over, %s", w) << last << passed << 0x1C << true;
            QTest::addRow("one passed over, no P0 tube, %s", w) << last << passed << 0x0C << true;
            QTest::addRow("ended early, %s", w) << last << early << 0x1C << false;
            QTest::addRow("on adsorption only, %s", w) << last << QVector<double>{0.1} << 0x1C << false;
            QTest::addRow("cancelled, %s", w) << last << passed << 0 << false;
            QTest::addRow("cancelled after the last point, %s", w) << last << all << 0 << false;
            QTest::addRow("an extra dose, ended early, %s", w) << last << QVector<double>{0.1, 0.3, 0.5, 0.95, 0.9, 0.5} << 0x1C << false;
            QTest::addRow("an adsorption target passed over, %s", w) << last << QVector<double>{0.1, 0.95, 0.9, 0.5, 0.1} << 0x1C << true;
        }
    }
    void fewerPointsThanTargets() {
        QFETCH(bool, last);
        QFETCH(QVector<double>, x);
        QFETCH(int, phase);
        QFETCH(bool, complete);
        Dev d(this);
        d.tri.run = 1;
        d.tri.state[0] = d.tri.state[1] = 3;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        Left l;
        left(l, d.tri.started, 0, {1, 2});
        for (Sample& s : l.s) {
            s.method.table.clear();
            for (double t : {0.1, 0.5, 0.95}) s.method.table << TablePoint{t, false, {}, 0};
            for (double t : {0.9, 0.5, 0.1}) s.method.table << TablePoint{t, true, {}, 0};
            QVERIFY(s.save());
        }
        reopen(l);
        for (int k = 0; k < x.size(); ++k) d.tri.pts[0] << FakeTriStar::Pt{float(x[k] * 750), 3.0f + k, quint32(40 + k)};
        d.tri.adsorption[0] = int(std::max_element(x.begin(), x.end()) - x.begin()) + 1;
        QTRY_COMPARE_WITH_TIMEOUT(l.now().points.size(), x.size(), 15000);
        QCOMPARE(l.now().status, Status::Analysing);
        d.tri.phase[0] = phase;
        if (last) d.tri.finishAll();
        else d.tri.state[0] = 0;
        QTRY_COMPARE_WITH_TIMEOUT(l.now().status, complete ? Status::Complete : Status::Stopped, 8000);
        const QString said = l.now().log.last().text;
        QCOMPARE(said.contains("passed 1 of the 6 targets without measuring"), complete && x.size() == 5);
        if (last) QTRY_VERIFY_WITH_TIMEOUT(d.signedOff(), 5000);
    }

    // Records of two runs: the one that started when the instrument's did is followed, the older one is closed
    void recordsOfTwoRuns() {
        Dev d(this);
        d.tri.run = 1;
        d.tri.state[0] = d.tri.state[1] = 3;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.measured(1, 1);
        d.measured(2, 1);
        Left l;
        left(l, d.tri.started.addSecs(-7200), 0, {1});
        left(l, d.tri.started, 0, {2});
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now(1).points.size()), 1, 10000);
        QCOMPARE(l.now(0).status, Status::Stopped);
        QCOMPARE(l.now(0).points.size(), 0);
        QCOMPARE(l.now(1).status, Status::Analysing);
        QVERIFY(l.now(1).uncertain.isEmpty());
    }

    // As above, but the older record holds more points than its port has now: only that one is closed for it
    void staleRecordBesideOurs() {
        Dev d(this);
        d.tri.run = 1;
        d.tri.state[1] = 3;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.measured(2, 2);
        Left l;
        left(l, d.tri.started.addSecs(-7200), 2, {1});
        left(l, d.tri.started, 0, {2});
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now(1).points.size()), 2, 10000);
        QCOMPARE(l.now(0).status, Status::Stopped);
        QCOMPARE(l.now(0).points.size(), 2);
        d.tri.finishAll();
        QTRY_VERIFY_WITH_TIMEOUT(d.signedOff(), 8000);
        QCOMPARE(l.now(1).status, Status::Complete);
    }

    // One port's record holds a point, the other's none, and the start does not tell (the PC's clock was moved, or
    // another run): the comparison comes first and decides for both, nothing is fetched into the empty one before
    void onePortsPointDecidesForBoth_data() {
        QTest::addColumn<bool>("ours");
        QTest::addColumn<int>("apart");   // s between the two records' starts
        QTest::newRow("ours") << true << 0;
        QTest::newRow("another run") << false << 0;
        QTest::newRow("ours, an older record beside it") << true << 7200;
    }
    void onePortsPointDecidesForBoth() {
        QFETCH(bool, ours);
        QFETCH(int, apart);
        Dev d(this);
        d.tri.run = 1;
        d.tri.state[0] = d.tri.state[1] = 3;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.measured(1, 2);
        if (ours) d.measured(2, 2);
        else d.tri.pts[1] << FakeTriStar::Pt{70.0f, 2.0f, 30} << FakeTriStar::Pt{140.0f, 2.5f, 45};
        Left l;
        left(l, d.tri.started.addSecs(-900 - apart), 0, {1});
        left(l, d.tri.started.addSecs(-900), 1, {2});
        reopen(l);
        QTest::qWait(8000);
        QVERIFY(!said(l, "Choose Whose points?"));
        for (int i = 0; i < 2; ++i) QVERIFY(l.now(i).uncertain.isEmpty());
        QCOMPARE(int(l.now(0).points.size()), ours && !apart ? 2 : 0);
        QCOMPARE(int(l.now(1).points.size()), ours ? 2 : 1);
        QCOMPARE(l.now(0).status, ours && !apart ? Status::Analysing : Status::Stopped);
        d.tri.finishAll();
        QTest::qWait(3000);
        QCOMPARE(d.signedOff(), ours);
    }

    // Two records of different runs, neither started when the instrument's was: the answer is for the port asked
    void twoRecordsInDoubt() {
        Dev d(this);
        d.tri.run = 4;
        d.tri.state[0] = d.tri.state[2] = 4;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.measured(1, 2);
        d.measured(3, 2);
        Left l;
        left(l, d.tri.started.addSecs(-7200), 0, {1});
        left(l, d.tri.started.addSecs(-600), 0, {3});
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now(0).points.size() + l.now(1).points.size()), 4, 15000);
        QTest::qWait(1500);
        QVERIFY(!d.signedOff());
        QCOMPARE(l.ses->inDoubtWith(1), QVector<int>{1});
        QString e;
        QVERIFY2(l.ses->confirmRun(3, true, &e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(d.signedOff(), 8000);
        QTRY_COMPARE_WITH_TIMEOUT(l.now(1).status, Status::Complete, 5000);
        QCOMPARE(l.now(1).points.size(), 2);
        QCOMPARE(l.now(0).status, Status::Stopped);
        QCOMPARE(l.now(0).points.size(), 0);
    }

    // The link lost for a while, LibreSorb open: the run is checked again when it is back
    void foreignRunAfterALostLink() {
        Rig r = rig();
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->calibration, testCalibration(), 8000);
        QTest::qWait(1200);
        Sample s;
        s.id = "s1", s.name = "alumina", s.massBefore = 0.2, s.method = twoPoints();
        QVERIFY2(r.a->startPorts({{1, s}}, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->run, 1, 5000);
        r.dev->answer = false;
        QTRY_VERIFY_WITH_TIMEOUT(!r.a->state().connected, 12000);
        r.dev->answer = true;                          // the same run: nothing in doubt
        QTRY_VERIFY_WITH_TIMEOUT(r.a->state().connected, 15000);
        QTest::qWait(1500);
        QVERIFY(r.a->state().ports[0].busy() && r.a->state().ports[0].uncertain.isEmpty());
        r.dev->answer = false;
        QTRY_VERIFY_WITH_TIMEOUT(!r.a->state().connected, 12000);
        r.dev->started = QDateTime::currentDateTime().addSecs(-600);   // not the start LibreSorb sent
        r.dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40};
        r.dev->finishAll();
        r.dev->answer = true;
        QTRY_VERIFY_WITH_TIMEOUT(!r.a->state().ports[0].uncertain.isEmpty(), 15000);
        QTest::qWait(2000);
        QCOMPARE(r.dev->run, 4);
        done(r);
    }

    // Measured free space on two ports: read back only once a port is on its isotherm (a log entry is not enough);
    // an unusable answer is asked again; the instrument's adsorption count decides the branch
    void triStarFreeSpaceAndBranch() {
        Rig r = rig();
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->calibration, testCalibration(), 8000);
        QTest::qWait(1200);
        Sample s1, s2;
        s1.id = "s1", s1.name = "one", s1.massBefore = 0.2, s1.method = twoPoints("measured");
        s2 = s1;
        s2.id = "s2", s2.name = "two";
        QSignalSpy points(r.a, &Analyser::pointMeasured);
        QVERIFY2(r.a->startPorts({{1, s1}, {2, s2}}, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->run, 1, 5000);
        r.dev->log << FakeTriStar::Log{1, 0x0F, {1, 0, 0, 0}};
        QTest::qWait(2000);
        for (const QByteArray& m : r.dev->received) QVERIFY(quint8(m[0]) != 0x15);
        r.dev->cold[0] = 0;   // not usable
        r.dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40};
        QTRY_VERIFY_WITH_TIMEOUT(r.dev->received.contains(QByteArray::fromHex("1500")), 5000);
        QTest::qWait(1500);
        QCOMPARE(points.count(), 0);
        QVERIFY(count(r.dev->received, QByteArray::fromHex("1500")) <= 2);   // not asked again at once
        r.dev->cold[0] = 23.0f;
        QTRY_COMPARE_WITH_TIMEOUT(points.count(), 1, 10000);
        QVERIFY(!r.dev->received.contains(QByteArray::fromHex("1501")));   // port 2 has no points, not on its isotherm
        // an extra adsorption point: the third point (index 2) is adsorption by the instrument's count
        r.dev->adsorption[0] = 3;
        r.dev->pts[0] << FakeTriStar::Pt{150.0f, 3.5f, 55} << FakeTriStar::Pt{300.0f, 4.0f, 70};
        QTRY_COMPARE_WITH_TIMEOUT(points.count(), 3, 8000);
        QCOMPARE(points.at(2).at(1).value<Point>().desorption, false);
        done(r);
    }

    // P0 measured in the P0 tube (real LN2 run 2026-12-11): asked with 1C when the status shows it measured (phase
    // bit 0x10), before the first point, and P/P0 uses it; the points wait for it (asked again after 30 s); phase 0x1E
    // is the isotherm (free space asked, shown as adsorption); a port that ends while others go on with phase 0x1C is
    // complete, not stopped
    void triStarMeasuredP0() {
        Rig r = rig();
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->calibration, testCalibration(), 8000);
        QTest::qWait(1200);
        Sample s1, s2;
        s1.id = "s1", s1.name = "one", s1.massBefore = 0.2, s1.method = twoPoints("measured");
        s1.method.p0Mode = "intervals";
        s2 = s1;
        s2.id = "s2", s2.name = "two";
        QSignalSpy points(r.a, &Analyser::pointMeasured), p0s(r.a, &Analyser::p0Measured), ended(r.a, &Analyser::finished);
        QVERIFY2(r.a->startPorts({{1, s1}, {2, s2}}, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->run, 1, 5000);
        QTest::qWait(1500);
        for (const QByteArray& m : r.dev->received) QVERIFY(quint8(m[0]) != 0x1C);   // not before it is measured
        // port 1: P0 measured, then on the isotherm (0x1E) with no point yet: P0 read, then the free space
        r.dev->p0[0] = 769.8196f;
        r.dev->phase[0] = 0x1E;
        QTRY_VERIFY_WITH_TIMEOUT(r.dev->received.contains(QByteArray::fromHex("1c000000")), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(r.dev->received.contains(QByteArray::fromHex("1500")), 5000);
        QVERIFY(!r.dev->received.contains(QByteArray::fromHex("1c010000")));   // port 2: not measured yet
        QTRY_COMPARE_WITH_TIMEOUT(p0s.count(), 1, 3000);
        QVERIFY(qAbs(r.a->state().p0 - 769.8196) < 1e-3);
        QCOMPARE(r.a->state().ports[0].phase, Phase::Adsorption);
        r.dev->phase[0] = -1;
        r.dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40};
        QTRY_COMPARE_WITH_TIMEOUT(points.count(), 1, 8000);
        QVERIFY(qAbs(points.at(0).at(1).value<Point>().p0 - 769.8196) < 1e-3);
        QVERIFY(qAbs(points.at(0).at(1).value<Point>().x - 75.0 / 769.8196) < 1e-6);
        QCOMPARE(count(r.dev->received, QByteArray::fromHex("1c000000")), 1);   // once, as the manufacturer's software
        // port 2: 1C unanswered at first: its point waits; answered at the next try (30 s): the point uses it
        r.dev->p0[1] = 761.25f;
        r.dev->p0Answer[1] = false;
        r.dev->pts[1] << FakeTriStar::Pt{76.0f, 2.0f, 41};
        QTRY_VERIFY_WITH_TIMEOUT(r.dev->received.contains(QByteArray::fromHex("1c010000")), 5000);
        QTest::qWait(5000);
        QCOMPARE(points.count(), 1);   // held
        r.dev->p0Answer[1] = true;
        QTRY_COMPARE_WITH_TIMEOUT(points.count(), 2, 40000);
        QCOMPARE(count(r.dev->received, QByteArray::fromHex("1c010000")), 2);
        QVERIFY(qAbs(points.at(1).at(1).value<Point>().p0 - 761.25) < 1e-3);
        // port 2 ends while port 1 goes on: state 0, phase 0x1C = complete
        r.dev->pts[1] << FakeTriStar::Pt{152.0f, 2.5f, 55};
        QTRY_COMPARE_WITH_TIMEOUT(points.count(), 3, 5000);
        r.dev->state[1] = 0;
        r.dev->phase[1] = 0x1C;
        QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 1, 5000);
        QCOMPARE(ended.at(0).at(0).toInt(), 2);
        QCOMPARE(ended.at(0).at(1).toBool(), true);
        done(r);
    }

    // A sign-off lost on the line is sent again while the instrument still shows the end
    void triStarSignOffResent() {
        Rig r = rig();
        r.dev->dropSignOff = 1;
        QString e;
        QVERIFY2(r.a->open(&e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->calibration, testCalibration(), 8000);
        QTest::qWait(1200);
        Sample s;
        s.id = "s1", s.name = "alumina", s.massBefore = 0.2, s.method = twoPoints();
        s.method.table.removeLast();
        QVERIFY2(r.a->startPorts({{1, s}}, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->run, 1, 5000);
        r.dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40};
        r.dev->finishAll();
        QTRY_COMPARE_WITH_TIMEOUT(count(r.dev->received, QByteArray(1, 0x11)), 1, 5000);
        QCOMPARE(r.dev->run, 4);
        QTRY_COMPARE_WITH_TIMEOUT(r.dev->run, 0, 30000);
        QCOMPARE(count(r.dev->received, QByteArray(1, 0x11)), 2);
        done(r);
    }

    // The points could not be saved (a full or read-only disk): no sign-off, the instrument keeps its copy until
    // they are saved
    void sessionSignOffWaitsForSave() {
        if (writesEverywhere()) QSKIP("an administrator can write to a locked folder");
        QTemporaryDir root;
        QFile cal(root.filePath("TEST.CAL"));
        QVERIFY(cal.open(QIODevice::WriteOnly));
        QByteArray head("SUBSET1024");
        head += QByteArray(8, 0) + QByteArray(1, 1);
        cal.write(head + testCalibration());
        cal.close();
        VirtualCable* c = cable();
        auto* dev = new FakeTriStar(m_dir.filePath("b"));
        QVERIFY(dev->open());
        {
            Session ses(root.filePath("data"));
            ses.setUser("Test User", "test-user", false);
            ses.setControl(true);
            QString e;
            QVERIFY2(ses.setCalibrationFile(cal.fileName(), &e), qPrintable(e));
            ses.connectInstruments(m_dir.filePath("a"), "", &e);
            QTRY_COMPARE_WITH_TIMEOUT(dev->calibration, testCalibration(), 8000);
            QTest::qWait(1200);
            Sample s = ses.newSample("alumina");
            s.massBefore = 0.2;
            s.method = twoPoints();
            QVERIFY2(ses.startAnalysis(s, 1, &e), qPrintable(e));
            QTRY_COMPARE_WITH_TIMEOUT(dev->run, 1, 5000);
            const QString dir = QFileInfo(s.path).absolutePath();
            QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
            dev->pts[0] << FakeTriStar::Pt{75.0f, 3.0f, 40} << FakeTriStar::Pt{150.0f, 3.5f, 55};
            dev->finishAll();
            QTest::qWait(3000);
            QVERIFY(!dev->received.contains(QByteArray(1, 0x11)));
            QCOMPARE(dev->run, 4);
            QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
            QTRY_COMPARE_WITH_TIMEOUT(dev->run, 0, 5000);
            Sample saved;
            QVERIFY(Sample::load(s.path, &saved));
            QCOMPARE(saved.points.size(), 2);
            QCOMPARE(saved.status, Status::Complete);
        }
        delete dev;
        pull(c);
    }

    // A port that ends while the other goes on, its last point not saved: the sign-off waits for it all the same
    void signOffWaitsForAnEarlierPortsSave() {
        if (writesEverywhere()) QSKIP("an administrator can write to a locked folder");
        Dev d(this);
        d.tri.run = 1;
        d.tri.state[0] = d.tri.state[1] = 3;
        d.tri.started = QDateTime::currentDateTime().addSecs(-3600);
        d.measured(1, 1);
        Left l;
        left(l, d.tri.started, 0, {1, 2});
        reopen(l);
        QTRY_COMPARE_WITH_TIMEOUT(int(l.now(0).points.size()), 1, 10000);
        const QString dir = QFileInfo(l.s[0].path).absolutePath();
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        d.measured(1, 2);
        d.tri.state[0] = 0;
        d.tri.phase[0] = 0x1C;   // finished
        QTRY_VERIFY_WITH_TIMEOUT(!l.ses->analyser()->state().ports[0].busy(), 8000);
        d.measured(2, 2);
        d.tri.finishAll();
        QTest::qWait(3000);
        QVERIFY(!d.signedOff());
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QTRY_VERIFY_WITH_TIMEOUT(d.signedOff(), 8000);
        for (const Sample& s : l.s) {
            Sample saved;
            QVERIFY(Sample::load(s.path, &saved));
            QCOMPARE(saved.points.size(), 2);
            QCOMPARE(saved.status, Status::Complete);
        }
    }

    // A start that never reaches the degasser does not leave the station "in use"; a garbled version answer does not
    // restart the degasser's program; a degas taken up again that was cancelled (K) is not complete
    void smartPrepLostStart() {
        VirtualCable* c = cable();
        auto* dev = new FakeSmartPrep(m_dir.filePath("b"));
        dev->garbledQry = true;
        dev->dropDeg = 1;
        dev->station[2] = " 25   0CIMK0 3";
        QVERIFY(dev->open());
        smartprep::SerialDegasser d(m_dir.filePath("a"));
        d.setControl(true);
        Sample old;
        old.id = "old", old.name = "taken up";
        old.degasStart = QDateTime::currentDateTime().addSecs(-6 * 3600);
        QSignalSpy ended(&d, &Degasser::finished);
        QString e;
        QVERIFY2(d.open(&e), qPrintable(e));
        d.adopt(3, old);
        QTRY_VERIFY_WITH_TIMEOUT(d.state().connected, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 1, 5000);
        QCOMPARE(ended.at(0).at(0).toInt(), 3);
        QCOMPARE(ended.at(0).at(1).toBool(), false);
        Sample s;
        s.id = "s1", s.name = "silica";
        QVERIFY2(d.start(1, s, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 2, 45000);
        QCOMPARE(ended.at(1).at(0).toInt(), 1);
        QCOMPARE(ended.at(1).at(1).toBool(), false);
        QCOMPARE(d.state().stations[0].phase, StationPhase::Free);
        QVERIFY(!d.state().stations[0].pending);      // a start that never arrived is no run in progress
        QVERIFY(!dev->commands.contains("EXE"));
        QVERIFY2(d.start(1, s, &e), qPrintable(e));   // the station is free again
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[0].phase, StationPhase::Soak, 5000);
        QVERIFY(!d.setGas(1, false, &e));                // degassing: its gas is the programme's
        d.close();
        delete dev;
        pull(c);
    }

    // As recorded: the K flag of an earlier cancel stays through a whole degas and hides the end flag. The heating is
    // over when the heater goes off; Stop then changes nothing; the gas goes off and the sample comes off while the
    // station cools; the next degas waits until the SmartPrep calls the station free
    void smartPrepCoolingBehindAnOldFlag() {
        VirtualCable* c = cable();
        auto* dev = new FakeSmartPrep(m_dir.filePath("b"));
        dev->station[0] = " 26  20CIMK0 3";
        QVERIFY(dev->open());
        smartprep::SerialDegasser d(m_dir.filePath("a"));
        d.setControl(true);
        QString e;
        QVERIFY2(d.open(&e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[0].flag, 'K', 5000);
        QSignalSpy done(&d, &Degasser::finished), cooled(&d, &Degasser::cooled);
        Sample s;
        s.id = "s1", s.name = "silica";
        s.degas.stages = {{150, 20, 120}};
        QVERIFY2(d.start(1, s, &e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(dev->commands.begin(), dev->commands.end(), [](const QByteArray& x) { return x.startsWith("DEG0"); }), 5000);
        dev->station[0] = " 60  62OD0RMK0 3";
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[0].phase, StationPhase::Ramp, 5000);
        QVERIFY(!d.setGas(1, false, &e));
        QVERIFY(!d.clear(1, &e));
        dev->station[0] = "149 150OD0S0MK0 3";
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[0].phase, StationPhase::Soak, 5000);
        QVERIFY(!d.setGas(1, false, &e));
        dev->station[0] = "150  20OCMK0 3";
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        QCOMPARE(done.at(0).at(1).toBool(), true);
        QCOMPARE(done.at(0).at(2).toString(), QString("Heating finished, cooling"));
        StationState st = d.state().stations[0];
        QCOMPARE(st.phase, StationPhase::Cool);
        QCOMPARE(st.ended, StationPhase::Done);
        QVERIFY2(st.minutesLeft > 52 && st.minutesLeft < 62, qPrintable(QString::number(st.minutesLeft)));   // recorded: 57
        QVERIFY(d.stop(1, &e));                          // too late: nothing to stop
        QVERIFY(!d.skip(1, &e));
        QVERIFY(!d.clear(1, &e));                        // the gas is on
        QVERIFY2(d.setGas(1, false, &e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(!d.state().stations[0].gas, 5000);
        QVERIFY(dev->commands.contains("VAL0C"));
        QVERIFY(d.setGas(1, true, &e));
        QTRY_VERIFY_WITH_TIMEOUT(d.state().stations[0].gas, 5000);
        QVERIFY(d.setGas(1, false, &e));
        QTRY_VERIFY_WITH_TIMEOUT(!d.state().stations[0].gas, 5000);
        QCOMPARE(dev->cans, 0);
        QCOMPARE(done.count(), 1);
        QVERIFY(!dev->commands.contains("CLR0"));        // the old flag is left alone, as the manufacturer's software does
        QVERIFY2(d.clear(1, &e), qPrintable(e));
        QCOMPARE(d.state().stations[0].phase, StationPhase::Cool);
        QVERIFY(d.state().stations[0].sampleName.isEmpty());
        QVERIFY(!d.start(1, s, &e));                     // still cooling
        dev->station[0] = " 61  20CIMK0 3";
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[0].phase, StationPhase::Free, 5000);
        QCOMPARE(cooled.count(), 0);                     // no sample on it any more
        QVERIFY2(d.start(1, s, &e), qPrintable(e));
        QVERIFY(d.stop(1, &e));                          // at once: the start is not sent after its cancel
        const int degs = int(std::count_if(dev->commands.begin(), dev->commands.end(), [](const QByteArray& x) { return x.startsWith("DEG"); }));
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 2, 5000);
        QCOMPARE(done.at(1).at(1).toBool(), false);
        QTest::qWait(1500);
        QCOMPARE(int(std::count_if(dev->commands.begin(), dev->commands.end(), [](const QByteArray& x) { return x.startsWith("DEG"); })), degs);
        d.close();
        delete dev;
        pull(c);
    }

    // The heater went off: complete or cancelled elsewhere?
    void smartPrepHeaterOff_data() {
        QTest::addColumn<QByteArray>("heating");
        QTest::addColumn<QByteArray>("off");
        QTest::addColumn<bool>("complete");
        QTest::newRow("last soak over, no flag seen") << QByteArray("119 120OD1S0M0") << QByteArray("120  20OCM0") << true;
        QTest::newRow("end flag") << QByteArray("119 120OD1S0M0") << QByteArray("120  20OCMF128") << true;
        QTest::newRow("cool enough at once") << QByteArray("119 120OD1S0MK0 3") << QByteArray(" 60  20OIMK0 3") << true;
        QTest::newRow("new cancel flag") << QByteArray("119 120OD1S0M0") << QByteArray("120  20OCMK0 3") << false;
        QTest::newRow("old flag, soak not over") << QByteArray("119 120OD1S80MK0 3") << QByteArray("120  20OCMK0 3") << false;
        QTest::newRow("old flag, 2 min left") << QByteArray("119 120OD1S2MK0 3") << QByteArray("120  20OCMK0 3") << false;
        QTest::newRow("old flag, first stage") << QByteArray("119 120OD0S0MK0 3") << QByteArray("120  20OCMK0 3") << false;
    }
    void smartPrepHeaterOff() {
        QFETCH(QByteArray, heating);
        QFETCH(QByteArray, off);
        QFETCH(bool, complete);
        VirtualCable* c = cable();
        auto* dev = new FakeSmartPrep(m_dir.filePath("b"));
        dev->station[3] = heating;
        QVERIFY(dev->open());
        smartprep::SerialDegasser d(m_dir.filePath("a"));
        d.setControl(true);
        QSignalSpy done(&d, &Degasser::finished), cooled(&d, &Degasser::cooled);
        Sample s;
        s.id = "s1", s.name = "silica";
        s.degas.stages = {{120, 10, 60}, {120, 10, 90}};
        s.degasStart = QDateTime::currentDateTime().addSecs(-150 * 60);
        QString e;
        QVERIFY2(d.open(&e), qPrintable(e));
        d.adopt(4, s);
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[3].phase, StationPhase::Soak, 5000);
        dev->station[3] = off;
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        QCOMPARE(done.at(0).at(1).toBool(), complete);
        QCOMPARE(d.state().stations[3].ended, complete ? StationPhase::Done : StationPhase::Stopped);
        if (off.contains("OCM")) {
            dev->station[3] = " 61  20OIM0";
            QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[3].phase, complete ? StationPhase::Done : StationPhase::Stopped, 5000);
            QCOMPARE(cooled.count(), complete ? 1 : 0);
            QVERIFY(d.state().stations[3].gas);          // the gas stays on until it is turned off
        }
        d.close();
        delete dev;
        pull(c);
    }

    // A stage is skipped and the end of the heating is not seen: the time passed must cover the stages after the skipped
    // one, not the skipped rest. The link is lost after the acknowledgement, or LibreSorb is closed and started again
    void smartPrepEndAfterASkip_data() {
        QTest::addColumn<bool>("restart");
        QTest::addColumn<QVector<DegasStage>>("stages");
        QTest::addColumn<int>("skips");
        QTest::addColumn<int>("minutes");
        QTest::addColumn<bool>("complete");
        // from 120 °C at least 2.4 min to the soak at 150 °C, then 5 min
        const QVector<DegasStage> two{{120, 10, 90}, {150, 10, 5}}, three{{120, 10, 90}, {140, 10, 60}, {150, 10, 5}};
        for (const bool restart : {false, true}) {
            const char* how = restart ? "restart" : "link lost";
            QTest::addRow("%s, through", how) << restart << two << 1 << 10 << true;
            QTest::addRow("%s, cancelled elsewhere", how) << restart << two << 1 << 3 << false;
            QTest::addRow("%s, two skipped", how) << restart << three << 2 << 10 << true;
            QTest::addRow("%s, one of three skipped", how) << restart << three << 1 << 10 << false;
            QTest::addRow("%s, last stage skipped", how) << restart << QVector<DegasStage>{{120, 10, 90}} << 1 << 1 << true;
        }
    }
    void smartPrepEndAfterASkip() {
#ifndef __GLIBC__
        QSKIP("the clock can be moved with glibc only");
#endif
        QFETCH(bool, restart);
        QFETCH(QVector<DegasStage>, stages);
        QFETCH(int, skips);
        QFETCH(int, minutes);
        QFETCH(bool, complete);
        const auto reset = qScopeGuard([] { g_clockShift = 0; });
        VirtualCable* c = cable();
        auto* dev = new FakeSmartPrep(m_dir.filePath("b"));
        QTemporaryDir root;
        QScopedPointer<Session> ses(new Session(root.path()));
        const auto closeAll = qScopeGuard([&] {          // also when a check fails: the next row needs the port
            ses.reset();
            delete dev;
            pull(c);
        });
        QVERIFY(dev->open());
        ses->setControl(true);
        QString e;
        ses->connectInstruments("", m_dir.filePath("a"), &e);
        QTRY_VERIFY_WITH_TIMEOUT(ses->degasser() && ses->degasser()->state().connected, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(std::isfinite(ses->degasser()->state().stations[0].temp), 5000);
        Sample s = ses->newSample("silica 1");
        s.massBefore = 0.1;
        s.degas.stages = stages;
        QVERIFY2(ses->startDegas(s, 1, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(ses->degasser()->state().stations[0].phase, StationPhase::Soak, 5000);
        for (int k = 1; k <= skips; ++k) {
            dev->silentAfterSkip = k == skips;
            QVERIFY2(ses->skipDegas(1, &e), qPrintable(e));
            QTRY_COMPARE_WITH_TIMEOUT(int(dev->commands.count("SKP0")), k, 5000);
            if (k < skips) {
                dev->station[0] = "120 140OD1RMK0 3";
                QTRY_COMPARE_WITH_TIMEOUT(ses->degasser()->state().stations[0].stage, 2, 5000);
            }
        }
        QTest::qWait(300);                               // the acknowledgement is read
        if (restart) ses.reset();
        g_clockShift += minutes * 60;
        dev->station[0] = "145  20OCMK0 3";
        dev->answer = true;
        if (restart) {
            ses.reset(new Session(root.path()));
            ses->setControl(true);
            ses->connectInstruments("", m_dir.filePath("a"), &e);
        }
        Sample b;
        QTRY_VERIFY_WITH_TIMEOUT(ses->findSample(s.id, &b) && b.status != Status::Degassing, 10000);
        QCOMPARE(b.status, complete ? Status::Degassed : Status::New);
        QVERIFY(b.degasSkipped);
    }

    // The same end of a degas at any time of day, also over midnight: only the minutes passed count
    void smartPrepEndAtAnyTime_data() {
        QTest::addColumn<QTime>("at");
        QTest::newRow("morning") << QTime(8, 0);
        QTest::newRow("early evening") << QTime(18, 30);
        QTest::newRow("late evening") << QTime(22, 50);
        QTest::newRow("the heating ends over midnight") << QTime(23, 59, 15);
        QTest::newRow("begun before midnight") << QTime(0, 30);
    }
    void smartPrepEndAtAnyTime() {
#ifndef __GLIBC__
        QSKIP("the clock can be moved with glibc only");
#endif
        QFETCH(QTime, at);
        const auto reset = qScopeGuard([] { g_clockShift = 0; });
        const QDateTime begin(QDate(2026, 1, 15), at);
        g_clockShift = QDateTime::currentDateTime().secsTo(begin);
        QVERIFY(std::abs(QDateTime::currentDateTime().secsTo(begin)) <= 2);   // Qt sees the moved clock
        VirtualCable* c = cable();
        auto* dev = new FakeSmartPrep(m_dir.filePath("b"));
        dev->station[0] = "149 150OD0S2MK0 3";           // K of an earlier cancel: only the time tells
        dev->station[1] = "149 150OD0S30MK0 3";
        dev->station[2] = "149 150OD0S2MK0 3";
        dev->station[3] = dev->station[4] = "100  20OCM0";
        QVERIFY(dev->open());
        smartprep::SerialDegasser d(m_dir.filePath("a"));
        d.setControl(true);
        QMap<int, QPair<bool, QString>> ends;
        connect(&d, &Degasser::finished, this, [&](int st, bool ok, const QString& t) { ends[st] = {ok, t}; });
        Sample s;
        s.id = "s1", s.name = "silica 1";
        s.degas.stages = {{150, 20, 120}};
        s.degasStart = begin.addSecs(-150 * 60);
        QString e;
        QVERIFY2(d.open(&e), qPrintable(e));
        for (int st = 1; st <= 4; ++st) d.adopt(st, s);
        s.degasStart = begin.addSecs(-60 * 60);
        d.adopt(5, s);
        // the heating ended while LibreSorb was closed
        QTRY_COMPARE_WITH_TIMEOUT(int(ends.size()), 2, 5000);
        QVERIFY2(ends.value(4).first, qPrintable(ends.value(4).second));    // 150 min ago: through
        QVERIFY(ends.contains(5) && !ends.value(5).first);                  // 60 min ago: cannot be
        for (int i = 0; i < 3; ++i) QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[i].phase, StationPhase::Soak, 5000);
        // S2: at least 1 min left. The clock is moved while the SmartPrep does not answer; no real time passes.
        // Over after 10 s: cancelled elsewhere
        dev->answer = false;
        QTest::qWait(500);                               // the answers under way are read
        g_clockShift += 10;
        dev->station[2] = "149  20OCMK0 3";
        dev->answer = true;
        QTRY_VERIFY_WITH_TIMEOUT(ends.contains(3), 10000);
        QVERIFY(!ends.value(3).first);
        // Over after 90 s: through where at least 1 min was left, cancelled where 29 min were
        dev->answer = false;
        QTest::qWait(500);
        g_clockShift += 90;
        dev->station[0] = dev->station[1] = "140  20OCMK0 3";
        dev->answer = true;
        QTRY_COMPARE_WITH_TIMEOUT(int(ends.size()), 5, 10000);
        QVERIFY2(ends.value(1).first, qPrintable(ends.value(1).second));
        QVERIFY(!ends.value(2).first);
        d.close();
        delete dev;
        pull(c);
    }

    // The heating ended while the link was away, or while LibreSorb was closed (adopt); the station still cools
    void smartPrepReconnectsWhileCooling() {
        VirtualCable* c = cable();
        auto* dev = new FakeSmartPrep(m_dir.filePath("b"));
        dev->station[0] = "149 150OD0S1MK0 3";           // the last minute
        dev->station[1] = dev->station[2] = "100  20OCMK0 3";
        dev->station[3] = "100  20OCM0";
        dev->station[4] = "100  20OCM0";
        QVERIFY(dev->open());
        smartprep::SerialDegasser d(m_dir.filePath("a"));
        d.setControl(true);
        QMap<int, QPair<bool, QString>> ends;
        connect(&d, &Degasser::finished, this, [&](int st, bool ok, const QString& t) { ends[st] = {ok, t}; });
        Sample s;
        s.id = "s1", s.name = "silica";
        s.degas.stages = {{150, 20, 120}};
        s.degasStart = QDateTime::currentDateTime().addSecs(-150 * 60);
        QString e;
        QVERIFY2(d.open(&e), qPrintable(e));
        d.adopt(1, s);
        d.adopt(3, s);                                   // K, not known from the start: a cancel
        d.adopt(4, s);
        Sample old = s;
        old.degasOldFlag = true;
        QVERIFY(Sample::fromJson(old.toJson()).degasOldFlag);
        d.adopt(2, old);                                 // K stood there before
        Sample early = s;
        early.degasStart = QDateTime::currentDateTime().addSecs(-60 * 60);
        d.adopt(5, early);                               // cannot be through yet
        QTRY_COMPARE_WITH_TIMEOUT(int(ends.size()), 4, 5000);
        QVERIFY(ends[2].first && ends[4].first);
        QCOMPARE(ends[2].second, QString("Heating finished while LibreSorb was disconnected, cooling"));
        QVERIFY(!ends[3].first && !ends[5].first);
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[0].phase, StationPhase::Soak, 5000);
        dev->answer = false;                             // the link is away while the heating ends
        QTRY_VERIFY_WITH_TIMEOUT(!d.state().connected, 20000);
        QVERIFY(!d.setGas(2, false, &e));
        dev->station[0] = "140  20OCMK0 3";
        dev->answer = true;
        QTRY_COMPARE_WITH_TIMEOUT(int(ends.size()), 5, 10000);
        QVERIFY2(ends[1].first, qPrintable(ends[1].second));
        QCOMPARE(d.state().stations[0].phase, StationPhase::Cool);
        QVERIFY(d.stop(1, &e));
        QTest::qWait(1500);
        QCOMPARE(dev->cans, 0);
        QVERIFY(ends[1].first);
        // Stop just as the heating ends: the status under way shows it, the cancel is not sent
        dev->station[5] = "149 150OD0S0M0";
        d.adopt(6, s);
        QTRY_COMPARE_WITH_TIMEOUT(d.state().stations[5].phase, StationPhase::Soak, 5000);
        dev->answer = false;
        QTest::qWait(1300);                              // a status request is waiting
        QVERIFY(d.stop(6, &e));
        dev->station[5] = "149  20OCMF128";
        dev->port.write(";0" + QByteArray("25 0CIM0:").repeated(5) + "149  20OCMF128:;");
        dev->answer = true;
        QTRY_VERIFY_WITH_TIMEOUT(ends.contains(6), 5000);
        QVERIFY2(ends[6].first, qPrintable(ends[6].second));
        QTest::qWait(1500);
        QCOMPARE(dev->cans, 0);
        // taken up again although it was never seen heating, and the station is idle: not degassed
        dev->station[2] = " 25  20CIM0";
        QTRY_VERIFY_WITH_TIMEOUT(!d.state().stations[2].busy(), 5000);
        ends.remove(3);
        d.adopt(3, s);
        QTRY_VERIFY_WITH_TIMEOUT(ends.contains(3), 5000);
        QVERIFY(!ends[3].first);
        d.close();
        delete dev;
        pull(c);
    }
};

QTEST_MAIN(TestReconnect)
#include "test_reconnect.moc"
