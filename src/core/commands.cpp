#include "core/commands.h"

#include "core/tristar.h"

#include <QMap>
#include <QtEndian>
#include <cmath>
#include <cstring>

namespace sorb::cmd {

namespace {

// Fixed record contents seen in every recorded start (port 3); the builder then sets the fields it knows.
// two layouts of the evacuation and P0-interval records: the instrument PC's program (recorded 2026-12-04, the
// default) and the copy tested in a virtual machine (14 recorded starts); the other records are the same in both
const char* kEvacTemplatePc =
    "190000000000000000a0400000000000000000000048420000a04000000000000000000000f0410000803f0ad7233c0a00680100000200"
    "007a4301001400cdcc4c3d00000000";
const char* kP0IntervalTemplatePc = "0100000040834478000000000000003e44a69bc43a0ad7233c";
const char* kEvacTemplate =
    "1c0000000000004b92941357120000 0000a0400000484217024692e49b0a000000a0400000f0410000803f0ad7233c0a00680100000200007a43"
    "01001400cdcc4c3d00000000";
const char* kEvacP0Template =
    "100000000000000000484200004842000048420000484200007a4400007a4400007a440000f0410000803f0ad7233c0a0000000000000000"
    "7a4301001400cdcc4c3d00000000";
const char* kLeakTemplate = "04000200000000002c0100000800000000009a99193e030108070a00";
const char* kFillP0Template = "080000004067442c010ad7233c0000803e0100";
const char* kWarmFsTemplate = "02000048440200180000001e000000";
const char* kP0IntervalTemplate = "040000004083440000000078000000 3e44a69bc43a0ad7233c";
const char* kTerminateTemplate = "000c0000009643000016440100000043440000484401000000803f";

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

// Fields the comparison names. 'b' u8, 'h' u16, 'i' u32, 'f' f32, 'x' bytes (ignored span, size in .size);
// ignore: varies with no setting behind it. layout: -1 both, else Layout.
struct Spec {
    quint16 op;
    int variant;   // for 0x11: 0 = sample side, 1 = P0 side (mask 0x10 only); -1 any
    int offset;
    char type;
    const char* name;
    bool ignore = false;
    int layout = -1;
    int size = 0;
};
const Spec kSpecs[] = {
    {0x08, -1, 0, 'b', "port 1 state"}, {0x08, -1, 1, 'b', "port 2 state"}, {0x08, -1, 2, 'b', "port 3 state"},
    {0x0A, -1, 0, 'f', "mass port 1 (g)"}, {0x0A, -1, 4, 'f', "mass port 2 (g)"}, {0x0A, -1, 8, 'f', "mass port 3 (g)"},
    {0x0B, -1, 0, 'b', "port index"}, {0x0B, -1, 1, 'f', "warm free space (cm³)"}, {0x0B, -1, 5, 'f', "cold free space (cm³)"},
    {0x0C, -1, 0, 'b', "port index"}, {0x0C, -1, 1, 'f', "bath temperature (K)"}, {0x0C, -1, 5, 'f', "non-ideality (1/mmHg)"},
    {0x0D, -1, 0, 'b', "port index"}, {0x0D, -1, 1, 'f', "P0 (mmHg)"},
    {0x11, 0, 0, 'b', "port mask"}, {0x11, 0, 49, 'i', "evacuation time (s)"}, {0x11, 0, 53, 'b', "stage"},
    {0x11, 0, 7, 'f', "evacuation rate (mmHg/s)", false, kLayoutPc}, {0x11, 0, 11, 'x', "(left-over memory)", true, kLayoutPc, 8},
    {0x11, 0, 23, 'f', "unrestricted from (mmHg)", false, kLayoutPc}, {0x11, 0, 27, 'x', "(left-over memory)", true, kLayoutPc, 8},
    {0x11, 0, 13, 'h', "(left-over memory)", true, kLayoutVm}, {0x11, 0, 15, 'f', "evacuation rate (mmHg/s)", false, kLayoutVm},
    {0x11, 0, 29, 'b', "(left-over memory)", true, kLayoutVm}, {0x11, 0, 31, 'f', "unrestricted from (mmHg)", false, kLayoutVm},
    {0x11, 1, 0, 'b', "port mask"},
    {0x18, -1, 0, 'b', "port mask"}, {0x18, -1, 2, 'b', "port index"}, {0x18, -1, 4, 'i', "(left-over memory)", true},
    {0x18, -1, 8, 'i', "duration (s)"}, {0x18, -1, 18, 'f', "limit (mmHg)"}, {0x18, -1, 23, 'b', "test kind"},
    {0x19, -1, 0, 'b', "port index"}, {0x1A, -1, 0, 'b', "port index"}, {0x1A, -1, 1, 'h', "time (s)"},
    {0x1E, -1, 0, 'b', "port mask"},
    {0x1E, -1, 7, 'h', "P0 interval (min)", false, kLayoutPc}, {0x1E, -1, 9, 'i', "(left-over memory)", true, kLayoutPc},
    {0x1E, -1, 7, 'i', "(left-over memory)", true, kLayoutVm}, {0x1E, -1, 11, 'h', "P0 interval (min)", false, kLayoutVm},
    {0x20, -1, 0, 'b', "port index"}, {0x20, -1, 5, 'f', "maximum manifold pressure (mmHg)"},
    {0x20, -1, 10, 'h', "adsorption points"}, {0x20, -1, 12, 'h', "points"},
    {0x20, -1, 6014, 'h', "equilibration interval (s)"}, {0x20, -1, 6016, 'f', "P/P0 for the minimum delay"},
    {0x20, -1, 6020, 'h', "minimum equilibration delay (s)"}, {0x20, -1, 6025, 'b', "first dose on"},
    {0x20, -1, 6026, 'f', "first dose (cm³ STP)"}, {0x20, -1, 6030, 'b', "dose limit on"},
    {0x20, -1, 6031, 'f', "maximum volume increment (cm³ STP)"}, {0x20, -1, 6035, 'f', "relative tolerance"},
    {0x20, -1, 6039, 'f', "absolute tolerance (mmHg)"},
    {0x22, -1, 1, 'b', "port mask"},
};
constexpr int kTableAt = 14, kMasksAt = 4014, kTableCap = 1000, kIsoLen = 6046;

int sizeOf(char t) { return t == 'b' ? 1 : t == 'h' ? 2 : 4; }
int sizeOf(const Spec& s) { return s.type == 'x' ? s.size : sizeOf(s.type); }
QString val(const QByteArray& d, int o, char t) {
    if (o + sizeOf(t) > d.size()) return "–";
    switch (t) {
    case 'b': return QString::number(quint8(d[o]));
    case 'h': return QString::number(qFromLittleEndian<quint16>(d.constData() + o));
    case 'i': return QString::number(qFromLittleEndian<quint32>(d.constData() + o));
    case 'x': return QString::fromLatin1(d.mid(o, 8).toHex(' '));
    default: return QString::number(getF(d, o), 'g', 7);
    }
}
int variantOf(const Record& r) { return r.op == 0x11 && !r.data.isEmpty() && quint8(r.data[0]) == 0x10 ? 1 : 0; }

QString ordinal(int k) {
    static const char* o[] = {"1st", "2nd", "3rd", "4th", "5th", "6th"};
    return k < 6 ? o[k] : QString::number(k + 1) + "th";
}

}  // namespace

QString layoutName(Layout l) { return l == kLayoutPc ? QStringLiteral("instrument PC") : QStringLiteral("virtual machine"); }

QString hex(const QByteArray& b, int max) {
    QString s = QString::fromLatin1(b.left(max).toHex(' '));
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

QVector<Record> buildScript(const AnalysisMethod& m, double mass, int port, Layout layout) {
    const int idx = std::clamp(port, 1, 3) - 1;
    const quint8 bit = quint8(1 << idx);
    const bool p0Tube = m.p0Mode != "entered";
    const bool measuredFs = m.freeSpace == "measured";
    QVector<Record> r;
    auto add = [&](quint16 op, const QByteArray& d = {}) { r << Record{op, d}; };
    float masses[3] = {1.0f, 1.0f, 1.0f};
    masses[idx] = float(mass > 0 ? mass : 1.0);
    add(0x0A, f32s({masses[0], masses[1], masses[2]}));
    QByteArray st(3, 0);
    st[idx] = 3;
    add(0x08, st);
    QByteArray fs(9, 0);
    fs[0] = char(idx);
    putF(fs, 1, float(m.warmFs));
    putF(fs, 5, float(m.coldFs));
    add(0x0B, fs);
    QByteArray gas(13, 0);
    gas[0] = char(idx);
    putF(gas, 1, float(m.gas.bathK));
    putF(gas, 5, float(m.gas.nonideality));
    add(0x0C, gas);
    QByteArray p0(5, 0);
    p0[0] = char(idx);
    putF(p0, 1, float(m.p0));
    add(0x0D, p0);

    auto evac = [&](quint8 mask, double hours, quint8 stage) {
        QByteArray d = tpl(layout == kLayoutPc ? kEvacTemplatePc : kEvacTemplate);
        d[0] = char(mask);
        if (layout == kLayoutPc) {
            putF(d, 7, float(m.evacRate));
            putF(d, 23, float(m.unrestrictedFrom));
        } else {
            d[13] = d[14] = 0;
            putF(d, 15, float(m.evacRate));
            putF(d, 31, float(m.unrestrictedFrom));
        }
        putI(d, 49, quint32(std::lround(hours * 3600)));
        d[53] = char(stage);
        add(0x11, d);
    };
    auto test = [&](int seconds, float limit, quint8 kind) {
        QByteArray d = tpl(kLeakTemplate);
        d[0] = char(bit);
        d[2] = char(idx);
        putI(d, 8, quint32(seconds));
        putF(d, 18, limit);
        d[23] = char(kind);
        add(0x18, d);
    };
    evac(quint8(bit | 0x10 | (p0Tube ? 0x08 : 0)), m.evacTimeH, 2);
    if (m.leakTest) test(m.leakTestS, 0.15f, 1);
    if (p0Tube) add(0x1C, tpl(kFillP0Template));
    if (measuredFs) {
        if (p0Tube) add(0x11, tpl(kEvacP0Template));
        QByteArray w = tpl(kWarmFsTemplate);
        w[0] = char(idx);
        add(0x19, w);
        add(0x09);
        add(0x0F);
        QByteArray c(3, 0);
        c[0] = char(idx);
        putH(c, 1, 30);
        add(0x1A, c);
        add(0x09);
        if (m.lowerDewar) add(0x10);
        evac(bit, m.fsEvacTimeH, 1);
        if (m.lowerDewar) add(0x0F);
        if (m.outgasTest) test(m.outgasTestS, 0.025f, 9);
    } else {
        add(0x0F);
    }
    if (p0Tube && m.p0Mode == "intervals") {
        QByteArray d = tpl(layout == kLayoutPc ? kP0IntervalTemplatePc : kP0IntervalTemplate);
        d[0] = char(bit);
        putH(d, layout == kLayoutPc ? 7 : 11, quint16(m.p0IntervalMin));
        add(0x1E, d);
    }
    // the isotherm: header, P/P0 table, calculation masks, equilibration and dosing
    QByteArray iso(kIsoLen, 0);
    iso[0] = char(idx);
    putF(iso, 5, 1050.0f);
    const int n = std::min<int>(int(m.table.size()), kTableCap);
    int top = -1;
    for (int i = 0; i < n; ++i)
        if (!m.table[i].desorption) top = i;
    putH(iso, 10, quint16(m.adsorptionPoints()));
    putH(iso, 12, quint16(n));
    for (int i = 0; i < n; ++i) {
        putF(iso, kTableAt + 4 * i, float(m.table[i].x));
        putH(iso, kMasksAt + 2 * i, calcMask(m.table[i], i == top));
    }
    const double g = double(float(mass > 0 ? mass : 1.0));   // the mass as sent (f32), then the product rounded once
    putH(iso, 6014, quint16(m.equilS));
    putF(iso, 6016, 0.995f);
    putH(iso, 6020, quint16(m.minDelayS));
    iso[6025] = char(m.firstDose ? 1 : 0);
    putF(iso, 6026, float(m.firstDoseAmount * g));
    iso[6030] = char(m.firstDose || m.maxIncrement ? 1 : 0);   // set with the first dose in every recorded start
    putF(iso, 6031, float(m.maxIncrementAmount * g));
    putF(iso, 6035, float(m.tolRel / 100.0));
    putF(iso, 6039, float(m.tolAbs));
    add(0x20, iso);
    add(0x09);
    add(0x7FF4);
    QByteArray fin(3, 0);
    fin[idx] = 4;
    add(0x08, fin);
    QByteArray t = tpl(kTerminateTemplate);
    t[1] = char(bit | (p0Tube ? 0x08 : 0));
    add(0x22, t);
    return r;
}

QByteArray conditionsMessage(const AnalysisMethod& m, double mass, int port, Layout layout) {
    return QByteArray(1, char(kConditions)) + scriptBytes(buildScript(m, mass, port, layout));
}

QByteArray startMessage() { return QByteArray(1, char(kStart)); }

QByteArray portMessage(quint8 type, int port) {
    QByteArray b(3, 0);
    b[0] = char(type);
    b[1] = char(port);
    return b;
}

int ScriptCompare::differences() const {
    int n = fixedDifferent + (sameSequence ? 0 : 1);
    for (const FieldDiff& f : fields) n += f.kind == FieldDiff::Different || f.kind == FieldDiff::Missing;
    return n;
}

ScriptCompare compareScripts(const QByteArray& oursMsg, const QByteArray& theirsMsg, Layout layout) {
    const QVector<Record> a = parseScript(oursMsg), b = parseScript(theirsMsg);
    ScriptCompare c;
    c.layout = layout;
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
        const int var = variantOf(b[ib]);
        for (const Spec& s : kSpecs) {
            if (s.op != any.op || (s.variant >= 0 && s.variant != var) || (s.layout >= 0 && s.layout != layout)) continue;
            const int sz = sizeOf(s);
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
    for (int i = 0; i < n; ++i) d.stages << DegasStage{v[3 * i].toDouble(), v[3 * i + 1].toDouble(), v[3 * i + 2].toDouble()};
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
