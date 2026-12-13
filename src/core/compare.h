#pragma once
// Calculations across samples: the f-ratio (the isotherm divided by a non-porous reference's at the same P/P0) and
// the isosteric heat of adsorption from isotherms of one sample at two or more temperatures (Clausius–Clapeyron).
#include <QString>
#include <QVector>
#include <cmath>

namespace sorb {
namespace calc {

// Linear interpolation of y at xi on rising x; NaN outside [x.front(), x.back()].
double interp(const QVector<double>& x, const QVector<double>& y, double xi);

struct FRatio {
    bool ok = false;
    QVector<double> x, n, nRef, ratio;   // at the sample's adsorption points inside the reference's range
};
// x, n: the sample's adsorption branch; rx, rn: the reference's (both rising in x).
FRatio fRatio(const QVector<double>& x, const QVector<double>& n, const QVector<double>& rx, const QVector<double>& rn);

struct IsostericHeat {
    bool ok = false;
    QString error;
    QVector<double> n;      // amount adsorbed, cm³/g STP
    QVector<double> q;      // isosteric heat, kJ/mol
    QVector<double> r;      // |r| of the ln P against 1/T fit (1 with two temperatures)
    QVector<double> temps;  // the temperatures used, K
};
// One isotherm per temperature: absolute pressure p (mmHg, rising) and amount n (cm³/g STP) on the adsorption branch.
// The heat at a loading n: −R · d ln P / d(1/T) at constant n, ln P interpolated in n. Isotherms at the same
// temperature (within 0.5 K) are an error; points: loadings evenly spaced over the range all isotherms share.
IsostericHeat isostericHeat(const QVector<double>& temps, const QVector<QVector<double>>& p,
                            const QVector<QVector<double>>& n, int points = 40);

}  // namespace calc
}  // namespace sorb