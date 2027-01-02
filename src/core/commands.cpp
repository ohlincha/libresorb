#include "core/commands.h"

#include "core/tristar.h"

#include <QMap>
#include <QtEndian>
#include <cmath>
#include <cstring>

namespace sorb::cmd {

namespace {

// Fixed record contents, as the instrument PC's software sends them (recorded 2026-12-10: nine starts on ports 1, 2,
// 1+2 and 1+2+3); the builder writes the fields. Slots of unused ports are zero here (left-over memory there).
// Evacuation (70 bytes): +0 port mask, +7/+11/+15 evacuation rate per port (f32 mmHg/s), +19 50.0, +23/+27/+31
// unrestricted-from per port (mmHg), +49 time (u32 s), +53 stage (2 first, 1 after the free space).
const char* kEvac =
    "00000000000000" "000000000000000000000000" "00004842" "000000000000000000000000"
    "0000f0410000803f0ad7233c0a00" "00000000" "00" "00007a4301001400cdcc4c3d00000000";
const char* kEvacP0 =
    "100000000000000000484200004842000048420000484200007a4400007a4400007a440000f0410000803f0ad7233c0a0000000000000000"
    "7a4301001400cdcc4c3d00000000";
const char* kFillP0 = "080000004067442c010ad7233c0000803e0100";
const char* kWarmFs = "00000048440200180000001e000000";
// P0 at intervals (25 bytes): +0 port mask, +3 1050.0, +7/+9/+11 interval per port (u16 min), +13 760.0
const char* kP0Interval = "00000000408344" "000000000000" "00003e44" "a69bc43a0ad7233c";
const char* kTerminate = "00000000009643000016440100000043440000484401000000803f";

QByteArray tpl(const char* h) { return QByteArray::fromHex(QByteArray(h).replace(" ", "")); }

void putF(QByteArray& d, int o, float v) {
    quint32 u;
    std::memcpy(&u, &v, 4);
    qToLittleEndian(u, d.data() + o);
}
void putH(QByteArray& d, int o, quint16 v) { qToLittleEndian(v, d.data() + o); }
void putI(QByteArray& d, int o, quint32 v) { qToLittleEndian(v, d.data() + o); }
float getF(const QByteArray& d, int o) {
    float v;
    const quint32 u = qFromLittleEndian<quint32>(d.constData() + o);
    std::memcpy(&v, &u, 4);
    return v;
}
QByteArray f32s(std::initializer_list<float> v) {
    QByteArray d(int(v.size()) * 4, 0);
    int o = 0;
    for (float x : v) putF(d, (o++) * 4, x);
    return d;
}

// Fields the comparison names. 'b' u8, 'h' u16, 'i' u32, 'f' f32; ignore: a slot the software did not clear.
struct Spec {
    int offset;
    char type;
    QString name;
    bool ignore = false;
};
QVector<Spec> specsFor(quint16 op, const QByteArray& theirs) {
    QVector<Spec> v;
    const quint8 used = theirs.isEmpty() ? 7 : quint8(theirs[0]) & 7;
    auto perPort = [&](int at, int step, char t, const QString& what) {
        for (int k = 0; k < 3; ++k)
            v << Spec{at + step * k, t, QStringLiteral("%1, port %2").arg(what).arg(k + 1), !(used & (1 << k))};
    };
    switch (op) {
    case 0x08: for (int k = 0; k < 3; ++k) v << Spec{k, 'b', QStringLiteral("port %1 state").arg(k + 1)}; break;
    case 0x0A: for (int k = 0; k < 3; ++k) v << Spec{4 * k, 'f', QStringLiteral("mass port %1 (g)").arg(k + 1)}; break;
    case 0x0B: v << Spec{0, 'b', "port index"} << Spec{1, 'f', "warm free space (cm³ STP at 760 mmHg)"} << Spec{5, 'f', "cold free space (cm³ STP at 760 mmHg)"}; break;
    case 0x0C: v << Spec{0, 'b', "port index"} << Spec{1, 'f', "bath temperature (K)"} << Spec{5, 'f', "non-ideality (1/mmHg)"}; break;
    case 0x0D: v << Spec{0, 'b', "port index"} << Spec{1, 'f', "P0 (mmHg)"}; break;
    case 0x11:
        v << Spec{0, 'b', "port mask"};
        if (used) {   // not the P0 tube's evacuation (mask 0x10)
            perPort(7, 4, 'f', "evacuation rate (mmHg/s)");
            perPort(23, 4, 'f', "unrestricted from (mmHg)");
            v << Spec{49, 'i', "evacuation time (s)"} << Spec{53, 'b', "stage"};
        }
        break;
    case 0x18:
        v << Spec{0, 'b', "port mask"};
        perPort(4, 2, 'h', "duration (s)");
        perPort(10, 4, 'f', "limit (mmHg)");
        v << Spec{23, 'b', "test kind"};
        break;
    case 0x19: v << Spec{0, 'b', "port index"}; break;
    case 0x1A: v << Spec{0, 'b', "port index"} << Spec{1, 'h', "time (s)"}; break;
    case 0x1E: v << Spec{0, 'b', "port mask"}; perPort(7, 2, 'h', "P0 interval (min)"); break;
    case 0x20:
        v << Spec{0, 'b', "port index"} << Spec{5, 'f', "maximum manifold pressure (mmHg)"} << Spec{10, 'h', "adsorption points"}
          << Spec{12, 'h', "points"} << Spec{6014, 'h', "equilibration interval (s)"} << Spec{6016, 'f', "P/P0 for the minimum delay"}
          << Spec{6020, 'h', "minimum equilibration delay (s)"} << Spec{6025, 'b', "first dose on"}
          << Spec{6026, 'f', "first dose (cm³ STP)"} << Spec{6030, 'b', "dose limit on"}
          << Spec{6031, 'f', "maximum volume increment (cm³ STP)"} << Spec{6035, 'f', "relative tolerance"}
          << Spec{6039, 'f', "absolute tolerance (mmHg)"};
        break;
    case 0x22: v << Spec{1, 'b', "port mask"}; break;
    default: break;
    }
    return v;
}
constexpr int kTableAt = 14, kMasksAt = 4014, kTableCap = 1000, kIsoLen = 6046;

int sizeOf(char t) { return t == 'b' ? 1 : t == 'h' ? 2 : 4; }
QString val(const QByteArray& d, int o, char t) {
    if (o + sizeOf(t) > d.size()) return "–";
    switch (t) {
    case 'b': return QString::number(quint8(d[o]));
    case 'h': return QString::number(qFromLittleEndian<quint16>(d.constData() + o));
    case 'i': return QString::number(qFromLittleEndian<quint32>(d.constData() + o));
    default: return QString::number(getF(d, o), 'g', 7);
    }
}

QString ordinal(int k) {
    static const char* o[] = {"1st", "2nd", "3rd", "4th", "5th", "6th"};
    return k < 6 ? o[k] : QString::number(k + 1) + "th";
}

}  // namespace

QString hex(const QByteArray& b, int max) {
    QString s;
    for (const char c : b.left(max)) s += QString::asprintf(s.isEmpty() ? "%02x" : " %02x", uchar(c));
    if (b.size() > max) s += QStringLiteral(" … (%1 bytes)").arg(b.size());
    return s;
}

QString opName(quint16 op) {
    switch (op) {
    case 0x08: return "Port state";
    case 0x09: return "Synchronize ports";
    case 0x0A: return "Sample masses";
    case 0x0B: return "Entered free space";
    case 0x0C: return "Bath and gas";
    case 0x0D: return "P0 estimate";
    case 0x0F: return "Raise dewar";
    case 0x10: return "Lower dewar";
    case 0x11: return "Evacuate";
    case 0x18: return "Leak test";
    case 0x19: return "Warm free space";
    case 0x1A: return "Cold free space";
    case 0x1C: return "Fill P0 tube";
    case 0x1E: return "P0 at intervals";
    case 0x20: return "Isotherm";
    case 0x22: return "Terminate";
    case 0x7FF4: return "End";
    default: return QStringLiteral("Op %1").arg(op, 2, 16, QChar('0')).toUpper();
    }
}

QVector<Record> parseScript(const QByteArray& msg) {
    QByteArray b = msg;
    if (!b.isEmpty() && quint8(b[0]) == kConditions) b = b.mid(1);   // a script never begins with op 0x0F
    QVector<Record> out;
    int i = 0;
    while (i + 4 <= b.size()) {
        Record r;
        r.op = qFromLittleEndian<quint16>(b.constData() + i);
        const int n = qFromLittleEndian<quint16>(b.constData() + i + 2);
        r.data = b.mid(i + 4, n);
        out << r;
        i += 4 + n;
    }
    return out;
}

QByteArray scriptBytes(const QVector<Record>& recs) {
    QByteArray out;
    for (const Record& r : recs) {
        QByteArray h(4, 0);
        putH(h, 0, r.op);
        putH(h, 2, quint16(r.data.size()));
        out += h + r.data;
    }
    return out;
}

quint16 calcMask(const TablePoint& p, bool topAdsorption) {
    if (p.calcMask) return p.calcMask;
    quint16 m = 0;
    if (p.roles.contains("BET")) m |= 0x01 | 0x02 | 0x08;   // the lab's files mark BET points for Langmuir and αs too
    if (p.roles.contains("t")) m |= 0x04;
    if (p.roles.contains("BJH")) m |= p.desorption ? 0x40 : 0x20;
    if (topAdsorption && p.roles.contains("BJH")) m |= 0x40;   // the top point starts the desorption branch too
    if (p.roles.contains("TPV")) m |= 0x200;
    return m;
}

QString checkStart(const QVector<PortRun>& runs) {
    if (runs.isEmpty() || runs.size() > 3) return "Choose one to three ports.";
    int seen = 0;
    for (const PortRun& r : runs) {
        if (r.port < 1 || r.port > 3) return QStringLiteral("There is no port %1.").arg(r.port);
        if (seen & (1 << r.port)) return QStringLiteral("Port %1 is chosen twice.").arg(r.port);
        seen |= 1 << r.port;
        const AnalysisMethod& m = r.method;
        if (m.freeSpace != "measured" && m.freeSpace != "entered")
            return QStringLiteral("Port %1: free space \"%2\" is not supported; choose measured or entered.").arg(r.port).arg(m.freeSpace);
        if (m.p0Mode != "intervals" && m.p0Mode != "entered")
            return QStringLiteral("Port %1: P0 \"%2\" is not supported; choose measured at intervals or entered.").arg(r.port).arg(m.p0Mode);
        if (!(r.mass > 0)) return QStringLiteral("Port %1: enter the sample mass.").arg(r.port);
        if (r.method.table.size() > kTableCap)
            return QStringLiteral("Port %1: at most %2 points in the pressure table.").arg(r.port).arg(kTableCap);
        const QString bad = m.check();
        if (!bad.isEmpty()) return QStringLiteral("Port %1: %2").arg(r.port).arg(bad);
    }
    // the ports share the manifold, the dewar and the P0 tube: these settings are one for all
    const AnalysisMethod& a = runs[0].method;
    for (const PortRun& r : runs) {
        const AnalysisMethod& m = r.method;
        auto differs = [&](const QString& what) {
            return QStringLiteral("Ports %1 and %2 must have the same %3 to start together.").arg(runs[0].port).arg(r.port).arg(what);
        };
        if (m.gas.formula != a.gas.formula || m.gas.name != a.gas.name) return differs("adsorptive");
        if (qAbs(m.gas.bathK - a.gas.bathK) > 1e-6) return differs("bath temperature");
        if (qAbs(m.evacTimeH - a.evacTimeH) > 1e-9) return differs("evacuation time");
        if (m.leakTest != a.leakTest) return differs("leak test setting");
        if (m.freeSpace != a.freeSpace) return differs("free-space setting");
        if (m.freeSpace == "measured") {
            if (qAbs(m.fsEvacTimeH - a.fsEvacTimeH) > 1e-9) return differs("free-space evacuation time");
            if (m.lowerDewar != a.lowerDewar) return differs("dewar setting");
            if (m.outgasTest != a.outgasTest) return differs("outgas test setting");
        }
        if (m.p0Mode != a.p0Mode) return differs("P0 setting");
    }
    return {};
}

QVector<Record> buildScript(const QVector<PortRun>& runs0) {
    QVector<PortRun> runs = runs0;
    std::sort(runs.begin(), runs.end(), [](const PortRun& x, const PortRun& y) { return x.port < y.port; });
    QVector<Record> r;
    if (runs.isEmpty()) return r;
    const AnalysisMethod& m = runs[0].method;   // the shared settings (checkStart)
    quint8 ports = 0;
    for (const PortRun& x : runs) ports |= portMask(x.port);
    const bool p0Tube = m.p0Mode != "entered";
    const bool measuredFs = m.freeSpace == "measured";
    auto idx = [](const PortRun& x) { return std::clamp(x.port, 1, 3) - 1; };
    auto add = [&](quint16 op, const QByteArray& d = {}) { r << Record{op, d}; };
    float masses[3] = {1.0f, 1.0f, 1.0f};
    for (const PortRun& x : runs) masses[idx(x)] = float(x.mass > 0 ? x.mass : 1.0);
    add(0x0A, f32s({masses[0], masses[1], masses[2]}));
    QByteArray st(3, 0);
    for (const PortRun& x : runs) st[idx(x)] = 3;
    add(0x08, st);
    for (const PortRun& x : runs) {
        QByteArray fs(9, 0);
        fs[0] = char(idx(x));
        putF(fs, 1, float(x.method.warmFs));
        putF(fs, 5, float(x.method.coldFs));
        add(0x0B, fs);
        QByteArray gas(13, 0);
        gas[0] = char(idx(x));
        putF(gas, 1, float(x.method.gas.bathK));
        putF(gas, 5, float(x.method.gas.nonideality));
        add(0x0C, gas);
    }
    for (const PortRun& x : runs) {
        QByteArray p0(5, 0);
        p0[0] = char(idx(x));
        putF(p0, 1, float(x.method.p0));
        add(0x0D, p0);
    }
    auto evac = [&](quint8 mask, double hours, quint8 stage) {
        QByteArray d = tpl(kEvac);
        d[0] = char(mask);
        for (const PortRun& x : runs) {
            putF(d, 7 + 4 * idx(x), float(x.method.evacRate));
            // fast evacuation: unrestricted from atmospheric pressure (1000 mmHg in the start, as sent 2026-12-10)
            putF(d, 23 + 4 * idx(x), float(x.method.fastEvac ? 1000.0 : x.method.unrestrictedFrom));
        }
        putI(d, 49, quint32(std::lround(hours * 3600)));
        d[53] = char(stage);
        add(0x11, d);
    };
    auto test = [&](bool outgas) {
        QByteArray d(28, 0);
        d[0] = char(ports);
        putH(d, 2, 2);
        for (const PortRun& x : runs) {
            putH(d, 4 + 2 * idx(x), quint16(outgas ? x.method.outgasTestS : x.method.leakTestS));
            putF(d, 10 + 4 * idx(x), outgas ? 0.025f : 0.15f);
        }
        d[22] = 3;
        d[23] = char(outgas ? 9 : 1);
        d[24] = 8;
        d[25] = 7;
        d[26] = 10;
        add(0x18, d);
    };
    evac(quint8(ports | 0x10 | (p0Tube ? 0x08 : 0)), m.evacTimeH, 2);
    if (m.leakTest) test(false);
    if (p0Tube) add(0x1C, tpl(kFillP0));
    if (measuredFs) {
        if (p0Tube) add(0x11, tpl(kEvacP0));
        for (const PortRun& x : runs) {
            QByteArray w = tpl(kWarmFs);
            w[0] = char(idx(x));
            add(0x19, w);
        }
        add(0x09);
        add(0x0F);
        for (const PortRun& x : runs) {
            QByteArray c(3, 0);
            c[0] = char(idx(x));
            putH(c, 1, 30);
            add(0x1A, c);
        }
        add(0x09);
        if (m.lowerDewar) add(0x10);
        evac(ports, m.fsEvacTimeH, 1);
        if (m.lowerDewar) add(0x0F);
        if (m.outgasTest) test(true);
    } else {
        add(0x0F);
    }
    if (p0Tube && m.p0Mode == "intervals") {
        QByteArray d = tpl(kP0Interval);
        d[0] = char(ports);
        for (const PortRun& x : runs) putH(d, 7 + 2 * idx(x), quint16(x.method.p0IntervalMin));
        add(0x1E, d);
    }
    // the isotherms: header, P/P0 table, calculation masks, equilibration and dosing
    for (const PortRun& x : runs) {
        const AnalysisMethod& mm = x.method;
        QByteArray iso(kIsoLen, 0);
        iso[0] = char(idx(x));
        putF(iso, 5, 1050.0f);
        const int n = std::min<int>(int(mm.table.size()), kTableCap);
        int top = -1;
        for (int i = 0; i < n; ++i)
            if (!mm.table[i].desorption) top = i;
        putH(iso, 10, quint16(mm.adsorptionPoints()));
        putH(iso, 12, quint16(n));
        for (int i = 0; i < n; ++i) {
            putF(iso, kTableAt + 4 * i, float(mm.table[i].x));
            putH(iso, kMasksAt + 2 * i, calcMask(mm.table[i], i == top));
        }
        const double g = double(float(x.mass > 0 ? x.mass : 1.0));   // the mass as sent (f32), then the product rounded once
        putH(iso, 6014, quint16(mm.equilS));
        putF(iso, 6016, 0.995f);
        putH(iso, 6020, quint16(mm.minDelayS));
        iso[6025] = char(mm.firstDose ? 1 : 0);
        putF(iso, 6026, float(mm.firstDoseAmount * g));
        iso[6030] = char(mm.firstDose || mm.maxIncrement ? 1 : 0);   // set with the first dose in every recorded start
        putF(iso, 6031, float(mm.maxIncrementAmount * g));
        putF(iso, 6035, float(mm.tolRel / 100.0));
        putF(iso, 6039, float(mm.tolAbs));
        add(0x20, iso);
    }
    add(0x09);
    add(0x7FF4);
    QByteArray fin(3, 0);
    for (const PortRun& x : runs) fin[idx(x)] = 4;
    add(0x08, fin);
    QByteArray t = tpl(kTerminate);
    t[1] = char(ports | (p0Tube ? 0x08 : 0));
    add(0x22, t);
    return r;
}

QByteArray conditionsMessage(const QVector<PortRun>& runs) {
    return QByteArray(1, char(kConditions)) + scriptBytes(buildScript(runs));
}

QVector<Record> buildScript(const AnalysisMethod& m, double mass, int port) { return buildScript({PortRun{port, m, mass}}); }

QByteArray conditionsMessage(const AnalysisMethod& m, double mass, int port) {
    return conditionsMessage({PortRun{port, m, mass}});
}

QByteArray startMessage() { return QByteArray(1, char(kStart)); }

quint8 portMask(int port) { return quint8(1 << (std::clamp(port, 1, 3) - 1)); }

QByteArray portMessage(quint8 type, int port) {
    QByteArray b(3, 0);
    b[0] = char(type);
    b[1] = char(portMask(port));
    return b;
}

QVector<int> scriptPorts(const QByteArray& msg) {
    QVector<int> ports;
    for (const Record& r : parseScript(msg))
        if (r.op == 0x08 && r.data.size() == 3) {
            for (int i = 0; i < 3; ++i)
                if (r.data[i] == 3) ports << i + 1;
            break;
        }
    return ports;
}

int ScriptCompare::differences() const {
    int n = fixedDifferent + (sameSequence ? 0 : 1);
    for (const FieldDiff& f : fields) n += f.kind == FieldDiff::Different || f.kind == FieldDiff::Missing;
    return n;
}

ScriptCompare compareScripts(const QByteArray& oursMsg, const QByteArray& theirsMsg) {
    const QVector<Record> a = parseScript(oursMsg), b = parseScript(theirsMsg);
    ScriptCompare c;
    auto seq = [](const QVector<Record>& r) {
        QStringList s;
        for (const Record& x : r) s << (x.op == 0x7FF4 ? QStringLiteral("END") : QStringLiteral("%1").arg(x.op, 2, 16, QChar('0')).toUpper());
        return s.join(' ');
    };
    c.oursSeq = seq(a);
    c.theirsSeq = seq(b);
    c.sameSequence = c.oursSeq == c.theirsSeq;
    // pair records by opcode and occurrence
    QMap<QString, QPair<int, int>> pairs;   // key "op#k" -> (index in a, index in b)
    QStringList order;
    auto index = [&](const QVector<Record>& r, bool first) {
        QMap<quint16, int> seen;
        for (int i = 0; i < r.size(); ++i) {
            const int k = seen[r[i].op]++;
            const QString key = QStringLiteral("%1#%2").arg(r[i].op, 4, 16, QChar('0')).arg(k);
            if (!pairs.contains(key)) {
                pairs[key] = {-1, -1};
                order << key;
            }
            (first ? pairs[key].first : pairs[key].second) = i;
        }
    };
    index(a, true);
    index(b, false);
    for (const QString& key : order) {
        const auto [ia, ib] = pairs[key];
        const Record& any = ia >= 0 ? a[ia] : b[ib];
        const int k = key.section('#', 1).toInt();
        const QString where = opName(any.op) + " (" + ordinal(k) + ")";
        if (ia < 0 || ib < 0) {
            c.fields << FieldDiff{where, "record", ia < 0 ? "absent" : "present", ib < 0 ? "absent" : "present", FieldDiff::Missing};
            continue;
        }
        const QByteArray& da = a[ia].data;
        const QByteArray& db = b[ib].data;
        if (da.size() != db.size()) {
            c.fields << FieldDiff{where, "length", QString::number(da.size()), QString::number(db.size()), FieldDiff::Different};
            continue;
        }
        QVector<bool> named(da.size(), false);
        for (const Spec& s : specsFor(any.op, db)) {
            const int sz = sizeOf(s.type);
            if (s.offset + sz > da.size()) continue;
            for (int i = 0; i < sz; ++i) named[s.offset + i] = true;
            FieldDiff f{where + QStringLiteral(" +%1").arg(s.offset), s.name, val(da, s.offset, s.type), val(db, s.offset, s.type)};
            f.kind = s.ignore ? FieldDiff::Ignored
                     : da.mid(s.offset, sz) == db.mid(s.offset, sz) ? FieldDiff::Same : FieldDiff::Different;
            c.fields << f;
        }
        if (any.op == 0x20 && da.size() == kIsoLen) {   // table and masks, summarised
            int n = std::max(qFromLittleEndian<quint16>(da.constData() + 12), qFromLittleEndian<quint16>(db.constData() + 12));
            n = std::min(n, kTableCap);
            int xs = 0, ms = 0;
            QStringList xd, md;
            for (int i = 0; i < kTableCap; ++i) {
                for (int j = 0; j < 4; ++j) named[kTableAt + 4 * i + j] = true;
                named[kMasksAt + 2 * i] = named[kMasksAt + 2 * i + 1] = true;
                if (da.mid(kTableAt + 4 * i, 4) == db.mid(kTableAt + 4 * i, 4)) ++xs;
                else if (xd.size() < 5) xd << QStringLiteral("#%1 %2≠%3").arg(i + 1).arg(val(da, kTableAt + 4 * i, 'f'), val(db, kTableAt + 4 * i, 'f'));
                if (da.mid(kMasksAt + 2 * i, 2) == db.mid(kMasksAt + 2 * i, 2)) ++ms;
                else if (md.size() < 5)
                    md << QStringLiteral("#%1 %2≠%3").arg(i + 1)
                              .arg(qFromLittleEndian<quint16>(da.constData() + kMasksAt + 2 * i), 0, 16)
                              .arg(qFromLittleEndian<quint16>(db.constData() + kMasksAt + 2 * i), 0, 16);
            }
            c.fields << FieldDiff{where + " +14", QStringLiteral("P/P0 table (%1 points)").arg(n),
                                  xd.isEmpty() ? "same" : xd.join(", "), QString::number(kTableCap - xs) + " differ",
                                  xd.isEmpty() ? FieldDiff::Same : FieldDiff::Different};
            c.fields << FieldDiff{where + " +4014", "calculation per point",
                                  md.isEmpty() ? "same" : md.join(", "), QString::number(kTableCap - ms) + " differ",
                                  md.isEmpty() ? FieldDiff::Same : FieldDiff::Different};
        }
        for (int i = 0; i < da.size(); ++i) {
            if (named[i]) continue;
            if (da[i] == db[i]) ++c.fixedSame;
            else {
                ++c.fixedDifferent;
                if (c.fixedDiffs.size() < 40)
                    c.fixedDiffs << QStringLiteral("%1 +%2: %3 ≠ %4").arg(where).arg(i)
                                        .arg(quint8(da[i]), 2, 16, QChar('0')).arg(quint8(db[i]), 2, 16, QChar('0'));
            }
        }
    }
    return c;
}

QVector<Message> decodeTristar(const QVector<QPair<double, QByteArray>>& chunks) {
    QVector<Message> out;
    tristar::Deframer d;
    struct Partial { quint8 type; QByteArray data; quint32 total; double t; };
    QMap<int, Partial> partial;
    int lastNs = -1;
    QByteArray lastPayload;
    for (const auto& [t, bytes] : chunks) {
        for (const QByteArray& body : d.feed(bytes)) {
            const tristar::Frame f = tristar::parseBody(body);
            if (!f.crcOk || f.payload.isEmpty() || f.ns == 31) continue;
            if (f.ns == lastNs && f.payload == lastPayload) continue;   // sent again
            lastNs = f.ns;
            lastPayload = f.payload;
            QByteArray p = f.payload;
            if (partial.contains(f.channel)) {
                Partial& part = partial[f.channel];
                part.data += p;
                if (quint32(part.data.size()) < part.total) continue;
                out << Message{part.t, f.channel, QByteArray(1, char(part.type)) + part.data.left(int(part.total))};
                partial.remove(f.channel);
                continue;
            }
            if (p.size() == 1029) {
                const quint32 total = qFromLittleEndian<quint32>(p.constData() + 1);
                if (total > 1024) {
                    partial[f.channel] = Partial{quint8(p[0]), p.mid(5), total, t};
                    continue;
                }
            }
            out << Message{t, f.channel, p};
        }
    }
    return out;
}

// ---------------------------------------------------------------- SmartPrep

QByteArray degasCommand(int station, const DegasMethod& m) {
    QByteArray c = "DEG";
    c += char('0' + std::clamp(station, 1, 6) - 1);
    const int n = std::min<int>(int(m.stages.size()), 5);
    c += char('0' + n);
    for (int i = 0; i < n; ++i)
        c += QByteArray::number(qRound(m.stages[i].temp)) + ' ' + QByteArray::number(qRound(m.stages[i].rate)) + ' ' +
             QByteArray::number(qRound(m.stages[i].soak)) + ' ';
    return c;
}

QByteArray stationCommand(const char* name, int station) {
    return QByteArray(name) + char('0' + std::clamp(station, 1, 6) - 1);
}

bool parseDegas(const QByteArray& c, int* station, DegasMethod* m) {
    if (!c.startsWith("DEG") || c.size() < 5) return false;
    const int st = c[3] - '0', n = c[4] - '0';
    if (st < 0 || st > 5 || n < 1 || n > 5) return false;
    const QList<QByteArray> v = c.mid(5).simplified().split(' ');
    if (v.size() != 3 * n) return false;
    DegasMethod d;
    d.stages.clear();
    for (int i = 0; i < n; ++i) {   // a field that is not a number: not a degas command (was read as 0)
        bool ok[3] = {false, false, false};
        d.stages << DegasStage{v[3 * i].toDouble(&ok[0]), v[3 * i + 1].toDouble(&ok[1]), v[3 * i + 2].toDouble(&ok[2])};
        if (!ok[0] || !ok[1] || !ok[2]) return false;
    }
    if (station) *station = st + 1;
    if (m) *m = d;
    return true;
}

QVector<Command> decodeSmartprep(const QVector<QPair<double, QByteArray>>& chunks) {
    QVector<Command> out;
    QByteArray buf;
    double t0 = 0;
    for (const auto& [t, bytes] : chunks) {
        for (char ch : bytes) {
            if (ch == ';') {
                if (buf.size() >= 2 && buf[0] >= '0' && buf[0] <= '9' && buf[1] >= 'A' && buf[1] <= 'Z') out << Command{t0, buf.mid(1)};
                buf.clear();
                t0 = t;
            } else if (buf.size() < 200) {
                if (buf.isEmpty()) t0 = t;
                buf += ch;
            }
        }
    }
    return out;
}

}  // namespace sorb::cmd
