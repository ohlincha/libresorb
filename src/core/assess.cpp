#include "core/assess.h"

#include "core/calc.h"

#include <QHash>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace sorb::calc {

namespace {

struct Curve2 {
    QVector<double> x, n;   // sorted by x
};

Curve2 sorted(const QVector<double>& x, const QVector<double>& n) {
    QVector<int> k;
    for (int i = 0; i < x.size() && i < n.size(); ++i)
        if (x[i] > 0 && std::isfinite(n[i])) k << i;
    std::stable_sort(k.begin(), k.end(), [&](int a, int b) { return x[a] < x[b]; });
    Curve2 c;
    for (int i : k) c.x << x[i], c.n << n[i];
    return c;
}

// N at P/P0 = at, linear between points; NAN outside the measured range
double at(const Curve2& c, double x) {
    if (c.x.isEmpty() || x < c.x.first() - 1e-12 || x > c.x.last() + 1e-12) return NAN;
    for (int i = 1; i < c.x.size(); ++i)
        if (x <= c.x[i]) {
            const double d = c.x[i] - c.x[i - 1];
            return d > 0 ? c.n[i - 1] + (c.n[i] - c.n[i - 1]) * (x - c.x[i - 1]) / d : c.n[i];
        }
    return c.n.last();
}

// the first P/P0 at which N reaches `target`; NAN if never or already at the first point
double reach(const Curve2& c, double target) {
    if (c.x.isEmpty() || c.n.first() >= target) return NAN;
    for (int i = 1; i < c.x.size(); ++i)
        if (c.n[i] >= target) {
            const double d = c.n[i] - c.n[i - 1];
            return d > 0 ? c.x[i - 1] + (c.x[i] - c.x[i - 1]) * (target - c.n[i - 1]) / d : c.x[i];
        }
    return NAN;
}

QString pct(double f) { return QString::number(100.0 * f, 'f', 0) + " %"; }

}  // namespace

// ---------------------------------------------------------------- BET consistency

QString BetRange::failed() const {
    QStringList f;
    if (!c1) f << "1";
    if (!c2) f << "2";
    if (!c3) f << "3";
    if (!c4) f << "4";
    return f.join(", ");
}

BetCheck betConsistency(const QVector<double>& x, const QVector<double>& n, const QVector<int>& use, double csa,
                        int minPoints, double tolerance, double maxX, double minR2) {
    BetCheck out;
    QVector<int> ord;
    for (int i = 0; i < x.size(); ++i)
        if (x[i] > 0 && x[i] < 1) ord << i;
    std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return x[a] < x[b]; });
    if (ord.size() < 2) return out;
    const Curve2 iso = sorted(x, n);
    // criterion 2: N(1 − x) rises from the first point up to position kmax
    int kmax = 0;
    double peak = n[ord[0]] * (1 - x[ord[0]]);
    while (kmax + 1 < ord.size()) {
        const double next = n[ord[kmax + 1]] * (1 - x[ord[kmax + 1]]);
        if (!(next > peak) && x[ord[kmax + 1]] - x[ord[kmax]] >= 1e-6) break;   // (measured twice at one P/P0: no end of the rise)
        peak = std::max(peak, next), ++kmax;
    }
    out.riseEndX = x[ord[kmax]];
    auto evaluate = [&](const QVector<int>& pos) {   // positions in ord, ascending
        BetRange r;
        QVector<double> bx, bn;
        for (int p : pos) bx << x[ord[p]], bn << n[ord[p]];
        r.from = ord[pos.first()];
        r.to = ord[pos.last()];
        r.lo = bx.first();
        r.hi = bx.last();
        r.n = int(pos.size());
        const Bet b = bet(bx, bn, csa);
        r.c2 = pos.last() <= kmax;
        if (!b.ok) return r;
        r.area = b.area;
        r.c = b.c;
        r.r = b.fit.r;
        r.c1 = b.c > 0 && b.fit.intercept > 0;
        r.xmBet = r.c1 ? 1.0 / (std::sqrt(b.c) + 1.0) : NAN;
        r.xmIso = reach(iso, b.vm);
        r.c3 = std::isfinite(r.xmIso) && r.xmIso >= r.lo - 1e-9 && r.xmIso <= r.hi + 1e-9;
        r.c4 = r.c1 && std::isfinite(r.xmIso) && r.xmIso > 0 && std::abs(r.xmBet - r.xmIso) / r.xmIso <= tolerance;
        return r;
    };
    QVector<int> cur;
    for (int p = 0; p < ord.size(); ++p)
        if (use.contains(ord[p])) cur << p;
    if (cur.size() >= 2) out.current = evaluate(cur);
    for (int a = 0; a <= kmax; ++a)
        for (int b = a + minPoints - 1; b <= kmax; ++b) {
            QVector<int> pos(b - a + 1);
            std::iota(pos.begin(), pos.end(), a);
            if (x[ord[b]] > maxX + 1e-9) break;
            const BetRange r = evaluate(pos);
            if (r.ok() && r.r * r.r >= minR2) out.valid << r;
        }
    for (int i = 0; i < out.valid.size(); ++i) {
        if (out.best < 0) {
            out.best = i;
            continue;
        }
        const BetRange& r = out.valid[i];
        const BetRange& b = out.valid[out.best];
        const double er = std::abs(r.xmBet - r.xmIso) / r.xmIso, eb = std::abs(b.xmBet - b.xmIso) / b.xmIso;
        if (r.n > b.n || (r.n == b.n && er < eb)) out.best = i;
    }
    return out;
}

// ---------------------------------------------------------------- loop closure

Closure closure(const QVector<double>& ax, const QVector<double>& an, const QVector<double>& dx,
                const QVector<double>& dn, const QString& adsorptive, double bathK) {
    Closure c;
    const Curve2 ads = sorted(ax, an);
    Curve2 des = sorted(dx, dn);
    if (ads.x.size() < 3 || des.x.size() < 2) return c;
    c.desorption = true;
    const QString g = adsorptive.toLower();
    if ((g == "n2" || g.startsWith("nitrogen")) && bathK > 70 && bathK < 82) {
        c.limitLo = 0.40, c.limitHi = 0.50;
    } else if ((g == "ar" || g.startsWith("argon")) && bathK > 82 && bathK < 92) {
        c.limitLo = 0.36, c.limitHi = 0.45;
    } else {
        c.limitLo = c.limitHi = 0;   // no known limit: no forced-closure check
    }
    const double top = *std::max_element(ads.n.begin(), ads.n.end());
    const double tol = std::max(0.015 * top, 0.05);
    // walk down the desorption branch: the loop is open while desorption lies above adsorption
    QVector<double> gx, gap;
    for (int i = des.x.size() - 1; i >= 0; --i) {
        const double a = at(ads, des.x[i]);
        if (!std::isfinite(a)) continue;
        gx << des.x[i];
        gap << des.n[i] - a;
    }
    if (gap.isEmpty()) return c;
    int open = 0;
    for (double v : gap) {
        c.maxGap = std::max(c.maxGap, v);
        if (v > tol) ++open;
    }
    c.hysteresis = (open >= 2 || c.maxGap > 4 * tol) && c.maxGap > 0.03 * top;   // a loop of at least 3 %
    if (!c.hysteresis) return c;
    int last = -1;   // the lowest point of the first open run
    for (int i = 0; i < gap.size(); ++i) {
        if (gap[i] > tol) last = i;
        else if (last >= 0) break;
    }
    if (last < 0) return c;
    if (last + 1 >= gap.size()) {
        c.open = true;
        c.closeX = gx[last];
        return c;
    }
    const double xo = gx[last], go = gap[last], xc = gx[last + 1], gc = gap[last + 1];
    c.closeX = go != gc ? std::clamp(xc + (xo - xc) * (0.0 - gc) / (go - gc), xc, xo) : xc;
    // abrupt: the loop shrinks from half its height to closed within 0.06 in P/P0
    double x50 = NAN;
    for (int i = 0; i <= last; ++i)
        if (gap[i] >= 0.5 * c.maxGap) x50 = gx[i];
    if (c.limitHi > 0)
        c.forced = c.closeX >= c.limitLo - 0.02 && c.closeX <= c.limitHi && std::isfinite(x50) && x50 - c.closeX <= 0.06;
    return c;
}

// ---------------------------------------------------------------- IUPAC classification

QString Classification::summary() const {
    if (type.isEmpty()) return {};
    QString s = "Type " + type;
    if (!hysteresis.isEmpty() && hysteresis != "none") s += " · " + hysteresis;
    if (tentative) s += " (tentative)";
    return s;
}

Classification classify(const QVector<double>& ax, const QVector<double>& an, const QVector<double>& dx,
                        const QVector<double>& dn, const Closure& cl, double betC) {
    Classification k;
    const Curve2 ads = sorted(ax, an);
    if (ads.x.size() < 5 || ads.x.last() < 0.8) {
        k.notes << "Isotherm type not known: fewer than 5 adsorption points up to P/P₀ 0.8.";
        return k;
    }
    // the plateau is judged from P/P0 0.90 to 0.95: above 0.95 condensation between particles often adds a rise
    const double xtop = ads.x.last(), x95 = std::min(0.95, xtop);
    const double ntop = at(ads, x95), nlast = ads.n.last();
    if (!(ntop > 0)) {
        k.notes << "Isotherm type not known: quantity adsorbed not above zero.";
        return k;
    }
    const double n01 = at(ads, 0.1), n03 = at(ads, 0.3), n09 = at(ads, x95 - 0.05);
    const double f01 = n01 / ntop;
    const double rise = (ntop - n09) / ntop;
    const bool plateau = rise < 0.04;
    const bool levels = rise < 0.07;
    const double r13 = n01 / n03;
    const bool convex = (std::isfinite(r13) && r13 < 0.30) || (betC > 0 && betC < 2.5);
    const double loop = cl.maxGap / ntop;
    const bool loopSig = cl.hysteresis;
    // a pore-filling step: a steep stretch (P/P0 0.15–0.6) followed by clearly flatter slopes up to 0.85, at least
    // 10 % of the uptake. A Type II isotherm only gets steeper with pressure.
    bool step = false;
    double stepX = NAN;
    {
        QVector<double> s, x0, x1, dN;
        for (int i = 1; i < ads.x.size(); ++i)
            if (ads.x[i - 1] >= 0.15 && ads.x[i] <= 0.85 && ads.x[i] - ads.x[i - 1] > 0.005) {
                s << (ads.n[i] - ads.n[i - 1]) / (ads.x[i] - ads.x[i - 1]);
                x0 << ads.x[i - 1];
                x1 << ads.x[i];
                dN << ads.n[i] - ads.n[i - 1];
            }
        int im = -1;
        for (int i = 0; i < s.size(); ++i)
            if (0.5 * (x0[i] + x1[i]) <= 0.6 && (im < 0 || s[i] > s[im])) im = i;
        if (im >= 0) {
            // the steep stretch around the steepest interval, its mean slope, and the median slope after it
            int a = im, b = im;
            while (a > 0 && s[a - 1] > 0.5 * s[im]) --a;
            while (b + 1 < s.size() && s[b + 1] > 0.5 * s[im]) ++b;
            const double height = std::accumulate(dN.begin() + a, dN.begin() + b + 1, 0.0);
            const double mean = height / (x1[b] - x0[a]);
            QVector<double> rest = s.mid(b + 1);
            std::sort(rest.begin(), rest.end());
            const double after = rest.size() >= 3 ? rest[rest.size() / 2] : NAN;
            step = std::isfinite(after) && mean > 2.0 * std::max(after, 0.0) && height >= 0.10 * ntop;
            stepX = 0.5 * (x0[im] + x1[im]);
        }
    }
    k.tentative = ads.x.size() < 10 || ads.x.first() > 0.1 || xtop < 0.95;

    if (std::isfinite(f01)) k.notes << "Adsorbed up to P/P₀ 0.1: " + pct(f01) + " of the largest quantity adsorbed.";
    else k.notes << "No point below P/P₀ 0.1: adsorption at low pressure not known.";
    k.notes << QStringLiteral("Quantity adsorbed rises by %3 from P/P₀ %1 to %2%4.").arg(x95 - 0.05, 0, 'f', 2).arg(x95, 0, 'f', 2).arg(pct(rise))
                   .arg(plateau ? " (a plateau)" : "");
    if (xtop > 0.97 && (nlast - ntop) / ntop > 0.05)
        k.notes << QStringLiteral("Quantity adsorbed rises by %1 above P/P₀ 0.95: condensation between particles.").arg(pct((nlast - ntop) / ntop));
    if (std::isfinite(betC)) k.notes << "BET C: " + QString::number(betC, 'f', 1) + ".";
    if (!cl.desorption) k.notes << "No desorption branch: hysteresis not known.";
    else if (!loopSig) k.notes << "Adsorption and desorption agree: no hysteresis loop.";
    else if (cl.open) k.notes << QStringLiteral("Loop still open at P/P₀ %1: swelling, chemisorption or points not at equilibrium.").arg(cl.closeX, 0, 'f', 2);
    else k.notes << QStringLiteral("Loop height %1 of the largest quantity adsorbed; loop closes at P/P₀ %2%3.")
                        .arg(pct(loop)).arg(cl.closeX, 0, 'f', 2).arg(cl.forced ? ", abruptly (cavitation limit)" : "");

    const bool f01known = std::isfinite(f01);
    if (f01known && f01 >= 0.7 && plateau && !loopSig) {
        k.type = "I";
        const double n005 = at(ads, 0.05), n05 = at(ads, 0.5);
        if (std::isfinite(n005) && n05 > 0) k.type = n005 / n05 >= 0.9 ? "Ia" : "Ib";
    } else if (convex) {
        k.type = loopSig && levels ? "V" : "III";
    } else if (step) {   // capillary condensation: with hysteresis around the step IVa, reversible IVb
        k.type = loopSig && !cl.open && cl.closeX <= stepX + 0.1 ? "IVa" : "IVb";
        k.notes << QStringLiteral("Pore-filling step near P/P₀ %1.").arg(stepX, 0, 'f', 2);
    } else if (f01known && f01 >= 0.4 && !plateau) {
        k.type = "I + II";
    } else if (levels && loopSig) {
        k.type = "IVa";
    } else {
        k.type = "II";
    }

    // hysteresis
    if (!cl.desorption) {
        k.hysteresis.clear();
    } else if (!loopSig) {
        k.hysteresis = "none";
    } else if (!plateau) {
        k.hysteresis = f01known && f01 >= 0.4 ? "H4" : "H3";
    } else {
        const Curve2 des = sorted(dx, dn);
        const double nc = at(ads, cl.closeX);
        const double h = ntop - nc;
        auto width = [&](const Curve2& c) {
            const double a = reach(c, nc + 0.2 * h), b = reach(c, nc + 0.8 * h);
            return std::isfinite(a) && std::isfinite(b) ? b - a : NAN;
        };
        const double wd = width(des), wa = width(ads);
        const double mid = reach(des, nc + 0.5 * h);
        // two separate steep stretches on desorption, each a good part of the loop
        int groups = 0;
        {
            double maxS = 0;
            QVector<double> s, dN;
            for (int i = 1; i < des.x.size(); ++i) {
                if (des.x[i - 1] < cl.closeX - 0.02 || des.x[i] <= des.x[i - 1]) {
                    s << 0;
                    dN << 0;
                    continue;
                }
                s << (des.n[i] - des.n[i - 1]) / (des.x[i] - des.x[i - 1]);
                dN << des.n[i] - des.n[i - 1];
                maxS = std::max(maxS, s.last());
            }
            double acc = 0;
            bool in = false;
            for (int i = 0; i < s.size(); ++i) {
                if (s[i] > 0.4 * maxS) {
                    acc += dN[i];
                    in = true;
                } else if (in) {
                    if (acc >= 0.15 * h) ++groups;
                    acc = 0;
                    in = false;
                }
            }
            if (in && acc >= 0.15 * h) ++groups;
        }
        if (groups >= 2) k.hysteresis = "H5";
        else if (std::isfinite(wd) && std::isfinite(wa) && wd <= 0.12 && wa <= 0.15 && wa <= 1.8 * wd && !cl.forced)
            k.hysteresis = "H1";
        else if (std::isfinite(wd) && std::isfinite(wa) && wd < 0.6 * wa)
            k.hysteresis = cl.forced || (std::isfinite(mid) && cl.limitHi > 0 && mid <= cl.limitHi + 0.03) ? "H2a" : "H2b";
        else {
            k.hysteresis = "H1";
            k.tentative = true;
        }
    }

    static const QHash<QString, QString> typeText{
        {"Ia", "Microporous: narrow micropores (below about 1 nm)."},
        {"Ib", "Microporous: wider micropores and possibly narrow mesopores (below about 2.5 nm)."},
        {"I", "Microporous."},
        {"II", "Non-porous or macroporous: unrestricted multilayer adsorption."},
        {"III", "Non-porous or macroporous, with weak adsorbent–adsorbate interaction."},
        {"IVa", "Mesoporous: capillary condensation with hysteresis (pores wider than about 4 nm)."},
        {"IVb", "Mesoporous: narrow mesopores (below about 4 nm), reversible condensation."},
        {"V", "Porous, with weak adsorbent–adsorbate interaction."},
        {"I + II", "Micropores together with mesopores or macropores."}};
    static const QHash<QString, QString> loopText{
        {"H1", "Loop H1: a narrow range of uniform, open mesopores."},
        {"H2a", "Loop H2a: pore blocking or cavitation in pores with narrow necks."},
        {"H2b", "Loop H2b: pore blocking, necks of a wide range of sizes."},
        {"H3", "Loop H3: aggregates of plate-like particles, or macropores not filled with condensate."},
        {"H4", "Loop H4: aggregated crystals or slit-shaped pores, with micropores."},
        {"H5", "Loop H5: open and partially blocked mesopores together."}};
    k.reading = typeText.value(k.type);
    if (loopText.contains(k.hysteresis)) k.reading += " " + loopText.value(k.hysteresis);

    const QString t = k.type;
    if (t.startsWith("I") && !t.startsWith("IV") && t != "II" && t != "III" && t != "I + II") {   // I, Ia, Ib
        k.suited << "BET" << "t-plot" << "αs" << "Dubinin" << "NLDFT";
        k.notSuited << "BJH";
        k.notes << "BET: use the ISO 9277 range (BET tab).";
    } else if (t == "I + II") {
        k.suited << "BET" << "t-plot" << "αs" << "Dubinin" << "NLDFT";
        k.notSuited << "Langmuir";
        k.notes << "BET: use the ISO 9277 range (BET tab).";
    } else if (t == "II") {
        k.suited << "BET" << "t-plot" << "αs";
        k.notSuited << "Langmuir" << "Dubinin" << "MP";
        if (loopSig) k.suited << "BJH" << "NLDFT";   // condensation in mesopores or wide pores: the adsorption branch is usable
        else k.notSuited << "BJH" << "NLDFT";
    } else if (t == "III") {
        k.suited << "t-plot";
        k.notSuited << "BET" << "Langmuir" << "BJH" << "Dubinin" << "MP" << "NLDFT";
        k.notes << "BET area not reliable with C below about 2.";
    } else if (t.startsWith("IV")) {
        k.suited << "BET" << "BJH" << "NLDFT" << "t-plot" << "αs";
        k.notSuited << "Langmuir" << "Dubinin" << "MP";
    } else if (t == "V") {
        k.suited << "BJH";
        k.notSuited << "BET" << "Langmuir" << "Dubinin" << "MP";
    }
    if (cl.forced)
        k.notes << QStringLiteral("BJH: use the adsorption branch. The desorption step near P/P₀ %1 is cavitation, not a pore size.").arg(cl.closeX, 0, 'f', 2);
    return k;
}

}  // namespace sorb::calc
