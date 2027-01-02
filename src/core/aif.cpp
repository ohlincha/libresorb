#include "core/aif.h"

#include <QMap>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace sorb {
namespace {

bool fail(QString* error, const QString& e) {
    if (error) *error = e;
    return false;
}

struct Token {
    QString text;
    bool quoted = false;
};

// STAR/CIF tokens: whitespace separates them; '…' and "…" quote (the closing quote is one followed by a space or the
// line end); a line beginning with ';' opens a text field up to the next such line; '#' starts a remark
QVector<Token> tokens(const QString& text) {
    QVector<Token> out;
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("\r\n|\r|\n")));
    for (int li = 0; li < lines.size(); ++li) {
        const QString& l = lines[li];
        if (l.startsWith(';')) {   // a text field
            QString field = l.mid(1);
            while (++li < lines.size() && !lines[li].startsWith(';')) field += '\n' + lines[li];
            out.append({field.trimmed(), true});
            continue;
        }
        int i = 0;
        while (i < l.size()) {
            if (l[i].isSpace()) {
                ++i;
                continue;
            }
            if (l[i] == '#') break;
            if (l[i] == '\'' || l[i] == '"') {
                const QChar qc = l[i];
                int j = i + 1;
                while (j < l.size() && !(l[j] == qc && (j + 1 == l.size() || l[j + 1].isSpace()))) ++j;
                out.append({l.mid(i + 1, j - i - 1), true});
                i = j + 1;
                continue;
            }
            int j = i;
            while (j < l.size() && !l[j].isSpace()) ++j;
            out.append({l.mid(i, j - i), false});
            i = j;
        }
    }
    return out;
}

struct Loop {
    QStringList tags;   // lower case
    QStringList values;
    int rows() const { return tags.isEmpty() ? 0 : int(values.size() / tags.size()); }
    QString at(int row, int col) const { return values.value(row * int(tags.size()) + col); }
};

struct Block {
    QString name;
    QMap<QString, QString> items;   // tag (lower case) -> value
    QVector<Loop> loops;
    int more = 0;                   // data blocks after this one (not read)
    QString value(std::initializer_list<const char*> tags) const {
        for (const char* t : tags)
            if (const QString v = items.value(QLatin1String(t)).trimmed(); !v.isEmpty() && v != "?" && v != ".") return v;
        return {};
    }
};

bool keyword(const Token& t) {
    if (t.quoted) return false;
    const QString l = t.text.toLower();
    return l == "loop_" || l.startsWith("data_") || l.startsWith("save_") || l == "global_" || l == "stop_";
}

bool readBlock(const QVector<Token>& tk, Block* b, QString* error) {
    int i = 0;
    while (i < tk.size() && !(!tk[i].quoted && tk[i].text.startsWith(QLatin1String("data_"), Qt::CaseInsensitive))) ++i;
    if (i == tk.size()) return fail(error, QStringLiteral("no data_ block. Expected is an AIF: data_NAME, then _tag value lines and loop_ tables."));
    b->name = tk[i++].text.mid(5);
    while (i < tk.size()) {
        const Token& t = tk[i];
        if (!t.quoted && t.text.startsWith(QLatin1String("data_"), Qt::CaseInsensitive)) {
            for (; i < tk.size(); ++i) b->more += !tk[i].quoted && tk[i].text.startsWith(QLatin1String("data_"), Qt::CaseInsensitive);
            break;
        }
        if (!t.quoted && t.text.compare(QLatin1String("loop_"), Qt::CaseInsensitive) == 0) {
            Loop lp;
            ++i;
            while (i < tk.size() && !tk[i].quoted && tk[i].text.startsWith('_')) lp.tags << tk[i++].text.toLower();
            while (i < tk.size() && !keyword(tk[i]) && !(!tk[i].quoted && tk[i].text.startsWith('_'))) lp.values << tk[i++].text;
            if (lp.tags.isEmpty()) return fail(error, QStringLiteral("a loop_ without column names."));
            if (lp.values.size() % lp.tags.size())
                return fail(error, QStringLiteral("the table of %1 has %2 values, not a whole number of rows of %3.")
                                       .arg(lp.tags[0]).arg(lp.values.size()).arg(lp.tags.size()));
            b->loops << lp;
            continue;
        }
        if (!t.quoted && t.text.startsWith('_')) {
            if (i + 1 >= tk.size() || keyword(tk[i + 1]) || (!tk[i + 1].quoted && tk[i + 1].text.startsWith('_')))
                return fail(error, QStringLiteral("%1 has no value.").arg(t.text));
            b->items.insert(t.text.toLower(), tk[i + 1].text);
            i += 2;
            continue;
        }
        ++i;   // save_ frames and stray words: passed over
    }
    return true;
}

// a number as STAR writes it: "1.23(4)" has its uncertainty in brackets; "?" and "." are unknown
double number(QString v, bool* ok) {
    v = v.trimmed();
    if (const int k = v.indexOf('('); k > 0) v = v.left(k);
    return v.toDouble(ok);
}

struct Gas {
    const char* formula;
    const char* name;
    double molarMass;   // g/mol
    double csa;         // nm², 0: nitrogen's kept
    double liquid;      // g/cm³ of the liquid adsorbate for pore volumes; 0: nitrogen's kept; NaN: none (no pore volumes)
    QStringList words;
};
// molar masses: IUPAC standard atomic weights; cross-sections: N₂ 0.162 nm² (the program's value), Ar 0.142 nm² and
// Kr 0.202 nm² (ISO 9277, as listed in report.cpp).
// Liquid densities for pore volumes (Gurvich: the adsorbate in the pores as the bulk liquid at the bath temperature):
// argon at its normal boiling point (87.3 K), 1.395 g/cm³ (34.93 mol/L; saturated liquid, NIST Chemistry WebBook, Thermophysical
// Properties of Fluid Systems, from the equation of state of Tegeler, Span and Wagner, J. Phys. Chem. Ref. Data 28 (1999) 779).
// Krypton is measured at 77 K, below its triple point (115.8 K): there is no liquid at that temperature and no generally agreed
// density of the adsorbate (supercooled liquid or solid values are in use), so no pore volume is given for krypton.
const Gas* gasFor(const QString& n) {
    static const QVector<Gas> gases{
        {"N2", "Nitrogen", 28.014, 0, 0, {"nitrogen", "n2"}},            {"Ar", "Argon", 39.948, 0.142, 1.395, {"argon", "ar"}},
        {"Kr", "Krypton", 83.798, 0.202, NAN, {"krypton", "kr"}},        {"CO2", "Carbon dioxide", 44.009, 0, 0, {"carbon dioxide", "co2"}},
        {"O2", "Oxygen", 31.998, 0, 0, {"oxygen", "o2"}},                {"CH4", "Methane", 16.043, 0, 0, {"methane", "ch4"}},
        {"H2", "Hydrogen", 2.016, 0, 0, {"hydrogen", "h2"}},             {"H2O", "Water", 18.015, 0, 0, {"water", "h2o"}}};
    const QString l = n.trimmed().toLower();
    for (const Gas& g : gases)
        if (g.words.contains(l)) return &g;
    return nullptr;
}

}  // namespace

namespace aif {

bool parse(const QByteArray& data, Sample* s, QString* error, const ReadChoices& choices, OpenQuestion* q) {
    *s = Sample();
    s->massBefore = NAN;
    Block b;
    if (!readBlock(tokens(textunits::decode(data)), &b, error)) return false;
    const char* const expected = "Expected is an AIF with loop_ tables of _adsorp_pressure, _adsorp_p0 and _adsorp_amount (and _desorp_…).";
    // the gas and its temperature
    AnalysisMethod& m = s->method;
    m.name = "From the file";
    const QString gasName = b.value({"_adsorptive_name", "_exptl_adsorptive"});
    const Gas* gas = gasName.isEmpty() ? nullptr : gasFor(gasName);
    if (gas && QLatin1String(gas->formula) != QLatin1String("N2")) {
        m.gas.name = gas->name;
        m.gas.formula = gas->formula;
        if (gas->csa > 0) m.gas.csa = gas->csa;
        QString liquid;
        if (std::isnan(gas->liquid)) {   // 0: no pore volumes (report.cpp)
            m.gas.density = 0;
            liquid = QStringLiteral("no pore volumes: at 77 K krypton is below its triple point, and there is no agreed density of the adsorbate");
        } else if (gas->liquid > 0) {
            m.gas.density = gas->molarMass / (gas->liquid * 22414.0);   // cm³ liquid per cm³ STP
            liquid = QStringLiteral("pore volumes with the liquid density of %1, %2 g/cm³").arg(QString::fromLatin1(gas->name).toLower()).arg(gas->liquid, 0, 'f', 3);
        } else {
            liquid = QStringLiteral("the liquid density of N₂ is used for pore volumes");
        }
        const QString note = QStringLiteral("Adsorptive %1: cross-section %2 nm²; %3.").arg(gas->name).arg(m.gas.csa, 0, 'f', 3).arg(liquid);
        s->note(note);
        if (q) q->taken << note;
    } else if (!gas && !gasName.isEmpty()) {
        m.gas.name = m.gas.formula = gasName.left(40);
        const QString note = QStringLiteral("Adsorptive %1: not known to LibreSorb; the constants of N₂ are used.").arg(gasName.left(40));
        s->note(note);
        if (q) q->taken << note;
    }
    if (const QString t = b.value({"_exptl_temperature"}); !t.isEmpty()) {
        bool ok = false;
        const double v = number(t, &ok);
        const QString u = b.value({"_units_temperature"}).toLower();
        const bool celsius = u.contains('c') && !u.contains('k');
        if (!ok || !(celsius ? v > -273.15 : v > 0)) return fail(error, QStringLiteral("the temperature \"%1\" is not a number. ").arg(t.left(20)) + expected);
        m.gas.bathK = celsius ? v + 273.15 : v;
    } else {
        s->note(QStringLiteral("The file gives no temperature; %1 K taken.").arg(m.gas.bathK));
    }
    // the sample
    s->name = b.value({"_adsnt_sample_name", "_adsnt_sample_id", "_sample_id", "_adsnt_material_name", "_adsnt_material_id", "_sample_material_id"});
    if (s->name.isEmpty()) s->name = b.name;
    const QString material = b.value({"_adsnt_material_name", "_adsnt_material_id", "_sample_material_id"});
    if (!material.isEmpty() && material != s->name) s->comment = "Material: " + material;
    if (const QString w = b.value({"_adsnt_sample_mass", "_exptl_sample_mass"}); !w.isEmpty()) {
        bool ok = false;
        const double v = number(w, &ok);
        const QString u = b.value({"_units_mass"}).trimmed().toLower();
        const double f = u.isEmpty() || u == "g" ? 1 : u == "mg" ? 1e-3 : u == "kg" ? 1e3 : NAN;
        if (std::isnan(f)) return fail(error, QStringLiteral("the mass unit \"%1\" is not known. Expected is g, mg or kg.").arg(u.left(20)));
        if (ok && v > 0) s->massBefore = v * f;
    }
    if (const QString t = b.value({"_adsnt_degas_temperature", "_exptl_activation_temperature"}); !t.isEmpty()) {   // one degas stage
        bool ok = false, okTime = false;
        const double v = number(t, &ok), time = number(b.value({"_adsnt_degas_time"}), &okTime);
        const QString u = b.value({"_units_temperature"}).toLower(), tu = b.value({"_units_time"}).toLower();
        const double c = u.contains('c') && !u.contains('k') ? v : v - 273.15;
        const double min = tu.startsWith('s') ? time / 60 : tu.startsWith('h') ? time * 60 : time;
        if (ok && c > -50 && c < 1000) {
            s->degas.name = QStringLiteral("From the file");
            s->degas.stages = {DegasStage{c, 10, okTime && min >= 0 && !tu.isEmpty() ? min : 0}};
        }
    }
    s->instrument = b.value({"_exptl_instrument"}).left(80);
    if (const QString d = b.value({"_exptl_date"}); !d.isEmpty()) {
        QDateTime t = QDateTime::fromString(d, Qt::ISODate);
        if (!t.isValid()) t = QDateTime(QDate::fromString(d.left(10), Qt::ISODate), QTime(0, 0));
        if (t.isValid()) s->start = s->end = t;
    }
    // units of the points; an explicit pressure unit (--pressure-unit, the window's answer) applies to the pressures and P₀
    const QString pu = b.value({"_units_pressure"}), au = b.value({"_units_sorbed_amount", "_units_loading"});
    const QString pl = pu.toLower();
    bool relative = pl.contains("relative") || pl.contains("p/p0") || pl.contains(QStringLiteral("p/p₀"));
    double pf = 0;   // mmHg per unit; 0: not named
    if (!pu.isEmpty() && !relative) {
        pf = QString(pl).remove(QLatin1Char(0x20)) == QLatin1String("mpa") ? 7500.617 : textunits::pressure("(" + pu + ")");
        if (!(pf > 0)) return fail(error, QStringLiteral("the pressure unit \"%1\" is not known. Expected is Pa, kPa, MPa, bar, mbar, mmHg, Torr, atm, psi or relative.").arg(pu.left(20)));
    }
    // a unit chosen (--pressure-unit, the window's answer) is for pressures the file gives without one; a unit the file
    // names stays, and the result says so
    bool chosenAbsolute = choices.pressure != PressureKind::Unset && choices.pressure != PressureKind::Relative;
    if (choices.pressure != PressureKind::Unset && !pu.isEmpty()) {
        const bool same = relative ? choices.pressure == PressureKind::Relative : chosenAbsolute && std::abs(pressureFactor(choices.pressure) / pf - 1) < 1e-6;
        if (!same) {
            const QString note = QStringLiteral("The file gives the pressures in %1 (_units_pressure); read so, not as %2.").arg(pu.left(20), pressureKindName(choices.pressure));
            s->note(note);
            if (q) q->taken << note;
        }
        chosenAbsolute = false;
    } else if (chosenAbsolute) {
        pf = pressureFactor(choices.pressure);
    }
    // "relative" chosen: for pressures without a unit in a file without saturation pressures (decided below)
    const bool chosenRelative = choices.pressure == PressureKind::Relative && pu.isEmpty();
    const double molarMass = gas ? gas->molarMass : 0;   // mg/g only for a gas the file names
    double af = 1;   // cm³ STP/g per unit
    if (!au.isEmpty()) {
        af = textunits::quantity(au);
        if (af == 0) {   // a mass per mass: needs the gas's molar mass
            const QString l = au.toLower();
            const double mgPerG = l.contains("wt") || l.contains('%') ? 10 : l.contains(QRegularExpression(QStringLiteral("\\bmg\\s*/\\s*g\\b"))) ? 1
                                  : l.contains(QRegularExpression(QStringLiteral("\\bg\\s*/\\s*g\\b"))) ? 1000 : NAN;
            if (std::isnan(mgPerG)) return fail(error, QStringLiteral("the unit of the quantity adsorbed \"%1\" is not known. Expected is cm³/g STP, mmol/g, mol/kg or mg/g.").arg(au.left(20)));
            if (!(molarMass > 0)) return fail(error, QStringLiteral("the quantity adsorbed is in %1, and the molar mass of %2 is not known.").arg(au.left(20), gasName.left(30)));
            af = mgPerG * 22.414 / molarMass;
        }
        if (!(af > 0)) return fail(error, QStringLiteral("the unit of the quantity adsorbed \"%1\" is not known. Expected is cm³/g STP, mmol/g, mol/kg or mg/g.").arg(au.left(20)));
        if (af != 1) s->note(QStringLiteral("The quantity adsorbed in the file is in %1; converted to cm³/g STP (22.414 cm³ STP per mmol).").arg(au.left(20)));
    }
    // the points: adsorption, then desorption. A loop is an adsorption or desorption table by its tags (any of them, not only
    // the first); the columns are found by name.
    struct Raw {
        double p, p0, n;
        bool des;
    };
    QVector<Raw> raw;
    int missingP0 = 0;   // rows without P₀ ("?" or ".") in a table that has P₀ for other rows
    bool p0Column = false;
    const QString globalP0Text = b.value({"_exptl_p0", "_adsorp_p0", "_exptl_saturation_pressure"});
    bool okGlobal = false;
    const double globalP0 = globalP0Text.isEmpty() ? NAN : number(globalP0Text, &okGlobal);
    const bool haveGlobalP0 = okGlobal && globalP0 > 0;
    for (bool des : {false, true}) {
        const QString pre = des ? QStringLiteral("_desorp_") : QStringLiteral("_adsorp_");
        for (const Loop& lp : b.loops) {
            if (!std::any_of(lp.tags.begin(), lp.tags.end(), [&](const QString& t) { return t.startsWith(pre); })) continue;
            const int pc = int(lp.tags.indexOf(pre + "pressure")), p0c = int(lp.tags.indexOf(pre + "p0"));
            int nc = int(lp.tags.indexOf(pre + "amount"));
            if (nc < 0) nc = int(lp.tags.indexOf(pre + "amount_excess"));
            if (nc < 0) nc = int(lp.tags.indexOf(pre + "amount_absolute"));
            if (pc < 0 || nc < 0) return fail(error, QStringLiteral("the table of %1 has no %2pressure or %2amount. ").arg(lp.tags[0], pre) + expected);
            p0Column = p0Column || p0c >= 0;
            const int first = int(raw.size());
            for (int r = 0; r < lp.rows(); ++r) {
                bool okP = false, okN = false, okP0 = false;
                const double p = number(lp.at(r, pc), &okP), n = number(lp.at(r, nc), &okN);
                const double p0 = p0c >= 0 ? number(lp.at(r, p0c), &okP0) : NAN;
                if (!okP || !okN || !std::isfinite(n))
                    return fail(error, QStringLiteral("row %1 of the %2 table (\"%3\", \"%4\") is not a pressure and a quantity. ")
                                           .arg(r + 1).arg(des ? "desorption" : "adsorption", lp.at(r, pc).left(20), lp.at(r, nc).left(20)) + expected);
                if (p0c >= 0 && !(okP0 && p0 > 0)) {
                    const QString v = lp.at(r, p0c).trimmed();
                    if (v != "?" && v != ".")
                        return fail(error, QStringLiteral("row %1 of the %2 table: the saturation pressure \"%3\" is not a pressure. ")
                                               .arg(r + 1).arg(des ? "desorption" : "adsorption", v.left(20)) + expected);
                }
                raw << Raw{p, okP0 && p0 > 0 ? p0 : NAN, n, des};
            }
            // a row without P₀ in a table with P₀: the P₀ of the nearest row before it (else after it) in the same table,
            // else the file's own P₀ item
            for (int r = first; r < raw.size(); ++r) {
                if (!std::isnan(raw[r].p0) || p0c < 0) continue;
                double near = NAN;
                for (int k = r - 1; k >= first && std::isnan(near); --k) near = raw[k].p0;
                for (int k = r + 1; k < raw.size() && std::isnan(near); ++k) near = raw[k].p0;
                if (std::isnan(near) && haveGlobalP0) near = globalP0;
                if (!std::isnan(near)) raw[r].p0 = near, ++missingP0;
            }
        }
    }
    if (raw.isEmpty()) return fail(error, QStringLiteral("no points. ") + expected);
    if (haveGlobalP0)   // rows of a table without its own P₀ column: the file's one P₀
        for (Raw& r : raw)
            if (std::isnan(r.p0)) r.p0 = globalP0;
    const bool noP0 = std::none_of(raw.begin(), raw.end(), [](const Raw& r) { return !std::isnan(r.p0); });
    const bool anyP0 = std::all_of(raw.begin(), raw.end(), [](const Raw& r) { return !std::isnan(r.p0); });
    if (missingP0) {
        const QString note = QStringLiteral("%1 point(s) have no saturation pressure in the file; the P₀ of the nearest point of the same table is used.").arg(missingP0);
        s->note(note);
        if (q) q->taken << note;
    }
    if (b.more) s->note(QStringLiteral("The file has %1 more data blocks; the first (%2) is read.").arg(b.more).arg(b.name));
    // a file with saturation pressures: P/P₀ is the pressure divided by them, whatever was chosen
    if (chosenRelative && noP0) relative = true;
    else if (chosenRelative) {
        const QString note = QStringLiteral("The file gives saturation pressures (_adsorp_p0); P/P₀ is the pressure divided by them, not the pressure read as P/P₀.");
        s->note(note);
        if (q) q->taken << note;
    }
    // P/P₀: the pressure divided by P₀, or the pressure itself when it is relative; without P₀ and unit, ask
    bool asRelative = relative;
    if (!relative && !anyP0) {
        const bool small = std::all_of(raw.begin(), raw.end(), [](const Raw& r) { return r.p >= 0 && r.p < 1.2; });
        if (p0Column && noP0)
            return fail(error, QStringLiteral("the table has a saturation pressure column (_adsorp_p0), but no value in it, so P/P₀ is not known. ") + expected);
        if (p0Column)
            return fail(error, QStringLiteral("a table without a saturation pressure column (_adsorp_p0 or _desorp_p0), and the file has no P₀ of its own (_exptl_p0), "
                                              "so P/P₀ is not known for its points. ") + expected);
        if (pu.isEmpty() && small) {
            if (q) q->pressure = true, q->likelyPressure = PressureKind::Relative;
            if (chosenAbsolute)
                return fail(error, QStringLiteral("the pressures are in %1, and the file has no saturation pressure (_adsorp_p0), so P/P₀ is not known.")
                                       .arg(pressureKindName(choices.pressure)));
            asRelative = true;
            if (choices.pressure == PressureKind::Unset) {
                const QString note = QStringLiteral("The file names no pressure unit and no P₀; the pressures taken as P/P₀.");
                s->note(note);
                if (q) q->taken << note;
            }
        } else {
            return fail(error, QStringLiteral("not every point has its saturation pressure (_adsorp_p0), so P/P₀ is not known. "
                                              "LibreSorb reads isotherms below the saturation pressure. ") + expected);
        }
    } else if (!relative && pf == 0) {
        s->note(QStringLiteral("The file names no pressure unit; P/P₀ is the pressure divided by P₀ (pressures in mmHg not known)."));
    }
    for (const Raw& r : raw) {
        Point p;
        p.x = asRelative ? r.p : r.p / r.p0;
        if (!(p.x >= 0 && p.x < 1.2))
            return fail(error, QStringLiteral("P/P₀ %1 (pressure %2) is not from 0 to 1. ").arg(p.x, 0, 'g', 4).arg(r.p, 0, 'g', 6) + expected);
        if (p.x == 0 && r.n != 0) return fail(error, QStringLiteral("a quantity adsorbed at P/P₀ 0. ") + expected);
        if (!asRelative && pf > 0) p.p0 = r.p0 * pf, p.p = r.p * pf;
        else p.p = p.x * p.p0;
        p.n = r.n * af;
        p.desorption = r.des;
        s->points << p;
    }
    if (au.isEmpty()) {   // no unit for the quantity adsorbed
        double top = 0;
        for (const Point& p : s->points) top = std::max(top, p.n);
        const AmountUnit likely = likelyAmountUnit(QStringLiteral("amount"), top);
        if (q) q->amount = true, q->likelyAmount = likely, q->massOffered = molarMass > 0, q->amountHeading = QStringLiteral("_adsorp_amount");
        const AmountUnit u = choices.amount == AmountUnit::Unset ? AmountUnit::Cm3Stp : choices.amount;
        const double f = amountFactor(u, molarMass);
        if (!(f > 0)) return fail(error, QStringLiteral("mg/g needs the molar mass of the gas (%1 is not known).").arg(gasName.left(30)));
        for (Point& p : s->points) p.n *= f;
        const QString note = choices.amount == AmountUnit::Unset
                                 ? QStringLiteral("The file names no unit for the quantity adsorbed (_units_sorbed_amount); taken as cm³/g STP.") +
                                       (likely != AmountUnit::Cm3Stp ? QStringLiteral(" The values look like %1.").arg(amountUnitName(likely)) : QString())
                                 : QStringLiteral("The file names no unit for the quantity adsorbed; read as %1, as chosen%2.")
                                       .arg(amountUnitName(u), f != 1 ? QStringLiteral(", converted to cm³/g STP") : QString());
        s->note(note);
        if (q) q->taken << note;
    }
    m.table.clear();
    for (const Point& p : s->points) m.table.append({p.x, p.desorption, {}});
    return true;
}

}  // namespace aif
}  // namespace sorb
