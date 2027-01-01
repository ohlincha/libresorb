#pragma once
// Gas-sorption data reduction: BET, single-point BET, Langmuir, t-plot, total pore volume, BJH, Dubinin
// (Radushkevich, Astakhov with Medek's pore widths), the MP method and alpha-s.
// The published methods, with the conventions of the classic static-volumetric instrument reports so the numbers
// agree with them (constants 6.023e23 and 22414 cm³ STP, N2 cross-section 0.162 nm², density conversion 0.0015468).
// A C++ port of engine/sorbcalc.py; the choices are documented in engine/README.md.
//
// Units: x = P/P0; N = quantity adsorbed, cm³/g STP; t, D, R in ångström; areas m²/g; liquid volumes cm³/g.
#include <QString>
#include <QVector>
#include <cmath>

namespace sorb {
namespace calc {

constexpr double kAvogadro = 6.023e23;
constexpr double kMolarVolume = 22414.0;
constexpr double kN2Csa = 0.162;
constexpr double kN2Density = 0.0015468;
constexpr double kN2AdsorbateFactor = 9.53;

double areaPerCm3Stp(double csa = kN2Csa);   // m² covered by 1 cm³ STP in a monolayer

struct LinFit {
    double slope = NAN, intercept = NAN, slopeErr = NAN, interceptErr = NAN, r = NAN;   // errors: from 3 points
    int n = 0;
    bool ok = false;
};
LinFit linfit(const QVector<double>& x, const QVector<double>& y);

struct Bet {
    LinFit fit;
    double area = NAN, areaErr = NAN, c = NAN, vm = NAN;   // m²/g, BET C, monolayer cm³/g STP
    QVector<double> transform;                             // 1/[N(1/x − 1)] = x/((1−x)N)
    bool ok = false;                                       // there is a number
    bool valid = false;                                    // and it is a BET area: C is positive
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
// Kjs: t(nm) = 0.1 [60.65/(0.03071 − log10 x)]^0.3968, KJS 1997 eq 5 (Harkins–Jura form; macroporous silica)
enum class Curve { Halsey, HarkinsJura, Stsa, BroekhoffDeBoer, Kjs };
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
// x, N in the order collected (adsorption: rising; desorption: falling). Points that are not in that order (a step
// back of more than 0.02 in P/P0, as in a file sorted otherwise) are sorted first.
// filmFromCurve: the last step, from the lowest pressure to P = 0, thins the film by the thickness curve's t at the lowest
// pressure ("corrected"); false: by the volume left over the open pores' walls, as the TriStar does, which widens every pore
// by the difference (synthetic 3 nm cylinders: 3.12 nm and 11 % more volume; the same from about 5 nm up)
Bjh bjh(QVector<double> x, QVector<double> n, Branch branch = Branch::Desorption, Curve curve = Curve::Halsey,
        double dmin = 17.0, double dmax = 3000.0, double a = kN2AdsorbateFactor, double f = 0.0,
        double density = kN2Density, double radiusOffset = 0.0, bool filmFromCurve = false);
// KJS (Kruk, Jaroniec, Sayari, Langmuir 13, 6267, 1997, doi:10.1021/la970776m): eq 9, pore radius =
// 2γV_L/(RT ln(p0/p)) + t + 0.3 nm (hemispherical meniscus, adsorption branch), with γ = 8.88 mN/m, V_L =
// 34.68 cm³/mol; t from eq 5 (Curve::Kjs). Calibrated on MCM-41 silicas for pore diameters of about 2–6.5 nm;
// the t formula is accurate for P/P0 0.1–0.95 (Jaroniec, Kruk, Olivier, Langmuir 15, 5410, 1999).
constexpr double kKjsOffset = 3.0;   // Å
inline double kjsKelvinFactor(double bathK) { return 2.0 * 8.88e-3 * 34.68e-6 / (8.314 * bathK) * 1e10; }   // Å

// Dubinin: log10 N = log10 V0 + S (log10(1/x))^n. Radushkevich: n = 2, area of a monolayer holding V0. Astakhov:
// n entered or optimised (the smallest standard error of the intercept, 1 <= n <= 6, to 1e-4, as the manual
// describes), Medek's area, mean and modal widths and dV/dD.
constexpr double kGasConstantKJ = 0.0083144;   // kJ/(K mol), as in the manual
constexpr double kMedekK = 2.95977;            // nm³ kJ/mol, as the instrument's reports use it
struct Dubinin {
    LinFit fit;
    QVector<double> lp, lv;          // the fitted points: (log10(1/x))^n, log10 N
    QVector<double> x;               // their P/P0
    QVector<double> widthNm, dVdD;   // Astakhov: each point's equivalent width (nm) and dV/dD (cm³/g nm)
    double exponent = 2, capacity = NAN, capacityErr = NAN, volume = NAN, volumeErr = NAN, energy = NAN, area = NAN;
    double modeWidthNm = NAN, meanWidthNm = NAN, maxDvdD = NAN;
    bool astakhov = false, optimised = false, ok = false;   // optimised: the exponent was (needs 3 points)
};
Dubinin dubinin(const QVector<double>& x, const QVector<double>& n, bool astakhov = false, double exponent = 2.0,
                bool optimise = false, double beta = 0.33, double bathK = 77.3, double csa = kN2Csa,
                double density = kN2Density);
double gammaPoly(double y);   // Γ(y), 1 <= y <= 2, by the manual's polynomial

// Akima's piecewise cubic through (x, y) (x increasing), evaluated at `at`
QVector<double> akima(const QVector<double>& x, const QVector<double>& y, const QVector<double>& at);

// MP method (Mikhail, Brunauer, Bodor) as in the manual: N against t interpolated (Akima) every 0.2 Å; the
// remaining area between consecutive points (from the origin's line through the first point; made to fall and
// stay >= 0); per step the area and volume of the pores filled, at the hydraulic radius R = mean t.
struct MpRow { double radius, area, cumArea, volume, cumVolume, dAdR, dVdR, remaining; };
struct Mp {
    QVector<MpRow> rows;
    double cumArea = 0, cumVolume = 0;
    bool ok = false;
};
Mp mpMethod(const QVector<double>& x, const QVector<double>& n, Curve curve = Curve::HarkinsJura, double step = 0.2,
            double density = kN2Density);

// alpha-s (Sing): N against αs = t(x)/t(0.4) of a reference curve, fitted for lo <= αs <= hi
struct AlphaS {
    LinFit fit;
    QVector<double> alpha;
    QVector<int> used;
    double externalArea = NAN, microporeVolume = NAN;
    bool ok = false;
};
AlphaS alphaS(const QVector<double>& x, const QVector<double>& n, Curve curve = Curve::HarkinsJura, double lo = 0.6,
              double hi = 1.0, double density = kN2Density);

}  // namespace calc
}  // namespace sorb