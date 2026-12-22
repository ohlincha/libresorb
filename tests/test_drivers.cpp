// The serial protocols: TriStar framing, CRC, compression, message parsing and the allowlist; SmartPrep status
// parsing and its allowlist. Synthetic frames only.
#include "core/smartprep.h"
#include "core/tristar.h"

#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

using namespace sorb;

class TestDrivers : public QObject {
    Q_OBJECT
private slots:
    void crc() {
        QCOMPARE(tristar::crc16("123456789"), quint16(0x31C3));   // CRC-16/XMODEM check value
    }

    // a point as recorded in a three-port run (synthetic values): the minutes are the low 16 bits, whatever follows them
    void pointMinutes() {
        for (const char* after : {"0000", "2f00", "2000", "6002", "4000"}) {
            const tristar::PointReply r = tristar::parsePoint(QByteArray::fromHex("7201000000009642000040409800") + QByteArray::fromHex(after));
            QVERIFY(r.ok);
            QCOMPARE(r.port, 2);
            QCOMPARE(r.p, 75.0f);
            QCOMPARE(r.dosed, 3.0f);
            QCOMPARE(r.minutes, 152u);
        }
    }

    // Samples saved with all 32 bits as the time: corrected when opened, the file left as it is; anything else as saved
    void savedMinutes() {
        QTemporaryDir dir;
        const auto times = [&](const QVector<double>& t, const QString& instrument, const QVector<double>& p0 = {}, int days = 0) {
            Sample s;
            s.id = "1", s.name = "alumina", s.instrument = instrument;
            s.path = dir.filePath("1.json");
            s.start = QDateTime(QDate(2026, 12, 11), QTime(15, 10));
            s.end = s.start.addDays(days).addSecs(9000);
            for (double m : t) {
                Point p;
                p.t = m;
                s.points << p;
            }
            for (double m : p0) s.p0Readings << QPointF(m, 760);
            if (!s.save()) return QVector<double>();
            const auto content = [&] {
                QFile f(s.path);
                return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
            };
            const QByteArray before = content();
            Sample back;
            if (!Sample::load(s.path, &back) || content() != before) return QVector<double>();
            QVector<double> out;
            for (const Point& p : back.points) out << p.t;
            for (const QPointF& q : back.p0Readings) out << q.x();
            return out;
        };
        const double a = 47 * 65536.0, b = 32 * 65536.0, c = 608 * 65536.0;
        using T = QVector<double>;
        QCOMPARE(times({a + 42, a + 47, b + 57, c + 96, c + 150}, "TriStar 3000", {0, c + 96}), (T{42, 47, 57, 96, 150, 0, 96}));
        QCOMPARE(times({12, 20, 31}, "TriStar 3000", {0, 12}), (T{12, 20, 31, 0, 12}));
        QCOMPARE(times({a + 42, a + 30}, "TriStar 3000"), (T{a + 42, a + 30}));                 // they do not run forward
        QCOMPARE(times({a + 42.5, a + 50}, "TriStar 3000"), (T{a + 42.5, a + 50}));             // never read as a whole number
        QCOMPARE(times({a + 42, a + 47}, "simulator"), (T{a + 42, a + 47}));
        QCOMPARE(times({a + 42, a + 47}, "TriStar 3000", {}, 60), (T{a + 42, a + 47}));         // 16 bits would have started again
    }

    void frameRoundTrip() {
        const QByteArray payload = QByteArray::fromHex("0410020310ff");
        const QByteArray f = tristar::frame(tristar::word(1, 5, 4), payload);
        QVERIFY(f.startsWith(QByteArray::fromHex("1002")));
        QVERIFY(f.endsWith(QByteArray::fromHex("1003")));
        QVERIFY(f.mid(2, f.size() - 4).count(QByteArray::fromHex("1003")) == 0);
        tristar::Deframer d;
        QVector<QByteArray> bodies = d.feed(f.left(5));
        QVERIFY(bodies.isEmpty());
        bodies = d.feed(f.mid(5) + tristar::frame(0x03FF));
        QCOMPARE(bodies.size(), 2);
        const tristar::Frame fr = tristar::parseBody(bodies[0]);
        QVERIFY(fr.crcOk);
        QCOMPARE(fr.channel, 1);
        QCOMPARE(fr.ns, 5);
        QCOMPARE(fr.nr, 4);
        QCOMPARE(fr.payload, payload);
        const tristar::Frame ack = tristar::parseBody(bodies[1]);
        QVERIFY(ack.crcOk);
        QCOMPARE(ack.ns, 31);
        QCOMPARE(ack.nr, 31);
        QCOMPARE(tristar::word(0, 31, 0), quint16(0x03E0));
    }

    void compression() {
        QByteArray data;
        for (int i = 0; i < 2137; ++i) data += char(i % 7 == 0 ? i & 0xff : 0);
        const QByteArray c = tristar::compress(data);
        QVERIFY(c.size() < data.size());
        QCOMPARE(tristar::decompress(c, 1), data);
        // a compressed frame: payload = passes, then the compressed bytes
        const tristar::Status s0{0x0219, 27.3f, 352.1f, {341.9f, 0.01f, 0.02f}, 5.0f, 7, 21, true};
        const QByteArray msg = tristar::makeStatus(s0);
        const QByteArray f = tristar::frame(tristar::word(1, 0, 30, true), QByteArray(1, 1) + tristar::compress(msg));
        tristar::Deframer d;
        const tristar::Frame fr = tristar::parseBody(d.feed(f).value(0));
        QVERIFY(fr.crcOk && fr.compressed);
        QCOMPARE(fr.payload.left(276), msg);
        const tristar::Status s = tristar::parseStatus(fr.payload);
        QVERIFY(s.ok);
        QCOMPARE(s.valves, 0x0219u);
        QCOMPARE(s.temperature, 27.3f);
        QCOMPARE(s.manifold, 352.1f);
        QCOMPARE(s.port[0], 341.9f);
        QCOMPARE(s.logCount, 7);
        QCOMPARE(s.step, 21);
    }

    void info() {
        QByteArray d(2138, 0);
        d[0] = 0x05;
        d[1] = 1;
        d[2] = 1;
        d.replace(1 + 17, 9, "BIOS 1.23");
        d.replace(1 + 49, 9, "APP 6.06x");
        const tristar::Info i = tristar::parseInfo(d);
        QCOMPARE(i.state, 1);
        QCOMPARE(i.region, 1);
        QCOMPARE(i.bios, QString("BIOS 1.23"));
        QCOMPARE(i.application, QString("APP 6.06x"));
    }

    void statusLogCount() {   // u16 at 124: the 256th log entry does not wrap to 0
        tristar::Status st;
        st.logCount = 300;
        st.ports[1].points = 7;
        st.ports[1].adsorption = 5;
        const tristar::Status back = tristar::parseStatus(tristar::makeStatus(st));
        QVERIFY(back.ok);
        QCOMPARE(back.logCount, 300);
        QCOMPARE(back.ports[1].points, 7);
        QCOMPARE(back.ports[1].adsorption, 5);
    }

    void tristarAllowlist() {
        QVERIFY(tristar::checkMessage(0, 0x04, nullptr));
        QVERIFY(tristar::checkMessage(1, 0x00, nullptr));
        QString why;
        for (quint8 t : {0x00, 0x12, 0x15, 0x1E, 0x1C}) QVERIFY(tristar::checkMessage(1, t, nullptr));   // status and read-backs
        // 1C only as the recorded read: 1C <port 0-2> 00 00
        QVERIFY(tristar::checkMessage(1, QByteArray::fromHex("1c020000"), nullptr));
        QVERIFY(!tristar::checkMessage(1, QByteArray::fromHex("1c000100"), nullptr));
        QVERIFY(!tristar::checkMessage(1, QByteArray::fromHex("1c030000"), nullptr));
        QVERIFY(!tristar::checkMessage(1, QByteArray::fromHex("1c00"), nullptr, true));
        // the P0 answer as recorded on 2026-12-11
        const tristar::P0Reply r0 = tristar::parseP0(QByteArray::fromHex("70010000757440442800"));
        QVERIFY(r0.ok);
        QCOMPARE(r0.port, 2);
        QVERIFY(qAbs(r0.p0 - 769.8196f) < 1e-3f);
        QCOMPARE(tristar::makeP0(2, r0.p0), QByteArray::fromHex("70010000757440442800"));
        QVERIFY(!tristar::parseP0(QByteArray::fromHex("70010100757440442800")).ok);   // another selector
        QVERIFY(!tristar::parseP0(QByteArray::fromHex("7001000075744044")).ok);       // short
        for (quint8 t : {0x01, 0x02, 0x03, 0x07, 0x0E, 0x0F, 0x10, 0x11, 0x1F, 0x20, 0x22}) QVERIFY(!tristar::checkMessage(1, t, &why));
        for (quint8 t : {0x0E, 0x0F, 0x10, 0x11, 0x1F, 0x20, 0x21, 0x22}) QVERIFY(tristar::checkMessage(1, t, nullptr, true));
        for (quint8 t : {0x01, 0x02, 0x03, 0x07}) QVERIFY(!tristar::checkMessage(1, t, nullptr, true));   // valves, servo, dewar
        for (quint8 t : {0x00, 0x02, 0x06, 0x08, 0x0A}) QVERIFY(!tristar::checkMessage(0, t, &why));
        QVERIFY(why.startsWith("refused"));
    }

    void smartprepStatus() {
        const QVector<smartprep::Record> rs =
            smartprep::parseStatus("26 20CIM0:60 60OD1S138M0:71 120OD2RM0:25 20CIM0:48 20CCM0:24 20CIM0:");
        QCOMPARE(rs.size(), 6);
        QVERIFY(rs[0].ok);
        QCOMPARE(rs[0].temp, 26);
        QCOMPARE(rs[0].setpoint, 20);
        QVERIFY(!rs[0].valveOpen);
        QCOMPARE(rs[0].heater, 'I');
        QVERIFY(rs[1].ok && rs[1].valveOpen && rs[1].soaking);
        QCOMPARE(rs[1].stage, 1);   // 0-based: the second stage
        QCOMPARE(rs[1].soakLeft, 138);
        QVERIFY(rs[2].ok && !rs[2].soaking);
        QCOMPARE(rs[2].setpoint, 120);
        QCOMPARE(rs[4].heater, 'C');
        QVERIFY(!smartprep::parseRecord("26 20XIM0").ok);
        QString boot, app;
        smartprep::parseVersions("Boot=V1.00 Apr 07 1998:App=065 V1.04 Feb 17 2003", &boot, &app);
        QCOMPARE(boot, QString("V1.00 Apr 07 1998"));
        QCOMPARE(app, QString("065 V1.04 Feb 17 2003"));
        QCOMPARE(smartprep::frame('0', "STT"), QByteArray(";0STT;"));
    }

    // a degas programme outside the SmartPrep's range is never formed into a command, on any driver
    void degasRange() {
        DegasMethod m;
        QVERIFY(m.check());
        for (auto bad : {DegasStage{1200, 10, 60}, DegasStage{-50, 10, 60}, DegasStage{120, 0, 60}, DegasStage{120, 10, -1},
                         DegasStage{std::nan(""), 10, 60}}) {
            m.stages = {bad};
            QString e;
            QVERIFY(!m.check(&e));
            QVERIFY(!e.isEmpty());
        }
        m.stages.clear();
        QVERIFY(!m.check());
        m.stages = QVector<DegasStage>(6, DegasStage{});
        QVERIFY(!m.check());
        smartprep::SerialDegasser d("/nonexistent");
        d.setControl(true);
        Sample s;
        s.degas.stages = {DegasStage{1200, 10, 60}};
        QString e;
        QVERIFY(!d.start(1, s, &e));
        QVERIFY2(e.contains("400"), qPrintable(e));
    }

    void smartprepAllowlist() {
        for (const char* c : {"STT", "QRY", "GSN", "EXE"}) QVERIFY(smartprep::checkCommand(c, nullptr));
        for (const char* c : {"DEG0260 10 150 ", "TMP090", "VAL0O", "VAL0C", "CAN0", "SKP0", "CLR0"}) {
            QVERIFY(!smartprep::checkCommand(c, nullptr));        // monitoring only
            QVERIFY(smartprep::checkCommand(c, nullptr, true));   // control on
        }
        QVERIFY(!smartprep::checkCommand("XYZ", nullptr, true));
    }
};

QTEST_MAIN(TestDrivers)
#include "test_drivers.moc"
