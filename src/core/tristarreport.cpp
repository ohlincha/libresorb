#include "core/tristarreport.h"

#include "core/aif.h"
#include "core/inflate.h"
#include "core/smp.h"

#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QXmlStreamReader>
#include <QtEndian>
#include <algorithm>
#include <cstring>

namespace sorb {
namespace {

constexpr int kMaxCells = 2000000;
constexpr int kMaxRow = 1048576, kMaxCol = 16384;   // Excel's own limits

struct Cell {
    bool number = false;
    double v = NAN;
    QString text;
    bool time = false;   // the cell shows its number (of days) as hours and minutes
};

// "h:mm", "[h]:mm:ss;@", "mm:ss.0"; not a date
bool timeFormat(QString f) {
    static const QRegularExpression other(QStringLiteral("\"[^\"]*\"|\\\\.|\\[(?![hms]+\\])[^\\]]*\\]")), time(QStringLiteral("h|s"));
    f = f.toLower().remove(other).remove(QStringLiteral("general"));
    return f.contains(time) && !f.contains('y') && !f.contains('d');
}

struct Sheet {
    QMap<int, QMap<int, Cell>> rows;
    int cells = 0;
    bool put(int r, int c, const Cell& x) {
        if (r < 0 || c < 0 || r >= kMaxRow || c >= kMaxCol || ++cells > kMaxCells) return false;
        rows[r][c] = x;
        return true;
    }
    Cell at(int r, int c) const {
        const auto i = rows.constFind(r);
        return i == rows.constEnd() ? Cell() : i->value(c);
    }
    QString text(int r, int c) const { return at(r, c).text.trimmed(); }
    int lastRow() const { return rows.isEmpty() ? -1 : rows.lastKey(); }
    // the cells there are in rows r0 to r1 and columns c0 to c1 (both ends not included), f(row, column, cell); false: stop.
    // Never count through rows and columns: one cell far out makes them 17 billion.
    template <class F> void each(int r0, int r1, int c0, int c1, F f) const {
        for (auto r = rows.lowerBound(r0); r != rows.constEnd() && r.key() < r1; ++r)
            for (auto c = r->lowerBound(c0); c != r->constEnd() && c.key() < c1; ++c)
                if (!f(r.key(), c.key(), *c)) return;
    }
};

bool fail(QString* error, const QString& e) {
    if (error) *error = e;
    return false;
}

// a text that is meant as a number: "0,05", "12.3x", "-5"
bool likeNumber(const QString& s) {
    static const QRegularExpression re(QStringLiteral("^\\s*[-+]?[.,]?[0-9]"));
    return re.match(s).hasMatch();
}
// Numbers with decimal commas, given as text: only a whole table of them is read, and only if one of them cannot be
// a number with a comma for the thousands (1,250).
struct CommaColumn {
    bool comma = false, certain = false, other = false;
    void add(const QString& text) {
        static const QRegularExpression number(QStringLiteral("^[-+]?[0-9]+(,[0-9]+)?([eE][-+]?[0-9]+)?$")),
            thousands(QStringLiteral("^[-+]?[1-9][0-9]{0,2},[0-9]{3}$"));
        const QString t = text.trimmed();
        if (!number.match(t).hasMatch()) other = true;
        else if (t.contains(',')) comma = true, certain = certain || !thousands.match(t).hasMatch();
    }
    bool ok() const { return comma && certain && !other; }
    static bool isNumber(const QString& text) {   // all of the text, with a point or a comma
        static const QRegularExpression re(QStringLiteral("^\\s*[-+]?[0-9]*[.,]?[0-9]+([eE][-+]?[0-9]+)?\\s*$"));
        return re.match(text).hasMatch();
    }
    static double value(const QString& text, bool* ok) { return text.trimmed().replace(',', '.').toDouble(ok); }
};

const char* const kExpected = "Expected is the report set of the TriStar 3000 software in English with its \"Isotherm Tabular Report\", "
                              "saved as .XLS or .xlsx.";

// ---------------------------------------------------------------- the two file forms

bool readBiff2(const QByteArray& d, Sheet* sheet, QString* error) {
    auto u16 = [&](int o) { return int(qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(d.constData()) + o)); };
    const int size = int(d.size());
    QVector<bool> times;   // of the file's number formats
    int p = 0;
    while (p + 4 <= size) {
        const int type = u16(p), len = u16(p + 2), b = p + 4;
        if (len > size - b) break;
        p = b + len;
        if (type == 0x0A) return true;   // the end of the sheet
        if (type == 0x1E && len >= 1) times << timeFormat(QString::fromLatin1(d.constData() + b + 1, std::min(len - 1, int(uchar(d[b])))));
        if (type < 2 || type > 6 || len < 8) continue;   // cells: row, column, three bytes of format, the value
        Cell c;
        c.time = times.value(uchar(d[b + 5]) & 0x3F);
        if (type == 2 && len >= 9) {
            c.number = true;
            c.v = u16(b + 7);
        } else if ((type == 3 || type == 6) && len >= 15) {
            quint64 u = qFromLittleEndian<quint64>(reinterpret_cast<const uchar*>(d.constData()) + b + 7);
            std::memcpy(&c.v, &u, 8);
            c.number = true;
        } else if (type == 4) {
            const int n = uchar(d[b + 7]);
            if (8 + n > len) return fail(error, "the Excel file is damaged (a text is cut short)");
            c.text = QString::fromLatin1(d.constData() + b + 8, n);
        } else {
            continue;
        }
        if (!sheet->put(u16(b), u16(b + 2), c)) return fail(error, "the Excel file is damaged (cells outside the sheet)");
    }
    return fail(error, "the Excel file is cut short (its end is missing)");
}

int columnOf(const QString& ref) {
    int c = 0;
    for (const QChar ch : ref) {
        if (ch < QLatin1Char('A') || ch > QLatin1Char('Z') || c > kMaxCol) break;
        c = c * 26 + (ch.unicode() - 'A' + 1);
    }
    return c - 1;
}

bool readXlsx(const QByteArray& data, Sheet* sheet, QString* error) {
    ZipReader z;
    QString why;
    if (!z.setData(data, &why)) return fail(error, QStringLiteral("the Excel file is damaged (%1)").arg(why));
    if (!z.contains("xl/workbook.xml")) return fail(error, QStringLiteral("not an Excel workbook. ") + kExpected);
    QVector<QString> strings;
    if (z.contains("xl/sharedStrings.xml")) {
        QByteArray part;
        if (!z.read("xl/sharedStrings.xml", &part, &why)) return fail(error, QStringLiteral("the Excel file is damaged (%1)").arg(why));
        QXmlStreamReader x(part);
        QString s;
        while (!x.atEnd()) {
            x.readNext();
            if (x.isStartElement() && x.name() == QLatin1String("si")) s.clear();
            else if (x.isStartElement() && x.name() == QLatin1String("rPh")) x.skipCurrentElement();
            else if (x.isStartElement() && x.name() == QLatin1String("t")) s += x.readElementText();
            else if (x.isEndElement() && x.name() == QLatin1String("si")) strings << s;
            if (strings.size() > kMaxCells) return fail(error, "the Excel file has too many texts");
        }
        if (x.hasError()) return fail(error, QStringLiteral("the Excel file is damaged (%1)").arg(x.errorString()));
    }
    QVector<bool> times;   // of the cell styles
    if (z.contains("xl/styles.xml")) {
        QByteArray part;
        if (!z.read("xl/styles.xml", &part, &why)) return fail(error, QStringLiteral("the Excel file is damaged (%1)").arg(why));
        QMap<int, bool> formats{{18, true}, {19, true}, {20, true}, {21, true}, {45, true}, {46, true}, {47, true}};   // Excel's own
        QXmlStreamReader x(part);
        bool cells = false;
        while (!x.atEnd()) {
            x.readNext();
            if (x.name() == QLatin1String("cellXfs")) cells = x.isStartElement();
            if (!x.isStartElement()) continue;
            const int id = x.attributes().value("numFmtId").toInt();
            if (x.name() == QLatin1String("numFmt")) formats[id] = timeFormat(x.attributes().value("formatCode").toString());
            else if (cells && x.name() == QLatin1String("xf")) times << formats.value(id);
        }
        if (x.hasError()) return fail(error, QStringLiteral("the Excel file is damaged (%1)").arg(x.errorString()));
    }
    // the sheet that holds the isotherm (a workbook can have others), else the last one looked at
    QStringList parts;
    for (const QString& n : z.names())
        if (n.startsWith("xl/worksheets/") && n.endsWith(".xml")) parts << n;
    if (parts.isEmpty()) return fail(error, QStringLiteral("the workbook has no sheet. ") + kExpected);
    Sheet found;
    int with = 0;
    for (const QString& n : parts) {
        QByteArray part;
        if (!z.read(n, &part, &why)) return fail(error, QStringLiteral("the Excel file is damaged (%1)").arg(why));
        Sheet sh;
        bool isotherm = false;
        QXmlStreamReader x(part);
        int row = -1, col = -1, style = 0;
        QString type, value;
        while (!x.atEnd()) {
            x.readNext();
            if (x.isStartElement()) {
                if (x.name() == QLatin1String("row")) {
                    const QString r = x.attributes().value("r").toString();
                    row = r.isEmpty() ? row + 1 : r.toInt() - 1;
                    col = -1;
                } else if (x.name() == QLatin1String("c")) {
                    const QString r = x.attributes().value("r").toString();
                    col = r.isEmpty() ? col + 1 : columnOf(r);
                    type = x.attributes().value("t").toString();
                    style = x.attributes().value("s").toInt();
                    value.clear();
                } else if (x.name() == QLatin1String("v") || x.name() == QLatin1String("t")) {
                    value += x.readElementText();
                }
            } else if (x.isEndElement() && x.name() == QLatin1String("c") && !value.isEmpty()) {
                Cell c;
                c.time = times.value(style);
                if (type == QLatin1String("s")) {
                    bool ok = false;
                    const int k = value.toInt(&ok);
                    if (!ok || k < 0 || k >= strings.size()) return fail(error, "the Excel file is damaged (a text is missing)");
                    c.text = strings[k];
                } else if (type.isEmpty() || type == QLatin1String("n")) {
                    c.v = value.toDouble(&c.number);
                    if (!c.number) return fail(error, "the Excel file is damaged (a number cannot be read)");
                } else {
                    c.text = value;
                }
                isotherm = isotherm || c.text.trimmed() == QLatin1String("Isotherm Tabular Report");
                if (!sh.put(row, col, c)) return fail(error, "the Excel file is damaged (cells outside the sheet)");
            }
        }
        if (x.hasError()) return fail(error, QStringLiteral("the Excel file is damaged (%1)").arg(x.errorString()));
        if (isotherm || with == 0) found = sh;
        with += isotherm;
    }
    if (with > 1) return fail(error, "the workbook has more than one sheet with an isotherm. Save each report as its own file.");
    *sheet = found;
    return true;
}

// ---------------------------------------------------------------- the report

struct Quantity {   // "30.6 ± 0.2 m²/g"
    double v = NAN, err = NAN;
    QString unit;
    bool ok = false;
};

Quantity quantity(const QString& text) {
    static const QRegularExpression re(QStringLiteral(
        "^\\s*([-+]?[0-9]*\\.?[0-9]+(?:[eE][-+]?[0-9]+)?)(?:\\s*\\x{00B1}\\s*([0-9]*\\.?[0-9]+(?:[eE][-+]?[0-9]+)?))?(?![0-9.,])\\s*(.*?)\\s*$"));
    Quantity q;
    const auto m = re.match(text);
    if (!m.hasMatch()) return q;
    q.v = m.captured(1).toDouble(&q.ok);
    if (!m.captured(2).isEmpty()) q.err = m.captured(2).toDouble();
    q.unit = m.captured(3);
    return q;
}
double inUnit(const QString& text, const QString& unit) {
    const Quantity q = quantity(text);
    return q.ok && q.unit == unit ? q.v : NAN;
}
double inNm(const QString& text) {   // a length in nm or Å
    const double nm = inUnit(text, QStringLiteral("nm"));
    return std::isnan(nm) ? inUnit(text, QStringLiteral("Å")) / 10 : nm;
}

double pressureFactor(const QString& unit) {   // to mmHg
    if (unit == QLatin1String("mmHg")) return 1;
    if (unit == QLatin1String("kPa")) return 760.0 / 101.325;
    return NAN;
}

const QString kStp = QStringLiteral("cm³/g STP");

// the lines of one report: its columns run to the next "|"
struct Block {
    const Sheet* sh = nullptr;
    int row = -1, col = -1, end = 0;
    bool ok() const { return row >= 0; }
    int find(const QString& label, int from = -1) const {   // the row whose first cell starts so, or -1
        int found = -1;
        if (ok()) sh->each(from < 0 ? row + 1 : from, kMaxRow, col, col + 1, [&](int r, int, const Cell& c) {
            if (c.text.trimmed().startsWith(label)) found = r;
            return found < 0;
        });
        return found;
    }
    QString value(const QString& label) const {
        const int r = find(label);
        return r < 0 ? QString() : sh->text(r, col + 1);
    }
};

QVector<Block> blocks(const Sheet& sh, const QString& title) {
    QVector<Block> v;
    for (auto r = sh.rows.constBegin(); r != sh.rows.constEnd(); ++r) {
        int open = int(v.size());   // from here on: no "|" yet
        for (auto c = r->constBegin(); c != r->constEnd(); ++c) {
            if (c->text == QLatin1String("|"))
                for (; open < v.size(); ++open) v[open].end = c.key();
            if (c->text.trimmed() != title) continue;
            Block b;
            b.sh = &sh;
            b.row = r.key();
            b.col = c.key();
            b.end = r->lastKey() + 8;
            v << b;
        }
    }
    return v;
}

// "12/31/2020 1:02:03PM"; with another clock the order of day and month is not certain: not read
QDateTime dateOf(const QString& s) {
    static const QRegularExpression re(QStringLiteral("^(\\d{1,2})/(\\d{1,2})/(\\d{4})\\s+(\\d{1,2}):(\\d{2}):(\\d{2})\\s*([AP])M$"));
    const auto m = re.match(s);
    if (!m.hasMatch()) return {};
    const int h = m.captured(4).toInt();
    if (h < 1 || h > 12) return {};
    const QDate d(m.captured(3).toInt(), m.captured(1).toInt(), m.captured(2).toInt());
    const QTime t(h % 12 + (m.captured(7) == QLatin1String("P") ? 12 : 0), m.captured(5).toInt(), m.captured(6).toInt());
    return d.isValid() && t.isValid() ? QDateTime(d, t) : QDateTime();
}

void put(QJsonObject* o, const char* key, double v) {
    if (std::isfinite(v)) (*o)[QLatin1String(key)] = v;
}

// the results the report states, and the settings they were calculated with
void readStated(const Sheet& sh, Sample* s) {
    const QString m2 = QStringLiteral("m²/g"), cm3 = QStringLiteral("cm³/g");
    auto one = [&](const char* title) {
        const QVector<Block> v = blocks(sh, QLatin1String(title));
        return v.size() == 1 ? v[0] : Block();
    };
    QJsonObject all;
    const Block bet = one("BET Surface Area Report"), lang = one("Langmuir Surface Area Report"), tp = one("t-Plot Report"),
                sum = one("Summary Report");
    if (const Quantity a = quantity(bet.value("BET Surface Area:")); a.ok && a.unit == m2) {
        QJsonObject o{{"area_m2_g", a.v}};
        put(&o, "area_err_m2_g", a.err);
        put(&o, "c", inUnit(bet.value("C:"), QString()));
        put(&o, "monolayer_cm3_g", inUnit(bet.value("Qm:"), kStp));
        put(&o, "r", inUnit(bet.value("Correlation Coefficient:"), QString()));
        // the points used
        const int head = bet.find("Relative Pressure (P/Po)");
        double lo = NAN, hi = NAN;
        int n = 0;
        for (int r = head + 1; head >= 0 && sh.at(r, bet.col).number; ++r, ++n) {
            const double x = sh.at(r, bet.col).v;
            lo = n ? std::min(lo, x) : x;
            hi = n ? std::max(hi, x) : x;
        }
        if (n >= 2 && lo > 0 && hi < 1 && lo < hi) {
            o["points"] = n;
            o["from"] = lo;
            o["to"] = hi;
            // three decimals, as in the window, unless that takes in another point
            auto count = [&](double a1, double b1) {
                return std::count_if(s->points.begin(), s->points.end(), [&](const Point& p) { return !p.desorption && p.x >= a1 && p.x <= b1; });
            };
            const double lo3 = std::floor(lo * 1000) / 1000, hi3 = std::ceil(hi * 1000) / 1000;
            const bool same = count(lo3, hi3) == count(lo - 1e-9, hi + 1e-9);
            s->report.betLo = same ? lo3 : lo;
            s->report.betHi = same ? hi3 : hi;
        }
        all["bet"] = o;
    }
    if (const Quantity a = quantity(lang.value("Langmuir Surface Area:")); a.ok && a.unit == m2) {
        QJsonObject o{{"area_m2_g", a.v}};
        put(&o, "area_err_m2_g", a.err);
        put(&o, "monolayer_cm3_g", inUnit(lang.value("Qm:"), kStp));
        all["langmuir"] = o;
    }
    if (const double a = inUnit(tp.value("External Surface Area:"), m2); std::isfinite(a)) {
        QJsonObject o{{"external_area_m2_g", a}};
        put(&o, "micropore_volume_cm3_g", inUnit(tp.value("Micropore Volume:").remove(QStringLiteral(" STP")), cm3));
        put(&o, "micropore_area_m2_g", inUnit(tp.value("Micropore Area:"), m2));
        const QStringList range = tp.value("Thickness Range:").split(QStringLiteral(" to "));
        const double lo = inNm(range.value(0)) * 10, hi = inNm(range.value(1)) * 10;
        if (lo > 0 && hi > lo) {
            o["from_A"] = lo;
            o["to_A"] = hi;
            s->report.tMin = lo;
            s->report.tMax = hi;
        }
        const QString curve = tp.value("Thickness Equation:");
        o["curve"] = curve;
        if (curve == QLatin1String("Harkins and Jura")) s->report.tCurve = "harkins-jura";
        else if (curve == QLatin1String("Halsey")) s->report.tCurve = "halsey";
        all["t_plot"] = o;
    }
    // the summary: a long name takes two lines, the value stands beside the last
    auto after = [&](const QString& label) {
        const int r = sum.find(label);
        if (r < 0) return QString();
        const QString v = sh.text(r, sum.col + 1);
        return v.isEmpty() ? sh.text(r + 1, sum.col + 1) : v;
    };
    static const QRegularExpression at(QStringLiteral("P/Po = ([0-9.]+):$"));
    for (const char* branch : {"Adsorption", "Desorption"}) {
        const QString b = QStringLiteral("BJH %1 ").arg(QLatin1String(branch));
        const double v = inUnit(after(b + "cumulative volume"), cm3);
        if (std::isnan(v)) continue;
        QJsonObject o{{"volume_cm3_g", v}};
        put(&o, "area_m2_g", inUnit(after(b + "cumulative surface area"), m2));
        put(&o, "average_diameter_nm", inNm(after(b + "average pore diameter")));
        const Block rep = one(qPrintable(b + "Pore Distribution Report"));
        const QStringList range = rep.value("Diameter Range:").split(QStringLiteral(" to "));
        const double lo = inNm(range.value(0)), hi = inNm(range.value(1));
        if (lo > 0 && hi > lo) {
            o["from_nm"] = lo;
            o["to_nm"] = hi;
            s->report.bjhMinNm = lo;
            s->report.bjhMaxNm = hi;
        }
        if (rep.find("t = 3.54 [ -5 / ln(P/Po) ] ^ 0.333") >= 0) o["curve"] = "halsey";
        all[QString("bjh_%1").arg(QString(branch).toLower())] = o;
    }
    if (const int r = sum.find("Single point surface area at P/Po"); r >= 0) {
        const double a = inUnit(sh.text(r, sum.col + 1), m2);
        if (std::isfinite(a)) {
            QJsonObject o{{"area_m2_g", a}};
            put(&o, "x", at.match(sh.text(r, sum.col)).captured(1).toDouble());
            all["single_point"] = o;
        }
    }
    if (const int r = sum.find("Single point adsorption total pore volume"); r >= 0) {
        const double v = inUnit(after("Single point adsorption total pore volume"), cm3);
        const double x = at.match(sh.text(r + 1, sum.col)).captured(1).toDouble();
        if (std::isfinite(v)) {
            QJsonObject o{{"volume_cm3_g", v}};
            if (x > 0) {
                o["x"] = x;
                s->report.tpvAt = std::min(x, 0.999);
            }
            all["total_pore_volume"] = o;
        }
    }
    s->stated = all;
}

bool fromSheet(const Sheet& sh, Sample* out, QString* error) {
    const QVector<Block> tables = blocks(sh, "Isotherm Tabular Report");
    if (tables.isEmpty()) return fail(error, QStringLiteral("no isotherm found. ") + kExpected);
    if (tables.size() > 1) return fail(error, "the file has more than one isotherm table. Save each sample's report as its own file.");
    const Block t = tables[0];
    Sample s;
    s.massBefore = NAN;

    // ---- the units: from the headings of the table, or (the software leaves those empty) of the other tables
    QSet<QString> pUnits, nUnits;
    static const QRegularExpression pHead(QStringLiteral("(?<!Relative )\\bPressure \\((?!P/Po)([^)]+)\\)")), nHead(QStringLiteral("Quantity Adsorbed \\(([^)]+)\\)"));
    int first = -1;   // the first row of numbers
    sh.each(t.row + 1, kMaxRow, t.col, t.col + 5, [&](int r, int, const Cell& c) {
        if (c.number || likeNumber(c.text)) first = r;   // also numbers as text: seen below
        return first < 0;
    });
    if (first < 0) return fail(error, "the isotherm table has no numbers. Expected are P/P₀, pressure and quantity adsorbed with decimal points.");
    QMap<int, QString> heads;   // of the columns that have one, counted from the first
    sh.each(t.row + 1, first, t.col, t.end, [&](int, int c, const Cell& x) {
        const QString h = x.text.trimmed();
        if (!h.isEmpty()) heads[c - t.col] += (heads.contains(c - t.col) ? QStringLiteral(" ") : QString()) + h;
        return true;
    });
    auto collect = [&](const QString& x) {
        const auto p = pHead.match(x), n = nHead.match(x);
        if (p.hasMatch()) pUnits << p.captured(1);
        if (n.hasMatch()) nUnits << n.captured(1);
    };
    for (const QString& h : heads) collect(h);
    static const char* const order[5] = {"Relative Pressure", "Absolute Pressure", "Quantity Adsorbed", "Elapsed Time", "Saturation Pressure"};
    for (int k = 0; k < 5; ++k)
        if (!heads.value(k).isEmpty() && !heads.value(k).startsWith(QLatin1String(order[k])))
            return fail(error, QStringLiteral("the isotherm table has the column \"%1\" where \"%2\" is expected.").arg(heads.value(k).left(60), order[k]));
    static const QRegularExpression pValue(QStringLiteral("^[0-9.]+ (mmHg|kPa|Pa|mbar|bar|Torr|atm|psi)$"));
    if (pUnits.isEmpty() || nUnits.isEmpty()) {
        const bool needP = pUnits.isEmpty(), needN = nUnits.isEmpty();
        QSet<QString> pp, nn;
        for (const auto& row : sh.rows)
            for (const Cell& c : row) {
                const auto p = pHead.match(c.text), n = nHead.match(c.text), v = pValue.match(c.text.trimmed());
                if (p.hasMatch()) pp << p.captured(1);
                if (v.hasMatch()) pp << v.captured(1);
                if (n.hasMatch()) nn << n.captured(1);
            }
        if (needP) pUnits = pp;
        if (needN) nUnits = nn;
    }
    if (nUnits.size() != 1 || !nUnits.contains(kStp))
        return fail(error, QStringLiteral("the quantity adsorbed must be stated in cm³/g STP (the file: %1).")
                               .arg(nUnits.isEmpty() ? QStringLiteral("no unit") : QStringList(nUnits.values()).join(", ")));
    const double toMmHg = pUnits.size() == 1 ? pressureFactor(*pUnits.constBegin()) : NAN;
    if (std::isnan(toMmHg))
        return fail(error, QStringLiteral("the pressure must be stated in mmHg or in kPa (the file: %1).")
                               .arg(pUnits.isEmpty() ? QStringLiteral("no unit") : QStringList(pUnits.values()).join(", ")));

    // ---- the points
    static const QRegularExpression hm(QStringLiteral("^(\\d+):([0-5]\\d)(?::([0-5]\\d))?$"));
    // Where the table ends: below an empty row only what looks like the isotherm belongs to it. A summary or a remark ends it.
    int end = kMaxRow;
    {
        int last = first - 1;
        double ref = NAN;   // the saturation pressure so far
        struct Look { bool any = false, text = false; int numbers = 0; double v[5]; bool time = false; };
        auto look = [&](int r) {
            Look l;
            for (int k = 0; k < 5; ++k) {
                const Cell c = sh.at(r, t.col + k);
                l.v[k] = NAN;
                const QString x = c.text.trimmed();
                if (!c.number && x.isEmpty()) continue;
                l.any = true;
                if (k == 3) l.time = c.number || hm.match(x).hasMatch();
                else if (c.number) l.v[k] = c.v;
                else if (bool ok = false; CommaColumn::isNumber(x)) l.v[k] = CommaColumn::value(x, &ok);
                else if (k == 0) l.text = true;
                if (k == 3 ? l.time : !std::isnan(l.v[k])) ++l.numbers;
            }
            return l;
        };
        auto near = [&](double p0) { return std::isnan(ref) || std::abs(p0 / ref - 1) <= 0.05; };
        auto isotherm = [&](const Look& l) {   // a point, or one with a value missing
            const double x = l.v[0], p = l.v[1], p0 = l.v[4];
            const bool haveX = !std::isnan(x), haveP = !std::isnan(p), haveP0 = !std::isnan(p0);
            if (l.text || (haveX && !(x > 0 && x < 1.2)) || (haveP && !(p > 0 && !(p > 1.25 * ref))) || (haveP0 && !near(p0))) return false;
            if (haveX && haveP) return near(p / x);
            return l.numbers >= 3 && (l.time || haveP0);
        };
        for (auto i = sh.rows.lowerBound(first); i != sh.rows.constEnd(); ++i) {
            const int r = i.key();
            const Look l = look(r);
            if (!l.any) continue;
            const bool like = isotherm(l);
            if (end < kMaxRow) {
                if (like) return fail(error, QStringLiteral("the isotherm table goes on below a text or other numbers (row %1 of the sheet). Expected is one table without them between the points.").arg(r + 1));
                continue;
            }
            if (r != last + 1 && !like) {
                // a saturation pressure with its time, right above more points, belongs to them
                const bool reading = l.numbers == 2 && l.time && !std::isnan(l.v[4]) && near(l.v[4]) && isotherm(look(r + 1));
                if (!reading) {
                    end = r;
                    if (l.numbers > 0) s.note(QStringLiteral("The isotherm table ends above row %1 of the sheet; the numbers from there on are not part of it.").arg(r + 1));
                    continue;
                }
            }
            last = r;
            if (std::isnan(ref)) ref = !std::isnan(l.v[4]) ? l.v[4] : l.v[1] / l.v[0];
        }
    }
    CommaColumn commas;   // one decision for all columns: 0,050 in one of them makes 12,345 in another certain
    double most = 0;   // the largest quantity given as text
    sh.each(first, end, t.col, t.col + 5, [&](int, int c, const Cell& x) {
        if (c - t.col == 3) return true;   // the time
        // a whole number has no comma, so the sheet has it as a number; 1250 can have been 1,250
        if (x.number) commas.other = commas.other || x.v != std::trunc(x.v) || std::abs(x.v) >= 1000;
        else if (likeNumber(x.text)) {
            commas.add(x.text);
            bool ok = false;
            if (const double v = CommaColumn::value(x.text, &ok); ok && c - t.col == 2) most = std::max(most, std::abs(v));
        }
        return true;
    });
    auto cell = [&](int r, int k) {
        Cell c = sh.at(r, t.col + k);
        if (k != 3 && commas.ok() && likeNumber(c.text)) c.v = CommaColumn::value(c.text, &c.number);
        return c;
    };
    if (commas.ok()) s.note("The numbers in the isotherm table are text with a decimal comma (0,5 is 0.5).");
    int last = first - 1, gap = -1;   // the last row of the table so far; an empty row before this one
    QStringList gaps, noTime;
    for (auto i = sh.rows.lowerBound(first); i != sh.rows.constEnd() && i.key() < end; ++i) {
        const int r = i.key();
        const Cell x = cell(r, 0), p = cell(r, 1), n = cell(r, 2), time = cell(r, 3), p0 = cell(r, 4);
        const int have = int(x.number) + int(p.number) + int(n.number);
        const bool noText = x.text.trimmed().isEmpty() && p.text.trimmed().isEmpty() && n.text.trimmed().isEmpty();
        const QString row = QStringLiteral("row %1 of the sheet").arg(r + 1);
        if (have == 0 && noText && !p0.number && !time.number && p0.text.trimmed().isEmpty() && time.text.trimmed().isEmpty()) continue;
        if (r != last + 1) gap = r;
        last = r;
        double minutes = NAN;
        if (time.number) {   // Excel's own times are days; another number needs its unit in the heading
            const double unit = time.time ? 1440 : heads.value(3).endsWith("(min)") ? 1 : heads.value(3).endsWith("(h)") ? 60 : heads.value(3).endsWith("(s)") ? 1 / 60.0 : NAN;
            if (std::isnan(unit)) return fail(error, QStringLiteral("the elapsed time is a number without a unit (%1). Expected is hours:minutes.").arg(row));
            minutes = time.v * unit;
        }
        else if (const auto m = hm.match(time.text.trimmed()); m.hasMatch())
            minutes = m.captured(1).toInt() * 60 + m.captured(2).toInt() + m.captured(3).toInt() / 60.0;
        else if (!time.text.trimmed().isEmpty())
            return fail(error, QStringLiteral("the elapsed time \"%1\" is not in the form hours:minutes (%2).").arg(time.text.trimmed().left(20), row));
        if (!noText && have < 3) return fail(error, QStringLiteral("the isotherm table has text where numbers are expected (%1).").arg(row));
        if (!p0.number && likeNumber(p0.text)) return fail(error, QStringLiteral("the saturation pressure is a text, not a number (%1).").arg(row));
        if (p0.number) {
            const double v = p0.v * toMmHg;
            if (!(v > 1 && v < 5000)) return fail(error, QStringLiteral("the saturation pressure is out of range (%1).").arg(row));
            s.p0Readings << QPointF(std::isnan(minutes) ? 0 : minutes, v);
        }
        if (have == 0) continue;
        // a program with commas for thousands makes 25 of 0,025; P/P₀ and the pressure are checked against each other below
        if (commas.ok() && sh.at(r, t.col + 2).number && std::abs(n.v) > 2 * most)
            return fail(error, QStringLiteral("the quantity adsorbed %1 does not fit the others, which have decimal commas (%2). It may have lost its comma.").arg(n.v).arg(row));
        if (have != 3) return fail(error, QStringLiteral("a value is missing in the isotherm table (%1).").arg(row));
        if (!(x.v > 0 && x.v < 1.2) || !(p.v > 0) || !std::isfinite(p.v) || !std::isfinite(n.v))
            return fail(error, QStringLiteral("the isotherm table has a value out of range (%1).").arg(row));
        Point pt;
        pt.x = x.v;
        pt.p = p.v * toMmHg;
        pt.p0 = pt.p / pt.x;
        pt.n = n.v;
        pt.t = std::isnan(minutes) ? 0 : minutes;
        s.points << pt;
        if (std::isnan(minutes)) noTime << QString::number(r + 1);
        if (gap >= 0) gaps << QString::number(gap + 1);
        gap = -1;
    }
    if (!gaps.isEmpty()) s.note(QStringLiteral("The isotherm table has an empty row above row %1 of the sheet; the points below it belong to the isotherm.").arg(gaps.join(", ")));
    if (!noTime.isEmpty()) s.note(QStringLiteral("The report has no elapsed time in row %1 of the sheet; it is set to 0 there.").arg(noTime.join(", ")));
    if (s.points.isEmpty()) return fail(error, "the isotherm table has no points. Expected are P/P₀, pressure and quantity adsorbed with decimal points.");
    // the order of the columns is right only if pressure / relative pressure is the saturation pressure
    const double ref = s.p0Readings.isEmpty() ? s.points.first().p0 : s.p0Readings.first().y();
    for (const Point& p : s.points)
        if (std::abs(p.p0 / ref - 1) > 0.05)
            return fail(error, "the columns of the isotherm table do not fit together: pressure divided by P/P₀ is not the saturation pressure.");
    // the branches: as in the report's plot (its desorption starts with the last adsorption point), else at the highest P/P0
    int top = 0;
    for (int i = 1; i < s.points.size(); ++i)
        if (s.points[i].x > s.points[top].x) top = i;
    const QVector<Block> plots = blocks(sh, "Isotherm Linear Plot");
    if (plots.size() == 1) {
        const int c = plots[0].col, h = plots[0].find("Relative Pressure (P/Po)");
        int na = 0, nd = 0;
        while (h >= 0 && sh.at(h + 1 + na, c).number) ++na;
        while (h >= 0 && sh.at(h + 1 + nd, c + 2).number) ++nd;
        if (na > 0 && na + std::max(0, nd - 1) == s.points.size() && std::abs(s.points[na - 1].x - sh.at(h + na, c).v) < 1e-6) top = na - 1;
    }
    for (int i = 0; i < s.points.size(); ++i) s.points[i].desorption = i > top;

    // ---- the sample and the conditions, above the table: name, value, name, value
    QHash<QString, QString> about;
    sh.each(0, t.row, t.col, t.end - 1, [&](int r, int c, const Cell& x) {
        const QString k = x.text.trimmed();
        if (k.endsWith(':') && !about.contains(k)) about.insert(k, sh.text(r, c + 1));
        return true;
    });
    s.name = about.value("Sample:");
    s.owner = about.value("Operator:");
    if (!about.value("Submitter:").isEmpty()) s.comment = "Submitter: " + about.value("Submitter:");
    for (int r = 0; r < t.row; ++r) {
        if (!sh.text(r, t.col).startsWith(QLatin1String("TriStar"))) continue;
        s.instrument = sh.text(r, t.col);
        sh.each(r, r + 1, t.col + 1, t.end, [&](int, int, const Cell& x) {
            const QString v = x.text.trimmed();
            if (v.startsWith(QLatin1String("Serial #:"))) s.instrument += " S/N " + v.mid(9).trimmed();
            static const QRegularExpression port(QStringLiteral("\\bPort ([1-3])$"));
            if (const auto m = port.match(v); m.hasMatch()) s.port = m.captured(1).toInt();
            return true;
        });
        break;
    }
    if (const QString m = about.value("Sample Mass:"); !m.isEmpty()) {
        s.massBefore = inUnit(m, QStringLiteral("g"));
        if (!(s.massBefore > 0)) return fail(error, QStringLiteral("the sample mass must be stated in g (the file: %1).").arg(m.left(30)));
    }
    s.start = dateOf(about.value("Started:"));
    s.end = dateOf(about.value("Completed:"));
    s.created = s.start;
    AnalysisMethod& m = s.method;
    m.name = "From the report";
    // the gas: nitrogen's constants are known; for another one the report has to state them
    const Block opts = blocks(sh, "Options Report").value(0);
    const QString gas = about.value("Analysis Adsorptive:");
    if (!gas.isEmpty()) m.gas.formula = gas;
    if (const QString n = opts.value("Adsorptive:"); !n.isEmpty()) m.gas.name = n;
    else if (gas != QLatin1String("N2") && !gas.isEmpty()) m.gas.name = gas;
    const double csa = inUnit(opts.value("Molecular cross-sectional area:"), QStringLiteral("nm²")),
                 density = inUnit(opts.value("Density conversion factor:"), QString()),
                 nonideal = inUnit(opts.value("Non-ideality factor:"), QString()),
                 factor = inNm(blocks(sh, "BJH Desorption Pore Distribution Report").value(0).value("Adsorbate Property Factor:")) * 10;
    if (csa > 0) m.gas.csa = csa;
    if (density > 0) m.gas.density = density;
    if (std::isfinite(nonideal)) m.gas.nonideality = nonideal;
    if (factor > 0) m.gas.adsorbateFactor = factor;
    if (!gas.isEmpty() && gas != QLatin1String("N2") && !(csa > 0 && density > 0))
        return fail(error, QStringLiteral("the report does not state the cross-section and the density of %1 (its \"Options Report\").").arg(gas.left(20)));
    if (const QString b = about.value("Analysis Bath Temp.:"); !b.isEmpty()) {
        const double c = inUnit(b, QStringLiteral("°C")), k = inUnit(b, QStringLiteral("K"));
        m.gas.bathK = std::isfinite(c) ? c + 273.15 : k;
        if (!(m.gas.bathK > 0)) return fail(error, QStringLiteral("the bath temperature must be stated in °C or K (the file: %1).").arg(b.left(30)));
    }
    auto freeSpace = [&](const char* k, double* v) {
        const Quantity q = quantity(about.value(QLatin1String(k)));
        if (!q.ok || !q.unit.startsWith(QStringLiteral("cm³"))) return;
        *v = q.v;
        m.freeSpace = q.unit.endsWith("Measured") ? "measured" : "entered";
    };
    freeSpace("Warm Free Space:", &s.warmFs);
    freeSpace("Cold Free Space:", &s.coldFs);
    if (std::isfinite(s.warmFs)) m.warmFs = s.warmFs;
    if (std::isfinite(s.coldFs)) m.coldFs = s.coldFs;
    if (const double e = inUnit(about.value("Equilibration Interval:"), QStringLiteral("s")); e > 0 && e < 1e6) m.equilS = int(e);
    m.table.clear();
    for (const Point& p : s.points) m.table.append({p.x, p.desorption, {}});
    // degas stages
    s.degas.stages.clear();
    s.degas.name = "From the report";
    for (int r = 0; r < t.row; ++r) {
        if (!sh.text(r, t.col).startsWith(QLatin1String("Sample Prep:"))) continue;
        if (sh.text(r, t.col + 1) != QStringLiteral("Soak Temperature (°C)") || sh.text(r, t.col + 2) != QStringLiteral("Ramp Rate (°C/min)") ||
            sh.text(r, t.col + 3) != QLatin1String("Soak Time (min)"))
            return fail(error, "the degas stages must be stated in °C, °C/min and min.");
        auto val = [&](int row, int c) { return sh.at(row, c).number ? sh.at(row, c).v : inUnit(sh.text(row, c), QString()); };
        for (int k = r + 1; k < t.row; ++k) {
            const double temp = val(k, t.col + 1), rate = val(k, t.col + 2), soak = val(k, t.col + 3);
            if (std::isnan(temp) || std::isnan(rate) || std::isnan(soak)) break;
            s.degas.stages.append({temp, rate, soak});
        }
        break;
    }
    readStated(sh, &s);
    if ((!about.value("Started:").isEmpty() && !s.start.isValid()) || (!about.value("Completed:").isEmpty() && !s.end.isValid()))
        s.note(QStringLiteral("The dates in the report (%1) are not in the form month/day/year with AM or PM and were not taken over.")
                   .arg(about.value("Started:").left(40)));
    s.status = s.end.isValid() ? Status::Complete : Status::Imported;
    *out = s;
    return true;
}

bool named(const QString& path, bool ok, QString* error) {
    const QString n = QFileInfo(path).fileName() + ": ";
    if (!ok && error && !error->startsWith(n)) *error = n + *error;
    return ok;
}

const char* const kNoPoints = "no measured points in this file. Expected is an analysed sample with its isotherm (P/P₀ and quantity adsorbed).";

// the fields of a line; a comma separates them only where it cannot be a decimal comma
// (commas: other lines of the file, 0.05,12.3 d, show that it separates)
bool pointAndComma(const QString& l) {
    const QString one = l.section(QRegularExpression(QStringLiteral("[;\t ]+")), 0, 0);
    return !l.contains(';') && !l.contains('\t') && one.contains(',') && one.contains('.');
}
QStringList fields(const QString& l, bool commas) {
    static const QRegularExpression all(QStringLiteral("[,;\t ]+")), noComma(QStringLiteral("[;\t ]+")), loose(QStringLiteral(",[;\t ]|[;\t ],"));
    if (!l.contains(noComma) || l.contains(loose)) return l.split(all);
    if (pointAndComma(l) || (commas && !l.contains(';') && !l.contains('\t'))) return l.split(all);   // "0.05,12.3 d"
    return l.split(noComma);
}

// The text of a file: UTF-16 (with or without a byte order mark: zeros in every other byte), UTF-8 (a BOM is dropped),
// else Latin-1 (° and ³ of an older program)
QString decodeText(const QByteArray& d) {
    const auto u = [&](int i) { return uchar(d[i]); };
    bool le = d.size() >= 2 && u(0) == 0xFF && u(1) == 0xFE, be = d.size() >= 2 && u(0) == 0xFE && u(1) == 0xFF;
    int start = le || be ? 2 : 0;
    if (!le && !be && d.size() >= 4) {
        int zeroEven = 0, zeroOdd = 0;
        const int n = int(std::min<qint64>(d.size(), 1024)) & ~1;
        for (int i = 0; i < n; i += 2) zeroEven += u(i) == 0, zeroOdd += u(i + 1) == 0;
        // text in UTF-16 has the zero high byte in every ASCII character; binary data has zeros on both sides
        if (zeroOdd * 2 >= n / 2 && zeroEven * 8 <= n / 2) le = true;
        else if (zeroEven * 2 >= n / 2 && zeroOdd * 8 <= n / 2) be = true;
    }
    if (le || be) {
        QString t;
        t.reserve(int(d.size() / 2));
        for (int i = start; i + 1 < d.size(); i += 2) t.append(QChar(ushort(le ? u(i) | u(i + 1) << 8 : u(i) << 8 | u(i + 1))));
        return t;
    }
    QString t = QString::fromUtf8(d);
    if (t.contains(QChar(0xFFFD)) && !d.contains("\xEF\xBF\xBD")) return QString::fromLatin1(d);
    if (t.startsWith(QChar(0xFEFF))) t.remove(0, 1);   // a UTF-8 byte-order mark
    return t;
}

// The unit of a quantity adsorbed named in a heading, as cm³/g STP per unit: 1 for cm³/g (or none named), 22.414 for mmol/g;
// 0 for a mass (mg/g, wt %), which needs the gas's molar mass; NaN for a unit not known.
double quantityUnit(const QString& heading, bool named = true) {
    const QString h = heading.toLower();
    static const QRegularExpression mass(QStringLiteral("\\bmg\\s*/\\s*g\\b|\\bmg\\s*g|\\bg\\s*/\\s*g\\b|\\bwt\\b|wt\\s*%|%")),
        micro(QStringLiteral("(\\x{00B5}|\\x{03BC}|\\bu)mol")), milli(QStringLiteral("mmol")),
        perKg(QStringLiteral("mol\\s*(/|\\s|\\x{00B7})\\s*kg|mol\\s*kg")), mol(QStringLiteral("\\bmol\\b")),
        volume(QStringLiteral("cm3|cm\\x{00B3}|cm\\^3|\\bcc\\b|\\bml\\b|ccstp|cm\\s*3"));
    static const QRegularExpression milliPerKg(QStringLiteral("mmol\\s*(/|\\s|\\x{00B7})\\s*kg|mmol\\s*kg")),
        perOther(QStringLiteral("mol\\s*/\\s*(?!g\\b|kg\\b)[a-z]"));   // per something other than g or kg: not known
    if (h.contains(perOther)) return NAN;
    if (h.contains(micro)) return h.contains(perKg) ? 22.414e-6 : 22.414e-3;
    if (h.contains(milliPerKg)) return 22.414e-3;
    if (h.contains(milli) || h.contains(perKg)) return 22.414;
    if (h.contains(mol)) return 22414;
    if (h.contains(volume)) {
        static const QRegularExpression perG(QStringLiteral("/\\s*g\\b|\\bg\\s*(-1|\\x{207B}\\x{00B9})|\\bper\\s+g")), perKgV(QStringLiteral("/\\s*kg\\b")), per(QStringLiteral("/\\s*[a-z]"));
        if (h.contains(perKgV)) return 1e-3;
        if (h.contains(per) && !h.contains(perG) && !h.contains(QStringLiteral("stp"))) return NAN;   // cm³ per something other than g
        return 1;
    }
    if (h.contains(mass)) return 0;
    return named ? NAN : 1;
}
// a pressure unit in mmHg; 0: none named; NaN: other
double pressureUnit(const QString& heading) {
    const QString h = heading.toLower();
    static const QVector<QPair<QRegularExpression, double>> units{
        {QRegularExpression(QStringLiteral("mm\\s*hg|\\btorr\\b")), 1.0}, {QRegularExpression(QStringLiteral("\\bkpa\\b")), 7.500617},
        {QRegularExpression(QStringLiteral("\\bmbar\\b")), 0.7500617}, {QRegularExpression(QStringLiteral("\\bbar\\b")), 750.0617},
        {QRegularExpression(QStringLiteral("\\bpa\\b")), 0.007500617}, {QRegularExpression(QStringLiteral("\\batm\\b")), 760.0},
        {QRegularExpression(QStringLiteral("\\bpsi[a]?\\b")), 51.71493}};
    for (const auto& u : units)
        if (h.contains(u.first)) return u.second;
    static const QRegularExpression unit(QStringLiteral("[(\\[]"));
    return h.contains(unit) ? NAN : 0;
}
const QRegularExpression& relativeName() {
    static const QRegularExpression re(QStringLiteral("p\\s*/\\s*p\\s*(0|o|\\x{2080}|sat)|relative\\s+pressure|\\brel\\.?\\s*press"),
                                       QRegularExpression::CaseInsensitiveOption);
    return re;
}

// The one recogniser of the unit of a quantity adsorbed in a column's name ("Amount mmol g-1", "n (mmol/g)", "(mmol g^-1)",
// "cm3/g STP", "cm³ g⁻¹"): *named says whether a unit is there at all; the factor is cm³/g STP per unit (0 a mass per
// mass, NaN a unit named but not known; 1 when none is named, converted later by the answer to the question, never twice)
double headingAmountUnit(const QString& heading, bool* named) {
    const double f = quantityUnit(heading, true);
    if (!std::isnan(f)) {
        *named = true;
        return f;
    }
    static const QRegularExpression unitIn(QStringLiteral("[(\\[]"));
    *named = heading.contains(unitIn) || QString(heading).remove(relativeName()).contains('/');
    return *named ? NAN : 1;
}

// A quantity adsorbed without a unit: the answer (or cm³/g STP, as before), and what the file leaves open for the window.
bool amountAnswer(Sample* s, const QString& heading, const ReadChoices& c, OpenQuestion* q, QString* error) {
    double top = 0;
    for (const Point& p : s->points) top = std::max(top, p.n);
    const AmountUnit likely = likelyAmountUnit(heading, top);
    if (q) q->amount = true, q->likelyAmount = likely, q->amountHeading = heading.trimmed();
    if (c.amount == AmountUnit::MgPerG)
        return fail(error, QStringLiteral("mg/g needs the molar mass of the gas, and a text file does not name the gas. Give cm³/g STP, mmol/g or mol/kg."));
    const AmountUnit u = c.amount == AmountUnit::Unset ? AmountUnit::Cm3Stp : c.amount;
    const double f = amountFactor(u);
    for (Point& p : s->points) p.n *= f;
    QString note = c.amount == AmountUnit::Unset
                       ? QStringLiteral("The file names no unit for the quantity adsorbed; taken as cm³/g STP.") +
                             (likely != AmountUnit::Cm3Stp ? QStringLiteral(" The values look like %1.").arg(amountUnitName(likely)) : QString())
                       : QStringLiteral("The file names no unit for the quantity adsorbed; read as %1, as chosen%2.")
                             .arg(amountUnitName(u), f != 1 ? QStringLiteral(", converted to cm³/g STP (22.414 cm³ STP per mmol)") : QString());
    s->note(note);
    if (q) q->taken << note;
    return true;
}

// A table whose first line names its columns, separated by tabs, semicolons or commas: P/P₀ and the quantity found by name,
// pressure, saturation pressure, time, branch and "excluded" if there (as LibreSorb's own CSV export and copies of the
// instrument's table). handled false: no such heading, the file is read as before.
bool namedColumns(const QStringList& lines, Sample* s, QString* error, bool* handled, const ReadChoices& choices, OpenQuestion* q) {
    *handled = false;
    static const QRegularExpression quantity(QStringLiteral("quantit|adsorbed|\\bamount|uptake|loading|volume|^\\s*[vnq]\\s*([(\\[]|$)|^\\s*[vnq]_?ads"),
                                             QRegularExpression::CaseInsensitiveOption),
        pressure(QStringLiteral("pressure|^\\s*p\\s*([(\\[]|$)|^\\s*p\\s*/\\s*(mmhg|kpa|torr|pa|bar)"), QRegularExpression::CaseInsensitiveOption),
        saturation(QStringLiteral("saturation|^\\s*p\\s*(0|o|\\x{2080}|sat)\\b|^\\s*p\\s*(0|o|\\x{2080})\\s*[(\\[/]"), QRegularExpression::CaseInsensitiveOption),
        time(QStringLiteral("time"), QRegularExpression::CaseInsensitiveOption), branch(QStringLiteral("branch"), QRegularExpression::CaseInsensitiveOption),
        excluded(QStringLiteral("excluded"), QRegularExpression::CaseInsensitiveOption), unitIn(QStringLiteral("[(\\[]")),
        notQuantity(QStringLiteral("dead|free\\s*space|void|cell|tube|dosed"), QRegularExpression::CaseInsensitiveOption);
    bool twoUnits = false;
    auto cells = [](const QString& l, QChar sep) {
        QStringList c = l.split(sep);
        for (QString& x : c) {
            x = x.trimmed();
            if (x.size() >= 2 && x.startsWith('"') && x.endsWith('"')) x = x.mid(1, x.size() - 2).replace("\"\"", "\"");
        }
        return c;
    };
    auto namesAmountUnit = [](const QString& n) {   // "Amount mmol g-1", "Quantity cm3/g STP", "(cm³/g STP)"
        bool named = false;
        headingAmountUnit(n, &named);
        return named;
    };
    int head = -1, xc = -1, nc = -1, pc = -1, p0c = -1, tc = -1, bc = -1, ec = -1;
    QChar sep;
    QStringList names;
    for (int i = 0; i < lines.size() && head < 0; ++i) {
        const QString l = lines[i].trimmed();
        if (l.isEmpty()) continue;
        // a line of numbers before any heading: not this layout
        const QStringList plain = l.split(QRegularExpression(QStringLiteral("[,;\t ]+")));
        bool a = false, b = false;
        plain[0].toDouble(&a), plain.value(1).toDouble(&b);
        if (a && b) return true;
        sep = l.contains('\t') ? QChar('\t') : l.contains(';') ? QChar(';') : l.contains(',') ? QChar(',') : QChar();
        if (sep.isNull()) continue;
        names = cells(l, sep);
        xc = nc = pc = p0c = tc = bc = ec = -1;
        twoUnits = false;
        for (int k = 0; k < names.size(); ++k) {
            const QString& n = names[k];
            if (n.contains(relativeName())) { if (xc < 0) xc = k; }
            else if (n.contains(excluded)) ec = ec < 0 ? k : ec;
            else if (n.contains(branch)) bc = bc < 0 ? k : bc;
            else if (n.contains(time)) tc = tc < 0 ? k : tc;
            else if (n.contains(saturation)) p0c = p0c < 0 ? k : p0c;
            else if (n.contains(quantity) && !n.contains(notQuantity)) {
                if (nc < 0) nc = k;
                else {
                    bool na = false, nb = false;
                    const double ua = headingAmountUnit(n, &na), ub = headingAmountUnit(names[nc], &nb);
                    if (na != nb || (na && ua != ub && !(std::isnan(ua) && std::isnan(ub)))) twoUnits = true;
                }
            }
            else if (n.contains(pressure)) pc = pc < 0 ? k : pc;
        }
        // two columns without units ("P/P0,Q") are read as before; without P/P₀, a pressure and its saturation pressure
        if (xc >= 0 && nc >= 0 && (names.size() > 2 || namesAmountUnit(names[nc]))) head = i;
        else if (xc < 0 && pc >= 0 && p0c >= 0 && nc >= 0) head = i;
    }
    if (head < 0) return true;
    *handled = true;
    const char* const expected = "Expected is a first line that names the columns (P/P₀ and the quantity adsorbed, with its unit), then one point per line.";
    for (int i = head + 1; i < lines.size(); ++i) {   // a row of units under the names ("", "mmHg", "mmol/g"): part of the names
        if (lines[i].trimmed().isEmpty()) continue;
        const QStringList u = cells(lines[i], sep);
        bool a = false, b = false;
        u.value(xc).toDouble(&a), u.value(nc).toDouble(&b);
        if (!a && !b && std::any_of(lines[i].begin(), lines[i].end(), [](QChar ch) { return ch.isLetter(); }))
            for (int k = 0; k < names.size() && k < u.size(); ++k)
                if (!u[k].isEmpty() && !names[k].contains(unitIn)) names[k] += QStringLiteral(" (") + u[k] + QLatin1Char(')');
        break;
    }
    if (twoUnits) return fail(error, QStringLiteral("two columns of the quantity adsorbed in different units. ") + expected);
    bool unitNamed = false;
    const double nUnit = headingAmountUnit(names[nc], &unitNamed);
    const bool unitMissing = !unitNamed;
    if (nUnit == 0) return fail(error, QStringLiteral("the quantity adsorbed is a mass (\"%1\"). Expected is cm³/g STP or mmol/g.").arg(names[nc]));
    if (std::isnan(nUnit)) return fail(error, QStringLiteral("the unit of the quantity adsorbed (\"%1\") is not known. Expected is cm³/g STP or mmol/g.").arg(names[nc]));
    for (int k : {pc, p0c})
        if (k >= 0 && std::isnan(pressureUnit(names[k])))
            return fail(error, QStringLiteral("the pressure unit in \"%1\" is not known. Expected is mmHg, Torr, Pa, kPa, mbar, bar, atm or psi.").arg(names[k]));
    // columns of pressure without a unit: the unit chosen (--pressure-unit, the window's answer), else, when P/P₀ is the
    // pressure divided by P₀, the unit of the other column (or none: P/P₀ still known, the pressures in mmHg not)
    const bool chosenAbsolute = choices.pressure != PressureKind::Unset && choices.pressure != PressureKind::Relative;
    double pUnit = pc >= 0 ? pressureUnit(names[pc]) : 0, p0Unit = p0c >= 0 ? pressureUnit(names[p0c]) : 0;
    // a pressure and a saturation pressure where only one names its unit: the other has the same unit, whatever
    // unit was chosen (the choice is for columns that name none)
    if (pc >= 0 && p0c >= 0) {
        if (pUnit == 0 && p0Unit > 0) pUnit = p0Unit;
        else if (p0Unit == 0 && pUnit > 0) p0Unit = pUnit;
    }
    if (chosenAbsolute) {
        if (pc >= 0 && pUnit == 0) pUnit = sorb::pressureFactor(choices.pressure);
        if (p0c >= 0 && p0Unit == 0) p0Unit = sorb::pressureFactor(choices.pressure);
    }
    const bool fromP0 = xc < 0;   // P/P₀ = pressure ÷ saturation pressure, row by row
    bool ratioOnly = false;       // neither column names a unit: P/P₀ known, the pressures not
    if (fromP0 && pUnit == 0 && p0Unit == 0) pUnit = p0Unit = 1, ratioOnly = true;
    const QString tName = tc >= 0 ? names[tc].toLower() : QString();
    const double tUnit = tName.contains("(min") || tName.contains("[min") ? 1 : tName.contains("(h)") || tName.contains("[h]") ? 60
                       : tName.contains("(s)") || tName.contains("[s]") ? 1 / 60.0 : NAN;
    static const QRegularExpression hm(QStringLiteral("^(\\d+):([0-5]\\d)(?::([0-5]\\d))?$"));
    // decimal commas: where the cells are not separated by commas, and no number has a decimal point
    bool point = false, comma = false;
    for (int i = head + 1; i < lines.size(); ++i)
        for (const QString& c : cells(lines[i], sep))
            if (CommaColumn::isNumber(c)) point = point || c.contains('.'), comma = comma || c.contains(',');
    const bool commas = sep != ',' && comma && !point;
    auto number = [&](const QString& t, bool* ok) { return commas ? CommaColumn::value(t, ok) : t.trimmed().toDouble(ok); };
    auto letters = [](const QString& t) { return std::any_of(t.begin(), t.end(), [](QChar ch) { return ch.isLetter(); }); };
    bool marked = false, gap = false;
    for (int i = head + 1; i < lines.size(); ++i) {
        const QString l = lines[i].trimmed();
        if (l.isEmpty()) {
            gap = true;
            continue;
        }
        const QStringList c = cells(lines[i], sep);
        bool firstNumber = false;
        l.split(QRegularExpression(QStringLiteral("\\s+"))).value(0).toDouble(&firstNumber);
        if (s->points.isEmpty() && c.size() <= std::max(xc, nc) && (firstNumber || !letters(l))) {   // the points have another separator than the names
            *handled = false;
            return true;
        }
        auto refuse = [&](const QString& why) { return fail(error, QStringLiteral("line %1: %2. ").arg(i + 1).arg(why) + expected); };
        bool okX = false, okN = false;
        double x = NAN;
        if (fromP0) {   // P/P₀ from the pressure and the saturation pressure of the same row
            bool a = false, b = false;
            const double pv = number(c.value(pc), &a) * pUnit, p0v = number(c.value(p0c), &b) * p0Unit;
            okX = a && b;
            if (okX && !(p0v > 0)) return refuse(QStringLiteral("the saturation pressure \"%1\" is not a pressure above 0").arg(c.value(p0c)));
            if (okX) x = pv / p0v;
        } else {
            x = number(c.value(xc), &okX);
        }
        const double n = number(c.value(nc), &okN);
        if (!okX && !okN && letters(l)) {   // a line of units or a remark; after an empty line, the next table of the file
            if (gap && !s->points.isEmpty()) break;   // (the CSV export's pore-size tables)
            continue;
        }
        gap = false;
        if (fromP0 && (!okX || !(x >= 0 && x < 1.2)))
            return refuse(QStringLiteral("the pressure \"%1\" divided by the saturation pressure \"%2\" is not a P/P₀ from 0 to 1").arg(c.value(pc), c.value(p0c)));
        if (!okX || !(x >= 0 && x < 1.2)) return refuse(QStringLiteral("P/P₀ \"%1\" is not a number from 0 to 1").arg(c.value(xc)));
        if (!okN || !std::isfinite(n)) return refuse(QStringLiteral("the quantity adsorbed \"%1\" is not a number").arg(c.value(nc)));
        if (x == 0 && n != 0) return refuse("a quantity adsorbed at P/P₀ 0");
        Point p;
        p.x = x;
        p.n = n * nUnit;
        bool okP = false, okP0 = false;
        const double pv = pc >= 0 && pUnit > 0 ? number(c.value(pc), &okP) * pUnit : NAN;
        const double p0v = p0c >= 0 && p0Unit > 0 ? number(c.value(p0c), &okP0) * p0Unit : NAN;
        okP = okP && pv >= 0 && std::isfinite(pv) && !ratioOnly;
        okP0 = okP0 && p0v > 0 && std::isfinite(p0v) && !ratioOnly;
        if (okP && okP0 && x > 0 && std::abs(pv / x / p0v - 1) > 0.05)
            return refuse("the pressure divided by P/P₀ is not the saturation pressure; the columns do not fit together");
        if (okP && x > 0) p.p = pv, p.p0 = pv / x;
        else if (okP0) p.p0 = p0v, p.p = x * p0v;
        else p.p = x * p.p0;
        if (okP && okP0) p.p0 = p0v;
        if (tc >= 0) {
            bool okT = false;
            const double tv = number(c.value(tc), &okT);
            if (okT && !std::isnan(tUnit)) p.t = tv * tUnit;
            else if (const auto m = hm.match(c.value(tc)); m.hasMatch())
                p.t = m.captured(1).toInt() * 60 + m.captured(2).toInt() + m.captured(3).toInt() / 60.0;
        }
        if (bc >= 0 && !c.value(bc).isEmpty()) {
            p.desorption = c.value(bc).startsWith('d', Qt::CaseInsensitive);
            marked = true;
        } else if (bc < 0 && c.size() > names.size() &&
                   QStringList{"a", "d", "ads", "des"}.contains(c.value(names.size()).toLower())) {   // a letter after the named columns, as the plain layout has it
            p.desorption = c.value(names.size()).startsWith('d', Qt::CaseInsensitive), marked = true;
        } else if (marked && !s->points.isEmpty())
            p.desorption = s->points.last().desorption;   // no letter: the branch of the point before
        const QString ex = c.value(ec).toLower();
        if (ec >= 0 && (ex == "yes" || ex == "x" || ex == "1" || ex == "true")) s->report.excluded << int(s->points.size());
        s->points << p;
    }
    if (s->points.isEmpty()) return fail(error, QStringLiteral("no points under the column names. ") + expected);
    if (commas) s->note("The numbers in the file have a decimal comma (0,5 is 0.5).");
    if (fromP0) {
        const QString note = ratioOnly ? QStringLiteral("P/P₀ is the pressure divided by the saturation pressure of each row; the columns name no pressure unit (pressures in mmHg not known).")
                                       : QStringLiteral("P/P₀ is the pressure divided by the saturation pressure of each row.");
        s->note(note);
        if (q) q->taken << note;
    }
    if (nUnit != 1) s->note(QStringLiteral("The quantity adsorbed in the file is in %1; converted to cm³/g STP (22.414 cm³ STP per mmol).").arg(names[nc]));
    if (unitMissing && !amountAnswer(s, names[nc], choices, q, error)) return false;
    if (!marked) {
        int top = 0;
        for (int i = 1; i < s->points.size(); ++i)
            if (s->points[i].x > s->points[top].x) top = i;
        for (int i = 0; i < s->points.size(); ++i) s->points[i].desorption = i > top;
    }
    return true;
}

// LibreSorb's own CSV export: the sample's name and mass from the summary above the isotherm (report.cpp, reportCsv)
bool ownExportSummary(const QStringList& lines, Sample* s) {
    if (!lines.value(0).trimmed().startsWith(QLatin1String("quantity,value,unit"))) return true;
    for (int i = 1; i < lines.size() && !lines[i].trimmed().isEmpty(); ++i) {
        const QString l = lines[i].trimmed();
        const int comma = l.indexOf(',');
        const QString key = l.left(comma);
        QString rest = l.mid(comma + 1);
        if (key == QLatin1String("sample") && rest.startsWith('"')) {
            const int end = rest.lastIndexOf('"');
            if (end > 0) s->name = rest.mid(1, end - 1).replace(QLatin1String("\"\""), QLatin1String("\""));
            continue;
        }
        bool ok = false;
        const double v = rest.section(',', 0, 0).toDouble(&ok);
        if (!ok || !(v > 0)) continue;
        if (key == QLatin1String("sample mass before degas")) s->massBefore = v;
        else if (key == QLatin1String("degassed sample mass")) s->massDegassed = v;
    }
    return true;
}

bool readText(const QByteArray& data, Sample* s, QString* error, const ReadChoices& choices, OpenQuestion* q) {
    const char* const expected = "Expected are lines of P/P₀, quantity adsorbed (cm³/g STP) and, if wanted, a or d for the branch, with decimal points.";
    *s = Sample();
    s->massBefore = NAN;   // not in the file
    bool des = false, marked = false;
    const QStringList lines = decodeText(data).split(QRegularExpression(QStringLiteral("\r\n|\r|\n")));
    bool named = false;
    const bool namedOk = namedColumns(lines, s, error, &named, choices, q);
    if (named || !namedOk) return namedOk && ownExportSummary(lines, s);
    // without column names: the words of the lines above the points say what the columns are
    QString above;
    for (const QString& l : lines) {
        const QStringList c = fields(l.trimmed(), false);
        bool a = false, b = false;
        c[0].toDouble(&a), c.value(1).toDouble(&b);
        if (a && b) break;
        above += l + "\n";
    }
    double factor = 1;
    QString header;   // the line just above the points that looks like column names (not "# ...", "P0 = ...", "Sample: ...")
    for (const QString& l : above.split('\n'))
        if (const QString t = l.trimmed(); !t.isEmpty()) header = t.startsWith('#') || t.contains('=') || t.contains(':') ? QString() : t;
    if (!header.contains(relativeName()) && pressureUnit(header) > 0)
        return fail(error, QStringLiteral("the first column is a pressure, not P/P₀. ") + expected);
    {   // a unit named above the points that is not known (e.g. "m3/t"): refused, not taken as cm³/g
        QString rest = header;
        rest.remove(relativeName());
        static const QRegularExpression slashUnit(QStringLiteral("[a-z\\x{00B5}\\x{00B3}0-9]+\\s*/\\s*[a-z]+"), QRegularExpression::CaseInsensitiveOption);
        if (rest.contains(slashUnit) && std::isnan(quantityUnit(rest)) && !(pressureUnit(rest) > 0))
            return fail(error, QStringLiteral("the unit named above the points (\"%1\") is not known. ").arg(rest.trimmed().left(40)) + expected);
    }
    // the first column named as a pressure, without a unit: P/P₀ or a pressure? (P in bar is close to P/P₀ for N₂ at 77 K)
    static const QRegularExpression pressureWord(QStringLiteral("^\\s*\"?\\s*(p\\b|press)"), QRegularExpression::CaseInsensitiveOption);
    const bool pressureOpen = !header.isEmpty() && !header.contains(relativeName()) && header.contains(pressureWord);
    // a pressure unit chosen for a file without a saturation pressure (with or without column names): P/P₀ not known, refused
    // (a first column named P/P₀ says so itself: a unit chosen for other files opened with it does not apply)
    if (choices.pressure != PressureKind::Unset && choices.pressure != PressureKind::Relative && !header.contains(relativeName()))
        return fail(error, QStringLiteral("the first column is a pressure in %1, and the file has no saturation pressure, so P/P₀ is not known. "
                                          "Name the columns in a first line (pressure (%1), P0 (%1), quantity (cm3/g STP)), or give P/P0.")
                               .arg(pressureKindName(choices.pressure)));
    static const QRegularExpression amountUnit(QStringLiteral("(\\x{00B5}|\\x{03BC}|\\bu|m|\\b)mol\\s*(/|g|kg|\\x{00B7})|mg\\s*/\\s*g|\\bg\\s*/\\s*g\\b|wt\\s*%"), QRegularExpression::CaseInsensitiveOption);
    if (above.contains(amountUnit)) {
        static const QRegularExpression volume(QStringLiteral("cm3|cm\\x{00B3}|\\bcc\\b|\\bml\\b"), QRegularExpression::CaseInsensitiveOption);
        if (above.contains(volume)) return fail(error, QStringLiteral("the lines above the points name two units of the quantity adsorbed. ") + expected);
        factor = quantityUnit(above);
        if (!(factor > 0)) return fail(error, QStringLiteral("the quantity adsorbed is not in cm³/g STP or mmol/g. ") + expected);
    }
    static const QRegularExpression volumeUnit(QStringLiteral("cm3|cm\\x{00B3}|cm\\^3|\\bcc\\b|\\bml\\b|ccstp|cm\\s*3"), QRegularExpression::CaseInsensitiveOption);
    const bool unitMissing = !above.contains(amountUnit) && !above.contains(volumeUnit);
    const bool separates = std::any_of(lines.begin(), lines.end(), [](const QString& l) {
        const QStringList c = fields(l.trimmed(), false);
        bool a = false, b = false;
        c[0].toDouble(&a), c.value(1).toDouble(&b);
        return a && b && pointAndComma(l.trimmed());
    });
    // decimal commas: only if no number has a decimal point
    CommaColumn commas;
    for (const QString& l : lines) {
        const QStringList c = fields(l.trimmed(), separates);
        if (c.size() >= 2 && likeNumber(c[0]) && likeNumber(c[1])) commas.add(c[0]), commas.add(c[1]);
    }
    auto number = [&](const QString& t, bool* ok) { return commas.ok() ? CommaColumn::value(t, ok) : t.toDouble(ok); };
    auto letters = [](const QString& t) { return std::any_of(t.begin(), t.end(), [](QChar ch) { return ch.isLetter(); }); };
    {   // P/P0, pressure, quantity without names: the second column is P/P0 times one saturation pressure
        double lo = INFINITY, hi = 0;
        int rows = 0;
        for (const QString& l : lines) {
            const QStringList c = fields(l.trimmed(), separates);
            bool a = false, b = false, k = false;
            const double x = c.size() >= 3 ? number(c[0], &a) : 0, y = number(c.value(1), &b);
            number(c.value(2), &k);
            if (!(a && b && k && x > 0)) continue;
            lo = std::min(lo, y / x), hi = std::max(hi, y / x), ++rows;
        }
        if (rows >= 3 && ((lo > 1.2 && hi < lo * 1.03) || (lo > 0 && hi < lo * 1.01)))   // (also a pressure in bar or atm: the ratio near 1)
            return fail(error, QStringLiteral("the second column is P/P₀ × %1, a pressure, not the quantity adsorbed. Name the columns in a first line "
                                              "(P/P0, pressure (mmHg), quantity (cm3/g STP)), separated by tabs, semicolons or commas.").arg(lo, 0, 'f', 1));
    }
    int line = 0;
    for (const QString& l : lines) {
        ++line;
        const QString t = l.trimmed();
        const QStringList c = fields(t, separates);
        auto refuse = [&] { return fail(error, QStringLiteral("line %1 is not P/P₀ and a quantity. ").arg(line) + expected); };
        bool ok1 = false, ok2 = false;
        const double x = number(c[0], &ok1), n = number(c.value(1), &ok2);
        const bool begun = !s->points.isEmpty();
        if (!ok1 || !ok2) {
            // "1,120 d": one number and the branch, or two numbers?
            static const QRegularExpression branch(QStringLiteral("^(a|d|ads.*|des.*)$"), QRegularExpression::CaseInsensitiveOption);
            if (c[0].contains(',') && CommaColumn::isNumber(c[0]) && branch.match(c.value(1)).hasMatch()) return refuse();
            // a heading or a remark is passed over, a point that cannot be read is not
            const bool title = !begun && (c.size() < 2 || (letters(c[1]) && !t.contains(',') && !t.contains(';') && !t.contains('\t')));
            if ((ok1 && !title) || (ok2 && !letters(c[0])) || (likeNumber(c[0]) && likeNumber(c.value(1)) && !letters(c[0]) && !letters(c[1]) && t.contains(',')))
                return refuse();
            continue;
        }
        // a decimal comma makes 0,05 two numbers, 0 and 5; percent or a pressure is no P/P0 either
        bool third = false;
        number(c.value(2), &third);
        if (!(x >= 0 && x < 1.2) || !std::isfinite(n) || (x == 0 && n != 0) || (third && t.contains(',') && !t.contains('.') && !commas.ok()))
            return refuse();
        if (c.size() > 2 && (c[2].startsWith("d", Qt::CaseInsensitive) || c[2].startsWith("a", Qt::CaseInsensitive))) {   // not another quantity
            des = c[2].startsWith("d", Qt::CaseInsensitive);
            marked = true;
        }
        Point p;
        p.x = x;
        p.n = n * factor;
        p.p = x * 760.0;
        p.desorption = des;
        s->points << p;
    }
    if (s->points.isEmpty()) return fail(error, QStringLiteral("no isotherm found. ") + expected);
    if (std::all_of(s->points.begin(), s->points.end(), [](const Point& p) { return p.x == 0 || p.x == 1; }))
        return fail(error, QStringLiteral("every P/P₀ in the file is 0 or 1. ") + expected);   // "1,12": one number with a decimal comma
    if (commas.ok()) s->note("The numbers in the file have a decimal comma (0,5 is 0.5).");
    if (factor != 1) s->note(QStringLiteral("The quantity adsorbed in the file is in mol; converted to cm³/g STP (22.414 cm³ STP per mmol)."));
    if (unitMissing) {
        const QStringList h = fields(header, false);
        if (!amountAnswer(s, h.size() >= 2 ? h[1] : QString(), choices, q, error)) return false;
    }
    if (pressureOpen) {
        if (q) q->pressure = true, q->likelyPressure = PressureKind::Relative;
        if (choices.pressure == PressureKind::Unset) {
            const QString note = QStringLiteral("The first column (\"%1\") names no unit; taken as P/P₀.").arg(fields(header, false).value(0).left(30));
            s->note(note);
            if (q) q->taken << note;
        }
    }
    if (!marked) {   // unmarked: desorption is everything after the highest P/P0
        int top = 0;
        for (int i = 1; i < s->points.size(); ++i)
            if (s->points[i].x > s->points[top].x) top = i;
        for (int i = 0; i < s->points.size(); ++i) s->points[i].desorption = i > top;
    }
    return true;
}

bool load(const QString& path, QByteArray* data, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(error, "can't read " + path);
    *data = f.readAll();
    return true;
}
}  // namespace

namespace tristarreport {

bool isExcel(const QByteArray& d) {
    return d.startsWith("PK\x03\x04") || d.startsWith("\xD0\xCF\x11\xE0") ||
           (d.size() >= 4 && d[0] == '\x09' && (d[1] == 0 || d[1] == 2 || d[1] == 4 || d[1] == 8) && d[2] >= 4 && d[2] <= 16 && d[3] == 0);
}

bool parse(const QByteArray& d, Sample* s, QString* error) {
    Sheet sh;
    if (d.startsWith("PK")) {
        if (!readXlsx(d, &sh, error)) return false;
    } else if (isExcel(d) && d[0] == '\x09' && d[1] == 0) {
        if (!readBiff2(d, &sh, error)) return false;
    } else if (isExcel(d)) {
        return fail(error, "this kind of Excel file (Excel 3 to 2003) is not read. Save it as .xlsx.");
    } else {
        return fail(error, QStringLiteral("not an Excel file. ") + kExpected);
    }
    return fromSheet(sh, s, error);
}

bool read(const QString& path, Sample* s, QString* error) {
    QByteArray d;
    if (!load(path, &d, error)) return false;
    if (!parse(d, s, error)) return named(path, false, error);
    s->source = QFileInfo(path).fileName();
    if (s->name.isEmpty()) s->name = QFileInfo(path).completeBaseName();
    return true;
}

}  // namespace tristarreport

bool readInstrumentFile(const QString& path, Sample* s, QString* error, bool needPoints) {
    QByteArray start;
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return fail(error, "can't read " + path);
        start = f.read(16);
    }
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (tristarreport::isExcel(start) || suffix == "xls" || suffix == "xlsx") return tristarreport::read(path, s, error);
    if (!smp::read(path, s, error)) return false;
    return !needPoints || s->hasData() || named(path, fail(error, kNoPoints), error);
}

// a text or AIF file: an imported sample, not measured here
static void markImported(const QString& path, Sample* s) {
    s->status = Status::Imported;
    s->source = QFileInfo(path).fileName();
    if (s->degas.name == DegasMethod().name) s->degas.stages.clear(), s->degas.name = QStringLiteral("Not in the file");   // not the default's 120 °C
    if (s->method.name == AnalysisMethod().name) {
        s->method.name = QStringLiteral("From the file");
        s->method.table.clear();
        for (const Point& p : s->points) s->method.table.append({p.x, p.desorption, {}});
    }
    if (!s->created.isValid()) s->created = QDateTime::currentDateTime();
}

bool readIsotherm(const QString& path, Sample* s, QString* error) { return readIsotherm(path, s, error, ReadChoices(), nullptr); }

bool readIsotherm(const QString& path, Sample* s, QString* error, const ReadChoices& choices, OpenQuestion* q) {
    if (q) *q = OpenQuestion(), q->files = QStringList{QFileInfo(path).fileName()};
    QByteArray d;
    if (!load(path, &d, error)) return false;
    if (fileKind(path) == FileKind::Aif) {
        if (!aif::parse(d, s, error, choices, q)) return named(path, false, error);
        if (s->name.isEmpty()) s->name = QFileInfo(path).completeBaseName();
        markImported(path, s);
        return true;
    }
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "smp" || suffix == "xls" || suffix == "xlsx" || d.startsWith("^vMIC") || tristarreport::isExcel(d))
        return readInstrumentFile(path, s, error);
    if (suffix == "json" || d.trimmed().startsWith('{')) {
        if (!Sample::load(path, s, error)) return named(path, false, error);
        return s->hasData() || named(path, fail(error, kNoPoints), error);
    }
    if (!readText(d, s, error, choices, q)) return named(path, false, error);
    if (s->name.isEmpty()) s->name = QFileInfo(path).completeBaseName();
    markImported(path, s);
    return true;
}

}  // namespace sorb

namespace sorb::textunits {
QString decode(const QByteArray& d) { return decodeText(d); }
double quantity(const QString& unit) { return quantityUnit(unit, true); }
double pressure(const QString& unit) { return pressureUnit(unit); }
}  // namespace sorb::textunits
