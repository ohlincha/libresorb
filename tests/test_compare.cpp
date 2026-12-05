// Calculations across samples: f-ratio and the isosteric heat (Langmuir isotherms with a known heat).
#include "core/compare.h"

#include <QtTest>

using namespace sorb::calc;

class TestCompare : public QObject {
    Q_OBJECT
private slots:
    void fRatioOfScaledIsotherm() {
        // a sample adsorbing 1.5 times the reference at every P/P0: the ratio is 1.5; points outside the reference dropped
        QVector<double> rx, rn, x, n;
        for (int i = 1; i <= 20; ++i) rx << 0.04 * i, rn << 10 + 30 * 0.04 * i;
        for (int i = 0; i <= 30; ++i) {
            const double xi = 0.01 + 0.03 * i;
            x << xi, n << 1.5 * (10 + 30 * xi);
        }
        const FRatio f = fRatio(x, n, rx, rn);
        QVERIFY(f.ok);
        for (int i = 0; i < f.x.size(); ++i) {
            QVERIFY(f.x[i] >= 0.04 && f.x[i] <= 0.8);
            QVERIFY(std::abs(f.ratio[i] - 1.5) < 1e-9);
        }
    }

    void isostericHeatLangmuir() {
        // n = nm b P / (1 + b P), b = b0 exp(Q / RT): the isosteric heat is Q at every loading
        const double nm = 50, b0 = 1e-6, q = 25.0, R = 8.314462618e-3;
        QVector<double> temps{273.15, 288.15, 298.15};
        QVector<QVector<double>> p, n;
        for (double t : temps) {
            const double b = b0 * std::exp(q / (R * t));
            QVector<double> pp, nn;
            for (int i = 0; i < 60; ++i) {
                const double pi = 1.0 * std::pow(10.0, 3.0 * i / 59.0);   // 1–1000 mmHg
                pp << pi, nn << nm * b * pi / (1 + b * pi);
            }
            p << pp, n << nn;
        }
        const IsostericHeat h = isostericHeat(temps, p, n);
        QVERIFY2(h.ok, qPrintable(h.error));
        for (int i = 0; i < h.q.size(); ++i) QVERIFY2(std::abs(h.q[i] - q) < 0.3, qPrintable(QString::number(h.q[i])));
        QVERIFY(!isostericHeat({77.3, 77.4}, {p[0], p[1]}, {n[0], n[1]}).ok);   // same temperature
        QVERIFY(!isostericHeat({273.15}, {p[0]}, {n[0]}).ok);
    }
};

QTEST_MAIN(TestCompare)
#include "test_compare.moc"
