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
    for (int i = 0; i < x.size(); ++i) b.transform << x[i] / ((1.0 - x[i]) * n[i]);
    b.fit = linfit(x, b.transform);
    if (!b.fit.ok) return b;
    const double s = b.fit.slope, i = b.fit.intercept;
    if (s + i <= 0) return b;
    b.vm = 1.0 / (s + i);
    b.area = areaPerCm3Stp(csa) * b.vm;
    b.c = i != 0 ? (s + i) / i : INFINITY;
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
    }
    return {0, 0, 0};
}

double thickness(Curve c, double x, const CurveParams& p) {
    switch (c) {
    case Curve::Halsey: return p.p1 * std::pow(p.p2 / std::log(x), p.p3);
    case Curve::HarkinsJura: return std::pow(p.p1 / (p.p2 - std::log10(x)), p.p3);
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
    }
    return {};
}

Curve curveFromName(const QString& name) {
    const QString n = name.toLower();
    if (n.startsWith("halsey")) return Curve::Halsey;
    if (n.startsWith("stsa") || n.startsWith("carbon")) return Curve::Stsa;
    if (n.startsWith("broek")) return Curve::BroekhoffDeBoer;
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

Bjh bjh(QVector<double> x, QVector<double> n, Branch branch, Curve curve, double dmin, double dmax, double a, double f,
        double density) {
    Bjh res;
    if (branch == Branch::Adsorption) {
        std::reverse(x.begin(), x.end());
        std::reverse(n.begin(), n.end());
    } else {
        f = 0.0;
    }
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
    QVector<double> rc{kelvinRadius(pr[0], a, f)};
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
        if (!groups.isEmpty() && vd > dv) {
            double saw = 0;
            for (const Group& g : groups) saw += M_PI * g.lp * g.davg * 1e-8;
            dtw = dv * 1e8 / saw;
        } else if (pr[i + 1] > 0.0 && dv - vd > 0.0) {
            const double vc = dv - vd;
            const double rk = kelvinRadius(pr[i], a, f);
            rk1 = kelvinRadius(pr[i + 1], a, f);
            const double davg = 2.0 * (rk + rk1) * rk * rk1 / (rk * rk + rk1 * rk1);
            const double pavg = std::exp(-2.0 * a / ((1.0 + f) * davg));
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

}  // namespace sorb::calc
