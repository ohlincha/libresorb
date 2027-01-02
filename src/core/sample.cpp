#include "core/sample.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>

namespace sorb {

namespace {
double num(const QJsonObject& o, const char* k, double def) {
    const QJsonValue v = o[k];
    return v.isDouble() ? v.toDouble() : def;
}
QJsonValue jnum(double v) { return std::isnan(v) ? QJsonValue() : QJsonValue(v); }
QString iso(const QDateTime& t) { return t.isValid() ? t.toString(Qt::ISODate) : QString(); }
QDateTime fromIso(const QJsonValue& v) { return QDateTime::fromString(v.toString(), Qt::ISODate); }
QString g(double v) { return QString::number(v, 'g', 4); }
}  // namespace

// ---------------------------------------------------------------- degas

double DegasMethod::totalMinutes(double startTemp) const {
    double t = 0, temp = startTemp;
    for (const DegasStage& s : stages) {
        if (s.rate > 0) t += std::abs(s.temp - temp) / s.rate;
        t += s.soak;
        temp = s.temp;
    }
    return t;
}

// recorded on three stations: 150 °C -> 122, 103, 88, 76, 67 °C after 10, 20, 30, 40, 50 min, 61 °C after 56–58 min
double stationCoolingMinutes(double temp) {
    if (!std::isfinite(temp) || temp <= kStationFreeTemp) return 0;
    return 46 * std::log((temp - 25) / (kStationFreeTemp - 25));
}

double DegasMethod::coolingMinutes() const { return stages.isEmpty() ? 0 : stationCoolingMinutes(stages.last().temp); }

bool DegasMethod::check(QString* error) const {
    if (stages.isEmpty() || stages.size() > 5) {
        if (error) *error = "A degas method has 1 to 5 stages.";
        return false;
    }
    for (const DegasStage& st : stages)
        if (!(st.temp >= 20 && st.temp <= 400) || !(st.rate > 0 && st.rate <= 50) || !(st.soak >= 0 && st.soak <= 9999)) {
            if (error) *error = "Each stage needs 20–400 °C, a ramp of 1–50 °C/min and a soak time of 0 min or more.";
            return false;
        }
    return true;
}

QString DegasMethod::summary() const {
    if (stages.isEmpty()) return "no stages";
    if (stages.size() == 1) return QStringLiteral("%1 °C, %2 min").arg(g(stages[0].temp), g(stages[0].soak));
    QStringList p;
    for (const DegasStage& s : stages) p << QStringLiteral("%1 °C %2 min").arg(g(s.temp), g(s.soak));
    return QStringLiteral("%1 stages: %2").arg(stages.size()).arg(p.join(", "));
}

QJsonObject DegasMethod::toJson() const {
    QJsonArray a;
    for (const DegasStage& s : stages) a.append(QJsonObject{{"temp_C", s.temp}, {"ramp_C_min", s.rate}, {"soak_min", s.soak}});
    return {{"name", name}, {"stages", a}};
}

DegasMethod DegasMethod::fromJson(const QJsonObject& o) {
    DegasMethod m;
    m.name = o["name"].toString(m.name);
    if (o["stages"].isArray()) {
        m.stages.clear();
        for (const QJsonValue& v : o["stages"].toArray()) {
            const QJsonObject s = v.toObject();
            m.stages.append({num(s, "temp_C", 120), num(s, "ramp_C_min", 10), num(s, "soak_min", 120)});
        }
    }
    return m;
}

// ---------------------------------------------------------------- adsorptive

QJsonObject Adsorptive::toJson() const {
    return {{"name", name}, {"formula", formula}, {"cross_section_nm2", csa}, {"nonideality_per_mmHg", nonideality},
            {"density_conversion", density}, {"bath_K", bathK}, {"adsorbate_factor_A", adsorbateFactor}};
}

Adsorptive Adsorptive::fromJson(const QJsonObject& o) {
    Adsorptive a;
    a.name = o["name"].toString(a.name);
    a.formula = o["formula"].toString(a.formula);
    a.csa = num(o, "cross_section_nm2", a.csa);
    a.nonideality = num(o, "nonideality_per_mmHg", a.nonideality);
    a.density = num(o, "density_conversion", a.density);
    a.bathK = num(o, "bath_K", a.bathK);
    a.adsorbateFactor = num(o, "adsorbate_factor_A", a.adsorbateFactor);
    return a;
}

// ---------------------------------------------------------------- analysis method

int AnalysisMethod::adsorptionPoints() const {
    return int(std::count_if(table.begin(), table.end(), [](const TablePoint& p) { return !p.desorption; }));
}
int AnalysisMethod::desorptionPoints() const { return int(table.size()) - adsorptionPoints(); }

QString AnalysisMethod::pointsSummary() const {
    if (table.isEmpty()) return "no points";
    double lo = 1, hi = 0, dlo = 1;
    for (const TablePoint& p : table) {
        if (p.desorption) dlo = std::min(dlo, p.x);
        else lo = std::min(lo, p.x), hi = std::max(hi, p.x);
    }
    if (desorptionPoints() == 0) return QStringLiteral("P/P₀ %1 → %2, %3 points").arg(g(lo), g(hi)).arg(table.size());
    return QStringLiteral("P/P₀ %1 → %2 (adsorption) → %3 (desorption), %4 points").arg(g(lo), g(hi), g(dlo)).arg(table.size());
}

QStringList AnalysisMethod::stepNames() const {
    QStringList s{"Evacuation"};
    if (leakTest) s << QStringLiteral("Leak test, %1 s").arg(leakTestS);
    if (freeSpace == "measured") s << (outgasTest ? "Free space (helium), outgas test" : "Free space (helium)");
    s << "Cooling";
    if (p0Mode == "intervals") s << "P₀";
    for (const TablePoint& p : table)
        s << QStringLiteral("%1 P/P₀ %2").arg(p.desorption ? "Desorption" : "Adsorption").arg(p.x, 0, 'f', p.x >= 0.99 || p.x < 0.01 ? 4 : 3);
    s << "Finishing";
    return s;
}

QString AnalysisMethod::check() const {
    if (table.isEmpty()) return "The pressure table is empty.";
    double last = 0;
    bool des = false;
    for (int i = 0; i < table.size(); ++i) {
        const TablePoint& p = table[i];
        if (p.x <= 0 || p.x >= 1) return QStringLiteral("Point %1: P/P₀ must be between 0 and 1.").arg(i + 1);
        if (p.desorption && !des) des = true;
        else if (!p.desorption && des) return QStringLiteral("Point %1: adsorption after desorption.").arg(i + 1);
        if (i > 0 && !p.desorption && p.x <= last) return QStringLiteral("Point %1: adsorption pressures must rise.").arg(i + 1);
        if (i > 0 && p.desorption && p.x >= last) return QStringLiteral("Point %1: desorption pressures must fall.").arg(i + 1);
        last = p.x;
    }
    if (gas.bathK <= 0) return "The bath temperature must be above 0 K.";
    return {};
}

QJsonObject AnalysisMethod::toJson() const {
    QJsonArray t;
    for (const TablePoint& p : table) {
        QJsonObject o{{"x", p.x}, {"branch", p.desorption ? "desorption" : "adsorption"},
                      {"roles", QJsonArray::fromStringList(p.roles)}};
        if (p.calcMask) o["calc_mask"] = int(p.calcMask);
        t.append(o);
    }
    return {{"name", name},
            {"note", note},
            {"adsorptive", gas.toJson()},
            {"evacuation", QJsonObject{{"rate_mmHg_s", evacRate}, {"unrestricted_from_mmHg", unrestrictedFrom},
                                       {"time_h", evacTimeH}, {"fast", fastEvac}, {"leak_test", leakTest},
                                       {"leak_test_s", leakTestS}}},
            {"free_space", QJsonObject{{"mode", freeSpace}, {"warm_cm3", warmFs}, {"cold_cm3", coldFs},
                                       {"evacuation_time_h", fsEvacTimeH}, {"lower_dewar", lowerDewar},
                                       {"outgas_test", outgasTest}, {"outgas_test_s", outgasTestS}}},
            {"p0", QJsonObject{{"mode", p0Mode}, {"interval_min", p0IntervalMin}, {"p0_mmHg", p0}}},
            {"equilibration", QJsonObject{{"interval_s", equilS}, {"min_delay_s", minDelayS}}},
            {"dosing", QJsonObject{{"tolerance_abs_mmHg", tolAbs}, {"tolerance_rel_pct", tolRel}, {"first_dose", firstDose},
                                   {"first_dose_cm3_g", firstDoseAmount}, {"max_increment", maxIncrement},
                                   {"max_increment_cm3_g", maxIncrementAmount}}},
            {"table", t}};
}

AnalysisMethod AnalysisMethod::fromJson(const QJsonObject& o) {
    AnalysisMethod m;
    m.name = o["name"].toString(m.name);
    m.note = o["note"].toString();
    m.gas = Adsorptive::fromJson(o["adsorptive"].toObject());
    const QJsonObject e = o["evacuation"].toObject(), f = o["free_space"].toObject(), p = o["p0"].toObject(),
                      q = o["equilibration"].toObject(), d = o["dosing"].toObject();
    m.evacRate = num(e, "rate_mmHg_s", m.evacRate);
    m.unrestrictedFrom = num(e, "unrestricted_from_mmHg", m.unrestrictedFrom);
    m.evacTimeH = num(e, "time_h", m.evacTimeH);
    m.fastEvac = e["fast"].toBool();
    m.leakTest = e["leak_test"].toBool();
    m.leakTestS = e["leak_test_s"].toInt(m.leakTestS);
    m.freeSpace = f["mode"].toString(m.freeSpace);
    m.warmFs = num(f, "warm_cm3", m.warmFs);
    m.coldFs = num(f, "cold_cm3", m.coldFs);
    m.fsEvacTimeH = num(f, "evacuation_time_h", m.fsEvacTimeH);
    m.lowerDewar = f["lower_dewar"].toBool();
    m.outgasTest = f["outgas_test"].toBool();
    m.outgasTestS = f["outgas_test_s"].toInt(m.outgasTestS);
    m.p0Mode = p["mode"].toString(m.p0Mode);
    m.p0IntervalMin = p["interval_min"].toInt(m.p0IntervalMin);
    m.p0 = num(p, "p0_mmHg", m.p0);
    m.equilS = q["interval_s"].toInt(m.equilS);
    m.minDelayS = q["min_delay_s"].toInt(m.minDelayS);
    m.tolAbs = num(d, "tolerance_abs_mmHg", m.tolAbs);
    m.tolRel = num(d, "tolerance_rel_pct", m.tolRel);
    m.firstDose = d["first_dose"].toBool();
    m.firstDoseAmount = num(d, "first_dose_cm3_g", m.firstDoseAmount);
    m.maxIncrement = d["max_increment"].toBool();
    m.maxIncrementAmount = num(d, "max_increment_cm3_g", m.maxIncrementAmount);
    m.table.clear();
    for (const QJsonValue& v : o["table"].toArray()) {
        const QJsonObject t = v.toObject();
        TablePoint tp;
        tp.x = num(t, "x", 0.1);
        tp.desorption = t["branch"].toString() == "desorption";
        for (const QJsonValue& r : t["roles"].toArray()) tp.roles << r.toString();
        tp.calcMask = quint16(t["calc_mask"].toInt());
        m.table << tp;
    }
    return m;
}

void AnalysisMethod::addSurfaceAreaPoints(QVector<TablePoint>* t) {
    for (double x : {0.05, 0.075, 0.10, 0.15, 0.20, 0.25, 0.30}) t->append({x, false, {"BET", "t"}});
}

void AnalysisMethod::addPoreSizePoints(QVector<TablePoint>* t) {
    // the standard table: adsorption to 0.995, desorption to 0.05
    for (double x : {0.3198, 0.3583, 0.3969, 0.4354, 0.474, 0.5125, 0.551, 0.5896, 0.6281, 0.6667, 0.7052, 0.7245, 0.7438,
                     0.763, 0.7823, 0.8016, 0.8208, 0.8401, 0.8594, 0.8786, 0.8979, 0.9172, 0.9365, 0.9413, 0.9461, 0.9509,
                     0.9557, 0.9754})
        t->append({x, false, x <= 0.6 ? QStringList{"t", "BJH"} : QStringList{"BJH"}});
    t->append({0.995, false, {"TPV", "BJH"}});
    for (double x : {0.9852, 0.9754, 0.9655, 0.9557, 0.9461, 0.9365, 0.9172, 0.8979, 0.8786, 0.8594, 0.8401, 0.8208, 0.8016,
                     0.7823, 0.763, 0.7438, 0.7245, 0.7052, 0.6859, 0.6667, 0.6281, 0.5896, 0.551, 0.5125, 0.474, 0.4354,
                     0.3969, 0.3583, 0.3198, 0.2812, 0.2427, 0.2042, 0.1656, 0.1271, 0.0885, 0.05})
        t->append({x, true, {"BJH"}});
}

AnalysisMethod AnalysisMethod::betSixPoint() {
    AnalysisMethod m;
    m.name = "N2 BET surface area";
    m.table.clear();
    for (int i = 0; i <= 10; ++i) m.table.append({0.05 + 0.025 * i, false, {"BET", "t"}});
    return m;
}

AnalysisMethod AnalysisMethod::fullIsotherm() {
    AnalysisMethod m;
    m.name = "N2 isotherm, adsorption and desorption";
    m.table.clear();
    for (double x : {0.05, 0.0885, 0.1078, 0.1271, 0.1464, 0.1656, 0.1849, 0.2042, 0.2234, 0.2427, 0.262, 0.2812})
        m.table.append({x, false, {"BET", "t"}});
    addPoreSizePoints(&m.table);
    return m;
}

AnalysisMethod AnalysisMethod::micropores() {
    AnalysisMethod m = fullIsotherm();
    m.name = "N2 micropores and isotherm (from P/P₀ 0.003)";
    m.leakTest = true;
    m.table.insert(0, {0.0315, false, {"t"}});
    m.table.insert(0, {0.0129, false, {}});
    m.table.insert(0, {0.0065, false, {}});
    m.table.insert(0, {0.0032, false, {}});
    return m;
}

QVector<AnalysisMethod> AnalysisMethod::standards() { return {fullIsotherm(), betSixPoint(), micropores()}; }

QVector<DegasMethod> DegasMethod::standards() {
    auto one = [](const QString& name, double temp, double rate, double soak) {
        DegasMethod m;
        m.name = name;
        m.stages = {{temp, rate, soak}};
        return m;
    };
    return {one("120 °C, 2 h", 120, 10, 120), one("60 °C, 2.5 h (polymers, resins)", 60, 10, 150),
            one("110 °C, 3 h", 110, 10, 180), one("200 °C, 2 h", 200, 20, 120), one("110 °C, 24 h", 110, 10, 1440),
            one("30 °C, 24 h (iron oxides)", 30, 10, 1440)};
}

bool sameMethod(const QJsonObject& a, const QJsonObject& b) {
    QJsonObject x = a, y = b;
    x.remove("name");
    y.remove("name");
    return x == y;
}

// ---------------------------------------------------------------- report settings

QJsonObject ReportSettings::toJson() const {
    QJsonObject o{{"bet_from", betLo}, {"bet_to", betHi}, {"t_curve", tCurve}, {"t_from_A", tMin}, {"t_to_A", tMax},
            {"bjh_branch", bjhBranch}, {"bjh_curve", bjhCurve}, {"bjh_from_nm", bjhMinNm}, {"bjh_to_nm", bjhMaxNm},
            {"tpv_at", tpvAt}, {"dubinin", dubKind}, {"dubinin_from", dubLo}, {"dubinin_to", dubHi},
            {"astakhov_optimise", daOptimise}, {"astakhov_exponent", daExponent}, {"dubinin_beta", dubBeta},
            {"mp_curve", mpCurve}, {"mp_to", mpHi}, {"alpha_s_curve", asCurve}, {"alpha_s_from", asLo},
            {"alpha_s_to", asHi}, {"nldft_kernel", nldftKernel}, {"nldft_branch", nldftBranch}, {"f_ratio_reference", fRatioRef}};
    if (!excluded.isEmpty()) {
        QJsonArray ex;
        for (int i : excluded) ex.append(i);
        o["excluded_points"] = ex;
    }
    return o;
}

ReportSettings ReportSettings::fromJson(const QJsonObject& o) {
    ReportSettings r;
    r.betLo = num(o, "bet_from", r.betLo);
    r.betHi = num(o, "bet_to", r.betHi);
    r.tCurve = o["t_curve"].toString(r.tCurve);
    r.tMin = num(o, "t_from_A", r.tMin);
    r.tMax = num(o, "t_to_A", r.tMax);
    r.bjhBranch = o["bjh_branch"].toString(r.bjhBranch);
    r.bjhCurve = o["bjh_curve"].toString(r.bjhCurve);
    r.bjhMinNm = num(o, "bjh_from_nm", r.bjhMinNm);
    r.bjhMaxNm = num(o, "bjh_to_nm", r.bjhMaxNm);
    r.tpvAt = num(o, "tpv_at", r.tpvAt);
    r.dubKind = o["dubinin"].toString(r.dubKind);
    r.dubLo = num(o, "dubinin_from", r.dubLo);
    r.dubHi = num(o, "dubinin_to", r.dubHi);
    r.daOptimise = o["astakhov_optimise"].toBool(r.daOptimise);
    r.daExponent = num(o, "astakhov_exponent", r.daExponent);
    r.dubBeta = num(o, "dubinin_beta", r.dubBeta);
    r.mpCurve = o["mp_curve"].toString(r.mpCurve);
    r.mpHi = num(o, "mp_to", r.mpHi);
    r.asCurve = o["alpha_s_curve"].toString(r.asCurve);
    r.asLo = num(o, "alpha_s_from", r.asLo);
    r.asHi = num(o, "alpha_s_to", r.asHi);
    for (const QJsonValue& v : o["excluded_points"].toArray())
        if (v.toInt(-1) >= 0 && !r.excluded.contains(v.toInt())) r.excluded << v.toInt();
    r.nldftKernel = o["nldft_kernel"].toString(r.nldftKernel);
    r.nldftBranch = o["nldft_branch"].toString(r.nldftBranch);
    r.fRatioRef = o["f_ratio_reference"].toString();
    return r;
}

// ---------------------------------------------------------------- free space

QString bathPlace(double bathK) {
    if (bathK >= 75 && bathK <= 80) return QStringLiteral("in liquid nitrogen");   // boils at 77.3 K
    if (bathK >= 85 && bathK <= 90) return QStringLiteral("in liquid argon");      // boils at 87.3 K
    return QStringLiteral("in the bath");
}

QString freeSpaceLine(const QString& warm, const QString& cold, bool helium, double bathK) {
    return QStringLiteral("Free space/dead space%1: %2 cm³ STP at room temperature, %3 cm³ STP %4")
        .arg(helium ? QStringLiteral(" (helium)") : QString(), warm, cold, bathPlace(bathK));
}

// ---------------------------------------------------------------- sample

QString statusText(Status s) {
    switch (s) {
    case Status::New: return "New";
    case Status::Degassing: return "Degassing";
    case Status::Degassed: return "Degassed";
    case Status::Analysing: return "Analysing";
    case Status::Complete: return "Complete";
    case Status::Stopped: return "Stopped";
    case Status::Imported: return "Imported";
    }
    return {};
}

Status statusFromText(const QString& s) {
    for (Status v : {Status::New, Status::Degassing, Status::Degassed, Status::Analysing, Status::Complete, Status::Stopped,
                     Status::Imported})
        if (statusText(v).compare(s, Qt::CaseInsensitive) == 0) return v;
    return Status::New;
}

QJsonObject Sample::toJson() const {
    QJsonArray pts, p0, trace, lg;
    for (const Point& p : points)
    {
        QJsonArray row{p.x, p.p, p.p0, p.n, p.t, p.desorption ? 1 : 0};
        if (!std::isnan(p.dosed)) row.append(p.dosed);
        pts.append(row);
    }
    for (const QPointF& q : p0Readings) p0.append(QJsonArray{q.x(), q.y()});
    for (const QPointF& q : degasTrace) trace.append(QJsonArray{q.x(), q.y()});
    for (const LogEntry& e : log) lg.append(QJsonArray{iso(e.t), e.text});
    QJsonObject o{{"format", "libresorb-sample-1"},
            {"id", id},
            {"name", name},
            {"owner", owner},
            {"owner_folder", ownerSlug},
            {"comment", comment},
            {"material", material},
            {"source", source},
            {"created", iso(created)},
            {"status", statusText(status)},
            {"mass", QJsonObject{{"tube_g", jnum(tubeMass)}, {"before_degas_g", jnum(massBefore)},
                                 {"degassed_g", jnum(massDegassed)}}},
            {"degas", QJsonObject{{"method", degas.toJson()}, {"station", station}, {"planned_port", plannedPort},
                                  {"start", iso(degasStart)}, {"end", iso(degasEnd)}, {"skipped", degasSkipped},
                                  {"skip_at", iso(degasSkipAt)}, {"skip_to_stage", degasSkipTo}, {"skip_temp_C", jnum(degasSkipTemp)},
                                  {"old_flag", degasOldFlag}, {"instrument", degasInstrument},
                                  {"trace_min_C", trace}}},
            {"analysis", QJsonObject{{"method", method.toJson()}, {"port", port}, {"start", iso(start)}, {"end", iso(end)},
                                     {"instrument", instrument}, {"free_space_warm_cm3", jnum(warmFs)},
                                     {"free_space_cold_cm3", jnum(coldFs)}, {"p0_min_mmHg", p0},
                                     {"points_columns", "P/P0, P mmHg, P0 mmHg, quantity cm3/g STP, time min, desorption[, gas dosed cm3 STP]"},
                                     {"points", pts}}},
            {"report", report.toJson()},
            {"log", lg}};
    if (!uncertain.isEmpty()) o["points_uncertain"] = uncertain;
    if (!stated.isEmpty()) o["stated_results"] = stated;
    return o;
}

// LibreSorb before 0.9.17 took the two bytes after a point's time for a part of it: 42 min was saved as
// 47 · 65536 + 42. The time is the low 16 bits (tristar-3000.md). Only for whole numbers of that size whose low bits
// run forward, in a run of the real analyser shorter than 45 days (where 16 bits would start again); else left as saved.
static void repairMinutes(const QVector<double*>& minutes) {
    bool wrong = false;
    double before = 0;
    for (const double* t : minutes) {
        if (!(*t >= 0 && *t <= 4294967295.0 && *t == std::floor(*t))) return;
        const double low = double(quint32(*t) & 0xFFFF);
        if (low < before) return;
        before = low;
        wrong = wrong || *t > 0xFFFF;
    }
    if (wrong)
        for (double* t : minutes) *t = double(quint32(*t) & 0xFFFF);
}

Sample Sample::fromJson(const QJsonObject& o) {
    Sample s;
    s.id = o["id"].toString();
    s.name = o["name"].toString();
    s.owner = o["owner"].toString();
    s.ownerSlug = o["owner_folder"].toString();
    s.comment = o["comment"].toString();
    s.material = o["material"].toString();
    s.source = o["source"].toString();
    s.created = fromIso(o["created"]);
    s.status = statusFromText(o["status"].toString());
    const QJsonObject m = o["mass"].toObject(), d = o["degas"].toObject(), a = o["analysis"].toObject();
    s.tubeMass = num(m, "tube_g", NAN);
    s.massBefore = num(m, "before_degas_g", NAN);
    s.massDegassed = num(m, "degassed_g", NAN);
    s.degas = DegasMethod::fromJson(d["method"].toObject());
    s.station = d["station"].toInt();
    s.plannedPort = d["planned_port"].toInt();
    s.degasStart = fromIso(d["start"]);
    s.degasInstrument = d["instrument"].toString();
    s.degasEnd = fromIso(d["end"]);
    s.degasSkipped = d["skipped"].toBool();
    s.degasSkipAt = fromIso(d["skip_at"]);
    s.degasSkipTo = std::max(0, d["skip_to_stage"].toInt());
    s.degasSkipTemp = num(d, "skip_temp_C", NAN);
    s.degasOldFlag = d["old_flag"].toBool();
    for (const QJsonValue& v : d["trace_min_C"].toArray()) {
        const QJsonArray r = v.toArray();
        s.degasTrace << QPointF(r.at(0).toDouble(), r.at(1).toDouble());
    }
    s.method = AnalysisMethod::fromJson(a["method"].toObject());
    s.port = a["port"].toInt();
    s.start = fromIso(a["start"]);
    s.end = fromIso(a["end"]);
    s.instrument = a["instrument"].toString();
    s.uncertain = o["points_uncertain"].toString();
    s.stated = o["stated_results"].toObject();
    s.warmFs = num(a, "free_space_warm_cm3", NAN);
    s.coldFs = num(a, "free_space_cold_cm3", NAN);
    for (const QJsonValue& v : a["p0_min_mmHg"].toArray()) {
        const QJsonArray r = v.toArray();
        s.p0Readings << QPointF(r.at(0).toDouble(), r.at(1).toDouble());
    }
    for (const QJsonValue& v : a["points"].toArray()) {
        const QJsonArray r = v.toArray();
        auto at = [&](int k) { return r.at(k).isNull() ? NAN : r.at(k).toDouble(); };   // NaN is saved as null
        s.points.append({at(0), at(1), at(2), at(3), at(4), r[5].toInt() != 0, r.size() > 6 ? at(6) : NAN});
    }
    if (s.instrument != "simulator" && !(s.end.isValid() && s.start.isValid() && s.start.daysTo(s.end) >= 45)) {
        QVector<double*> points, p0;
        for (Point& p : s.points) points << &p.t;
        for (QPointF& q : s.p0Readings) p0 << &q.rx();
        repairMinutes(points);
        repairMinutes(p0);
    }
    s.report = ReportSettings::fromJson(o["report"].toObject());
    for (const QJsonValue& v : o["log"].toArray()) {
        const QJsonArray r = v.toArray();
        s.log.append({fromIso(r.at(0)), r.at(1).toString()});
    }
    return s;
}

bool Sample::save(QString* error) {
    if (path.isEmpty()) {
        if (error) *error = "the sample has no file";
        return false;
    }
    return saveJson(path, toJson(), error);
}

bool Sample::load(const QString& path, Sample* s, QString* error) {
    QString e;
    const QJsonObject o = readJson(path, &e);
    if (o["format"].toString() != "libresorb-sample-1") {
        if (error) *error = o.isEmpty() && !e.isEmpty() ? e : QStringLiteral("not a LibreSorb sample file");
        return false;
    }
    *s = fromJson(o);
    s->path = path;
    return true;
}

QString samplesDir(const QString& root, const QString& slug) { return root + "/" + slug + "/samples"; }

QString newSampleId(const QString& root) {
    // yyMM-nnn, counting every user's samples of the month (ids are unique in the data folder)
    const QString prefix = QDate::currentDate().toString("yyMM") + "-";
    int top = 0;
    const QDir rd(root);
    for (const QString& u : rd.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QDir sd(samplesDir(root, u));
        for (const QString& f : sd.entryList({prefix + "*.json"}, QDir::Files))
            top = std::max(top, QFileInfo(f).completeBaseName().mid(prefix.size()).toInt());   // also past 999
    }
    return prefix + QString::number(top + 1).rightJustified(3, '0');
}

QVector<Sample> listSamples(const QString& root, const QString& slug) {
    QVector<Sample> v;
    QStringList users;
    if (slug.isEmpty()) users = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    else users << slug;
    for (const QString& u : users) {
        const QDir sd(samplesDir(root, u));
        for (const QFileInfo& fi : sd.entryInfoList({"*.json"}, QDir::Files)) {
            Sample s;
            if (Sample::load(fi.absoluteFilePath(), &s)) v << s;
        }
    }
    std::sort(v.begin(), v.end(), [](const Sample& a, const Sample& b) {
        return a.created != b.created ? a.created > b.created : a.id > b.id;
    });
    return v;
}

QString methodFileName(const QString& name) {
    QString s = name.toLower().normalized(QString::NormalizationForm_D);
    s.remove(QRegularExpression("[\\x{0300}-\\x{036f}]"));
    s.replace(QRegularExpression("[^a-z0-9]+"), "-");
    s.remove(QRegularExpression("^-+|-+$"));
    return (s.isEmpty() ? QStringLiteral("method") : s) + ".json";
}

bool saveJson(const QString& path, const QJsonObject& o, QString* error) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson(QJsonDocument::Indented)) < 0 || !f.commit()) {
        if (error) *error = "can't write " + QDir::toNativeSeparators(path);
        return false;
    }
    return true;
}

QJsonObject readJson(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = "can't read " + QDir::toNativeSeparators(path);
        return {};
    }
    QJsonParseError pe;
    const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &pe);
    if (!d.isObject()) {
        if (error) *error = QDir::toNativeSeparators(path) + ": " + pe.errorString();
        return {};
    }
    return d.object();
}

template <typename M>
static QVector<Named<M>> listMethods(const QString& root, const QString& slug, const QString& kind) {
    QVector<Named<M>> v;
    const QStringList dirs{root + "/methods/" + kind, slug.isEmpty() ? QString() : root + "/" + slug + "/methods/" + kind};
    for (int i = 0; i < dirs.size(); ++i) {
        if (dirs[i].isEmpty()) continue;
        for (const QFileInfo& fi : QDir(dirs[i]).entryInfoList({"*.json"}, QDir::Files, QDir::Name)) {
            const QJsonObject o = readJson(fi.absoluteFilePath());
            if (o.isEmpty()) continue;
            v.append({M::fromJson(o), fi.absoluteFilePath(), i == 0});
        }
    }
    return v;
}

QVector<Named<DegasMethod>> listDegasMethods(const QString& root, const QString& slug) {
    return listMethods<DegasMethod>(root, slug, "degas");
}

QVector<Named<AnalysisMethod>> listAnalysisMethods(const QString& root, const QString& slug) {
    return listMethods<AnalysisMethod>(root, slug, "analysis");
}

}  // namespace sorb
