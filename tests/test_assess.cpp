// Reading isotherms: IUPAC type, BET consistency (ISO 9277), forced closure, KJS, on synthetic isotherms.
#include "core/assess.h"
#include "core/calc.h"
#include "core/report.h"

#include <QtTest>

using namespace sorb;
using namespace sorb::calc;

namespace {
QVector<double> grid(double lo, double hi, int n) {
    QVector<double> x;
    for (int i = 0; i < n; ++i) x << lo + (hi - lo) * i / (n - 1);
    return x;
}
double sig(double z) { return 1.0 / (1.0 + std::exp(-z)); }
}  // namespace

class TestAssess : public QObject {
    Q_OBJECT
private slots:
    void typeII() {   // the BET equation itself: no plateau, no knee problems, the criteria met
        QVector<double> x = grid(0.01, 0.99, 50), n;
        for (double v : x) n << 5.0 * 100 * v / ((1 - v) * (1 - v + 100 * v));
        const Closure cl = closure(x, n, {}, {});
        const Classification k = classify(x, n, {}, {}, cl, 100);
        QCOMPARE(k.type, QString("II"));
        QVERIFY(k.hysteresis.isEmpty());
        QVERIFY(k.notSuited.contains("BJH"));
        QVector<int> use;
        for (int i = 0; i < x.size(); ++i)
            if (x[i] >= 0.05 && x[i] <= 0.3) use << i;
        const BetCheck b = betConsistency(x, n, use);
        QVERIFY(b.current.ok());
        QVERIFY(b.best >= 0);
        QVERIFY(std::abs(b.valid[b.best].c - 100) < 1e-6);
    }

    void typeI() {   // Langmuir with a strong affinity: narrow micropores
        QVector<double> x = grid(0.001, 0.99, 60), n;
        for (double v : x) n << 10.0 * 500 * v / (1 + 500 * v);
        const Classification k = classify(x, n, {}, {}, closure(x, n, {}, {}), NAN);
        QCOMPARE(k.type, QString("Ia"));
        QVERIFY(k.notSuited.contains("BJH"));
        QVERIFY(k.suited.contains("Dubinin"));
    }

    void typeIVForcedClosure() {   // mesopores with cavitation: desorption drops at P/P0 0.45
        QVector<double> x = grid(0.01, 0.99, 70), n;
        auto base = [](double v) { return 5.0 * 100 * v / (1 + 100 * v) + 2 * v; };
        for (double v : x) n << base(v) + 20 * sig((v - 0.7) / 0.02);
        QVector<double> dx, dn;
        for (double v = 0.98; v > 0.2; v -= 0.01) {
            dx << v;
            dn << std::max(base(v) + 20 * sig((v - 0.45) / 0.004), base(v) + 20 * sig((v - 0.7) / 0.02));
        }
        const Closure cl = closure(x, n, dx, dn, "N2", 77.3);
        QVERIFY(cl.hysteresis);
        QVERIFY(cl.forced);
        QVERIFY(std::abs(cl.closeX - 0.44) < 0.03);
        const Classification k = classify(x, n, dx, dn, cl, 100);
        QCOMPARE(k.type, QString("IVa"));
        QCOMPARE(k.hysteresis, QString("H2a"));
    }

    void sbaWithTopRise() {   // SBA-15-like: H1 step at 0.72, plateau, then condensation between particles at 0.99
        auto ads = [](double v) { return 100 * 100 * v / (1 + 100 * v) + 200 * v + 250 * sig((v - 0.72) / 0.012) + 60 * sig((v - 0.985) / 0.004); };
        QVector<double> x = grid(0.02, 0.99, 60), n, dx, dn;
        for (double v : x) n << ads(v);
        for (double v = 0.985; v > 0.05; v -= 0.02) {
            dx << v;
            dn << std::max(ads(v), ads(v) - 250 * sig((v - 0.72) / 0.012) + 250 * sig((v - 0.66) / 0.01));
        }
        const Closure cl = closure(x, n, dx, dn, "N2", 77.3);
        const Classification k = classify(x, n, dx, dn, cl, 100);
        QCOMPARE(k.type, QString("IVa"));
        QCOMPARE(k.hysteresis, QString("H1"));
    }

    void mcmStep() {   // MCM-41-like: reversible step near 0.3, then a textural rise at high pressure
        QVector<double> x = grid(0.02, 0.99, 60), n;
        for (double v : x) n << 80 * 100 * v / (1 + 100 * v) + 60 * v + 80 * sig((v - 0.32) / 0.03) + 80 * std::pow(v, 12);
        const Classification k = classify(x, n, x, n, closure(x, n, x, n), 60);
        QCOMPARE(k.type, QString("IVb"));
    }

    void noisyTypeII() {   // a low-area BET curve with 1 % scatter stays Type II
        QVector<double> x = grid(0.05, 0.99, 45), n;
        int i = 0;
        for (double v : x) n << 0.35 * 50 * v / ((1 - v) * (1 - v + 50 * v)) * (1 + 0.01 * ((i++ * 7919) % 5 - 2) / 2.0);
        QCOMPARE(classify(x, n, {}, {}, closure(x, n, {}, {}), 50).type, QString("II"));
    }

    void tubeAreaAdvice() {   // too little surface in the tube: the assessment says so and gives a mass
        Sample s;
        s.massBefore = 0.1;
        for (double v : grid(0.02, 0.99, 40)) {
            Point p;
            p.x = v;
            p.p = v * 760;
            p.n = 0.35 * 60 * v / ((1 - v) * (1 - v + 60 * v));   // about 1.5 m²/g
            s.points << p;
        }
        const Report r = computeReport(s);
        bool found = false;
        for (const Report::Advice& a : r.assessment)
            if (a.warn && a.text.contains("of sample surface in the tube")) found = true;
        QVERIFY(found);
    }

    void kjs() {   // the KJS thickness curve and radius offset
        QVERIFY(std::abs(thickness(Curve::Kjs, 0.5) - std::pow(60.65 / (0.03071 + std::log10(2.0)), 0.3968)) < 1e-12);
        QCOMPARE(curveFromName("kjs"), Curve::Kjs);
        // a cylinder-pore adsorption step at P/P0 0.6: KJS puts the pore 0.6 nm wider than BJH (Harkins–Jura form)
        QVector<double> x = grid(0.05, 0.95, 40), n;
        for (double v : x) n << 50 * v + 100 * sig((v - 0.6) / 0.005);
        const Bjh plain = bjh(x, n, Branch::Adsorption, Curve::Kjs, 10, 3000);
        const Bjh shifted = bjh(x, n, Branch::Adsorption, Curve::Kjs, 10, 3000, kN2AdsorbateFactor, 0, kN2Density, kKjsOffset);
        QVERIFY(plain.ok && shifted.ok);
        auto peak = [](const Bjh& b) {
            int k = 0;
            for (int i = 1; i < b.rows.size(); ++i)
                if (b.rows[i].volume > b.rows[k].volume) k = i;
            return b.rows[k].dAvg;
        };
        QVERIFY(std::abs(peak(shifted) - peak(plain) - 6.0) < 1.5);
    }
};

QTEST_GUILESS_MAIN(TestAssess)
#include "test_assess.moc"
