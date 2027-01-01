// The calculations on synthetic isotherms with known answers.
#include "core/calc.h"
#include "core/report.h"

#include <QtTest>

using namespace sorb;
using namespace sorb::calc;

class TestCalc : public QObject {
    Q_OBJECT
private slots:
    void csvQuotesName() {   // a sample name with a comma stays one field
        Sample s;
        s.name = "silica, batch 2";
        QVERIFY(reportCsv(s, computeReport(s)).contains("sample,\"silica, batch 2\",\n"));
    }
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

    // the same synthetic micropore isotherm in the Python reference engine (engine/sorbcalc.py) gives these values
    void micropores() {
        const QVector<double> x{0.01, 0.03, 0.05, 0.075, 0.1, 0.15, 0.2, 0.25, 0.3, 0.35, 0.4, 0.45, 0.5};
        const QVector<double> n{65.323773, 67.884999, 69.641811, 71.444929, 73.023745, 75.820285, 78.340677,
                                80.695079, 82.936906, 85.096556, 87.193156, 89.239602, 91.245048};
        auto near = [](double a, double b) { return std::abs(a - b) <= 1e-9 * std::max(1.0, std::abs(b)); };
        const calc::Dubinin dr = calc::dubinin(x.mid(0, 5), n.mid(0, 5));
        QVERIFY(dr.ok);
        QVERIFY(near(dr.fit.slope, -0.015293914970953806));
        QVERIFY(near(dr.fit.intercept, 1.8728662384236376));
        QVERIFY(near(dr.energy, 23.899240611352642));
        QVERIFY(near(dr.area, 324.84392442288424));
        QVERIFY(near(dr.volumeErr, 0.0014569552115259903));
        const calc::Dubinin da = calc::dubinin(x.mid(0, 5), n.mid(0, 5), true, 1.0);
        QVERIFY(near(da.energy, 41.06287909024444));
        QVERIFY(near(da.area, 370.58403696906805));
        QVERIFY(near(da.meanWidthNm, 1.3488182206227266));
        QVERIFY(near(da.modeWidthNm, 1.0943308085550774));
        QVERIFY(near(da.maxDvdD, 0.12040158296539279));
        QVERIFY(near(da.widthNm[2], 2.2746982331352945));
        QVERIFY(near(da.dVdD[2], 0.021091862327668794));
        const calc::Dubinin opt = calc::dubinin(x.mid(0, 5), n.mid(0, 5), true, 2.0, true);
        QCOMPARE(opt.exponent, 2.683);
        QVERIFY(std::abs(calc::gammaPoly(4.0 / 3) - std::tgamma(4.0 / 3)) < 3e-7);
        const calc::Mp mp = calc::mpMethod(x, n);
        QCOMPARE(int(mp.rows.size()), 19);
        QVERIFY(near(mp.cumArea, 309.10268967212716));
        QVERIFY(near(mp.cumVolume, 0.09250258836568512));
        QVERIFY(near(mp.rows[3].radius, 3.322608007886142));
        const calc::Mp mph = calc::mpMethod(x, n, calc::Curve::Halsey);
        QVERIFY(near(mph.cumArea, 174.65798189435253));
        QVERIFY(near(mph.cumVolume, 0.06766608153775869));
        const calc::AlphaS as = calc::alphaS(x, n);
        QCOMPARE(as.used, (QVector<int>{3, 4, 5, 6, 7, 8, 9, 10}));
        QVERIFY(near(as.externalArea, 110.86402158595064));
        QVERIFY(near(as.microporeVolume, 0.07239065811343513));
        // Akima through a straight line is the line
        QVERIFY(near(calc::akima({0, 1, 2, 3, 4}, {1, 3, 5, 7, 9}, {2.5})[0], 6.0));
    }

    // the published forms, worked by hand (calc check 2027-01-01)
    void publishedFormulas() {
        auto close = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };
        // t in Å: Harkins–Jura [13.99/(0.034 − log x)]^½; Halsey 3.54 (−5/ln x)^⅓; carbon black STSA 0.88x² + 6.45x + 2.98;
        // KJS 0.1 [60.65/(0.03071 − log x)]^0.3968 nm (Jaroniec, Kruk, Jaroniec, Sayari, Adsorption 5, 39, 1999);
        // Broekhoff–de Boer log x = −16.11/t² + 0.1682 exp(−0.1137 t)
        QVERIFY(close(thickness(Curve::HarkinsJura, 0.2), 4.36884, 1e-4));
        QVERIFY(close(thickness(Curve::Halsey, 0.5), 6.83542, 1e-4));
        QVERIFY(close(thickness(Curve::Stsa, 0.2), 4.3052, 1e-9));
        QVERIFY(close(thickness(Curve::Kjs, 0.5), 7.89905, 1e-4));
        QVERIFY(close(thickness(Curve::BroekhoffDeBoer, 0.5), 6.49949, 1e-4));
        // KJS Kelvin term 2γV_L/RT with γ = 8.88 mN/m, V_L = 34.68 cm³/mol (same paper), T = 77 K
        QVERIFY(close(kjsKelvinFactor(77.0), 9.62102, 1e-4));
        // liquid-density conversion M/(22414 ρ) for N2 (ρ = 0.808 g/cm³) and the t-plot area factor 15.47 per unit slope
        QVERIFY(close(28.0134 / (kMolarVolume * 0.808), kN2Density, 1e-6));
        QVector<double> tx, tn;
        for (double x = 0.2; x < 0.5; x += 0.05) tx << x, tn << 7.0 + thickness(Curve::HarkinsJura, x);
        QVERIFY(close(tplot(tx, tn).externalArea, 15.468, 1e-9));
    }

    void bjhRecoversCylinders() {
        // desorption from cylinders of one diameter D (total liquid volume 0.5 cm³/g): filled above the P/P0 at which
        // D/2 = A/(−ln x) + t(x) (Kelvin, hemispherical meniscus, plus the Halsey film), below it only the film,
        // V (1 − ((D/2 − t)/(D/2))²); a tiny rise along the branch so that no point is dropped
        for (double dp : {30.0, 40.0, 60.0, 100.0}) {
            double lo = 1e-6, hi = 0.999999;
            for (int k = 0; k < 200; ++k) {
                const double m = 0.5 * (lo + hi);
                (kelvinRadius(m) + thickness(Curve::Halsey, m) < dp / 2 ? lo : hi) = m;
            }
            const double xe = 0.5 * (lo + hi);
            QVector<double> x, n;
            for (int i = 90; i >= 0; --i) {
                const double xi = 0.05 + 0.01 * i, t = thickness(Curve::Halsey, xi), r = dp / 2;
                const double v = xi >= xe ? 0.5 : 0.5 * (1 - (r - t) * (r - t) / (r * r));
                x << xi, n << v / kN2Density + 1e-3 * i;
            }
            // corrected (the last step's film from the thickness curve): right at every size; as the TriStar: from 6 nm up,
            // below wider and with too much volume (3 nm: 3.12 nm, 0.556 cm³/g)
            for (bool corrected : {true, false}) {
                const Bjh b = bjh(x, n, Branch::Desorption, Curve::Halsey, 17.0, 3000.0, kN2AdsorbateFactor, 0.0, kN2Density, 0.0, corrected);
                QVERIFY(b.ok);
                BjhRow best{};
                for (const BjhRow& row : b.rows)
                    if (row.volume > best.volume) best = row;
                QVERIFY(best.dLow <= best.dAvg && best.dAvg <= best.dHigh);
                if (corrected || dp >= 60) {
                    QVERIFY2(std::abs(best.dAvg - dp) < 0.03 * dp, qPrintable(QString("%1: %2").arg(dp).arg(best.dAvg)));
                    QVERIFY2(std::abs(b.cumVolume - 0.5) < 0.03 * 0.5, qPrintable(QString("%1: %2").arg(dp).arg(b.cumVolume)));
                } else if (dp == 30) {
                    QVERIFY2(best.dAvg > 31 && b.cumVolume > 0.54, qPrintable(QString("%1 %2").arg(best.dAvg).arg(b.cumVolume)));
                }
            }
        }
    }

    void astakhovRecoversItsIsotherm() {
        // W = W0 exp(−(A/E)^n), A = RT ln(1/x): W0 = 0.3 cm³/g, E = βE0 = 20 kJ/mol, n = 2 are recovered, and the Medek
        // widths follow from the distribution dV/dD = ½ W0 q k^n r^−(q+1) exp(−k^n r^−q), r = D/2, q = 3n, k = K/E
        const double w0 = 0.3, e = 20.0, T = 77.3, beta = 0.33;
        QVector<double> x, n;
        for (double xi : {1e-5, 1e-4, 1e-3, 3e-3, 0.01, 0.03, 0.05, 0.1}) {
            const double a = kGasConstantKJ * T * std::log(1 / xi);
            x << xi, n << w0 * std::exp(-(a / e) * (a / e)) / kN2Density;
        }
        const Dubinin d = dubinin(x, n, true, 2.0, false, beta, T);
        QVERIFY(d.ok);
        QVERIFY(std::abs(d.volume - w0) < 1e-3 * w0);
        QVERIFY2(std::abs(d.energy * beta - e) < 0.01 * e, qPrintable(QString::number(d.energy * beta)));   // 2.303 rounds ln 10
        const double q = 6, k = kMedekK / (beta * d.energy);
        auto dist = [&](double dnm) { const double r = dnm / 2; return 0.5 * d.volume * q * std::pow(k, 2) * std::pow(r, -(q + 1)) * std::exp(-std::pow(k, 2) * std::pow(r, -q)); };
        double top = 0, at = 0;
        for (double dnm = 0.3; dnm < 5; dnm += 1e-4)
            if (dist(dnm) > top) top = dist(dnm), at = dnm;
        QVERIFY(std::abs(at - d.modeWidthNm) < 2e-4);
        QVERIFY(std::abs(top - d.maxDvdD) < 1e-6 * top);
        QVERIFY(std::abs(d.meanWidthNm - 4000 * d.volume / d.area) < 1e-9);   // the mean width is 4V/S of the distribution
    }

    static Sample isotherm(const QVector<double>& x, const QVector<double>& n) {
        Sample s;
        s.massBefore = 0.2;
        for (int i = 0; i < x.size(); ++i) {
            Point p;
            p.x = x[i];
            p.p = x[i] * 760;
            p.n = n[i];
            s.points << p;
        }
        return s;
    }
    void bjhBothInTheReport() {   // 3 nm cylinders: both BJH results in JSON, text and CSV; the line for pores below 10 nm
        double lo = 1e-6, hi = 0.999999;
        for (int k = 0; k < 200; ++k) {
            const double m = 0.5 * (lo + hi);
            (kelvinRadius(m) + thickness(Curve::Halsey, m) < 15 ? lo : hi) = m;
        }
        const double xe = 0.5 * (lo + hi);
        Sample s;
        s.massBefore = 0.2;
        for (int i = 5; i <= 95; ++i) {   // adsorption (the same curve: no hysteresis), then desorption
            Point p;
            p.x = 0.01 * i, p.p = p.x * 760;
            const double t = thickness(Curve::Halsey, p.x);
            p.n = (p.x >= xe ? 0.5 : 0.5 * (1 - (15 - t) * (15 - t) / 225)) / kN2Density + 1e-3 * i;
            s.points << p;
        }
        for (int i = 95; i >= 5; --i) {
            Point p = s.points[i - 5];
            p.desorption = true;
            s.points << p;
        }
        const Report r = computeReport(s);
        QVERIFY(r.bjh.ok && r.bjhCorrected.ok);
        QVERIFY2(r.bjh.cumVolume > 1.05 * r.bjhCorrected.cumVolume, qPrintable(QString("%1 %2").arg(r.bjh.cumVolume).arg(r.bjhCorrected.cumVolume)));
        const QJsonObject j = reportJson(s, r);
        QVERIFY(j["bjh"].toObject()["as"].toString().contains("TriStar") && j["bjh_corrected"].toObject()["volume_cm3_g"].toDouble() > 0);
        QVERIFY(j["bjh"].toObject()["small_pores"].toString().contains("20–30 %"));
        const QByteArray csv = reportCsv(s, r);
        QVERIFY(csv.contains("pore volume (corrected),") && csv.contains("BJH desorption corrected pore diameter range"));
        s.report.bjhCurve = "kjs";
        QVERIFY(bjhSmallPores(s, r.bjh).isEmpty());
        // krypton with the TriStar's 0.210 nm²: the BET area also with ISO 9277's 0.202
        Sample k = isotherm({0.05, 0.1, 0.15, 0.2, 0.25, 0.3}, {1.0, 1.2, 1.35, 1.5, 1.65, 1.8});
        k.method.gas.formula = "Kr", k.method.gas.name = "Krypton", k.method.gas.csa = 0.210;
        const Report kr = computeReport(k);
        QVERIFY(kr.bet.valid && std::abs(kr.betAreaIsoKr - kr.bet.area * 0.202 / 0.210) < 1e-9);
        k.method.gas.csa = 0.202;
        QVERIFY(std::isnan(computeReport(k).betAreaIsoKr));
    }
    static bool warns(const Report& r, const QString& text) {
        for (const Report::Advice& a : r.assessment)
            if (a.warn && a.text.contains(text)) return true;
        return false;
    }

    void betNotValidIsSaid() {
        const QVector<double> x{0.05, 0.10, 0.15, 0.20, 0.25, 0.30};
        const Sample s = isotherm(x, {100, 101, 101.5, 101.8, 102, 102.1});
        const Report r = computeReport(s);
        QVERIFY(r.bet.c < 0 && !r.bet.valid);
        QVERIFY(r.betFault().contains("not valid"));
        QVERIFY(warns(r, "BET area not valid"));
        QVERIFY(std::isnan(r.tplot.microporeArea));
        QCOMPARE(reportJson(s, r)["bet"].toObject()["valid"].toBool(), false);
        QVERIFY(reportCsv(s, r).contains("BET surface area note"));
        // a point without adsorption does not turn the area into nan
        const Report z = computeReport(isotherm(x, {0, 0.20, 0.22, 0.24, 0.26, 0.28}));
        QVERIFY(z.bet.valid && std::isfinite(z.bet.area));
        QCOMPARE(z.betIdx.size(), 5);
        // one point in the range: said, too
        QVERIFY(computeReport(isotherm({0.1, 0.5}, {10, 12})).betFault().contains("fewer than 2"));
    }

    void twoPointsHaveNoError() {
        const Bet b = bet({0.1, 0.2}, {12, 14});
        QVERIFY(b.valid && std::isnan(b.areaErr));
        const calc::Dubinin d = calc::dubinin({0.01, 0.05}, {65, 70}, true, 2.0, true);
        QVERIFY(d.ok && !d.optimised && std::isnan(d.volumeErr));
        QCOMPARE(d.exponent, 2.0);
    }

    void samePressureTwice() {
        QVector<double> x, n;
        for (int k = 0; k < 14; ++k) {
            x << 0.02 + 0.03 * k;
            n << 60 + 8 * thickness(Curve::HarkinsJura, x.last());
        }
        const Report a = computeReport(isotherm(x, n));
        for (int k : {9, 4}) x.insert(k, x[k]), n.insert(k, n[k]);
        const Report b = computeReport(isotherm(x, n));
        QVERIFY(a.mp.cumVolume > 0.01);
        QVERIFY(std::abs(b.mp.cumVolume - a.mp.cumVolume) < 1e-9);
        QVERIFY(std::abs(b.betCheck.riseEndX - a.betCheck.riseEndX) < 1e-12);
    }

    void bjhSortsAFileInAnotherOrder() {
        const QVector<double> x{0.99, 0.90, 0.80, 0.70, 0.60, 0.50, 0.40, 0.30, 0.20, 0.10};
        const QVector<double> n{300, 299, 298, 120, 115, 110, 105, 100, 95, 90};
        const Bjh a = bjh(x, n);
        QVector<double> rx, rn;
        for (int k : {3, 9, 0, 5, 1, 7, 2, 8, 6, 4}) rx << x[k], rn << n[k];
        QCOMPARE(bjh(rx, rn).cumVolume, a.cumVolume);
        {   // rising in small steps: out of order as well
            QVector<double> dx, dn;
            for (int i = 0; i <= 118; ++i) dx << 0.99 - 0.005 * i, dn << 100 + 300 / (1 + std::exp((0.7 - dx.last()) / 0.02)) + 20 * dx.last();
            const Bjh down = bjh(dx, dn), up = bjh(QVector<double>(dx.rbegin(), dx.rend()), QVector<double>(dn.rbegin(), dn.rend()));
            QVERIFY(down.ok && up.ok);
            QCOMPARE(up.cumVolume, down.cumVolume);
        }
        {   // three points at two pressures: every exponent fits, none is reported as optimised
            const Dubinin d = dubinin({0.001, 0.001, 0.01}, {50, 50.5, 80}, true, 2, true, 0.33, 77.35, 0.162, 0.0015468);
            QVERIFY(!d.optimised);
        }
        {   // a pressure measured twice at the maximum of N(1 - x), the second a little lower: the rise ends there
            const QVector<double> px{0.05, 0.1, 0.15, 0.2, 0.2, 0.25, 0.3};
            QVector<double> pn{17, 18, 19, 20, 19.5, 19.8, 18};
            for (int i = 0; i < pn.size(); ++i) pn[i] /= 1 - px[i];
            QCOMPARE(betConsistency(px, pn, {0, 1, 2, 3}, 0.162).riseEndX, 0.2);
        }
        QCOMPARE(bjh(rx, rn, Branch::Adsorption).cumVolume, bjh(QVector<double>(x.rbegin(), x.rend()), QVector<double>(n.rbegin(), n.rend()), Branch::Adsorption).cumVolume);
    }

    void onlyNitrogenHasThicknessCurves() {
        QVector<double> x, n;
        for (int i = 0; i < 16; ++i) {
            x << 0.02 + 0.06 * i;
            n << 8 * thickness(Curve::HarkinsJura, x.last());
        }
        Sample s = isotherm(x, n);
        s.report.bjhBranch = "adsorption";
        QVERIFY(computeReport(s).tplot.ok && computeReport(s).bjh.ok && computeReport(s).onlyN2.isEmpty());
        for (const auto& [gas, bath] : {std::pair<const char*, double>{"Ar", 87.3}, {"Kr", 77.3}, {"CO2", 273.15}, {"N2", 87.3}}) {
            s.method.gas.formula = gas;
            s.method.gas.bathK = bath;
            const Report r = computeReport(s);
            QVERIFY2(r.bet.valid && !r.tplot.ok && !r.bjh.ok && !r.mp.ok && !r.alphaS.ok, gas);
            QVERIFY(r.onlyN2.contains("77 K"));
            QCOMPARE(computeNldft(s, r).error, r.onlyN2);
            QVERIFY(reportJson(s, r).contains("pore_sizes_note"));
        }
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
