#include "core/calc.h"

#include <algorithm>

namespace sorb::calc {

double areaPerCm3Stp(double csa) { return csa * kAvogadro / (kMolarVolume * 1e18); }

LinFit linfit(const QVector<double>& x, const QVector<double>& y) {
    LinFit f;
    const int n = int(x.size());
    f.n = n;
    if (n < 2 || n != y.size()) return f;
    double mx = 0, my = 0;
    for (int i = 0; i < n; ++i) mx += x[i], my += y[i];
    mx /= n;
    my /= n;
    double sxx = 0, syy = 0, sxy = 0;
    for (int i = 0; i < n; ++i) {
        sxx += (x[i] - mx) * (x[i] - mx);
        syy += (y[i] - my) * (y[i] - my);
        sxy += (x[i] - mx) * (y[i] - my);
    }
    if (sxx == 0) return f;
    f.slope = sxy / sxx;
    f.intercept = my - f.slope * mx;
    if (n > 2) {
        double ssr = 0, sx2 = 0;
        for (int i = 0; i < n; ++i) {
            const double r = y[i] - (f.slope * x[i] + f.intercept);
            ssr += r * r;
            sx2 += x[i] * x[i];
        }
        f.slopeErr = std::sqrt(ssr / (n - 2) / sxx);
        f.interceptErr = f.slopeErr * std::sqrt(sx2 / n);
    }
    f.r = syy > 0 ? sxy / std::sqrt(sxx * syy) : 1.0;
    f.ok = true;
    return f;
}

Bet bet(const QVector<double>& x, const QVector<double>& n, double csa) {
    Bet b;
    QVector<double> fx, fy;
    for (int i = 0; i < x.size() && i < n.size(); ++i) {
        const bool use = x[i] > 0 && x[i] < 1 && n[i] > 0;   // the transform exists only there
        b.transform << (use ? x[i] / ((1.0 - x[i]) * n[i]) : NAN);
        if (use) fx << x[i], fy << b.transform.last();
    }
    b.fit = linfit(fx, fy);
    if (!b.fit.ok) return b;
    const double s = b.fit.slope, i = b.fit.intercept;
    if (s + i <= 0) return b;
    b.vm = 1.0 / (s + i);
    b.area = areaPerCm3Stp(csa) * b.vm;
    b.c = i != 0 ? (s + i) / i : INFINITY;
    b.valid = i > 0;   // C positive and finite
    // without the covariance of slope and intercept, as the instruments' reports do. The covariance would be right for
    // a scatter that is the same everywhere on the line; for a scatter in proportion to N it makes the error 20 % too small.
    b.areaErr = b.area * std::sqrt(b.fit.slopeErr * b.fit.slopeErr + b.fit.interceptErr * b.fit.interceptErr) / (s + i);
    b.ok = true;
    return b;
}

SinglePoint betSinglePoint(const QVector<double>& x, const QVector<double>& n, double csa, double near) {
    SinglePoint r;
    if (x.isEmpty()) return r;
    int j = 0;
    for (int k = 1; k < x.size(); ++k)
        if (std::abs(x[k] - near) < std::abs(x[j] - near)) j = k;
    r.x = x[j];
    r.n = n[j];
    r.area = n[j] * (1.0 - x[j]) * areaPerCm3Stp(csa);
    r.ok = true;
    return r;
}

Langmuir langmuir(const QVector<double>& p, const QVector<double>& n, double csa) {
    Langmuir l;
    for (int i = 0; i < p.size(); ++i) l.transform << p[i] / n[i];
    l.fit = linfit(p, l.transform);
    if (!l.fit.ok || l.fit.slope <= 0) return l;
    const double s = l.fit.slope, i = l.fit.intercept;
    l.vm = 1.0 / s;
    l.area = areaPerCm3Stp(csa) / s;
    l.b = i != 0 ? s / i : INFINITY;
    l.areaErr = l.area * l.fit.slopeErr / s;
    l.ok = true;
    return l;
}

CurveParams defaultParams(Curve c) {
    switch (c) {
    case Curve::Halsey: return {3.54, -5.0, 0.333};
    case Curve::HarkinsJura: return {13.99, 0.034, 0.5};
    case Curve::Stsa: return {0.88, 6.45, 2.98};
    case Curve::BroekhoffDeBoer: return {-16.11, 0.1682, -0.1137};
    case Curve::Kjs: return {60.65, 0.03071, 0.3968};
    }
    return {0, 0, 0};
}

double thickness(Curve c, double x, const CurveParams& p) {
    switch (c) {
    case Curve::Halsey: return p.p1 * std::pow(p.p2 / std::log(x), p.p3);
    case Curve::HarkinsJura:
    case Curve::Kjs: return std::pow(p.p1 / (p.p2 - std::log10(x)), p.p3);
    case Curve::Stsa: return p.p1 * x * x + p.p2 * x + p.p3;
    case Curve::BroekhoffDeBoer: {
        // log10 x = p1/t² + p2 exp(p3 t), solved for t by bisection
        const double lx = std::log10(x);
        auto g = [&](double t) { return p.p1 / (t * t) + p.p2 * std::exp(p.p3 * t) - lx; };
        double lo = 1.0, hi = 2000.0;
        if (g(lo) > 0) return lo;
        if (g(hi) < 0) return hi;
        for (int k = 0; k < 200; ++k) {
            const double mid = 0.5 * (lo + hi);
            (g(mid) < 0 ? lo : hi) = mid;
        }
        return 0.5 * (lo + hi);
    }
    }
    return NAN;
}

QString curveName(Curve c) {
    switch (c) {
    case Curve::Halsey: return "halsey";
    case Curve::HarkinsJura: return "harkins-jura";
    case Curve::Stsa: return "stsa";
    case Curve::BroekhoffDeBoer: return "broekhoff-de-boer";
    case Curve::Kjs: return "kjs";
    }
    return {};
}

Curve curveFromName(const QString& name) {
    const QString n = name.toLower();
    if (n.startsWith("halsey")) return Curve::Halsey;
    if (n.startsWith("stsa") || n.startsWith("carbon")) return Curve::Stsa;
    if (n.startsWith("broek")) return Curve::BroekhoffDeBoer;
    if (n.startsWith("kjs")) return Curve::Kjs;
    return Curve::HarkinsJura;
}

TPlot tplot(const QVector<double>& x, const QVector<double>& n, Curve curve, double tmin, double tmax,
            double totalArea, double density) {
    TPlot r;
    QVector<double> tx, ny;
    for (int k = 0; k < x.size(); ++k) {
        const double t = x[k] > 0 && x[k] < 1 ? thickness(curve, x[k]) : NAN;
        r.t << t;
        if (t >= tmin && t <= tmax) {
            r.used << k;
            tx << t;
            ny << n[k];
        }
    }
    r.fit = linfit(tx, ny);
    if (!r.fit.ok) return r;
    r.externalArea = r.fit.slope * 1e10 * density / 1e6;
    r.microporeVolume = r.fit.intercept * density;
    if (!std::isnan(totalArea) && r.microporeVolume >= 0 && r.externalArea <= totalArea)
        r.microporeArea = totalArea - r.externalArea;
    r.ok = true;
    return r;
}

double kelvinRadius(double x, double a, double f) { return -a / ((1.0 + f) * std::log(x)); }

PoreVolume totalPoreVolume(const QVector<double>& x, const QVector<double>& n, double at, double density, Curve curve) {
    PoreVolume r;
    if (x.isEmpty()) return r;
    int j = 0;
    for (int k = 1; k < x.size(); ++k)
        if (std::abs(x[k] - at) < std::abs(x[j] - at)) j = k;
    r.x = x[j];
    r.n = n[j];
    r.volume = n[j] * density;
    r.maxDiameter = r.x > 0 && r.x < 1 ? 2.0 * (kelvinRadius(r.x) + thickness(curve, r.x)) : INFINITY;
    r.ok = true;
    return r;
}

namespace {
// The points BJH uses, from a branch ordered high to low pressure. Desorption ('xN-max'): from the highest-x point,
// keep a point only if x and N are both below the last kept one. Adsorption ('xN-prev'): keep a point if x and N are
// below its immediate predecessor. Points outside 0 < x < 1 or with N <= 0 are dropped first.
void selectDecreasing(const QVector<double>& x, const QVector<double>& n, bool prevRule, QVector<double>* xo,
                      QVector<double>* no) {
    QVector<QPair<double, double>> pts;
    for (int k = 0; k < x.size(); ++k)
        if (x[k] > 0 && x[k] < 1 && n[k] > 0) pts.append({x[k], n[k]});
    QVector<QPair<double, double>> out;
    if (prevRule) {
        for (int k = 0; k < pts.size(); ++k)
            if (k == 0 || (pts[k].first < pts[k - 1].first && pts[k].second < pts[k - 1].second)) out << pts[k];
    } else {
        int k0 = 0;
        for (int k = 1; k < pts.size(); ++k)
            if (pts[k].first > pts[k0].first) k0 = k;
        for (int k = k0; k < pts.size(); ++k)
            if (out.isEmpty() || (pts[k].first < out.last().first && pts[k].second < out.last().second)) out << pts[k];
    }
    for (const auto& p : out) {
        *xo << p.first;
        *no << p.second;
    }
}
}  // namespace

// Points that are not in the order collected, sorted by falling P/P0 (equal P/P0: the order given). The instrument's
// own small steps back stay as they are: the point rules above are made for them.
static void sortFalling(QVector<double>* x, QVector<double>* n) {
    bool ordered = true;
    double low = x->isEmpty() ? 0 : x->first();   // against the lowest so far: a rising list with small steps is out of order, too
    for (double v : *x) ordered = ordered && !(v > low + 0.02), low = std::min(low, v);
    if (ordered) return;
    QVector<QPair<double, double>> p;
    for (int i = 0; i < x->size(); ++i) p << qMakePair((*x)[i], (*n)[i]);
    std::stable_sort(p.begin(), p.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (int i = 0; i < p.size(); ++i) (*x)[i] = p[i].first, (*n)[i] = p[i].second;
}

Bjh bjh(QVector<double> x, QVector<double> n, Branch branch, Curve curve, double dmin, double dmax, double a, double f,
        double density, double radiusOffset, bool filmFromCurve) {
    Bjh res;
    if (branch == Branch::Adsorption) {
        std::reverse(x.begin(), x.end());
        std::reverse(n.begin(), n.end());
    } else {
        f = 0.0;
    }
    if (x.size() != n.size()) return res;
    sortFalling(&x, &n);
    QVector<double> pr, va;
    selectDecreasing(x, n, branch == Branch::Adsorption, &pr, &va);
    if (pr.size() < 2) return res;
    pr << 0.0;
    va << 0.0;
    QVector<double> vl, tw;
    for (int i = 0; i < pr.size(); ++i) {
        vl << va[i] * density;
        tw << (pr[i] > 0 ? thickness(curve, pr[i]) : 0.0);
    }
    struct Group { double davg, lp; int k; };
    QVector<double> rc{kelvinRadius(pr[0], a, f) + radiusOffset};
    QVector<Group> groups;
    for (int i = 0; i + 1 < pr.size(); ++i) {
        const double dv = vl[i] - vl[i + 1];
        double dtw = tw[i] - tw[i + 1];
        double vd = 0;
        for (const Group& g : groups) {
            const double r = g.davg / 2.0;
            vd += g.lp * M_PI * ((r + dtw) * (r + dtw) - r * r) * 1e-16;
        }
        bool haveNew = false;
        Group ng{};
        double rk1 = 0;
        if (!groups.isEmpty() && vd > dv && !(filmFromCurve && pr[i + 1] == 0.0)) {
            double saw = 0;
            for (const Group& g : groups) saw += M_PI * g.lp * g.davg * 1e-8;
            dtw = dv * 1e8 / saw;
        } else if (pr[i + 1] > 0.0 && dv - vd > 0.0) {
            const double vc = dv - vd;
            const double rk = kelvinRadius(pr[i], a, f) + radiusOffset;
            rk1 = kelvinRadius(pr[i + 1], a, f) + radiusOffset;
            const double davg = 2.0 * (rk + rk1) * rk * rk1 / (rk * rk + rk1 * rk1);
            const double pavg = std::exp(-a / ((1.0 + f) * (davg / 2.0 - radiusOffset)));
            const double dtd = thickness(curve, pavg) - tw[i + 1];
            const double csac = M_PI * (davg / 2.0 + dtd) * (davg / 2.0 + dtd) * 1e-16;
            ng = Group{davg + 2.0 * dtd, vc / csac, int(rc.size()) - 1};
            haveNew = true;
        } else if (groups.isEmpty()) {
            continue;
        }
        for (Group& g : groups) g.davg += 2.0 * dtw;
        for (double& r : rc) r += dtw;
        if (haveNew) {
            rc << rk1;
            groups << ng;
        }
    }
    // reported: the contiguous run from the first group with Davg <= dmax to the last with Davg >= dmin
    int k0 = -1, k1 = -1;
    for (int k = 0; k < groups.size(); ++k) {
        if (k0 < 0 && groups[k].davg <= dmax) k0 = k;
        if (groups[k].davg >= dmin) k1 = k;
    }
    double cv = 0, ca = 0;
    if (k0 >= 0 && k1 >= k0) {
        for (int gi = k0; gi <= k1; ++gi) {
            const Group& g = groups[gi];
            const double dh = 2.0 * rc[g.k], dl = 2.0 * rc[g.k + 1];
            const double vp = M_PI * g.lp * (g.davg / 2.0) * (g.davg / 2.0) * 1e-16;
            const double sa = M_PI * g.lp * g.davg * 1e-12;
            cv += vp;
            ca += sa;
            const double dd = dh - dl;
            const double lg = dl > 0 && dh > 0 ? std::log10(dh / dl) : NAN;
            res.rows.append({dh, dl, g.davg, vp, sa, cv, ca, dd ? vp / dd : NAN, lg ? vp / lg : NAN, dd ? sa / dd : NAN,
                             lg ? sa / lg : NAN});
        }
    }
    res.cumVolume = cv;
    res.cumArea = ca;
    res.avgDiameter = ca ? 4.0 * cv / ca * 1e4 : NAN;
    res.pointsUsed = int(pr.size()) - 1;
    res.ok = !res.rows.isEmpty();
    return res;
}

// ---------------------------------------------------------------- Dubinin

double gammaPoly(double y) {
    static const double b[8] = {-0.577191652, 0.988205891, -0.897056937, 0.918206857,
                                -0.756704078, 0.482199394, -0.193527818, 0.035868343};
    const double x = y - 1.0;
    double s = 1.0, p = 1.0;
    for (double k : b) s += k * (p *= x);
    return s;
}

Dubinin dubinin(const QVector<double>& x, const QVector<double>& n, bool astakhov, double exponent, bool optimise,
                double beta, double bathK, double csa, double density) {
    Dubinin d;
    d.astakhov = astakhov;
    QVector<double> lp1;
    for (int i = 0; i < x.size() && i < n.size(); ++i)
        if (x[i] > 0 && x[i] < 1 && n[i] > 0) {
            d.x << x[i];
            lp1 << std::log10(1.0 / x[i]);
            d.lv << std::log10(n[i]);
        }
    if (d.x.size() < 2) return d;
    QVector<double> pressures = d.x;
    std::sort(pressures.begin(), pressures.end());
    pressures.erase(std::unique(pressures.begin(), pressures.end(), [](double a, double b) { return b - a < 1e-9; }), pressures.end());
    d.optimised = astakhov && optimise && pressures.size() > 2;   // a line through two pressures fits with every exponent
    auto fit = [&](double e) {
        QVector<double> a;
        for (double v : lp1) a << std::pow(v, e);
        return linfit(a, d.lv);
    };
    double e = astakhov ? exponent : 2.0;
    if (d.optimised) {
        auto err = [&](double v) { return fit(v).interceptErr; };
        const double lo = 1.0, hi = 6.0;
        int best = 0;
        double bestErr = INFINITY;
        for (int k = 0; k <= 200; ++k) {
            const double v = err(lo + (hi - lo) * k / 200);
            if (v < bestErr) bestErr = v, best = k;
        }
        double a = lo + (hi - lo) * std::max(best - 1, 0) / 200, b = lo + (hi - lo) * std::min(best + 1, 200) / 200;
        const double g = (std::sqrt(5.0) - 1) / 2;
        while (b - a > 1e-5) {
            const double c = b - g * (b - a), dd = a + g * (b - a);
            if (err(c) <= err(dd)) b = dd;
            else a = c;
        }
        e = std::round((a + b) / 2 * 1e4) / 1e4;
    }
    d.exponent = e;
    d.fit = fit(e);
    if (!d.fit.ok) return d;
    for (double v : lp1) d.lp << std::pow(v, e);
    const double s = d.fit.slope;
    d.capacity = std::pow(10.0, d.fit.intercept);
    d.capacityErr = d.capacity * (std::pow(10.0, d.fit.interceptErr) - 1.0);
    d.volume = d.capacity * density;
    d.volumeErr = d.volume * (std::pow(10.0, d.fit.interceptErr) - 1.0);
    if (s < 0) d.energy = 2.303 * kGasConstantKJ * bathK / std::pow(2.303 * -s, 1.0 / e) / beta;
    if (!astakhov) d.area = csa * d.capacity * kAvogadro / (kMolarVolume * 1e18);
    else if (s < 0) {
        const double be = beta * d.energy, q = 3 * e, g = gammaPoly((q + 1) / q), k = kMedekK / be;
        const double cube = std::cbrt(k);   // nm
        d.modeWidthNm = 2 * std::pow(q / (q + 1), 1.0 / q) * cube;
        d.meanWidthNm = 2 * cube / g;
        d.maxDvdD = 0.5 * (q + 1) * d.volume * std::pow((q + 1) / q, 1.0 / q) / cube * std::exp(-(q + 1) / q);
        d.area = 2000.0 * d.volume / cube * g;
        for (int i = 0; i < d.x.size(); ++i) {
            const double den = d.lv[i] * std::log(10.0) + std::log(density) - std::log(d.volume);   // ln W − ln W0
            if (den >= 0) {
                d.widthNm << NAN;
                d.dVdD << NAN;
                continue;
            }
            const double kn = std::pow(k, e), di = 2 * std::pow(-kn / den, 1.0 / q);
            d.widthNm << di;
            d.dVdD << 0.5 * d.volume * q * kn * std::pow(di / 2, -(q + 1)) * std::exp(-kn * std::pow(di / 2, -q));
        }
    }
    d.ok = std::isfinite(d.capacity);
    return d;
}

// ---------------------------------------------------------------- Akima, MP

QVector<double> akima(const QVector<double>& x, const QVector<double>& y, const QVector<double>& at) {
    const int n = int(x.size());
    QVector<double> out;
    if (n < 2 || y.size() != n) return out;
    QVector<double> m(n - 1);
    for (int k = 0; k < n - 1; ++k) m[k] = (y[k + 1] - y[k]) / (x[k + 1] - x[k]);
    QVector<double> t(n);
    if (n == 2) t[0] = t[1] = m[0];
    else {
        QVector<double> mm;
        mm << 3 * m[0] - 2 * m[1] << 2 * m[0] - m[1] << m << 2 * m[n - 2] - m[n - 3] << 3 * m[n - 2] - 2 * m[n - 3];
        for (int k = 0; k < n; ++k) {
            const double a = mm[k], b = mm[k + 1], c = mm[k + 2], d = mm[k + 3];
            const double w1 = std::abs(d - c), w2 = std::abs(b - a);
            t[k] = w1 + w2 == 0 ? (b + c) / 2 : (w1 * b + w2 * c) / (w1 + w2);
        }
    }
    for (double v : at) {
        int k = 0;
        while (k < n - 2 && x[k + 1] <= v) ++k;
        const double h = x[k + 1] - x[k], u = v - x[k];
        const double p2 = (3 * m[k] - 2 * t[k] - t[k + 1]) / h, p3 = (t[k] + t[k + 1] - 2 * m[k]) / (h * h);
        out << y[k] + t[k] * u + p2 * u * u + p3 * u * u * u;
    }
    return out;
}

Mp mpMethod(const QVector<double>& x, const QVector<double>& n, Curve curve, double step, double density) {
    Mp r;
    QVector<QPair<double, double>> pts;
    for (int i = 0; i < x.size() && i < n.size(); ++i)
        if (x[i] > 0 && x[i] < 1) pts << qMakePair(thickness(curve, x[i]), n[i]);
    std::sort(pts.begin(), pts.end());
    // points measured at the same P/P0 count once, with their mean: the slope between them has no meaning
    QVector<double> t, v;
    int same = 0;
    for (const auto& p : pts) {
        if (!t.isEmpty() && p.first - t.last() < 1e-3) {   // Å
            v.last() += (p.second - v.last()) / ++same;
            continue;
        }
        t << p.first;
        v << p.second;
        same = 1;
    }
    if (t.size() < 2) return r;
    QVector<double> grid{t.first()};
    while (grid.last() + step <= t.last() + 1e-9) grid << grid.last() + step;
    const QVector<double> vs = akima(t, v, grid);
    double prev = std::max(0.0, v.first() * density * 1e-6 / (t.first() * 1e-10));   // the line from the origin
    for (int k = 1; k < grid.size(); ++k) {
        double s = (vs[k] - vs[k - 1]) * density * 1e-6 / ((grid[k] - grid[k - 1]) * 1e-10);
        s = std::max(0.0, std::min(s, prev));
        MpRow row;
        row.radius = (grid[k] + grid[k - 1]) / 2;
        row.area = prev - s;
        row.volume = row.area * 1e4 * row.radius * 1e-8;
        r.cumArea += row.area;
        r.cumVolume += row.volume;
        row.cumArea = r.cumArea;
        row.cumVolume = r.cumVolume;
        row.dAdR = row.area / step;
        row.dVdR = row.volume / step;
        row.remaining = s;
        r.rows << row;
        prev = s;
    }
    r.ok = !r.rows.isEmpty();
    return r;
}

AlphaS alphaS(const QVector<double>& x, const QVector<double>& n, Curve curve, double lo, double hi, double density) {
    AlphaS a;
    const double t04 = thickness(curve, 0.4);
    QVector<double> fx, fy;
    for (int i = 0; i < x.size() && i < n.size(); ++i) {
        const double v = x[i] > 0 && x[i] < 1 ? thickness(curve, x[i]) / t04 : NAN;
        a.alpha << v;
        if (std::isfinite(v) && v >= lo - 1e-12 && v <= hi + 1e-12) {
            a.used << i;
            fx << v;
            fy << n[i];
        }
    }
    a.fit = linfit(fx, fy);
    if (!a.fit.ok) return a;
    a.microporeVolume = a.fit.intercept * density;
    a.externalArea = a.fit.slope / t04 * 1e4 * density;
    a.ok = true;
    return a;
}

}  // namespace sorb::calc
