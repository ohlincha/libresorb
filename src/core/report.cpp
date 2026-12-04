#include "core/report.h"

#include <QJsonArray>

namespace sorb {

Report computeReport(const Sample& s) {
    Report r;
    for (const Point& p : s.points) {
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
        if (r.adsX[i] >= o.betLo - 1e-9 && r.adsX[i] <= o.betHi + 1e-9) {
            r.betIdx << i;
            bx << r.adsX[i];
            bn << r.adsN[i];
            bp << r.adsP[i];
        }
    if (bx.size() >= 2) {
        r.bet = calc::bet(bx, bn, csa);
        r.single = calc::betSinglePoint(bx, bn, csa, 0.3);
        r.langmuir = calc::langmuir(bp, bn, csa);
    }
    r.tplot = calc::tplot(r.adsX, r.adsN, calc::curveFromName(o.tCurve), o.tMin, o.tMax,
                          r.bet.ok ? r.bet.area : NAN, den);
    // total pore volume: the adsorption point nearest to the chosen P/P0, if one is within 0.01
    calc::PoreVolume tpv = calc::totalPoreVolume(r.adsX, r.adsN, o.tpvAt, den);
    if (tpv.ok && std::abs(tpv.x - o.tpvAt) <= 0.01) r.tpv = tpv;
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
    if (fx.size() >= 3)
        r.bjh = calc::bjh(fx, fn, des ? calc::Branch::Desorption : calc::Branch::Adsorption,
                          calc::curveFromName(o.bjhCurve), o.bjhMinNm * 10, o.bjhMaxNm * 10, s.method.gas.adsorbateFactor,
                          0.0, den);
    if (r.tpv.ok && r.bet.ok && r.bet.area > 0) r.avgPoreWidthNm = 4.0 * r.tpv.volume / r.bet.area * 1e3;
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
    r.dr = calc::dubinin(dx, dn, false, 2.0, false, o.dubBeta, bath, csa, den);
    r.da = calc::dubinin(dx, dn, true, o.daExponent, o.daOptimise, o.dubBeta, bath, csa, den);
    r.mp = calc::mpMethod(mx, mn, calc::curveFromName(o.mpCurve), 0.2, den);
    r.alphaS = calc::alphaS(r.adsX, r.adsN, calc::curveFromName(o.asCurve), o.asLo, o.asHi, den);
    return r;
}

static QJsonValue jv(double v) { return std::isnan(v) || std::isinf(v) ? QJsonValue() : QJsonValue(v); }

QJsonObject reportJson(const Sample& s, const Report& r) {
    QJsonObject o{{"sample", s.name}, {"id", s.id}, {"mass_g", jv(s.mass())}, {"points", int(s.points.size())},
                  {"settings", s.report.toJson()}};
    if (r.bet.ok)
        o["bet"] = QJsonObject{{"area_m2_g", r.bet.area}, {"area_err_m2_g", jv(r.bet.areaErr)}, {"c", jv(r.bet.c)},
                               {"monolayer_cm3_g", r.bet.vm}, {"r", jv(r.bet.fit.r)}, {"points", r.bet.fit.n}};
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
                               {"area_m2_g", r.bjh.cumArea}, {"average_diameter_nm", jv(r.bjh.avgDiameter / 10)}};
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
    return o;
}

QByteArray isothermCsv(const Sample& s) {
    QByteArray out = "branch,P/P0,P (mmHg),P0 (mmHg),quantity adsorbed (cm3/g STP),time (min)\n";
    for (const Point& p : s.points)
        out += QStringLiteral("%1,%2,%3,%4,%5,%6\n")
                   .arg(p.desorption ? "desorption" : "adsorption")
                   .arg(p.x, 0, 'f', 6)
                   .arg(p.p, 0, 'f', 4)
                   .arg(p.p0, 0, 'f', 3)
                   .arg(p.n, 0, 'f', 5)
                   .arg(p.t, 0, 'f', 1)
                   .toUtf8();
    return out;
}

QByteArray reportCsv(const Sample& s, const Report& r) {
    auto row = [](const QString& k, double v, const QString& unit) {
        return QStringLiteral("%1,%2,%3\n").arg(k, std::isnan(v) ? QString() : QString::number(v, 'g', 6), unit).toUtf8();
    };
    QByteArray out = "quantity,value,unit\n";
    out += "sample," + s.name.toUtf8() + ",\n";
    out += row("mass", s.mass(), "g");
    if (r.bet.ok) {
        out += row("BET surface area", r.bet.area, "m2/g");
        out += row("BET C", r.bet.c, "");
        out += row("BET correlation coefficient", r.bet.fit.r, "");
    }
    if (r.single.ok) out += row(QStringLiteral("single point area at P/P0 %1").arg(r.single.x, 0, 'f', 3), r.single.area, "m2/g");
    if (r.langmuir.ok) out += row("Langmuir surface area", r.langmuir.area, "m2/g");
    if (r.tplot.ok) {
        out += row("t-plot external area", r.tplot.externalArea, "m2/g");
        out += row("t-plot micropore area", r.tplot.microporeArea, "m2/g");
        out += row("t-plot micropore volume", r.tplot.microporeVolume, "cm3/g");
    }
    if (r.tpv.ok) out += row(QStringLiteral("total pore volume at P/P0 %1").arg(r.tpv.x, 0, 'f', 3), r.tpv.volume, "cm3/g");
    if (r.bjh.ok) {
        out += row("BJH " + s.report.bjhBranch + " pore volume", r.bjh.cumVolume, "cm3/g");
        out += row("BJH " + s.report.bjhBranch + " pore area", r.bjh.cumArea, "m2/g");
        out += row("BJH " + s.report.bjhBranch + " average diameter (4V/A)", r.bjh.avgDiameter / 10, "nm");
    }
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
    out += "\n" + isothermCsv(s);
    if (r.bjh.ok) {
        out += "\nBJH pore diameter range (nm),average diameter (nm),pore volume (cm3/g),cumulative volume (cm3/g),"
               "dV/dlog(D) (cm3/g),pore area (m2/g),cumulative area (m2/g)\n";
        for (const calc::BjhRow& b : r.bjh.rows)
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
    return out;
}

}  // namespace sorb
