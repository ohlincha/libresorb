#include "core/report.h"

#include "core/material.h"

#include <QJsonArray>

namespace sorb {

// The assessment: plain statements a scientist would make about the measurement, each with what to do.
// Thresholds: kMinTubeArea (N₂ BET below about 1 m² in the tube is unreliable), 3 % for "the BET area stands".
static constexpr double kMinTubeArea = 1.0;   // m²

static QVector<Report::Advice> assess(const Sample& s, const Report& r) {
    QVector<Report::Advice> out;
    auto info = [&](const QString& t) { out << Report::Advice{false, t}; };
    auto warn = [&](const QString& t) { out << Report::Advice{true, t}; };
    auto f = [](double v, int d) { return QString::number(v, 'f', d); };
    const calc::Classification& k = r.iupac;
    const QString t = k.type;
    const bool micro = t == "I" || t == "Ia" || t == "Ib" || t == "I + II";
    // 0. points that may be another sample's
    if (!s.uncertain.isEmpty())
        warn(QStringLiteral("Do not report these points until it is settled whose they are. %1. "
                            "Compare them with the results of the analysis started then.").arg(s.uncertain));
    // a measurement that failed
    double nmin = 0, nmax = 0;
    for (double v : r.adsN) nmin = std::min(nmin, v), nmax = std::max(nmax, v);
    if (!r.adsN.isEmpty() && (nmin < -0.01 || nmax <= 0)) {
        warn(QStringLiteral("Quantity adsorbed negative (down to %1 cm³ STP per g): results not usable. Check the free space and the seals, then repeat the analysis.").arg(f(nmin, 3)));
        return out;
    }
    // 1. what the isotherm is
    if (t.isEmpty()) {
        warn(k.notes.value(0) + " Measure up to P/P₀ 0.99.");
    } else {
        info(k.summary() + ". " + k.reading);
    }
    // 1b. what the material needs
    const MaterialKind& m = material(s.material);
    double degasMax = NAN;
    if (s.degasEnd.isValid() || !s.source.isEmpty())   // degassed here, or the file records the degas
        for (const DegasStage& st : s.degas.stages) degasMax = std::isnan(degasMax) ? st.temp : std::max(degasMax, st.temp);
    if (std::isfinite(degasMax) && m.maxDegasC > 0 && degasMax > m.maxDegasC)
    {
        const QString why = m.id == "polymer"     ? QStringLiteral("polymers and resins soften")
                            : m.id == "clay"      ? QStringLiteral("clays lose interlayer and structural water")
                            : m.id == "cellulose" ? QStringLiteral("cellulose and lignin begin to change")
                                                  : QStringLiteral("ferrihydrite and goethite transform");
        warn(QStringLiteral("Degassed at %1 °C, but %2 above about %3 °C: BET area may be wrong. Degas below %3 °C, for longer.")
                 .arg(f(degasMax, 0), why, f(m.maxDegasC, 0)));
    }
    if (std::isfinite(degasMax) && m.minDegasC > 0 && degasMax < m.minDegasC)
        warn(QStringLiteral("Degassed at %1 °C, zeolites hold water up to about 300 °C: micropore volume and BET area probably too low. Degas at 300 to 350 °C.").arg(f(degasMax, 0)));
    if (m.id == "carbon" && micro)
        info("Carbon: pores below about 0.7 nm are not measured with N₂ at 77 K. Measure them with CO₂ at 273 K.");
    else if (m.id == "zeolite")
        info("Zeolite: NLDFT pore widths are approximate (no zeolite kernel). Measure with argon at 87 K for micropore widths.");
    else if (m.id == "mof")
        info("MOF: NLDFT pore widths are approximate (no MOF kernel); use the micropore volume. Report the activation with the BET area.");
    else if (m.id == "clay")
        info("Clay: BJH and NLDFT pore sizes are approximate (slit-shaped pores). The BET area does not include the interlayer space.");
    else if (m.id == "cellulose")
        info("Cellulose: the BET area depends on the drying. Report the drying method with the BET area.");
    else if (m.id == "polymer" && r.closure.open)
        info("Polymer: the open loop may be swelling of the sample in N₂.");
    // 2. surface in the tube
    const double mass = s.mass();
    if (r.bet.valid && mass > 0 && r.bet.area > 0) {
        const double tube = mass * r.bet.area;
        if (tube < kMinTubeArea)
            warn(QStringLiteral("Only %1 m² of sample surface in the tube (%2 g × %3 m²/g), at least %4 m² needed: BET area not reliable. Use at least %5 g, or measure with krypton.")
                     .arg(f(tube, 2), f(mass, 4), f(r.bet.area, 2), f(kMinTubeArea, 0),
                          f(std::ceil(kMinTubeArea / r.bet.area * 10.0) / 10.0, 1)));
        else
            info(QStringLiteral("%1 m² of sample surface in the tube: enough for N₂.").arg(f(tube, 1)));
    }
    // 3. the BET area
    auto betNotValid = [&] {
        const calc::BetCheck& b = r.betCheck;
        const QString what = r.bet.ok ? QStringLiteral("BET C not positive") : r.bet.fit.ok ? QStringLiteral("BET line: slope + intercept not positive") : QStringLiteral("No BET line: all points at the same P/P₀");
        if (b.best >= 0) {
            const calc::BetRange& g = b.valid[b.best];
            warn(what + QStringLiteral(": BET area not valid. Use P/P₀ %1 to %2 (BET tab, Use ISO 9277 range): BET area %3 m²/g.")
                            .arg(f(g.lo, 3), f(g.hi, 3), f(g.area, 2)));
        } else {
            warn(what + QStringLiteral(": BET area not valid. Set a BET range that ends at a lower P/P₀; if there are too few points, measure more below P/P₀ 0.1."));
        }
    };
    if (!r.bet.ok && r.betIdx.size() >= 2) betNotValid();
    if (r.bet.ok) {
        const calc::BetCheck& b = r.betCheck;
        if (!r.bet.valid) {
            betNotValid();
        } else if (b.current.ok()) {
            info(QStringLiteral("BET area %1 m²/g: BET range meets the ISO 9277 criteria.").arg(f(r.bet.area, 2)));
        } else if (b.best >= 0) {
            const calc::BetRange& g = b.valid[b.best];
            const double d = (g.area - r.bet.area) / r.bet.area;
            QString why = (b.current.failed().contains(',') ? "criteria " : "criterion ") + b.current.failed();
            if (!b.current.c2) why += QStringLiteral(" (N(1 − P/P₀) rises only up to P/P₀ %1)").arg(f(b.riseEndX, 3));
            if (std::abs(d) <= 0.03)
                info(QStringLiteral("BET area %1 m²/g is usable: BET range misses ISO 9277 %2, but a range that meets them gives %3 m²/g (%4 %).")
                         .arg(f(r.bet.area, 2), why, f(g.area, 2), QString::asprintf("%+.1f", 100 * d)));
            else
                warn(QStringLiteral("BET range misses ISO 9277 %1. Use P/P₀ %2 to %3 (BET tab, Use ISO 9277 range): BET area %4 m²/g instead of %5 m²/g.")
                         .arg(why, f(g.lo, 3), f(g.hi, 3), f(g.area, 2), f(r.bet.area, 2)));
        } else {
            warn("No BET range meets the ISO 9277 criteria. Report the BET area as approximate.");
        }
        if (r.bet.fit.n < 4)
            warn(QStringLiteral("Only %1 points in the BET range. Measure more points between P/P₀ 0.05 and 0.3.").arg(r.bet.fit.n));
        if (r.bet.c > 0 && r.bet.c < 2)
            warn("BET C below 2: BET area not reliable. Do not report it.");
    }
    // 4. micropores
    if (r.tplot.ok) {
        if (r.tplot.microporeVolume <= 0.0005)
            info(QStringLiteral("No micropores: t-plot micropore volume %1 cm³/g, zero within the error.")
                     .arg(f(r.tplot.microporeVolume, 5)));
        else
            info(QStringLiteral("Micropores: t-plot micropore volume %1 cm³/g.").arg(f(r.tplot.microporeVolume, 4)));
    }
    if (micro && !r.adsX.isEmpty() && *std::min_element(r.adsX.begin(), r.adsX.end()) > 0.01)
        warn("No points below P/P₀ 0.01: micropore widths (Dubinin, NLDFT) not reliable. Add low-pressure dosing.");
    // 5. pore sizes: BJH, honestly
    const bool loop = r.closure.hysteresis;
    if (!r.onlyN2.isEmpty()) {
        info("t-plot, αs, MP, BJH, NLDFT: " + r.onlyN2.left(1).toLower() + r.onlyN2.mid(1));
    } else if (!t.isEmpty()) {
        if ((t == "II" || t == "III") && !loop)
            warn("No mesopores: do not report BJH pore sizes. Measure macropores with mercury porosimetry or imaging.");
        else if (micro)
            warn("BJH not valid for micropores (below 2 nm). Use the t-plot, αs or Dubinin results.");
        else if (r.closure.forced)
            warn(QStringLiteral("Loop closes abruptly at P/P₀ %1 (cavitation): the BJH desorption peak near 4 nm is not a pore size. Use the BJH adsorption branch.").arg(f(r.closure.closeX, 2)));
        else if (loop && r.closure.closeX > 0.8 && !r.adsN.isEmpty() &&
                 r.closure.maxGap < 0.15 * *std::max_element(r.adsN.begin(), r.adsN.end())) {
            const double x = r.closure.closeX;
            const double d = 2.0 * (calc::kelvinRadius(x, s.method.gas.adsorbateFactor) + calc::thickness(calc::Curve::Halsey, x)) / 10.0;
            warn(QStringLiteral("Small loop, closes at P/P₀ %1: only pores wider than about %2 nm, such as voids between particles. Report BJH pore sizes as approximate.")
                     .arg(f(x, 2), f(d, 0)));
        } else if (loop && (k.hysteresis == "H3" || k.hysteresis == "H4"))
            info(QStringLiteral("Loop %1: condensation between particles or in wide pores. Use the BJH adsorption branch.").arg(k.hysteresis));
        else if (t.startsWith("IV") || loop)
            info("Mesopores: use BJH for the pore-size distribution (KJS thickness curve for silica).");
        if (!micro && t != "V" && !k.notSuited.isEmpty())
            info("Not valid for this isotherm: " + k.notSuited.join(", ") + ".");
    }
    // 6. measurement
    if (r.closure.open)
        warn(QStringLiteral("Loop still open at P/P₀ %1: sample swells, or points not at equilibrium. Use an equilibration interval longer than %2 s.")
                 .arg(f(r.closure.closeX, 2)).arg(s.method.equilS));
    if (r.desX.isEmpty() && !t.isEmpty())
        info("No desorption branch: hysteresis not known. Add desorption points for the pore shape.");
    if (!r.adsX.isEmpty() && *std::max_element(r.adsX.begin(), r.adsX.end()) < 0.95)
        warn("Isotherm ends below P/P₀ 0.95: total pore volume and isotherm type uncertain. Measure up to P/P₀ 0.99.");
    return out;
}

QVector<Stated> compareStated(const Sample& s, const Report& r) {
    QVector<Stated> v;
    auto add = [&](const char* part, const char* field, const QString& name, const QString& unit, double ours, bool same) {
        const QJsonValue x = s.stated[QLatin1String(part)].toObject()[QLatin1String(field)];
        if (x.isDouble()) v.append({QStringLiteral("%1.%2").arg(QLatin1String(part), QLatin1String(field)), name, unit, x.toDouble(), ours, same});
    };
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };
    const QString m2 = QStringLiteral("m²/g"), cm3 = QStringLiteral("cm³/g");
    // the same points: the first, the last and their number
    const QJsonObject b = s.stated["bet"].toObject(), t = s.stated["t_plot"].toObject();
    const bool bet = r.bet.ok && !r.betIdx.isEmpty() && r.betIdx.size() == b["points"].toInt() &&
                     near(r.adsX[r.betIdx.first()], b["from"].toDouble(), 1e-6) && near(r.adsX[r.betIdx.last()], b["to"].toDouble(), 1e-6);
    add("bet", "area_m2_g", "BET area", m2, r.bet.ok ? r.bet.area : NAN, bet);
    add("bet", "c", "BET C", {}, r.bet.ok ? r.bet.c : NAN, bet);
    add("bet", "monolayer_cm3_g", "BET monolayer", QStringLiteral("cm³ STP per g"), r.bet.ok ? r.bet.vm : NAN, bet);
    add("langmuir", "area_m2_g", "Langmuir area", m2, r.langmuir.ok ? r.langmuir.area : NAN, bet);
    const QString curve = t["curve"].toString() == "Harkins and Jura" ? "harkins-jura" : t["curve"].toString().toLower();
    const bool tp = curve == s.report.tCurve && near(s.report.tMin, t["from_A"].toDouble(), 1e-3) && near(s.report.tMax, t["to_A"].toDouble(), 1e-3);
    add("t_plot", "external_area_m2_g", "t-plot external area", m2, r.tplot.ok ? r.tplot.externalArea : NAN, tp);
    add("t_plot", "micropore_volume_cm3_g", "t-plot micropore volume", cm3, r.tplot.ok ? r.tplot.microporeVolume : NAN, tp);
    const char* part = s.report.bjhBranch == "adsorption" ? "bjh_adsorption" : "bjh_desorption";
    const QJsonObject j = s.stated[QLatin1String(part)].toObject();
    const bool bjh = j["curve"].toString() == s.report.bjhCurve && near(s.report.bjhMinNm, j["from_nm"].toDouble(), 1e-3) &&
                     near(s.report.bjhMaxNm, j["to_nm"].toDouble(), 1e-3);
    add(part, "volume_cm3_g", "BJH " + s.report.bjhBranch + " pore volume", cm3, r.bjh.ok ? r.bjh.cumVolume : NAN, bjh);
    add(part, "area_m2_g", "BJH " + s.report.bjhBranch + " pore area", m2, r.bjh.ok ? r.bjh.cumArea : NAN, bjh);
    add("total_pore_volume", "volume_cm3_g", "total pore volume", cm3, r.tpv.ok ? r.tpv.volume : NAN,
        r.tpv.ok && near(r.tpv.x, s.stated["total_pore_volume"].toObject()["x"].toDouble(), 1e-6));
    return v;
}

// one line of the assessment: the report's BET area beside ours, and what differs although calculated alike
static void assessStated(const Sample& s, Report* r) {
    QStringList differ;
    const Stated* area = nullptr;
    const QVector<Stated> all = compareStated(s, *r);
    for (const Stated& v : all) {
        if (v.key == "bet.area_m2_g") area = &v;
        // a volume near zero has no meaningful ratio: 0.001 cm³/g is less than any of these methods resolves
        const bool volume = v.unit == QStringLiteral("cm³/g") && std::abs(v.ours - v.stated) < 0.001;
        if (v.same && !volume && !(std::abs(v.difference()) <= 2))
            differ << QStringLiteral("%1 (report %2, here %3)").arg(v.name).arg(v.stated, 0, 'g', 4).arg(v.ours, 0, 'g', 4);
    }
    if (!differ.isEmpty())
        r->assessment << Report::Advice{true, QStringLiteral("Values differ from the instrument's report at the same settings: %1. Compare the points used.").arg(differ.join(", "))};
    if (!area || !std::isfinite(area->ours) || (area->same && !differ.filter("BET area").isEmpty())) return;
    const QJsonObject b = s.stated["bet"].toObject();
    const QString there = QStringLiteral("BET area in the instrument's report %1 m²/g").arg(area->stated, 0, 'g', 4);
    if (area->same)
        r->assessment << Report::Advice{false, there + QStringLiteral(", here %1 m²/g from the same points.").arg(area->ours, 0, 'g', 4)};
    else if (b.contains("from"))
        r->assessment << Report::Advice{false, there + QStringLiteral(" from P/P₀ %1 to %2, here %3 m²/g from the BET range set.")
                                                           .arg(b["from"].toDouble(), 0, 'f', 3).arg(b["to"].toDouble(), 0, 'f', 3).arg(area->ours, 0, 'g', 4)};
}

QString Report::betFault() const {
    if (betIdx.size() < 2) return adsX.isEmpty() ? QString() : QStringLiteral("fewer than 2 points in the BET range");
    if (!bet.fit.ok) return QStringLiteral("no BET line: all points at the same P/P₀");
    if (!bet.ok) return QStringLiteral("no BET area: slope + intercept not positive");
    return bet.valid ? QString() : QStringLiteral("not valid: BET C not positive");
}

// The thickness curves, the Kelvin factor and the NLDFT kernels are for nitrogen near its boiling point.
static QString onlyForN2(const Adsorptive& g) {
    const QString f = g.formula.trimmed().toUpper();
    const bool n2 = f.isEmpty() || f == "N2" || f == QStringLiteral("N₂") || f == "NITROGEN";
    if (n2 && std::abs(g.bathK - 77.35) <= 3) return {};
    return QStringLiteral("Not calculated for %1 at %2 K: thickness curves, Kelvin factor and NLDFT kernels are for N₂ at 77 K.")
        .arg(n2 ? QStringLiteral("N₂") : g.formula.trimmed()).arg(g.bathK, 0, 'f', 1);
}

Report computeReport(const Sample& s) {
    Report r;
    for (int i = 0; i < s.points.size(); ++i) {
        if (s.report.isExcluded(i)) continue;
        const Point& p = s.points[i];
        if (p.desorption) {
            r.desX << p.x;
            r.desN << p.n;
        } else {
            r.adsX << p.x;
            r.adsN << p.n;
            r.adsP << p.p;
        }
    }
    if (r.adsX.isEmpty()) return r;
    const ReportSettings& o = s.report;
    const double csa = s.method.gas.csa, den = s.method.gas.density;
    QVector<double> bx, bn, bp;
    for (int i = 0; i < r.adsX.size(); ++i)
        if (r.adsX[i] >= o.betLo - 1e-9 && r.adsX[i] <= o.betHi + 1e-9 && r.adsX[i] > 0 && r.adsX[i] < 1 && r.adsN[i] > 0) {
            r.betIdx << i;
            bx << r.adsX[i];
            bn << r.adsN[i];
            bp << r.adsP[i];
        }
    if (bx.size() >= 2) {
        r.bet = calc::bet(bx, bn, csa);
        r.single = calc::betSinglePoint(bx, bn, csa, 0.3);
        r.langmuir = calc::langmuir(bp, bn, csa);
        // krypton: no generally valid cross-section (IUPAC 2015: 0.17–0.23 nm² in use); ISO 9277 lists 0.202 nm²
        if (s.method.gas.formula.compare(QLatin1String("Kr"), Qt::CaseInsensitive) == 0 && r.bet.valid && r.bet.area > 0 && csa > 0 && std::abs(csa - 0.202) > 1e-6)
            r.betAreaIsoKr = r.bet.area * 0.202 / csa;
    }
    r.onlyN2 = onlyForN2(s.method.gas);
    const bool n2 = r.onlyN2.isEmpty();
    if (n2)
        r.tplot = calc::tplot(r.adsX, r.adsN, calc::curveFromName(o.tCurve), o.tMin, o.tMax,
                              r.bet.valid ? r.bet.area : NAN, den);
    // total pore volume: the adsorption point nearest to the chosen P/P0, if one is within 0.01
    // (a liquid density of 0: none known for the gas at its temperature, e.g. krypton at 77 K: no pore volumes)
    const bool liquid = den > 0;
    calc::PoreVolume tpv = calc::totalPoreVolume(r.adsX, r.adsN, o.tpvAt, den);
    if (liquid && tpv.ok && std::abs(tpv.x - o.tpvAt) <= 0.01) r.tpv = tpv;
    const bool des = o.bjhBranch != "adsorption";
    const QVector<double>& bjx = des ? r.desX : r.adsX;
    const QVector<double>& bjn = des ? r.desN : r.adsN;
    QVector<double> fx = bjx, fn = bjn;
    if (des && !r.adsX.isEmpty()) {   // the desorption walk starts at the top of the adsorption branch
        int top = 0;
        for (int i = 1; i < r.adsX.size(); ++i)
            if (r.adsX[i] > r.adsX[top]) top = i;
        if (bjx.isEmpty() || r.adsX[top] > bjx.first()) {
            fx.prepend(r.adsX[top]);
            fn.prepend(r.adsN[top]);
        }
    }
    const bool kjs = calc::curveFromName(o.bjhCurve) == calc::Curve::Kjs;
    if (n2 && fx.size() >= 3)
        for (bool corrected : {false, true})
            (corrected ? r.bjhCorrected : r.bjh) =
                calc::bjh(fx, fn, des ? calc::Branch::Desorption : calc::Branch::Adsorption, calc::curveFromName(o.bjhCurve), o.bjhMinNm * 10,
                          o.bjhMaxNm * 10, kjs ? calc::kjsKelvinFactor(s.method.gas.bathK) : s.method.gas.adsorbateFactor, 0.0, den,
                          kjs ? calc::kKjsOffset : 0.0, corrected);
    if (r.tpv.ok && r.bet.valid && r.bet.area > 0) r.avgPoreWidthNm = 4.0 * r.tpv.volume / r.bet.area * 1e3;
    // micropores: Dubinin on the points in its range, MP up to its P/P0, alpha-s on all adsorption points
    QVector<double> dx, dn, mx, mn;
    for (int i = 0; i < r.adsX.size(); ++i) {
        if (r.adsX[i] >= o.dubLo - 1e-9 && r.adsX[i] <= o.dubHi + 1e-9) {
            r.dubIdx << i;
            dx << r.adsX[i];
            dn << r.adsN[i];
        }
        if (r.adsX[i] <= o.mpHi + 1e-9) mx << r.adsX[i], mn << r.adsN[i];
    }
    const double bath = s.method.gas.bathK;
    if (liquid) {
        r.dr = calc::dubinin(dx, dn, false, 2.0, false, o.dubBeta, bath, csa, den);
        r.da = calc::dubinin(dx, dn, true, o.daExponent, o.daOptimise, o.dubBeta, bath, csa, den);
    }
    if (n2) r.mp = calc::mpMethod(mx, mn, calc::curveFromName(o.mpCurve), 0.2, den);
    if (n2) r.alphaS = calc::alphaS(r.adsX, r.adsN, calc::curveFromName(o.asCurve), o.asLo, o.asHi, den);
    // reading the isotherm: BET C over the usual range (not the chosen one), loop, type
    r.betCheck = calc::betConsistency(r.adsX, r.adsN, r.betIdx, csa);
    QVector<double> sx, sn;
    for (int i = 0; i < r.adsX.size(); ++i)
        if (r.adsX[i] >= 0.05 - 1e-9 && r.adsX[i] <= 0.30 + 1e-9) sx << r.adsX[i], sn << r.adsN[i];
    const calc::Bet std = sx.size() >= 2 ? calc::bet(sx, sn, csa) : calc::Bet{};
    r.closure = calc::closure(r.adsX, r.adsN, r.desX, r.desN, s.method.gas.formula, bath);
    r.iupac = calc::classify(r.adsX, r.adsN, r.desX, r.desN, r.closure, std.ok ? std.c : NAN);
    r.assessment = assess(s, r);
    if (!s.stated.isEmpty()) assessStated(s, &r);
    return r;
}

static QJsonValue jv(double v) { return std::isnan(v) || std::isinf(v) ? QJsonValue() : QJsonValue(v); }

QString nldftKernelFor(const Sample& s, const Report& r) {
    if (s.report.nldftKernel != "auto") return s.report.nldftKernel;
    const QString& h = r.iupac.hysteresis;
    const bool loop = !h.isEmpty() && h != "none", des = s.report.nldftBranch == "desorption";
    QString family = material(s.material).kernelFamily;
    if (family.isEmpty()) {
        const QString& t = r.iupac.type;
        family = !loop && t.startsWith("I") && !t.startsWith("II") && !t.startsWith("IV") ? "carbon" : "silica";
    }
    const QString geometry = family == "carbon" ? "carbon-slit-" : "silica-cyl-";
    return geometry + (loop && !des ? "ads" : "eq");
}

nldft::Result computeNldft(const Sample& s, const Report& r) {
    const QString id = nldftKernelFor(s, r);
    if (!r.onlyN2.isEmpty()) {
        nldft::Result e;
        e.kernel = id;
        e.error = r.onlyN2;
        return e;
    }
    const nldft::Kernel* k = nldft::builtinKernel(id);
    if (!k) {
        nldft::Result e;
        e.kernel = id;
        e.error = "No such kernel: " + id;
        return e;
    }
    const bool des = s.report.nldftBranch == "desorption";
    return nldft::invert(*k, des ? r.desX : r.adsX, des ? r.desN : r.adsN);
}

QJsonObject nldftJson(const nldft::Result& n) {
    if (!n.ok) return {{"kernel", n.kernel}, {"error", n.error}};
    QJsonArray dist;
    for (int j = 0; j < n.w.size(); ++j) dist.append(QJsonArray{n.w[j], n.f[j], n.V[j], n.A[j]});
    return {{"kernel", n.kernel}, {"kernel_title", nldft::kernelTitle(n.kernel)}, {"points", n.points},
            {"lambda", n.lambda}, {"lambda_by_gcv", n.lambdaAuto}, {"residual_cm3_g", n.residual},
            {"pore_volume_cm3_g", n.volume}, {"micropore_volume_cm3_g", n.microVolume}, {"mesopore_volume_cm3_g", n.mesoVolume},
            {"surface_area_m2_g", n.area}, {"mode_nm", n.modeNm},
            {"distribution_columns", "width nm, dV/dlog w cm3/g, V cm3/g, wall area m2/g"}, {"distribution", dist}};
}

QString bjhSmallPores(const Sample& s, const calc::Bjh& b) {
    if (!b.ok || s.report.bjhCurve.compare(QLatin1String("kjs"), Qt::CaseInsensitive) == 0) return {};
    const calc::BjhRow* top = nullptr;
    for (const calc::BjhRow& row : b.rows)
        if (std::isfinite(row.dVdlogD) && (!top || row.dVdlogD > top->dVdlogD)) top = &row;
    if (!top || top->dAvg >= 100) return {};
    return QStringLiteral("Most pores below 10 nm: BJH (Kelvin equation) gives such diameters about 20–30 % too small (IUPAC 2015); "
                          "NLDFT gives better sizes when its kernel suits the material.");
}

QJsonObject reportJson(const Sample& s, const Report& r) {
    QJsonObject o{{"sample", s.name}, {"id", s.id}, {"mass_g", jv(s.mass())}, {"material", s.material}, {"points", int(s.points.size())},
                  {"settings", s.report.toJson()}};
    if (s.status == Status::Imported) o["imported_from"] = s.source;
    if (r.bet.ok)
        o["bet"] = QJsonObject{{"area_m2_g", r.bet.area}, {"area_err_m2_g", jv(r.bet.areaErr)}, {"c", jv(r.bet.c)}, {"valid", r.bet.valid},
                               {"monolayer_cm3_g", r.bet.vm}, {"r", jv(r.bet.fit.r)}, {"points", r.bet.fit.n}};
    if (const QString e = r.betFault(); !e.isEmpty()) o["bet_note"] = e;
    if (!r.onlyN2.isEmpty()) o["pore_sizes_note"] = r.onlyN2;
    if (r.single.ok) o["single_point"] = QJsonObject{{"area_m2_g", r.single.area}, {"x", r.single.x}};
    if (r.langmuir.ok)
        o["langmuir"] = QJsonObject{{"area_m2_g", r.langmuir.area}, {"b_per_mmHg", jv(r.langmuir.b)}, {"r", jv(r.langmuir.fit.r)}};
    if (r.tplot.ok)
        o["t_plot"] = QJsonObject{{"external_area_m2_g", r.tplot.externalArea},
                                  {"micropore_area_m2_g", jv(r.tplot.microporeArea)},
                                  {"micropore_volume_cm3_g", r.tplot.microporeVolume}, {"points", r.tplot.fit.n}};
    if (r.tpv.ok) o["total_pore_volume"] = QJsonObject{{"volume_cm3_g", r.tpv.volume}, {"x", r.tpv.x}};
    if (r.bjh.ok)
        o["bjh"] = QJsonObject{{"branch", s.report.bjhBranch}, {"volume_cm3_g", r.bjh.cumVolume},
                               {"area_m2_g", r.bjh.cumArea}, {"average_diameter_nm", jv(r.bjh.avgDiameter / 10)},
                               {"as", "the TriStar (last step: film thinned by the volume left)"}, {"small_pores", bjhSmallPores(s, r.bjh)}};
    if (r.bjhCorrected.ok)
        o["bjh_corrected"] = QJsonObject{{"branch", s.report.bjhBranch}, {"volume_cm3_g", r.bjhCorrected.cumVolume},
                                         {"area_m2_g", r.bjhCorrected.cumArea}, {"average_diameter_nm", jv(r.bjhCorrected.avgDiameter / 10)},
                                         {"as", "corrected (last step: film from the thickness curve)"}, {"small_pores", bjhSmallPores(s, r.bjhCorrected)}};
    if (std::isfinite(r.betAreaIsoKr)) o["bet_area_kr_iso9277_m2_g"] = r.betAreaIsoKr;
    auto dub = [](const calc::Dubinin& d) {
        QJsonObject j{{"micropore_volume_cm3_g", jv(d.volume)}, {"micropore_volume_err_cm3_g", jv(d.volumeErr)},
                      {"capacity_cm3_g_stp", jv(d.capacity)}, {"area_m2_g", jv(d.area)}, {"energy_kj_mol", jv(d.energy)},
                      {"exponent", d.exponent}, {"r", jv(std::abs(d.fit.r))}, {"points", d.fit.n}};
        if (d.astakhov) {
            j["mean_width_nm"] = jv(d.meanWidthNm);
            j["modal_width_nm"] = jv(d.modeWidthNm);
            j["max_dv_dw_cm3_g_nm"] = jv(d.maxDvdD);
        }
        return j;
    };
    if (r.dr.ok) o["dubinin_radushkevich"] = dub(r.dr);
    if (r.da.ok) o["dubinin_astakhov"] = dub(r.da);
    if (r.mp.ok) o["mp"] = QJsonObject{{"micropore_volume_cm3_g", r.mp.cumVolume}, {"micropore_area_m2_g", r.mp.cumArea},
                                       {"remaining_area_m2_g", r.mp.rows.last().remaining}};
    if (r.alphaS.ok)
        o["alpha_s"] = QJsonObject{{"external_area_m2_g", r.alphaS.externalArea},
                                   {"micropore_volume_cm3_g", r.alphaS.microporeVolume}, {"points", r.alphaS.fit.n},
                                   {"r", jv(r.alphaS.fit.r)}};
    {
        QJsonArray a;
        for (const Report::Advice& v : r.assessment) a << QJsonObject{{"action", v.warn}, {"text", v.text}};
        o["assessment"] = a;
    }
    if (!r.iupac.type.isEmpty())
        o["iupac"] = QJsonObject{{"type", r.iupac.type}, {"hysteresis", r.iupac.hysteresis},
                                 {"reading", r.iupac.reading}, {"tentative", r.iupac.tentative},
                                 {"suited", QJsonArray::fromStringList(r.iupac.suited)},
                                 {"not_suited", QJsonArray::fromStringList(r.iupac.notSuited)},
                                 {"notes", QJsonArray::fromStringList(r.iupac.notes)}};
    if (r.closure.desorption)
        o["hysteresis_loop"] = QJsonObject{{"present", r.closure.hysteresis}, {"closes_at", jv(r.closure.hysteresis ? r.closure.closeX : NAN)},
                                           {"forced_closure", r.closure.forced}, {"open", r.closure.open}};
    {
        const calc::BetCheck& b = r.betCheck;
        QJsonObject j{{"criteria_met", b.current.ok()}, {"criteria_failed", b.current.failed()},
                      {"ranges_meeting", int(b.valid.size())}};
        if (b.best >= 0) {
            const calc::BetRange& g = b.valid[b.best];
            j["suggested_from"] = g.lo;
            j["suggested_to"] = g.hi;
            j["suggested_area_m2_g"] = g.area;
            j["suggested_c"] = g.c;
            j["suggested_points"] = g.n;
        }
        o["bet_iso9277"] = j;
    }
    if (!s.stated.isEmpty()) {   // an imported report's own results
        o["stated_results"] = s.stated;
        QJsonArray a;
        for (const Stated& v : compareStated(s, r))
            a << QJsonObject{{"quantity", v.key}, {"stated", v.stated}, {"here", jv(v.ours)}, {"difference_pct", jv(v.difference())}, {"same_settings", v.same}};
        o["stated_comparison"] = a;
    }
    return o;
}

QByteArray isothermCsv(const Sample& s) {
    QByteArray out = "branch,P/P0,P (mmHg),P0 (mmHg),quantity adsorbed (cm3 STP per g sample),time since the start of the analysis (min),excluded from the calculations\n";
    for (int i = 0; i < s.points.size(); ++i) {
        const Point& p = s.points[i];
        out += QStringLiteral("%1,%2,%3,%4,%5,%6,%7\n")
                   .arg(p.desorption ? "desorption" : "adsorption")
                   .arg(p.x, 0, 'f', 6)
                   .arg(p.p, 0, 'f', 4)
                   .arg(p.p0, 0, 'f', 3)
                   .arg(p.n, 0, 'f', 5)
                   .arg(p.t, 0, 'f', 1)
                   .arg(s.report.isExcluded(i) ? "yes" : "")
                   .toUtf8();
    }
    return out;
}

QByteArray reportCsv(const Sample& s, const Report& r) {
    auto row = [](const QString& k, double v, const QString& unit) {
        return QStringLiteral("%1,%2,%3\n").arg(k, std::isnan(v) ? QString() : QString::number(v, 'g', 6), unit).toUtf8();
    };
    QByteArray out = "quantity,value,unit\n";
    out += "sample,\"" + QString(s.name).replace('"', "\"\"").toUtf8() + "\",\n";   // quoted: a name may hold a comma
    if (!s.uncertain.isEmpty()) out += "points uncertain,\"" + QString(s.uncertain).replace('"', "\"\"").toUtf8() + "\",\n";
    if (s.status == Status::Imported) out += "imported from,\"" + QString(s.source).replace('"', "\"\"").toUtf8() + "\",\n";
    out += row(std::isnan(s.massDegassed) ? "sample mass before degas" : "degassed sample mass", s.mass(), "g");
    if (r.bet.ok) {
        out += row("BET surface area", r.bet.area, "m2/g");
        out += row("BET range from P/P0", s.report.betLo, "");
        out += row("BET range to P/P0", s.report.betHi, "");
        out += row("BET C", r.bet.c, "");
        out += row("BET correlation coefficient", r.bet.fit.r, "");
    }
    if (const QString e = r.betFault(); !e.isEmpty()) out += "BET surface area note,\"" + e.toUtf8() + "\",\n";
    if (!r.onlyN2.isEmpty()) out += "t-plot alpha-s MP BJH NLDFT note,\"" + r.onlyN2.toUtf8() + "\",\n";
    if (r.single.ok) out += row(QStringLiteral("single point area at P/P0 %1").arg(r.single.x, 0, 'f', 3), r.single.area, "m2/g");
    if (r.langmuir.ok) out += row("Langmuir surface area", r.langmuir.area, "m2/g");
    if (r.tplot.ok) {
        out += row("t-plot external area", r.tplot.externalArea, "m2/g");
        out += row("t-plot micropore area", r.tplot.microporeArea, "m2/g");
        out += row("t-plot micropore volume", r.tplot.microporeVolume, "cm3/g");
    }
    if (r.tpv.ok) out += row(QStringLiteral("total pore volume at P/P0 %1").arg(r.tpv.x, 0, 'f', 3), r.tpv.volume, "cm3/g");
    if (r.bjh.ok) {
        out += row("BJH " + s.report.bjhBranch + " pore volume (as the TriStar)", r.bjh.cumVolume, "cm3/g");
        out += row("BJH " + s.report.bjhBranch + " pore area (as the TriStar)", r.bjh.cumArea, "m2/g");
        out += row("BJH " + s.report.bjhBranch + " average diameter 4V/A (as the TriStar)", r.bjh.avgDiameter / 10, "nm");
    }
    if (r.bjhCorrected.ok) {
        out += row("BJH " + s.report.bjhBranch + " pore volume (corrected)", r.bjhCorrected.cumVolume, "cm3/g");
        out += row("BJH " + s.report.bjhBranch + " pore area (corrected)", r.bjhCorrected.cumArea, "m2/g");
        out += row("BJH " + s.report.bjhBranch + " average diameter 4V/A (corrected)", r.bjhCorrected.avgDiameter / 10, "nm");
    }
    if (std::isfinite(r.betAreaIsoKr)) out += row("BET area with Kr 0.202 nm2 (ISO 9277)", r.betAreaIsoKr, "m2/g");
    if (r.dr.ok) {
        out += row("Dubinin-Radushkevich micropore volume", r.dr.volume, "cm3/g");
        out += row("Dubinin-Radushkevich equivalent area", r.dr.area, "m2/g");
        out += row("Dubinin-Radushkevich characteristic energy", r.dr.energy, "kJ/mol");
    }
    if (r.da.ok) {
        out += row("Dubinin-Astakhov micropore volume", r.da.volume, "cm3/g");
        out += row("Dubinin-Astakhov exponent", r.da.exponent, "");
        out += row("Dubinin-Astakhov characteristic energy", r.da.energy, "kJ/mol");
        out += row("Dubinin-Astakhov mean pore width", r.da.meanWidthNm, "nm");
        out += row("Dubinin-Astakhov modal pore width", r.da.modeWidthNm, "nm");
    }
    if (r.mp.ok) {
        out += row("MP micropore volume", r.mp.cumVolume, "cm3/g");
        out += row("MP micropore area", r.mp.cumArea, "m2/g");
    }
    if (r.alphaS.ok) {
        out += row("alpha-s external area", r.alphaS.externalArea, "m2/g");
        out += row("alpha-s micropore volume", r.alphaS.microporeVolume, "cm3/g");
    }
    for (const Stated& v : compareStated(s, r)) out += row(v.name + " in the instrument's report", v.stated, QString(v.unit).replace("²", "2").replace("³", "3"));
    out += "\n" + isothermCsv(s);
    for (bool corrected : {false, true}) {
        const calc::Bjh& bj = corrected ? r.bjhCorrected : r.bjh;
        if (!bj.ok) continue;
        out += "\nBJH " + s.report.bjhBranch.toUtf8() + (corrected ? " corrected" : " as the TriStar") +
               " pore diameter range (nm),average diameter (nm),pore volume (cm3/g),cumulative volume (cm3/g),"
               "dV/dlog(D) (cm3/g),pore area (m2/g),cumulative area (m2/g)\n";
        for (const calc::BjhRow& b : bj.rows)
            out += QStringLiteral("%1 - %2,%3,%4,%5,%6,%7,%8\n")
                       .arg(b.dHigh / 10, 0, 'f', 2)
                       .arg(b.dLow / 10, 0, 'f', 2)
                       .arg(b.dAvg / 10, 0, 'f', 2)
                       .arg(b.volume, 0, 'g', 5)
                       .arg(b.cumVolume, 0, 'g', 5)
                       .arg(b.dVdlogD, 0, 'g', 5)
                       .arg(b.area, 0, 'g', 5)
                       .arg(b.cumArea, 0, 'g', 5)
                       .toUtf8();
    }
    if (r.mp.ok) {
        out += "\nMP hydraulic radius (A),pore area (m2/g),cumulative area (m2/g),pore volume (cm3/g),cumulative volume (cm3/g),"
               "dV/dR (cm3/g A)\n";
        for (const calc::MpRow& m : r.mp.rows)
            out += QStringLiteral("%1,%2,%3,%4,%5,%6\n")
                       .arg(m.radius, 0, 'f', 2)
                       .arg(m.area, 0, 'g', 5)
                       .arg(m.cumArea, 0, 'g', 5)
                       .arg(m.volume, 0, 'g', 5)
                       .arg(m.cumVolume, 0, 'g', 5)
                       .arg(m.dVdR, 0, 'g', 5)
                       .toUtf8();
    }
    if (!r.assessment.isEmpty()) {
        out += "\nassessment,to act on\n";
        for (const Report::Advice& v : r.assessment)
            out += "\"" + QString(v.text).replace('"', "\"\"").toUtf8() + "\"," + (v.warn ? "yes" : "no") + "\n";
    }
    return out;
}

}  // namespace sorb
