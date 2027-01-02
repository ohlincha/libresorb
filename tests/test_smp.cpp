// The .SMP reader on a synthetic file built here (subset container, sample, degas, conditions, adsorptive, data).
#include "core/report.h"
#include "core/smp.h"

#include <QtEndian>
#include <QtTest>
#include <cstring>

using namespace sorb;

namespace {
struct W {
    QByteArray b;
    explicit W(int size = 0) : b(size, 0) {}
    void u8(int o, int v) { grow(o + 1); b[o] = char(v); }
    void u16(int o, int v) { grow(o + 2); qToLittleEndian(quint16(v), b.data() + o); }
    void u32(int o, quint32 v) { grow(o + 4); qToLittleEndian(v, b.data() + o); }
    void f64(int o, double v) {
        grow(o + 8);
        quint64 u;
        std::memcpy(&u, &v, 8);
        qToLittleEndian(u, b.data() + o);
    }
    void str(int o, const QByteArray& s) { grow(o + int(s.size()) + 1); b.replace(o, s.size(), s); }
    void tm(int o, int y, int mo, int d, int h, int mi, int s) {
        const int v[9] = {s, mi, h, d, mo - 1, y - 1900, 0, 0, 0};
        for (int i = 0; i < 9; ++i) u16(o + 2 * i, v[i]);
    }
    // a point record: flag, P, P/P0, Q, time, codes
    int rec(int o, double p, double x, double q, int t, const QVector<int>& codes) {
        u8(o, 0);
        f64(o + 1, p);
        f64(o + 9, x);
        f64(o + 17, q);
        u16(o + 25, t);
        u16(o + 27, int(codes.size()));
        for (int i = 0; i < codes.size(); ++i) u16(o + 29 + 2 * i, codes[i]);
        return o + 29 + 2 * int(codes.size());
    }
    void grow(int n) {
        if (b.size() < n) b.append(QByteArray(n - b.size(), 0));
    }
};

QByteArray container(const QMap<int, QByteArray>& subsets) {
    W f(0x20);
    f.str(0, "^vMIC##&&FS");
    f.b.replace(0x0c, 4, "0200");
    f.u32(0x10, 1733313600);
    f.u32(0x14, 1733313600);
    const int dirOff = 0x20, n = int(subsets.size());
    const int dirLen = 3 + 10 * n;
    f.u32(0x18, dirOff);
    f.u32(0x1c, dirLen);
    int off = dirOff + 18 + dirLen;
    W dir(dirLen);
    dir.u8(0, 2);
    dir.u16(1, n);
    int i = 0;
    QByteArray body;
    for (auto it = subsets.begin(); it != subsets.end(); ++it, ++i) {
        dir.u16(3 + 10 * i, it.key());
        dir.u32(5 + 10 * i, off);
        dir.u32(9 + 10 * i, quint32(it.value().size()));
        W h(18);
        h.str(0, "SUBSET" + QByteArray::number(it.key()));
        h.u16(12, it.key());
        h.u32(14, quint32(it.value().size()));
        body += h.b + it.value();
        off += 18 + int(it.value().size());
    }
    W dh(18);
    dh.str(0, "SUBSET101");
    dh.u16(12, 101);
    dh.u32(14, dirLen);
    return f.b + dh.b + dir.b + body;
}
}  // namespace

class TestSmp : public QObject {
    Q_OBJECT
private slots:
    void synthetic() {
        const double mass = 0.0950, cold = 23.9872, warm = 7.6804, C = 6.2e-5, T = 77.3, p0 = 760.0;
        const double vm = 30, c = 90;
        const QVector<double> xs{0.05, 0.10, 0.15, 0.20, 0.25, 0.30, 0.6, 0.98, 0.5, 0.2};
        auto model = [&](double x) { return vm * c * x / ((1 - x) * (1 + (c - 1) * x)) * (x > 0.4 ? 0.3 : 1) + (x > 0.4 ? 40 : 0); };

        W s301(0x2dc);
        s301.f64(1, mass);
        s301.str(0x0b, "reference-1");
        s301.str(0x3e, "Operator Name");
        s301.str(0x67, "Submitter Name");
        s301.f64(0x2d3, 1.0);
        s301.u8(0x2db, 1);

        W s725(0x37 + 2 * 13 + 92);
        s725.str(1, "Two stages");
        s725.u16(0x35, 2);
        s725.u8(0x37, 2);
        s725.f64(0x38, 90);
        s725.u16(0x40, 10);
        s725.u16(0x42, 60);
        s725.u8(0x44, 2);
        s725.f64(0x45, 150);
        s725.u16(0x4d, 5);
        s725.u16(0x4f, 180);

        W s302(0xbf);
        s302.str(1, "Synthetic conditions");
        s302.f64(0x2f, 5.0);
        s302.f64(0x37, 5.0);
        s302.f64(0x3f, 0.1);
        s302.u16(0x81, 5);
        s302.u16(0x83, 600);
        s302.str(0x8e, "N2");
        s302.u16(0x9f, int(xs.size()));
        s302.u16(0xa1, 100);
        int o = 0xbf;
        for (int i = 0; i < xs.size(); ++i)
            o = s302.rec(o, 0, xs[i], 0, 0, i < 6 ? QVector<int>{0x67, 0x69} : (i == 7 ? QVector<int>{0x64} : QVector<int>{0x6b}));
        s302.f64(o + 0x84 - 2, 0);   // make room
        s302.u16(o + 0x84, 120);
        s302.f64(o + 0x86, 760);
        s302.f64(o + 0x8e, T);
        s302.grow(o + 0xb0);

        W s320(0x60);
        s320.str(1, "Nitrogen");
        s320.str(0x2a, "N2");
        s320.f64(0x30, 1050);
        s320.f64(0x38, C);
        s320.f64(0x40, 0.0015468);
        s320.f64(0x50, 0.162);

        W s303(0x64);
        s303.str(4, "1579");
        s303.tm(0x1e, 2024, 12, 4, 14, 38, 2);
        s303.tm(0x30, 2024, 12, 4, 22, 10, 40);
        s303.u16(0x44, int(xs.size()));
        s303.u16(0x46, 100);
        o = 0x64;
        const double vabt = (cold - warm) / (1 - T / 298.0);
        for (int i = 0; i < xs.size(); ++i) {
            const double p = xs[i] * p0;
            const double q = model(xs[i]) * mass + p / 760.0 * (cold + p * vabt * C);
            o = s303.rec(o, p, xs[i], q, 10 * i, {});
        }
        s303.u8(o, 0);
        s303.u16(o + 1, 2);     // P0 list
        s303.u16(o + 3, 100);
        s303.f64(o + 9, 782.469);
        s303.u16(o + 17, 40);
        s303.f64(o + 19, 779.850);
        s303.u16(o + 27, 161);
        o += 40;
        s303.f64(o, cold);
        s303.f64(o + 8, warm);
        s303.str(o + 16, "\x01Sample Tube");

        W s705(5);
        int l = 5;
        // as in the instrument's files: struct tm, u16 length with the closing NUL, the text, the next entry at once
        int minute = 10;
        for (const QByteArray& t : {QByteArray("Start degas stage 1 of 1: ramp to 120."), QByteArray("Start degas cooldown."),
                                    QByteArray("Measured free space on port 2, Warm: 7.6804 cm3"), QByteArray("Skip analysis step.")}) {
            s705.tm(l, 2024, 12, 4, 11, minute++, 8);
            s705.u16(l + 18, int(t.size()) + 1);
            s705.str(l + 20, t);
            l += 20 + int(t.size()) + 1;
        }

        const QByteArray file = container({{301, s301.b}, {302, s302.b}, {303, s303.b}, {320, s320.b}, {705, s705.b}, {725, s725.b}});
        Sample smp;
        QString e;
        QVERIFY2(smp::parse(file, &smp, &e), qPrintable(e));
        QCOMPARE(smp.name, QString("reference-1"));
        QCOMPARE(smp.owner, QString("Operator Name"));
        QVERIFY(smp.comment.contains("Submitter Name"));
        QCOMPARE(smp.massBefore, mass);
        QCOMPARE(smp.degas.stages.size(), 2);
        QCOMPARE(smp.degas.stages[1].temp, 150.0);
        QCOMPARE(smp.degas.stages[1].rate, 5.0);
        QCOMPARE(smp.degas.stages[1].soak, 180.0);
        QCOMPARE(smp.method.name, QString("Synthetic conditions"));
        QCOMPARE(smp.method.table.size(), xs.size());
        QVERIFY(smp.method.table[8].desorption);
        QVERIFY(smp.method.table[0].roles.contains("BET"));
        QCOMPARE(smp.method.gas.bathK, T);
        QCOMPARE(smp.method.gas.csa, 0.162);
        QCOMPARE(smp.report.betLo, 0.05);
        QCOMPARE(smp.report.betHi, 0.30);
        QCOMPARE(smp.instrument, QString("TriStar 3000 S/N 1579"));
        QCOMPARE(smp.start, QDateTime(QDate(2024, 12, 4), QTime(14, 38, 2)));
        QCOMPARE(smp.coldFs, cold);
        QCOMPARE(smp.warmFs, warm);
        QCOMPARE(smp.p0Readings.size(), 2);
        QCOMPARE(smp.p0Readings[1].y(), 779.850);
        QCOMPARE(smp.points.size(), xs.size());
        for (int i = 0; i < xs.size(); ++i) {
            QVERIFY2(std::abs(smp.points[i].n - model(xs[i])) < 1e-9, qPrintable(QString::number(i)));
            QCOMPARE(smp.points[i].desorption, i > 7);
        }
        QCOMPARE(smp.log.size(), 4);
        QCOMPARE(smp.log[3].text, QString("Skip analysis step."));
        QCOMPARE(smp.port, 2);   // from the log, as a run here records it
        QCOMPARE(smp.degasStart.time().minute(), 10);
        QCOMPARE(smp.degasEnd.time().minute(), 11);
        QCOMPARE(smp.degasInstrument, QString("SmartPrep"));
        const Report r = computeReport(smp);
        QVERIFY(r.bet.ok);
        QVERIFY(std::abs(r.bet.vm - vm) < 1e-6);

        // a point whose pressure cannot be (0 mmHg) is left out, and the sample's log says so
        QByteArray cut = file;
        const double p4 = xs[3] * p0, zero = 0;
        const int at = int(cut.indexOf(QByteArray(reinterpret_cast<const char*>(&p4), 8)));
        QVERIFY(at > 0);
        cut.replace(at, 8, QByteArray(reinterpret_cast<const char*>(&zero), 8));
        Sample left;
        QVERIFY2(smp::parse(cut, &left, &e), qPrintable(e));
        QCOMPARE(int(left.points.size()), int(xs.size()) - 1);
        QVERIFY2(!left.log.isEmpty() && left.log.last().text.contains("point 4"), qPrintable(left.log.isEmpty() ? QString() : left.log.last().text));
    }

    void roomTemperature() {   // a bath at 298 K: no cold zone to correct for, not a division by zero
        const double n = smp::quantityAdsorbed(100, 5, 10, 10, 298.0, 1e-5, 0.5);
        QVERIFY(std::isfinite(n));
        QVERIFY(std::abs(n - (5 - 100 / 760.0 * 10) / 0.5) < 1e-9);
    }

    void rejectsOtherFiles() {
        Sample s;
        QString e;
        QVERIFY(!smp::parse("hello", &s, &e));
        QVERIFY(!e.isEmpty());
    }
};

QTEST_MAIN(TestSmp)
#include "test_smp.moc"
