#include "core/nldft.h"

#include <QFile>
#include <QHash>
#include <QMutex>
#include <algorithm>
#include <limits>

namespace sorb::nldft {

namespace {

// Cholesky factor of the symmetric matrix m (size n, row-major) in place (lower triangle); false if not positive
// definite
bool cholesky(QVector<double>& m, int n) {
    for (int j = 0; j < n; ++j) {
        double d = m[j * n + j];
        for (int k = 0; k < j; ++k) d -= m[j * n + k] * m[j * n + k];
        if (!(d > 0)) return false;
        d = std::sqrt(d);
        m[j * n + j] = d;
        for (int i = j + 1; i < n; ++i) {
            double s = m[i * n + j];
            for (int k = 0; k < j; ++k) s -= m[i * n + k] * m[j * n + k];
            m[i * n + j] = s / d;
        }
    }
    return true;
}

void cholSolve(const QVector<double>& l, int n, double* b) {   // L Lᵀ x = b, in place
    for (int i = 0; i < n; ++i) {
        double s = b[i];
        for (int k = 0; k < i; ++k) s -= l[i * n + k] * b[k];
        b[i] = s / l[i * n + i];
    }
    for (int i = n - 1; i >= 0; --i) {
        double s = b[i];
        for (int k = i + 1; k < n; ++k) s -= l[k * n + i] * b[k];
        b[i] = s / l[i * n + i];
    }
}

// the passive-set least-squares step: solve (AᵀA)_PP z = (Aᵀb)_P; a tiny ridge if the block is singular
bool solvePassive(const QVector<double>& ata, const QVector<double>& atb, int n, const QVector<int>& idx, QVector<double>* z) {
    const int m = idx.size();
    QVector<double> sub(m * m);
    double tr = 0;
    for (int a = 0; a < m; ++a) {
        for (int b = 0; b < m; ++b) sub[a * m + b] = ata[idx[a] * n + idx[b]];
        tr += sub[a * m + a];
    }
    QVector<double> f = sub;
    if (!cholesky(f, m)) {
        f = sub;
        for (int a = 0; a < m; ++a) f[a * m + a] += 1e-12 * tr / std::max(1, m);
        if (!cholesky(f, m)) return false;
    }
    z->resize(m);
    for (int a = 0; a < m; ++a) (*z)[a] = atb[idx[a]];
    cholSolve(f, m, z->data());
    return true;
}

double interpLn(const QVector<double>& x, const QVector<double>& y, double at) {   // y linear in ln x
    if (at <= x.first()) return y.first();
    if (at >= x.last()) return y.last();
    const int i = int(std::upper_bound(x.begin(), x.end(), at) - x.begin());
    const double t = (std::log(at) - std::log(x[i - 1])) / (std::log(x[i]) - std::log(x[i - 1]));
    return y[i - 1] + t * (y[i] - y[i - 1]);
}

QVector<double> logWeights(const QVector<double>& w) {   // trapezoid weights on the log10 w axis
    QVector<double> d(w.size(), 0.0);
    for (int j = 0; j + 1 < w.size(); ++j) {
        const double h = std::log10(w[j + 1]) - std::log10(w[j]);
        d[j] += h / 2;
        d[j + 1] += h / 2;
    }
    return d;
}

}  // namespace

QVector<double> nnls(const QVector<double>& ata, const QVector<double>& atb, int n, const QVector<double>& start) {
    QVector<double> x(n, 0.0), w = atb;
    QVector<bool> passive(n, false);
    double scale = 0;
    for (double v : atb) scale = std::max(scale, std::abs(v));
    for (int j = 0; j < n; ++j) scale = std::max(scale, std::abs(ata[j * n + j]));
    const double tol = 1e-12 * std::max(scale, 1e-300);
    // the inner loop: solve on the passive set and step back until every passive component is positive
    auto feasible = [&](int added) {
        for (int inner = 0; inner < 3 * n + 10; ++inner) {
            QVector<int> idx;
            for (int i = 0; i < n; ++i)
                if (passive[i]) idx << i;
            if (idx.isEmpty()) return;
            QVector<double> z;
            if (!solvePassive(ata, atb, n, idx, &z)) {
                if (added >= 0) passive[added] = false;
                return;
            }
            bool allPos = true;
            for (double v : z) allPos &= v > 0;
            if (allPos) {
                for (int a = 0; a < idx.size(); ++a) x[idx[a]] = z[a];
                return;
            }
            double alpha = 1;
            for (int a = 0; a < idx.size(); ++a)
                if (z[a] <= 0) alpha = std::min(alpha, x[idx[a]] / (x[idx[a]] - z[a]));
            for (int a = 0; a < idx.size(); ++a) {
                x[idx[a]] += alpha * (z[a] - x[idx[a]]);
                if (x[idx[a]] <= 1e-15 * std::max(1.0, std::abs(z[a]))) {
                    x[idx[a]] = 0;
                    passive[idx[a]] = false;
                }
            }
        }
    };
    auto gradient = [&] {
        for (int i = 0; i < n; ++i) {
            double s = atb[i];
            for (int k = 0; k < n; ++k) s -= ata[i * n + k] * x[k];
            w[i] = s;
        }
    };
    if (start.size() == n) {   // warm start: begin from the previous solution's support (x = 0 is feasible)
        for (int i = 0; i < n; ++i) passive[i] = start[i] > 0;
        feasible(-1);
        gradient();
    }
    for (int outer = 0; outer < 3 * n + 10; ++outer) {
        int j = -1;
        double best = tol;
        for (int i = 0; i < n; ++i)
            if (!passive[i] && w[i] > best) {
                best = w[i];
                j = i;
            }
        if (j < 0) break;
        passive[j] = true;
        feasible(j);
        gradient();
    }
    return x;
}

bool readKernel(const QString& path, Kernel* k, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = "can't read " + path;
        return false;
    }
    Kernel r;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty()) continue;
        if (line.startsWith('#')) {
            if (line.contains("cylindrical")) r.cylinder = true;
            if (line.startsWith("# branch: adsorption")) r.adsorptionBranch = true;
            continue;
        }
        const QStringList c = line.split(',');
        if (r.w.isEmpty()) {
            for (int i = 1; i < c.size(); ++i) r.w << c[i].toDouble();
            continue;
        }
        if (c.size() != r.w.size() + 1) {
            if (error) *error = "kernel row with the wrong number of columns in " + path;
            return false;
        }
        r.x << c[0].toDouble();
        QVector<double> row;
        for (int i = 1; i < c.size(); ++i) row << c[i].toDouble();
        r.k << row;
    }
    r.g = r.cylinder ? 4 : 2;
    if (!r.ok()) {
        if (error) *error = "no kernel in " + path;
        return false;
    }
    *k = r;
    return true;
}

QStringList kernelIds() { return {"carbon-slit-eq", "carbon-slit-ads", "silica-cyl-eq", "silica-cyl-ads"}; }

QString kernelTitle(const QString& id) {
    const QString mat = id.startsWith("silica") ? QStringLiteral("Silica, cylindrical pores") : QStringLiteral("Carbon, slit pores");
    return mat + (id.endsWith("-ads") ? QStringLiteral(", adsorption branch") : QStringLiteral(", equilibrium"));
}

const Kernel* builtinKernel(const QString& id) {
    static QMutex mutex;
    static QHash<QString, Kernel> cache;
    QMutexLocker lock(&mutex);
    auto it = cache.find(id);
    if (it != cache.end()) return it->ok() ? &it.value() : nullptr;
    Kernel k;
    readKernel(QStringLiteral(":/kernels/n2-77-%1.csv").arg(id), &k);
    k.id = id;
    k.title = kernelTitle(id);
    it = cache.insert(id, k);
    return it->ok() ? &it.value() : nullptr;
}

Result invert(const Kernel& k, const QVector<double>& x0, const QVector<double>& n0, double lambda) {
    Result r;
    r.kernel = k.id;
    if (!k.ok()) {
        r.error = "No kernel.";
        return r;
    }
    // the points inside the kernel's pressure range
    for (int i = 0; i < x0.size() && i < n0.size(); ++i)
        if (x0[i] >= k.x.first() && x0[i] <= k.x.last() && std::isfinite(n0[i])) {
            r.x << x0[i];
            r.n << n0[i];
        }
    const int m = r.x.size(), nw = k.w.size();
    r.points = m;
    if (m < 5) {
        r.error = "At least five points in the kernel's pressure range are needed.";
        return r;
    }
    // B (m × nw): N = B f, f = dV/dlog w at the kernel widths
    const QVector<double> D = logWeights(k.w);
    QVector<double> B(m * nw);
    for (int j = 0; j < nw; ++j) {
        QVector<double> col(k.x.size());
        for (int i = 0; i < k.x.size(); ++i) col[i] = k.k[i][j];
        const double c = k.g * D[j] / (k.w[j] * 1e-3);
        for (int i = 0; i < m; ++i) B[i * nw + j] = interpLn(k.x, col, r.x[i]) * c;
    }
    QVector<double> btb(nw * nw, 0.0), btn(nw, 0.0), ltl(nw * nw, 0.0);
    double bNorm2 = 0;
    for (int i = 0; i < m; ++i)
        for (int a = 0; a < nw; ++a) {
            const double ba = B[i * nw + a];
            bNorm2 += ba * ba;
            btn[a] += ba * r.n[i];
            for (int b = a; b < nw; ++b) btb[a * nw + b] += ba * B[i * nw + b];
        }
    for (int a = 0; a < nw; ++a)
        for (int b = 0; b < a; ++b) btb[a * nw + b] = btb[b * nw + a];
    for (int row = 0; row + 2 < nw; ++row) {   // LᵀL of the second-difference matrix
        const int c[3] = {row, row + 1, row + 2};
        const double v[3] = {1, -2, 1};
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) ltl[c[a] * nw + c[b]] += v[a] * v[b];
    }
    const double s = std::sqrt(bNorm2 / (6.0 * std::max(1, nw - 2)));   // ‖B‖_F / ‖L‖_F
    QVector<double> previous;   // the last solution: the next smoothing starts from its support
    auto solveAt = [&](double lam, QVector<double>* f) {
        QVector<double> ata = btb;
        const double l2 = lam * lam * s * s;
        for (int i = 0; i < nw * nw; ++i) ata[i] += l2 * ltl[i];
        *f = nnls(ata, btn, nw, previous);
        previous = *f;
        double res = 0;
        for (int i = 0; i < m; ++i) {
            double fit = 0;
            for (int j = 0; j < nw; ++j) fit += B[i * nw + j] * (*f)[j];
            res += (fit - r.n[i]) * (fit - r.n[i]);
        }
        return res;
    };
    r.lambdaAuto = !std::isfinite(lambda);
    if (r.lambdaAuto) {
        // GCV, n‖Bf − N‖² / (n − tr H)² with H restricted to the non-zero components of f: its minimum on a log grid
        // 1e-5…10 (quarter decades), then refined to 0.05 decade around it
        auto gcvAt = [&](double lam) {
            QVector<double> f;
            const double res = solveAt(lam, &f);
            QVector<int> P;
            for (int j = 0; j < nw; ++j)
                if (f[j] > 0) P << j;
            const int p = P.size();
            QVector<double> M(p * p);
            for (int a = 0; a < p; ++a)
                for (int b = 0; b < p; ++b) M[a * p + b] = btb[P[a] * nw + P[b]] + lam * lam * s * s * ltl[P[a] * nw + P[b]];
            if (!cholesky(M, p)) return std::numeric_limits<double>::infinity();
            double trH = 0;   // tr(M⁻¹ BᵀB) on the free set
            QVector<double> col(p);
            for (int b = 0; b < p; ++b) {
                for (int a = 0; a < p; ++a) col[a] = btb[P[a] * nw + P[b]];
                cholSolve(M, p, col.data());
                trH += col[b];
            }
            return m * res / std::pow(std::max(m - trH, 1e-9), 2);
        };
        double bestG = std::numeric_limits<double>::infinity(), bestE = 0;
        for (int g = 0; g <= 24; ++g) {
            const double e = -5.0 + 0.25 * g, v = gcvAt(std::pow(10.0, e));
            if (v < bestG) {
                bestG = v;
                bestE = e;
            }
        }
        const double centre = bestE;
        for (int g = -4; g <= 4; ++g) {
            const double e = centre + 0.05 * g;
            if (g == 0 || e < -5 || e > 1) continue;
            const double v = gcvAt(std::pow(10.0, e));
            if (v < bestG) {
                bestG = v;
                bestE = e;
            }
        }
        if (std::isfinite(bestG)) lambda = std::pow(10.0, bestE);
        if (!std::isfinite(lambda)) lambda = 0.5;
    }
    r.lambda = lambda;
    QVector<double> f;
    r.residual = std::sqrt(solveAt(lambda, &f));
    r.w = k.w;
    r.f = f;
    r.V.resize(nw);
    r.A.resize(nw);
    r.volume = r.area = r.microVolume = r.mesoVolume = 0;
    double top = -1;
    for (int j = 0; j < nw; ++j) {
        r.V[j] = f[j] * D[j];
        r.A[j] = k.g * r.V[j] / (k.w[j] * 1e-3);
        r.volume += r.V[j];
        r.area += r.A[j];
        if (k.w[j] < 2) r.microVolume += r.V[j];
        else if (k.w[j] <= 50) r.mesoVolume += r.V[j];
        if (f[j] > top) {
            top = f[j];
            r.modeNm = k.w[j];
        }
    }
    r.fit.resize(m);
    for (int i = 0; i < m; ++i) {
        double v = 0;
        for (int j = 0; j < nw; ++j) v += B[i * nw + j] * f[j];
        r.fit[i] = v;
    }
    r.ok = r.volume > 0;
    if (!r.ok) r.error = "No pore-size distribution fits these points.";
    return r;
}

}  // namespace sorb::nldft
