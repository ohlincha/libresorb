// The calculations on synthetic isotherms with known answers.
#include "core/calc.h"
#include "core/report.h"

#include <QtTest>

using namespace sorb;
using namespace sorb::calc;

class TestCalc : public QObject {
    Q_OBJECT
private slots:
    void betExact() {
        const double vm = 50, c = 100;
        QVector<double> x{0.05, 0.10, 0.15, 0.20, 0.25, 0.30}, n;
        for (double xi : x) n << vm * c * xi / ((1 - xi) * (1 + (c - 1) * xi));
        const Bet b = bet(x, n);
        QVERIFY(b.ok);
        QVERIFY(std::abs(b.vm - vm) < 1e-9);
        QVERIFY(std::abs(b.c - c) < 1e-6);
        QVERIFY(std::abs(b.area - vm * areaPerCm3Stp()) < 1e-9);
        QVERIFY(std::abs(b.fit.r - 1.0) < 1e-12);
        // 1 cm³ STP of N2 covers 4.353 m² (0.162 nm², 6.023e23, 22414 cm³)
        QVERIFY(std::abs(areaPerCm3Stp() - 4.3535) < 1e-3);
    }

    void singlePoint() {
        const SinglePoint s = betSinglePoint({0.1, 0.2, 0.29}, {10, 12, 14});
        QCOMPARE(s.x, 0.29);
        QVERIFY(std::abs(s.area - 14 * 0.71 * areaPerCm3Stp()) < 1e-12);
    }

    void langmuirExact() {
        QVector<double> p{10, 50, 100, 200, 400}, n;
        for (double pi : p) n << 20 * 0.01 * pi / (1 + 0.01 * pi);
        const Langmuir l = langmuir(p, n);
        QVERIFY(l.ok);
        QVERIFY(std::abs(l.vm - 20) < 1e-9);
        QVERIFY(std::abs(l.b - 0.01) < 1e-12);
    }

    void tplotMicropores() {
        QVector<double> x, n;
        for (int k = 0; k < 12; ++k) {
            x << 0.1 + 0.02 * k;
            n << 0.05 / kN2Density + 10 * thickness(Curve::HarkinsJura, x.last());
        }
        const TPlot t = tplot(x, n, Curve::HarkinsJura, 3.5, 5.0, 300.0);
        QVERIFY(t.ok);
        QVERIFY(std::abs(t.microporeVolume - 0.05) < 1e-12);
        QVERIFY(std::abs(t.externalArea - 10 * 1e4 * kN2Density) < 1e-9);
        QVERIFY(std::abs(t.microporeArea - (300.0 - t.externalArea)) < 1e-9);
    }

    void thicknessCurves() {
        QVERIFY(std::abs(thickness(Curve::Halsey, 0.5) - 3.54 * std::pow(-5.0 / std::log(0.5), 0.333)) < 1e-12);
        const double t = thickness(Curve::BroekhoffDeBoer, 0.5);
        QVERIFY(std::abs(-16.11 / (t * t) + 0.1682 * std::exp(-0.1137 * t) - std::log10(0.5)) < 1e-12);
        QCOMPARE(curveFromName("Harkins-Jura"), Curve::HarkinsJura);
        QCOMPARE(curveFromName("halsey"), Curve::Halsey);
    }

    void bjhOnePoreSize() {
        // all pore volume empties in one step: one group carries it
        const QVector<double> x{0.99, 0.90, 0.80, 0.70, 0.60, 0.50, 0.40, 0.30, 0.20, 0.10};
        const QVector<double> n{300, 300, 300, 120, 115, 110, 105, 100, 95, 90};
        const Bjh r = bjh(x, n);
        QVERIFY(r.ok);
        QVERIFY(r.cumVolume > 0.2 && r.cumVolume < 0.5);
        double best = 0, bestD = 0;
        for (const BjhRow& row : r.rows)
            if (row.volume > best) best = row.volume, bestD = row.dAvg;
        QVERIFY2(bestD > 50 && bestD < 120, qPrintable(QString::number(bestD)));   // Kelvin + film at 0.8–0.7
    }

    void reportFromSample() {
        Sample s;
        s.name = "synthetic";
        s.massBefore = 0.1;
        const double vm = 20, c = 80;
        for (double x : {0.05, 0.10, 0.15, 0.20, 0.25, 0.30, 0.50, 0.995}) {
            Point p;
            p.x = x;
            p.p = x * 760;
            p.n = vm * c * x / ((1 - x) * (1 + (c - 1) * x));
            if (x > 0.9) p.n = 300;
            s.points << p;
        }
        const Report r = computeReport(s);
        QVERIFY(r.bet.ok);
        QCOMPARE(r.betIdx.size(), 6);
        QVERIFY(std::abs(r.bet.vm - vm) < 1e-9);
        QVERIFY(r.tpv.ok);
        QVERIFY(std::abs(r.tpv.volume - 300 * kN2Density) < 1e-12);
        s.report.betHi = 0.2;
        QCOMPARE(computeReport(s).betIdx.size(), 4);
        QVERIFY(reportCsv(s, r).contains("BET surface area"));
    }
};

QTEST_MAIN(TestCalc)
#include "test_calc.moc"
