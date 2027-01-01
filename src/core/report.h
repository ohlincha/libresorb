#pragma once
// All results of one sample from its points and its report settings: BET, single point, Langmuir, t-plot, total pore
// volume, BJH. Recalculated whenever a setting changes; the raw data never change.
#include "core/assess.h"
#include "core/calc.h"
#include "core/nldft.h"
#include "core/sample.h"

#include <QJsonObject>

namespace sorb {

struct Report {
    QVector<double> adsX, adsN, adsP, desX, desN;   // the two branches
    QVector<int> betIdx;                            // adsorption points inside the BET range
    calc::Bet bet;
    calc::SinglePoint single;
    calc::Langmuir langmuir;
    calc::TPlot tplot;
    calc::PoreVolume tpv;
    calc::Bjh bjh;            // as the TriStar calculates it
    calc::Bjh bjhCorrected;   // the last step's film from the thickness curve (calc::bjh, filmFromCurve)
    double betAreaIsoKr = NAN;   // krypton: the BET area with ISO 9277's 0.202 nm² (when the method uses another value)
    calc::Dubinin dr, da;           // Radushkevich and Astakhov on the same points
    QVector<int> dubIdx;            // adsorption points inside the Dubinin range
    calc::Mp mp;
    calc::AlphaS alphaS;
    double avgPoreWidthNm = NAN;   // 4V/A (BET)
    QString onlyN2;                 // why there is no t-plot, αs, MP, BJH or NLDFT; empty for N2 at 77 K
    // why the BET area is not one, for the place where the number stands; empty when it is
    QString betFault() const;
    calc::BetCheck betCheck;        // ISO 9277 criteria for the BET range, and the ranges meeting them
    calc::Closure closure;          // the hysteresis loop and where it closes
    calc::Classification iupac;     // isotherm and hysteresis type, methods suited
    struct Advice {
        bool warn = false;           // false: a finding; true: something to act on
        QString text;
    };
    QVector<Advice> assessment;     // what the isotherm shows, which results to use, what to change next time
    bool hasData() const { return !adsX.isEmpty(); }
};

Report computeReport(const Sample& s);
// NLDFT pore-size distribution with the sample's kernel and branch (not part of computeReport: about a second)
nldft::Result computeNldft(const Sample& s, const Report& r);
// The kernel used: the sample's, or for "auto" one chosen from the isotherm. A hysteresis loop: silica cylinders
// (adsorption-branch kernel on the adsorption branch, equilibrium on the desorption branch). No loop: carbon slits
// for types I and I + II, silica cylinders (equilibrium) otherwise.
QString nldftKernelFor(const Sample& s, const Report& r);
// The results an imported report states beside ours. same: calculated with the same settings (range, curve, branch)
struct Stated {
    QString key, name, unit;
    double stated = NAN, ours = NAN;
    bool same = true;
    double difference() const { return (ours / stated - 1) * 100; }   // %
};
QVector<Stated> compareStated(const Sample& s, const Report& r);
QJsonObject reportJson(const Sample& s, const Report& r);   // for the command line and agents
// a line for a BJH result whose pores lie mostly below 10 nm (the largest dV/dlogD there): the Kelvin equation gives them
// about 20–30 % too small (IUPAC, Thommes et al. 2015); empty when not so, or with the KJS curve (calibrated for them)
QString bjhSmallPores(const Sample& s, const calc::Bjh& b);
QJsonObject nldftJson(const nldft::Result& n);
QByteArray isothermCsv(const Sample& s);
QByteArray reportCsv(const Sample& s, const Report& r);     // summary, then the isotherm, then the BJH table

}  // namespace sorb
