// NLDFT inversion: NNLS against a known solution, and the self-test of tools/nldft/invert.py (a known two-peak
// distribution through the kernel, 0.5 % noise, recovered by the inversion with GCV).
#include "core/nldft.h"

#include <QRandomGenerator>
#include <QtTest>

using namespace sorb::nldft;

class TestNldft : public QObject {
    Q_OBJECT
private slots:
    void nnlsSmall() {
        // A = [[1,0],[0,1],[1,1]], b = [1,-1,0]: unconstrained (2/3·... ) has x2 < 0; NNLS gives x = (0.5, 0)
        const QVector<double> ata{2, 1, 1, 2}, atb{1, -1};
        const QVector<double> x = nnls(ata, atb, 2);
        QVERIFY(std::abs(x[0] - 0.5) < 1e-12);
        QCOMPARE(x[1], 0.0);
    }

    void kernelsLoad() {
        for (const QString& id : kernelIds()) {
            const Kernel* k = builtinKernel(id);
            QVERIFY2(k, qPrintable(id));
            QVERIFY(k->x.size() > 100 && k->w.size() > 50);
            QCOMPARE(k->cylinder, id.startsWith("silica"));
            QCOMPARE(k->adsorptionBranch, id.endsWith("-ads"));
        }
    }

    void selftest_data() {
        QTest::addColumn<QString>("id");
        QTest::newRow("carbon slit") << "carbon-slit-eq";
        QTest::newRow("silica cylinder") << "silica-cyl-eq";
    }
    void selftest() {
        QFETCH(QString, id);
        const Kernel* k = builtinKernel(id);
        QVERIFY(k);
        struct Peak { double mode, sd, v; };
        const QVector<Peak> peaks = k->cylinder ? QVector<Peak>{{3.0, 0.06, 0.30}, {8.0, 0.08, 0.40}}
                                                : QVector<Peak>{{0.8, 0.07, 0.25}, {6.0, 0.10, 0.30}};
        const int nw = k->w.size();
        QVector<double> f(nw, 0.0), D(nw, 0.0);
        for (int j = 0; j < nw; ++j) {
            for (const Peak& p : peaks) {
                const double z = (std::log10(k->w[j]) - std::log10(p.mode)) / p.sd;
                f[j] += p.v / (p.sd * std::sqrt(2 * M_PI)) * std::exp(-0.5 * z * z);
            }
            if (j + 1 < nw) {
                const double h = std::log10(k->w[j + 1]) - std::log10(k->w[j]);
                D[j] += h / 2;
                D[j + 1] += h / 2;
            }
        }
        double vTrue = 0;
        for (int j = 0; j < nw; ++j) vTrue += f[j] * D[j];
        // the isotherm at pressures between the kernel nodes, 0.5 % noise
        QVector<double> x, n;
        for (int i = 0; i < 35; ++i) x << 2e-6 * std::pow(0.09 / 2e-6, i / 34.0);
        for (double v = 0.105; v < 0.99; v += 0.025) x << v;
        QRandomGenerator rng(1);
        for (double xi : x) {
            const int i = int(std::upper_bound(k->x.begin(), k->x.end(), xi) - k->x.begin());
            const double t = (std::log(xi) - std::log(k->x[i - 1])) / (std::log(k->x[i]) - std::log(k->x[i - 1]));
            double sum = 0;
            for (int j = 0; j < nw; ++j)
                sum += (k->k[i - 1][j] + t * (k->k[i][j] - k->k[i - 1][j])) * k->g * f[j] * D[j] / (k->w[j] * 1e-3);
            const double u1 = std::max(1e-12, rng.generateDouble()), u2 = rng.generateDouble();
            n << sum * (1 + 0.005 * std::sqrt(-2 * std::log(u1)) * std::cos(2 * M_PI * u2));
        }
        const Result r = invert(*k, x, n);
        QVERIFY2(r.ok, qPrintable(r.error));
        qInfo("%s: lambda %.3g, V %.4f (true %.4f), micro %.4f, meso %.4f, area %.1f m2/g, mode %.2f nm", qPrintable(id), r.lambda,
              r.volume, vTrue, r.microVolume, r.mesoVolume, r.area, r.modeNm);
        QVERIFY2(std::abs(r.volume - vTrue) / vTrue < 0.02, qPrintable(QStringLiteral("V %1 against %2").arg(r.volume).arg(vTrue)));
        QVERIFY(r.lambda > 1e-3 && r.lambda < 5);   // GCV picks a moderate smoothing, as in the Python self-test
        // both peaks recovered within one kernel step or so
        for (const Peak& p : peaks) {
            double best = -1, at = 0;
            for (int j = 0; j < nw; ++j)
                if (std::abs(std::log10(r.w[j]) - std::log10(p.mode)) < 3 * p.sd && r.f[j] > best) {
                    best = r.f[j];
                    at = r.w[j];
                }
            QVERIFY2(std::abs(std::log10(at / p.mode)) < 0.06, qPrintable(QStringLiteral("peak %1 found at %2").arg(p.mode).arg(at)));
        }
    }
};

QTEST_GUILESS_MAIN(TestNldft)
#include "test_nldft.moc"
