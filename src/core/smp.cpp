#include "core/smp.h"
#include "qtcompat.h"

#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QtEndian>
#include <cmath>
#include <cstring>

namespace sorb::smp {

namespace {

struct Buf {
    QByteArray b;
    bool has(int off, int n) const { return off >= 0 && off + n <= b.size(); }
    quint8 u8(int o) const { return has(o, 1) ? quint8(b[o]) : 0; }
    quint16 u16(int o) const { return has(o, 2) ? qFromLittleEndian<quint16>(b.constData() + o) : 0; }
    quint32 u32(int o) const { return has(o, 4) ? qFromLittleEndian<quint32>(b.constData() + o) : 0; }
    double f64(int o) const {
        if (!has(o, 8)) return NAN;
        const quint64 u = qFromLittleEndian<quint64>(b.constData() + o);
        double d;
        std::memcpy(&d, &u, 8);
        return d;
    }
    QString str(int o, int n) const {
        if (!has(o, 1)) return {};
        QByteArray s = b.mid(o, n);
        const int z = int(s.indexOf('\0'));
        if (z >= 0) s.truncate(z);
        return QString::fromLatin1(s).trimmed();
    }
    QDateTime tm(int o) const {   // C struct tm as 9 x u16
        if (!has(o, 18)) return {};
        const int sec = u16(o), min = u16(o + 2), hour = u16(o + 4), mday = u16(o + 6), mon = u16(o + 8), year = u16(o + 10);
        const QDate d(1900 + year, mon + 1, mday);
        const QTime t(hour, min, sec);
        return d.isValid() && t.isValid() && year > 0 ? QDateTime(d, t) : QDateTime();
    }
};

struct Rec { quint8 flag; double p, x, q; int t; QVector<quint16> codes; };

// n records from o: u8 flag, f64 P (mmHg), f64 P/P0, f64 quantity dosed (cm³ STP), u16 time (min), u16 k, k × u16 codes
QVector<Rec> records(const Buf& b, int o, int n, int* end) {
    QVector<Rec> v;
    for (int i = 0; i < n; ++i) {
        if (!b.has(o, 29)) break;
        Rec r;
        r.flag = b.u8(o);
        r.p = b.f64(o + 1);
        r.x = b.f64(o + 9);
        r.q = b.f64(o + 17);
        r.t = b.u16(o + 25);
        const int k = b.u16(o + 27);
        if (k > 16 || !b.has(o + 29, 2 * k)) break;
        for (int j = 0; j < k; ++j) r.codes << b.u16(o + 29 + 2 * j);
        v << r;
        o += 29 + 2 * k;
    }
    if (end) *end = o;
    return v;
}

// the instrument's flags for the calculations a point takes part in (start message, protocols/tristar-3000.md)
quint16 calcMask(const QVector<quint16>& codes) {
    quint16 m = 0;
    for (quint16 c : codes) {
        switch (c) {
        case 0x67: m |= 0x01; break;    // BET
        case 0x68: m |= 0x02; break;    // Langmuir
        case 0x69: m |= 0x04; break;    // t-plot
        case 0x74: m |= 0x08; break;    // alpha-s
        case 0x6d: m |= 0x80; break;    // Dubinin
        case 0x6a: m |= 0x20; break;    // BJH adsorption
        case 0x6b: m |= 0x40; break;    // BJH desorption
        case 0x64: m |= 0x200; break;   // total pore volume
        default: break;
        }
    }
    return m;
}

QStringList roles(const QVector<quint16>& codes) {
    QStringList r;
    for (quint16 c : codes) {
        if (c == 0x67 && !r.contains("BET")) r << "BET";
        else if (c == 0x69 && !r.contains("t")) r << "t";
        else if ((c == 0x6a || c == 0x6b) && !r.contains("BJH")) r << "BJH";
        else if (c == 0x64 && !r.contains("TPV")) r << "TPV";
    }
    return r;
}

}  // namespace

bool parse(const QByteArray& data, Sample* s, QString* error) {
    auto fail = [&](const QString& e) {
        if (error) *error = e;
        return false;
    };
    if (!data.startsWith("^vMIC##&&FS")) return fail("not a TriStar sample file");
    const Buf f{data};
    const int dirOff = int(f.u32(0x18));
    const int q = dirOff + 18;
    const int n = f.u16(q + 1);
    if (!f.has(q, 3 + 10 * n) || n > 500) return fail("the file's directory is damaged");
    QMap<int, Buf> sub;
    for (int i = 0; i < n; ++i) {
        const int id = f.u16(q + 3 + 10 * i), off = int(f.u32(q + 5 + 10 * i)), len = int(f.u32(q + 9 + 10 * i));
        if (f.has(off + 18, len)) sub[id] = Buf{data.mid(off + 18, len)};
    }
    if (!sub.contains(301) || !sub.contains(302)) return fail("the file has no sample information or analysis conditions");

    Sample& o = *s;
    o = Sample();
    // sample information
    const Buf& si = sub[301];
    o.name = si.str(0x0b, 51);
    o.owner = si.str(0x3e, 41);
    const QString submitter = si.str(0x67, 41);
    o.comment = si.str(0xd3, 512);
    if (!submitter.isEmpty()) o.comment = (o.comment.isEmpty() ? QString() : o.comment + "\n") + "Submitter: " + submitter;
    o.massBefore = si.f64(1);
    o.created = qtcompat::fromSecsSinceEpoch(f.u32(0x10));

    // degas (none in the file: no programme, not the default one)
    o.degas.stages.clear();
    if (sub.contains(725)) {
        const Buf& dg = sub[725];
        o.degas.name = dg.str(1, 51);
        if (o.degas.name.isEmpty()) o.degas.name = "Degas";
        o.degas.stages.clear();
        const int ns = dg.u16(0x35);
        for (int i = 0, p = 0x37; i < ns && i < 5 && dg.has(p, 13); ++i, p += 13)
            o.degas.stages.append({dg.f64(p + 1), double(dg.u16(p + 9)), double(dg.u16(p + 11))});
    }

    // analysis conditions
    const Buf& ac = sub[302];
    AnalysisMethod& m = o.method;
    m.name = ac.str(1, 41);
    m.fastEvac = ac.u8(0x2d);
    m.evacRate = ac.f64(0x2f);
    m.unrestrictedFrom = ac.f64(0x37);
    m.evacTimeH = ac.f64(0x3f);
    m.leakTest = ac.u16(0x47);
    m.leakTestS = ac.u16(0x49);
    // free-space type: 0 measured, 3 calculated (from the sample density; verified 2026-12-10), 1 entered (inferred)
    switch (ac.u8(0x5e)) {
    case 0: m.freeSpace = "measured"; break;
    case 3: m.freeSpace = "calculated"; break;
    default: m.freeSpace = "entered"; break;
    }
    m.lowerDewar = ac.u8(0x60);
    m.fsEvacTimeH = ac.f64(0x62);
    m.warmFs = ac.f64(0x6a);
    m.coldFs = ac.f64(0x72);
    m.outgasTest = ac.u16(0x7a);
    m.outgasTestS = ac.u16(0x7c);
    m.equilS = ac.u16(0x81);
    m.minDelayS = ac.u16(0x83);
    int end = 0;
    const QVector<Rec> table = records(ac, 0xbf, ac.u16(0x9f), &end);
    m.table.clear();
    double prev = 0;
    bool des = false;
    for (const Rec& r : table) {
        if (!m.table.isEmpty() && r.x < prev) des = true;
        m.table.append({r.x, des, roles(r.codes), calcMask(r.codes)});
        prev = r.x;
    }
    if (ac.has(end, 0xb0)) {
        m.firstDoseAmount = ac.f64(end + 0x5a);
        m.firstDose = ac.u16(end + 0x62);
        m.maxIncrementAmount = ac.f64(end + 0x64);
        m.tolAbs = ac.f64(end + 0x6c);
        m.tolRel = ac.f64(end + 0x74);
        // P0: 0 entered, 1 measured in the P0 tube at intervals (both verified against recorded starts, 2026-12-10)
        m.p0Mode = ac.u8(end + 0x80) == 0 ? "entered" : "intervals";
        m.p0IntervalMin = ac.u16(end + 0x84);
        m.p0 = ac.f64(end + 0x86);
        const double bath = ac.f64(end + 0x8e);
        if (bath > 0 && bath < 400) m.gas.bathK = bath;
    }
    if (sub.contains(320)) {
        const Buf& ad = sub[320];
        m.gas.name = ad.str(1, 40);
        m.gas.formula = ad.str(0x2a, 6);
        m.gas.nonideality = ad.f64(0x38);
        m.gas.density = ad.f64(0x40);
        m.gas.csa = ad.f64(0x50);
    }

    // BET range of the report: the BET-assigned adsorption points
    double lo = 1, hi = 0;
    for (const TablePoint& t : m.table)
        if (!t.desorption && t.roles.contains("BET")) lo = std::min(lo, t.x), hi = std::max(hi, t.x);
    if (hi > lo) {
        o.report.betLo = lo;
        o.report.betHi = hi;
    }

    // collected data
    QStringList leftOut;   // points whose pressure cannot be
    if (sub.contains(303)) {
        const Buf& cd = sub[303];
        o.instrument = "TriStar 3000 S/N " + cd.str(4, 26);
        o.start = cd.tm(0x1e);
        o.end = cd.tm(0x30);
        int pend = 0;
        const QVector<Rec> pts = records(cd, 0x64, cd.u16(0x44), &pend);
        const int k = int(cd.b.indexOf("\x01Sample Tube"));
        if (k > 16) {
            o.coldFs = cd.f64(k - 16);
            o.warmFs = cd.f64(k - 8);
        }
        // P0 readings: u16 n, u16 capacity, then (after a few bytes) n × {f64 P0, u16 min}
        for (int off = pend; off < std::min(int(cd.b.size()) - 4, pend + 400) && o.p0Readings.isEmpty(); ++off) {
            const int cnt = cd.u16(off), cap = cd.u16(off + 2);
            if (cnt < 1 || cnt > 200 || cnt > cap || (cap != 100 && cap != 151 && cap != 200)) continue;
            for (int gap = 4; gap < 32; ++gap) {
                const int base = off + gap;
                if (!cd.has(base, 10 * cnt)) break;
                bool good = true;
                int lastT = -1;
                for (int i = 0; i < cnt && good; ++i) {
                    const double v = cd.f64(base + 10 * i);
                    const int t = cd.u16(base + 10 * i + 8);
                    good = v > 300 && v < 1200 && t >= lastT;
                    lastT = t;
                }
                if (good) {
                    for (int i = 0; i < cnt; ++i) o.p0Readings << QPointF(cd.u16(base + 10 * i + 8), cd.f64(base + 10 * i));
                    break;
                }
            }
        }
        const double mass = o.massBefore;
        const double T = m.gas.bathK > 0 ? m.gas.bathK : 77.3;
        const double C = std::isnan(m.gas.nonideality) ? 0 : m.gas.nonideality;
        const bool fsOk = !std::isnan(o.coldFs) && !std::isnan(o.warmFs) && o.coldFs > 1.0;
        auto usable = [&](const Rec& r) { return r.p > 0 && r.p < 2000 && r.x >= 0 && r.x < 1.2; };
        int top = -1;   // points after the highest usable P/P0 are the desorption branch
        for (int i = 0; i < pts.size(); ++i)
            if (usable(pts[i]) && (top < 0 || pts[i].x > pts[top].x)) top = i;
        for (int i = 0; i < pts.size(); ++i) {
            const Rec& r = pts[i];
            if (!(mass > 0) || !fsOk) continue;
            if (!(r.p > 0 && r.p < 2000) || !(r.x >= 0 && r.x < 1.2)) {
                leftOut << QString::number(i + 1);
                continue;
            }
            Point p;
            p.x = r.x;
            p.p = r.p;
            p.p0 = r.x > 0 ? r.p / r.x : NAN;
            p.n = quantityAdsorbed(r.p, r.q, o.warmFs, o.coldFs, T, C, mass);
            p.dosed = r.q;
            p.t = r.t;
            p.desorption = i > top;
            o.points << p;
        }
    }

    // sample log
    if (sub.contains(705)) {
        const Buf& lg = sub[705];
        int i = 5;
        while (lg.has(i, 20)) {
            const QDateTime t = lg.tm(i);
            const int len = lg.u16(i + 18);
            if (!t.isValid() || len > 400) break;
            o.log.append({t, lg.str(i + 20, len)});
            i += 20 + len;   // len counts the closing NUL; the next entry follows at once
        }
    }
    // what a run in LibreSorb records, from the sample log (checked on the analyser's files): the port
    // ("Starting analysis of file … on port 2.", "Measured free space on port 2, …"; the report's "Port 2"), and the
    // degas start and end ("Start degas stage 1 of 2: …", "Start degas cooldown."). The degas station is not stored.
    static const QRegularExpression portRe(QStringLiteral("\\bon port (\\d)\\b"));
    for (const LogEntry& e : o.log) {
        if (o.port == 0) {
            const auto m = portRe.match(e.text);
            if (m.hasMatch() && m.captured(1).toInt() >= 1 && m.captured(1).toInt() <= 3) o.port = m.captured(1).toInt();
        }
        if (e.text.startsWith(QLatin1String("Start degas stage 1 ")) && !o.degasStart.isValid()) o.degasStart = e.t;
        if (e.text.startsWith(QLatin1String("Start degas cooldown"))) o.degasEnd = e.t;
    }
    if (o.degasStart.isValid()) o.degasInstrument = QStringLiteral("SmartPrep");
    // a finished run reads as one measured here; anything else stays "Imported" (not offered for a new analysis)
    o.status = !o.points.isEmpty() && o.end.isValid() ? Status::Complete : Status::Imported;
    if (!leftOut.isEmpty())
        o.note(QStringLiteral("Left out: point %1 of the file (pressure or P/P₀ out of range).").arg(leftOut.join(", ")), o.end.isValid() ? o.end : o.created);
    if (o.points.isEmpty()) o.note("Imported without measured points");
    return true;
}

double quantityAdsorbed(double p, double dosed, double warm, double cold, double bathK, double nonideality, double mass) {
    if (!(mass > 0) || std::isnan(warm) || std::isnan(cold)) return NAN;
    const double T = bathK > 0 ? bathK : 77.3;
    const double C = std::isnan(nonideality) ? 0 : nonideality;
    // the gas in the cold zone at 760 mmHg (cm³ STP): none to correct for at room temperature (the free spaces are then the same)
    const double vabt = std::abs(1 - T / 298.0) > 1e-6 ? (cold - warm) / (1 - T / 298.0) : 0.0;
    return (dosed - p / 760.0 * (cold + p * vabt * C)) / mass;
}

bool read(const QString& path, Sample* s, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = "can't read " + path;
        return false;
    }
    if (!parse(f.readAll(), s, error)) {
        if (error) *error = QFileInfo(path).fileName() + ": " + *error;
        return false;
    }
    s->source = QFileInfo(path).fileName();
    return true;
}

}  // namespace sorb::smp
