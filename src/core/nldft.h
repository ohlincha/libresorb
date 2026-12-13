#pragma once
// NLDFT pore-size distribution: the isotherm as a non-negative sum of kernel isotherms (one per pore width), with
// second-difference (Tikhonov) smoothing; the smoothing chosen by generalised cross-validation. Port of
// tools/nldft/invert.py, whose README describes the kernels (our own, N2 at 77 K) and the method.
#include <QString>
#include <QStringList>
#include <QVector>
#include <cmath>

namespace sorb {
namespace nldft {

struct Kernel {
    QString id;                  // "carbon-slit-eq", ...
    QString title;               // "Carbon, slit pores (equilibrium)"
    QVector<double> x;           // P/P0 nodes, rising
    QVector<double> w;           // pore widths (slit) or diameters (cylinder), nm, rising
    QVector<QVector<double>> k;  // k[i][j]: excess amount at x[i] in pores of width w[j], cm³ STP per m² of wall
    double g = 2;                // wall area = g · volume / width: 2 slits, 4 cylinders
    bool cylinder = false;
    bool adsorptionBranch = false;   // kernel of the adsorption branch (else equilibrium)
    bool ok() const { return !x.isEmpty() && !w.isEmpty(); }
};

bool readKernel(const QString& path, Kernel* k, QString* error = nullptr);
QStringList kernelIds();                       // the built-in kernels
const Kernel* builtinKernel(const QString& id);  // read once from the resources; nullptr if missing
QString kernelTitle(const QString& id);

struct Result {
    bool ok = false;
    QString error;
    QString kernel;
    double lambda = NAN;              // relative smoothing actually used
    bool lambdaAuto = true;
    double residual = NAN;            // ‖Bf − N‖, cm³/g STP
    int points = 0;
    QVector<double> w, f, V, A;       // width (nm), dV/dlog w (cm³/g), bin volume (cm³/g), bin wall area (m²/g)
    QVector<double> x, n, fit;        // the points used and the kernel fit
    double volume = NAN, area = NAN;  // totals
    double microVolume = NAN;         // below 2 nm
    double mesoVolume = NAN;          // 2–50 nm
    double modeNm = NAN;              // width of the largest dV/dlog w
};

// x, n: one branch of the isotherm (P/P0, cm³/g STP). lambda: relative smoothing, NaN = chosen by GCV.
Result invert(const Kernel& k, const QVector<double>& x, const QVector<double>& n, double lambda = NAN);

// Lawson–Hanson non-negative least squares on the normal equations: minimise ‖Ax − b‖ for x ≥ 0, given AᵀA (n×n,
// row-major) and Aᵀb. Exposed for the tests.
// start: a previous solution (a nearby smoothing) whose positive entries are the first passive set; much faster.
QVector<double> nnls(const QVector<double>& ata, const QVector<double>& atb, int n, const QVector<double>& start = {});

}  // namespace nldft
}  // namespace sorb