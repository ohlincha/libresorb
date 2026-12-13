#pragma once
// Reading an isotherm before choosing methods:
//  - the IUPAC 2015 isotherm type (I–V) and hysteresis type (H1–H5) (Thommes et al., Pure Appl. Chem. 87, 1051, 2015),
//    with the methods suited to it;
//  - the BET consistency criteria (Rouquerol, Llewellyn, Rouquerol, Stud. Surf. Sci. Catal. 160, 49, 2007;
//    ISO 9277:2022) for a range, and every range that meets them (as in BETSI: Osterrieth et al., Adv. Mater. 34,
//    2201502, 2022);
//  - the forced closure of the hysteresis loop (cavitation, the "tensile-strength effect"): with N2 at 77 K the
//    desorption branch cannot close below P/P0 ≈ 0.42, so a step there gives a false BJH desorption peak near 4 nm.
// Heuristics on the measured points; the thresholds are in assess.cpp and engine/README.md.
#include <QString>
#include <QStringList>
#include <QVector>

namespace sorb {
namespace calc {

struct BetRange {
    int from = -1, to = -1;   // indices into the adsorption points given
    double lo = 0, hi = 0;    // their P/P0
    int n = 0;
    double area = 0, c = 0, r = 0;
    double xmBet = 0, xmIso = 0;   // P/P0 at the monolayer: from C, 1/(√C + 1), and from the isotherm at N = Nm
    bool c1 = false, c2 = false, c3 = false, c4 = false;
    bool ok() const { return c1 && c2 && c3 && c4; }
    QString failed() const;   // "3, 4"
};
struct BetCheck {
    BetRange current;              // the points in use
    QVector<BetRange> valid;       // every range of at least minPoints consecutive points up to maxX meeting all
                                   // four, with r² >= minR2 (BETSI's default)
    int best = -1;                 // index into valid: the most points, then the closest monolayer pressures
    double riseEndX = 0;           // the last P/P0 up to which N(1 − x) rises (criterion 2)
};
// x, n: the adsorption branch; use: the indices fitted now
BetCheck betConsistency(const QVector<double>& x, const QVector<double>& n, const QVector<int>& use,
                        double csa = 0.162, int minPoints = 3, double tolerance = 0.2, double maxX = 0.35,
                        double minR2 = 0.995);

struct Closure {
    bool desorption = false, hysteresis = false;
    double closeX = 0;        // P/P0 where the loop closes
    double maxGap = 0;        // largest desorption − adsorption difference, cm³/g STP
    bool forced = false;      // closes abruptly at the cavitation limit
    bool open = false;        // still open at the lowest desorption point
    double limitLo = 0.40, limitHi = 0.50;   // that limit for the adsorptive and temperature
};
Closure closure(const QVector<double>& ax, const QVector<double>& an, const QVector<double>& dx,
                const QVector<double>& dn, const QString& adsorptive = "N2", double bathK = 77.3);

struct Classification {
    QString type;          // "I", "Ia", "Ib", "II", "III", "IVa", "IVb", "V", "I + II", or empty: too few points
    QString hysteresis;    // "H1", "H2a", "H2b", "H3", "H4", "H5", "none", or empty: no desorption branch
    QString reading;       // what it indicates
    bool tentative = false;
    QStringList suited, notSuited;   // method names as on the Results tabs
    QStringList notes;               // why, per feature
    QString summary() const;         // "Type II · H3"
};
Classification classify(const QVector<double>& ax, const QVector<double>& an, const QVector<double>& dx,
                        const QVector<double>& dn, const Closure& cl, double betC);

}  // namespace calc
}  // namespace sorb