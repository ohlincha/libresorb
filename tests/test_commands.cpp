// Shadow mode: the control commands LibreSorb builds (and logs, never sends), their decoding from a recorded byte
// stream and the field comparison. Synthetic data only.
#include "core/commands.h"
#include "core/smartprep.h"
#include "core/tristar.h"

#include <QtTest>

using namespace sorb;

class TestCommands : public QObject {
    Q_OBJECT
private slots:
    void scriptSequence() {
        AnalysisMethod m = AnalysisMethod::fullIsotherm();
        m.freeSpace = "measured";
        m.p0Mode = "intervals";
        m.leakTest = true;
        const QVector<cmd::Record> r = cmd::buildScript(m, 0.1, 2);
        QStringList ops;
        for (const cmd::Record& x : r) ops << QString::number(x.op, 16);
        QCOMPARE(ops.join(' '), QStringLiteral("a 8 b c d 11 18 1c 11 19 9 f 1a 9 11 1e 20 9 7ff4 8 22"));
        QCOMPARE(r[1].data, QByteArray::fromHex("000300"));        // port 2 in analysis
        QCOMPARE(quint8(r[5].data[0]), quint8(0x02 | 0x08 | 0x10));   // port 2, P0 tube, manifold
        const QByteArray msg = cmd::conditionsMessage(m, 0.1, 2);
        QCOMPARE(quint8(msg[0]), quint8(cmd::kConditions));
        QCOMPARE(cmd::parseScript(msg).size(), r.size());
        // entered free space and entered P0: no helium, no P0 tube
        m.freeSpace = "entered";
        m.p0Mode = "entered";
        m.leakTest = false;
        ops.clear();
        for (const cmd::Record& x : cmd::buildScript(m, 0.1, 1)) ops << QString::number(x.op, 16);
        QCOMPARE(ops.join(' '), QStringLiteral("a 8 b c d 11 f 20 9 7ff4 8 22"));
    }

    void compareFindsChanges() {
        AnalysisMethod m = AnalysisMethod::betSixPoint();
        const QByteArray a = cmd::conditionsMessage(m, 0.05, 1);
        const cmd::ScriptCompare same = cmd::compareScripts(a, a);
        QVERIFY(same.sameSequence);
        QCOMPARE(same.differences(), 0);
        m.equilS = 10;
        const cmd::ScriptCompare c = cmd::compareScripts(cmd::conditionsMessage(m, 0.05, 1), a);
        QCOMPARE(c.differences(), 1);
        bool found = false;
        for (const cmd::FieldDiff& f : c.fields)
            if (f.kind == cmd::FieldDiff::Different) found = f.name.startsWith("equilibration interval") && f.ours == "10" && f.theirs == "5";
        QVERIFY(found);
    }

    void tableCap() {   // the 0x20 record holds 1000 points: a longer table is refused, not cut
        AnalysisMethod m = AnalysisMethod::betSixPoint();
        m.table.clear();
        for (int i = 0; i < 1001; ++i) m.table << TablePoint{0.001 + 0.0009 * i, false, {}, 0};
        QVERIFY(m.check().isEmpty());
        const QString bad = cmd::checkStart({cmd::PortRun{1, m, 0.1}});
        QVERIFY2(bad.contains("1000"), qPrintable(bad));
        m.table.removeLast();
        QVERIFY(cmd::checkStart({cmd::PortRun{1, m, 0.1}}).isEmpty());
    }

    void portMessages() {
        QCOMPARE(cmd::portMessage(cmd::kSkip, 1), QByteArray::fromHex("1f0100"));
        QCOMPARE(cmd::portMessage(cmd::kCancel, 3), QByteArray::fromHex("220400"));   // a bit mask: port 3 = 04
        QCOMPARE(cmd::portMessage(cmd::kSuspend, 2), QByteArray::fromHex("200200"));
        QCOMPARE(cmd::startMessage(), QByteArray::fromHex("10"));
    }

    void decodeLongMessage() {   // a 0x0F message over 1024 bytes in parts, compressed frames, a resend, acks
        const QByteArray msg = cmd::conditionsMessage(AnalysisMethod::fullIsotherm(), 0.1, 1);
        const QByteArray body = msg.mid(1);
        QVector<QByteArray> parts;
        QByteArray first(1, char(cmd::kConditions));
        QByteArray len(4, 0);
        qToLittleEndian(quint32(body.size()), len.data());
        parts << first + len + body.left(1024);
        for (int i = 1024; i < body.size(); i += 1024) parts << body.mid(i, 1024);
        QVector<QPair<double, QByteArray>> stream;
        int ns = 0;
        stream << qMakePair(0.0, tristar::frame(0x03E0));
        for (const QByteArray& p : parts) {
            QByteArray payload = p;
            bool z = false;
            if (p.size() > 128) {
                payload = QByteArray(1, char(1)) + tristar::compress(p);
                z = true;
            }
            const QByteArray f = tristar::frame(tristar::word(1, ns, 0, z), payload);
            stream << qMakePair(1.0, f.left(7)) << qMakePair(1.0, f.mid(7));
            if (ns == 0) stream << qMakePair(1.5, f);   // sent again
            stream << qMakePair(1.6, tristar::frame(tristar::word(0, ns, 3)));
            ++ns;
        }
        stream << qMakePair(2.0, tristar::frame(tristar::word(1, ns, 0), cmd::startMessage()));
        const QVector<cmd::Message> out = cmd::decodeTristar(stream);
        QCOMPARE(out.size(), 2);
        QCOMPARE(out[0].data, msg);
        QCOMPARE(out[1].data, cmd::startMessage());
    }

    void degas() {
        DegasMethod m;
        m.stages = {DegasStage{60, 10, 150}, DegasStage{120, 5, 45}};
        const QByteArray c = cmd::degasCommand(1, m);
        QCOMPARE(c, QByteArray("DEG0260 10 150 120 5 45 "));
        QCOMPARE(smartprep::frame('0', c), QByteArray(";0DEG0260 10 150 120 5 45 ;"));
        int st = 0;
        DegasMethod back;
        QVERIFY(cmd::parseDegas(c, &st, &back));
        QCOMPARE(st, 1);
        QCOMPARE(back.stages.size(), 2);
        QCOMPARE(back.stages[1].soak, 45.0);
        QVERIFY(!cmd::parseDegas("DEG0160 1x 150 ", &st, &back));   // a field that is not a number
        QCOMPARE(cmd::stationCommand("SKP", 6), QByteArray("SKP5"));
        const QVector<cmd::Command> cs = cmd::decodeSmartprep({{0.0, ";0STT;;0DEG0"}, {1.0, "160 10 150 ;;0CAN0;"}});
        QCOMPARE(cs.size(), 3);
        QCOMPARE(cs[1].text, QByteArray("DEG0160 10 150 "));
        QCOMPARE(cs[2].text, QByteArray("CAN0"));
    }
};

QTEST_GUILESS_MAIN(TestCommands)
#include "test_commands.moc"
