#include "core/compare.h"

#include <algorithm>

namespace sorb::calc {

double interp(const QVector<double>& x, const QVector<double>& y, double xi) {
    if (x.size() < 2 || x.size() != y.size() || !(xi >= x.front() && xi <= x.back())) return NAN;
    const auto it = std::lower_bound(x.begin(), x.end(), xi);
    int i = int(it - x.begin());
    if (i == 0) return y[0];
    const double t = (xi - x[i - 1]) / (x[i] - x[i - 1]);
    return y[i - 1] + t * (y[i] - y[i - 1]);
}

// the points sorted by x, with repeated x dropped (interpolation needs rising x)
static void rising(const QVector<double>& x, const QVector<double>& y, QVector<double>* ox, QVector<double>* oy) {
    QVector<int> idx(x.size());
    for (int i = 0; i < idx.size(); ++i) idx[i] = i;
    std::sort(idx.begin(), idx.end(), [&](int a, int b) { return x[a] < x[b]; });
    ox->clear();
    oy->clear();
    for (int i : idx) {
        if (!std::isfinite(x[i]) || !std::isfinite(y[i])) continue;
        if (!ox->isEmpty() && x[i] <= ox->last()) continue;
        *ox << x[i];
        *oy << y[i];
    }
}

FRatio fRatio(const QVector<double>& x, const QVector<double>& n, const QVector<double>& rx, const QVector<double>& rn) {
    FRatio f;
    QVector<double> ax, an, bx, bn;
    rising(x, n, &ax, &an);
    rising(rx, rn, &bx, &bn);
    for (int i = 0; i < ax.size(); ++i) {
        const double r = interp(bx, bn, ax[i]);
        if (!(r > 0)) continue;
        f.x << ax[i];
        f.n << an[i];
        f.nRef << r;
        f.ratio << an[i] / r;
    }
    f.ok = f.x.size() >= 2;
    return f;
}

IsostericHeat isostericHeat(const QVector<double>& temps, const QVector<QVector<double>>& p,
                            const QVector<QVector<double>>& n, int points) {
    IsostericHeat h;
    const int m = int(temps.size());
    if (m < 2 || p.size() != m || n.size() != m) {
        h.error = "Isotherms at two or more temperatures are needed.";
        return h;
    }
    for (int i = 0; i < m; ++i)
        for (int j = i + 1; j < m; ++j)
            if (std::abs(temps[i] - temps[j]) < 0.5) {
                h.error = QStringLiteral("Two isotherms at the same temperature (%1 K): the heat needs different temperatures.")
                              .arg(temps[i], 0, 'f', 1);
                return h;
            }
    // ln P against n, per isotherm (n rising)
    QVector<QVector<double>> nn(m), lp(m);
    double lo = -INFINITY, hi = INFINITY;
    for (int i = 0; i < m; ++i) {
        QVector<double> a, b;
        for (int k = 0; k < p[i].size() && k < n[i].size(); ++k)
            if (p[i][k] > 0 && n[i][k] > 0) a << n[i][k], b << std::log(p[i][k]);
        rising(a, b, &nn[i], &lp[i]);
        if (nn[i].size() < 3) {
            h.error = QStringLiteral("The isotherm at %1 K has fewer than three points.").arg(temps[i], 0, 'f', 1);
            return h;
        }
        lo = std::max(lo, nn[i].front());
        hi = std::min(hi, nn[i].back());
    }
    if (!(hi > lo)) {
        h.error = "The isotherms share no range of amounts adsorbed.";
        return h;
    }
    constexpr double R = 8.314462618e-3;   // kJ/(mol K)
    for (int k = 0; k < points; ++k) {
        const double nk = lo + (hi - lo) * (k + 0.5) / points;
        double sx = 0, sy = 0, sxx = 0, sxy = 0, syy = 0;
        for (int i = 0; i < m; ++i) {
            const double xi = 1.0 / temps[i], yi = interp(nn[i], lp[i], nk);
            sx += xi, sy += yi, sxx += xi * xi, sxy += xi * yi, syy += yi * yi;
        }
        const double vx = sxx - sx * sx / m, vy = syy - sy * sy / m, cxy = sxy - sx * sy / m;
        const double slope = cxy / vx;
        h.n << nk;
        h.q << -R * slope;
        h.r << (m == 2 || vy <= 0 ? 1.0 : std::abs(cxy) / std::sqrt(vx * vy));
    }
    h.temps = temps;
    h.ok = true;
    return h;
}

}  // namespace sorb::calc
