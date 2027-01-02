#include "core/fileread.h"

#include "core/tristarreport.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>

namespace sorb {

FileKind fileKind(const QString& path) {
    QByteArray d;
    {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) d = f.read(65536);
    }
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "smp" || suffix == "xls" || suffix == "xlsx" || d.startsWith("^vMIC") || tristarreport::isExcel(d)) return FileKind::Instrument;
    if (suffix == "json" || d.trimmed().startsWith('{')) return FileKind::SampleJson;
    if (suffix == "aif") return FileKind::Aif;
    // an AIF (a CIF-like STAR file): a data_ block with an adsorption loop or the AIF version
    static const QRegularExpression block(QStringLiteral("(^|\\n)\\s*data_\\S"));
    if (QString::fromLatin1(d).contains(block) && (d.contains("_adsorp_") || d.contains("_audit_aif_version"))) return FileKind::Aif;
    return FileKind::Text;
}

bool isImportedKind(FileKind k) { return k == FileKind::Text || k == FileKind::Aif; }

OpenQuestion mergeQuestions(const QVector<OpenQuestion>& qs) {
    OpenQuestion m;
    QMap<int, int> amountVotes, pressureVotes;
    AmountUnit firstAmount = AmountUnit::Unset;
    PressureKind firstPressure = PressureKind::Unset;
    bool massAll = true;
    for (const OpenQuestion& q : qs) {
        m.taken += q.taken;
        if (!q.any()) continue;
        m.files += q.files;
        if (q.amount) {
            if (!m.amount) m.amountHeading = q.amountHeading, firstAmount = q.likelyAmount;
            else if (m.amountHeading != q.amountHeading) m.amountHeading.clear();
            m.amount = true;
            massAll = massAll && q.massOffered;
            ++amountVotes[int(q.likelyAmount)];
        }
        if (q.pressure) {
            if (!m.pressure) firstPressure = q.likelyPressure;
            m.pressure = true;
            ++pressureVotes[int(q.likelyPressure)];
        }
    }
    auto pick = [](const QMap<int, int>& votes, int first) {
        int best = first, n = votes.value(first);
        for (auto it = votes.begin(); it != votes.end(); ++it)
            if (it.value() > n) best = it.key(), n = it.value();
        return best;
    };
    m.massOffered = m.amount && massAll;   // mg/g only if every file names its gas
    if (m.amount) m.likelyAmount = AmountUnit(pick(amountVotes, int(firstAmount)));
    if (m.amount && m.likelyAmount == AmountUnit::MgPerG && !m.massOffered) m.likelyAmount = AmountUnit::Cm3Stp;
    if (m.pressure) m.likelyPressure = PressureKind(pick(pressureVotes, int(firstPressure)));
    return m;
}

QString questionText(const OpenQuestion& q, bool pressure) {
    const QString which = q.files.size() == 1 ? q.files[0] : QStringLiteral("%1 files").arg(q.files.size());
    if (pressure) return QStringLiteral("%1: is the first column P/P₀ or a pressure?").arg(which);
    const QString col = q.amountHeading.isEmpty() ? QString() : QStringLiteral(" (\"%1\")").arg(q.amountHeading.left(40));
    return QStringLiteral("%1: the quantity adsorbed%2 has no unit. Which unit is it?").arg(which, col);
}

QVector<AmountUnit> amountChoices(bool massOffered) {
    QVector<AmountUnit> v{AmountUnit::Cm3Stp, AmountUnit::MmolPerG, AmountUnit::MolPerKg};
    if (massOffered) v << AmountUnit::MgPerG;
    return v;
}

QVector<PressureKind> pressureChoices() { return {PressureKind::Relative, PressureKind::MmHg, PressureKind::KPa, PressureKind::Bar}; }

QString amountUnitName(AmountUnit u) {
    switch (u) {
    case AmountUnit::Cm3Stp: return QStringLiteral("cm³/g STP");
    case AmountUnit::MmolPerG: return QStringLiteral("mmol/g");
    case AmountUnit::MolPerKg: return QStringLiteral("mol/kg");
    case AmountUnit::MgPerG: return QStringLiteral("mg/g");
    case AmountUnit::Unset: break;
    }
    return {};
}

QString pressureKindName(PressureKind p) {
    switch (p) {
    case PressureKind::Relative: return QStringLiteral("P/P₀ (relative pressure)");
    case PressureKind::MmHg: return QStringLiteral("mmHg");
    case PressureKind::KPa: return QStringLiteral("kPa");
    case PressureKind::Bar: return QStringLiteral("bar");
    case PressureKind::Unset: break;
    }
    return {};
}

bool amountUnitFromText(const QString& t0, AmountUnit* u) {
    QString t = t0.trimmed().toLower();
    t.remove(' ').replace(QStringLiteral("³"), QStringLiteral("3"));
    static const QMap<QString, AmountUnit> names{
        {"cm3/g", AmountUnit::Cm3Stp}, {"cm3/gstp", AmountUnit::Cm3Stp}, {"cm3stp/g", AmountUnit::Cm3Stp}, {"cm3stp", AmountUnit::Cm3Stp},
        {"ccstp", AmountUnit::Cm3Stp}, {"cc/g", AmountUnit::Cm3Stp}, {"mmol/g", AmountUnit::MmolPerG}, {"mol/kg", AmountUnit::MolPerKg},
        {"mg/g", AmountUnit::MgPerG}};
    if (!names.contains(t)) return false;
    *u = names[t];
    return true;
}

bool pressureKindFromText(const QString& t0, PressureKind* p) {
    QString t = t0.trimmed().toLower();
    t.remove(' ').replace(QStringLiteral("₀"), QStringLiteral("0"));
    static const QMap<QString, PressureKind> names{{"p/p0", PressureKind::Relative}, {"relative", PressureKind::Relative},
                                                   {"mmhg", PressureKind::MmHg}, {"torr", PressureKind::MmHg},
                                                   {"kpa", PressureKind::KPa}, {"bar", PressureKind::Bar}};
    if (!names.contains(t)) return false;
    *p = names[t];
    return true;
}

double amountFactor(AmountUnit u, double molarMass) {
    switch (u) {
    case AmountUnit::Unset:
    case AmountUnit::Cm3Stp: return 1;
    case AmountUnit::MmolPerG:
    case AmountUnit::MolPerKg: return 22.414;   // cm³ STP per mmol, as the rest of the program
    case AmountUnit::MgPerG: return molarMass > 0 ? 22.414 / molarMass : 0;
    }
    return 1;
}

double pressureFactor(PressureKind p) {
    switch (p) {
    case PressureKind::MmHg: return 1;
    case PressureKind::KPa: return 7.500617;
    case PressureKind::Bar: return 750.0617;
    default: return 0;
    }
}

// Words first: n, amount, loading, uptake or mol suggest mmol/g; V, volume, cc or "quantity adsorbed" cm³/g STP (the
// analyser's own word). Then the values: more than 60 is too much for mmol/g of a gas near its boiling point (60 mmol/g
// would be 1340 cm³/g STP), so cm³/g STP. Without words or a telling value, cm³/g STP, as the program read such files before.
AmountUnit likelyAmountUnit(const QString& heading, double largest) {
    static const QRegularExpression molar(QStringLiteral("\\bn\\b|^\\s*n_|\\bamount|loading|uptake|\\bmol|excess"), QRegularExpression::CaseInsensitiveOption);
    if (largest > 60) return AmountUnit::Cm3Stp;
    if (heading.contains(molar)) return AmountUnit::MmolPerG;
    return AmountUnit::Cm3Stp;
}

QString openedNameKey(const Sample& s) { return s.source.toLower() + QLatin1Char('|') + s.name; }

QString openedKey(const Sample& s) {
    QCryptographicHash h(QCryptographicHash::Sha1);
    for (const Point& p : s.points)
        h.addData(QStringLiteral("%1 %2 %3 %4 %5;").arg(p.x, 0, 'g', 12).arg(p.n, 0, 'g', 12).arg(p.p, 0, 'g', 12).arg(p.p0, 0, 'g', 12)
                      .arg(p.desorption ? 'd' : 'a').toUtf8());
    return openedNameKey(s) + QStringLiteral("|%1|").arg(s.points.size()) + QString::fromLatin1(h.result().toHex());
}

}  // namespace sorb
