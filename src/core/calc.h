#pragma once
// Gas-sorption data reduction: BET, single-point BET, Langmuir, t-plot, total pore volume, BJH.
// The published methods, with the conventions of the classic static-volumetric instrument reports so the numbers
// agree with them (constants 6.023e23 and 22414 cm³ STP, N2 cross-section 0.162 nm², density conversion 0.0015468).
// A C++ port of engine/sorbcalc.py; the choices are documented in engine/README.md.
//
// Units: x = P/P0; N = quantity adsorbed, cm³/g STP; t, D, R in ångström; areas m²/g; liquid volumes cm³/g.
#include <QString>
#include <QVector>
#include <cmath>

namespace sorb::calc {

constexpr double kAvogadro = 6.023e23;
constexpr double kMolarVolume = 22414.0;
constexpr double kN2Csa = 0.162;
constexpr double kN2Density = 0.0015468;
constexpr double kN2AdsorbateFactor = 9.53;

double areaPerCm3Stp(double csa = kN2Csa);   // m² covered by 1 cm³ STP in a monolayer

struct LinFit {
    double slope = NAN, intercept = NAN, slopeErr = 0, interceptErr = 0, r = NAN;
    int n = 0;
    bool ok = false;
};
LinFit linfit(const QVector<double>& x, const QVector<double>& y);

struct Bet {
    LinFit fit;
    double area = NAN, areaErr = NAN, c = NAN, vm = NAN;   // m²/g, BET C, monolayer cm³/g STP
    QVector<double> transform;                             // 1/[N(1/x − 1)] = x/((1−x)N)
    bool ok = false;
};
Bet bet(const QVector<double>& x, const QVector<double>& n, double csa = kN2Csa);

struct SinglePoint { double area = NAN, x = NAN, n = NAN; bool ok = false; };
SinglePoint betSinglePoint(const QVector<double>& x, const QVector<double>& n, double csa = kN2Csa, double near = 0.3);

struct Langmuir {
    LinFit fit;
    double area = NAN, areaErr = NAN, vm = NAN, b = NAN;
    QVector<double> transform;   // p/N
    bool ok = false;
};
// p: absolute pressure in mmHg, as the instrument reports (the area does not depend on the choice)
Langmuir langmuir(const QVector<double>& p, const QVector<double>& n, double csa = kN2Csa);

// thickness curves (ångström)
enum class Curve { Halsey, HarkinsJura, Stsa, BroekhoffDeBoer };
struct CurveParams { double p1, p2, p3; };
CurveParams defaultParams(Curve c);
double thickness(Curve c, double x, const CurveParams& p);
inline double thickness(Curve c, double x) { return thickness(c, x, defaultParams(c)); }
QString curveName(Curve c);
Curve curveFromName(const QString& name);   // "halsey", "harkins-jura", "stsa", "broekhoff-de-boer"

struct TPlot {
    LinFit fit;
    QVector<double> t;    // thickness at every point
    QVector<int> used;    // indices inside the thickness range
    double externalArea = NAN, microporeVolume = NAN, microporeArea = NAN;   // micropore area NAN = not defined
    bool ok = false;
};
TPlot tplot(const QVector<double>& x, const QVector<double>& n, Curve curve = Curve::HarkinsJura,
            double tmin = 3.5, double tmax = 5.0, double totalArea = NAN, double density = kN2Density);

double kelvinRadius(double x, double a = kN2AdsorbateFactor, double f = 0.0);

struct PoreVolume { double volume = NAN, x = NAN, n = NAN, maxDiameter = NAN; bool ok = false; };
// the point nearest to `at` among the given points (the vendor's "assigned point")
PoreVolume totalPoreVolume(const QVector<double>& x, const QVector<double>& n, double at = 0.995,
                           double density = kN2Density, Curve curve = Curve::Halsey);

struct BjhRow {
    double dHigh, dLow, dAvg, volume, area, cumVolume, cumArea, dVdD, dVdlogD, dAdD, dAdlogD;
};
struct Bjh {
    QVector<BjhRow> rows;
    double cumVolume = 0, cumArea = 0, avgDiameter = NAN;
    int pointsUsed = 0;
    bool ok = false;
};
enum class Branch { Adsorption, Desorption };
// x, N in the order collected (adsorption: rising; desorption: falling)
Bjh bjh(QVector<double> x, QVector<double> n, Branch branch = Branch::Desorption, Curve curve = Curve::Halsey,
        double dmin = 17.0, double dmax = 3000.0, double a = kN2AdsorbateFactor, double f = 0.0,
        double density = kN2Density);

}  // namespace sorb::calc
