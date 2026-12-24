// The Excel reports of the TriStar software, on synthetic files built here (invented values): BIFF2 and .xlsx, damaged
// ones, other units and languages; and that no reader calls a file without an isotherm "ok".
#include "core/inflate.h"
#include "core/report.h"
#include "core/tristarreport.h"

#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>
#include <cstring>

using namespace sorb;

namespace {
using Row = QMap<int, QVariant>;   // column -> number or text
using Grid = QMap<int, Row>;

void le(QByteArray* b, quint64 v, int n) {
    for (int i = 0; i < n; ++i) b->append(char(v >> (8 * i)));
}
QByteArray biff2(const Grid& g) {
    QByteArray b;
    auto rec = [&](int type, const QByteArray& d) {
        le(&b, type, 2);
        le(&b, d.size(), 2);
        b += d;
    };
    rec(9, QByteArray("\x00\x00\x10\x00", 4));
    for (auto r = g.begin(); r != g.end(); ++r)
        for (auto c = r->begin(); c != r->end(); ++c) {
            QByteArray d;
            le(&d, r.key(), 2);
            le(&d, c.key(), 2);
            le(&d, 0, 3);
            if (c->userType() == QMetaType::Double) {
                const double v = c->toDouble();
                quint64 u;
                std::memcpy(&u, &v, 8);
                le(&d, u, 8);
                rec(3, d);
            } else {
                const QByteArray t = c->toString().toLatin1();
                d.append(char(t.size()));
                rec(4, d + t);
            }
        }
    rec(10, {});
    return b;
}
QByteArray zip(const QVector<QPair<QByteArray, QByteArray>>& files) {   // stored entries
    QByteArray b, dir;
    for (const auto& f : files) {
        QByteArray h;
        le(&h, 0, 2);   // flags
        le(&h, 0, 2);   // stored
        le(&h, 0, 4);
        le(&h, crc32(f.second), 4);
        le(&h, f.second.size(), 4);
        le(&h, f.second.size(), 4);
        le(&h, f.first.size(), 2);
        le(&h, 0, 2);
        const int at = int(b.size());
        b += QByteArray("PK\x03\x04\x14\x00", 6) + h + f.first + f.second;
        dir += QByteArray("PK\x01\x02\x14\x00\x14\x00", 8) + h + QByteArray(10, 0);
        le(&dir, at, 4);
        dir += f.first;
    }
    const int at = int(b.size());
    b += dir + QByteArray("PK\x05\x06\x00\x00\x00\x00", 8);
    le(&b, files.size(), 2);
    le(&b, files.size(), 2);
    le(&b, dir.size(), 4);
    le(&b, at, 4);
    le(&b, 0, 2);
    return b;
}
QByteArray xlsx(const Grid& g) {
    QByteArray sheet = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><worksheet><sheetData>", strings = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><sst>";
    int n = 0;
    for (auto r = g.begin(); r != g.end(); ++r) {
        sheet += "<row r=\"" + QByteArray::number(r.key() + 1) + "\">";
        for (auto c = r->begin(); c != r->end(); ++c) {
            QByteArray ref;
            for (int k = c.key() + 1; k > 0; k = (k - 1) / 26) ref.prepend(char('A' + (k - 1) % 26));
            ref += QByteArray::number(r.key() + 1);
            if (c->userType() == QMetaType::Double) {
                sheet += "<c r=\"" + ref + "\"><v>" + QByteArray::number(c->toDouble(), 'g', 17) + "</v></c>";
            } else {
                sheet += "<c r=\"" + ref + "\" t=\"s\"><v>" + QByteArray::number(n++) + "</v></c>";
                strings += "<si><t>" + c->toString().toHtmlEscaped().toUtf8() + "</t></si>";
            }
        }
        sheet += "</row>";
    }
    return zip({{"xl/workbook.xml", "<workbook/>"}, {"xl/sharedStrings.xml", strings + "</sst>"},
                {"xl/worksheets/sheet1.xml", sheet + "</sheetData></worksheet>"}});
}

// an invented report: a BET isotherm with C = 80 and Qm = 5 cm³/g STP up to P/P0 0.35, rising above; P0 = 750 mmHg
constexpr double kC = 80, kQm = 5, kP0 = 750;
double quantityAt(double x) { return kQm * kC * x / ((1 - x) * (1 + (kC - 1) * x)); }
const double kArea = kQm * 0.162 * 6.023e23 / (22414 * 1e18);

Grid report(const QString& pUnit = "mmHg", double perMmHg = 1) {
    Grid g;
    auto put = [&](int r, int c, const QVariant& v) { g[r][c] = v; };
    const QString nHead = QStringLiteral("Quantity Adsorbed (cm³/g STP)"), xHead = "Relative Pressure (P/Po)";
    const QVector<int> starts{0, 6, 11, 16, 21, 26};
    for (int c : starts) {
        put(0, c, "Full Report Set");
        put(1, c, "TriStar 3000 V0.00 A");
        put(1, c + 1, "Unit 1  Port 2");
        put(1, c + 2, "Serial #: 000");
        const char* const about[][4] = {{"Sample:", "Synthetic", "", ""}, {"Operator:", "Nobody", "", ""},
                                        {"Started:", "12/31/2020 11:58:22PM", "Analysis Adsorptive:", "N2"},
                                        {"Completed:", "1/1/2021 12:30:57AM", "Analysis Bath Temp.:", "-195.850 °C"},
                                        {"Report Time:", "1/2/2021 11:02:05AM", "Sample Mass:", "0.2500 g"},
                                        {"Warm Free Space:", "8.0000 cm³ Measured", "Cold Free Space:", "24.0000 cm³ Measured"},
                                        {"Equilibration Interval:", "10 s", "Low Pressure Dose:", "None"}};
        for (int r = 0; r < 7; ++r)
            for (int k = 0; k < 4; ++k)
                if (*about[r][k]) put(4 + r, c + k, QString::fromUtf8(about[r][k]));
        put(12, c, "Sample Prep:  Stage");
        put(12, c + 1, QStringLiteral("Soak Temperature (°C)"));
        put(12, c + 2, QStringLiteral("Ramp Rate (°C/min)"));
        put(12, c + 3, "Soak Time (min)");
        put(13, c, "1"), put(13, c + 1, "90"), put(13, c + 2, "10"), put(13, c + 3, "   60");
        put(14, c, "2"), put(14, c + 1, "150"), put(14, c + 2, "5"), put(14, c + 3, "  120");
        for (int r = 0; r < 40; ++r) put(r, c == 0 ? 5 : c + 4, "|");
    }
    QVector<double> x{0.05, 0.10, 0.15, 0.20, 0.25, 0.30, 0.50, 0.70, 0.90, 0.99, 0.80, 0.60, 0.40, 0.20};
    put(16, 0, "Isotherm Tabular Report");
    for (int c = 0; c < 5; ++c) put(18, c, "");   // the headings are empty
    put(19, 3, "00:30");
    put(19, 4, kP0 * perMmHg);
    for (int i = 0; i < x.size(); ++i) {
        put(20 + i, 0, x[i]);
        put(20 + i, 1, x[i] * kP0 * perMmHg);
        put(20 + i, 2, quantityAt(x[i]) + (i > 9 ? 0.5 : 0));
        put(20 + i, 3, QStringLiteral("0%1:%2").arg((31 + i) / 60).arg((31 + i) % 60, 2, 10, QLatin1Char('0')));
    }
    put(16, 6, "Isotherm Linear Plot");
    for (int c : {6, 8}) put(18, c, xHead), put(18, c + 1, nHead);
    for (int i = 0; i < 10; ++i) put(19 + i, 6, x[i]), put(19 + i, 7, quantityAt(x[i]));
    for (int i = 9; i < x.size(); ++i) put(10 + i, 8, x[i]), put(10 + i, 9, quantityAt(x[i]));
    put(16, 11, "BET Surface Area Report");
    put(18, 11, "BET Surface Area:"), put(18, 12, QStringLiteral("%1 ± 0.0100 m²/g").arg(kArea, 0, 'f', 4));
    put(19, 11, "C:"), put(19, 12, "80.000000");
    put(20, 11, "Qm:"), put(20, 12, QStringLiteral("5.0000 cm³/g STP"));
    put(22, 11, xHead), put(22, 12, nHead);
    for (int i = 0; i < 5; ++i) put(23 + i, 11, x[i]), put(23 + i, 12, quantityAt(x[i]));
    put(16, 16, "Langmuir Surface Area Report");
    put(22, 16, QString("Pressure (%1)").arg(pUnit)), put(22, 17, nHead);
    put(16, 21, "Summary Report");
    put(18, 21, "BJH Desorption cumulative volume of pores "), put(18, 22, " ");
    put(19, 21, "between 2.0000 nm and 200.0000 nm diameter:"), put(19, 22, QStringLiteral("0.500000 cm³/g"));
    put(16, 26, "Options Report");
    put(18, 26, "Adsorptive:"), put(18, 27, "Nitrogen");
    put(19, 26, "Molecular cross-sectional area:"), put(19, 27, QStringLiteral("0.162 nm²"));
    put(20, 26, "Maximum manifold pressure:"), put(20, 27, QString("%1 %2").arg(1050 * perMmHg, 0, 'f', 2).arg(pUnit));
    return g;
}
}  // namespace

class TestTristarReport : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    QString file(const QString& name, const QByteArray& d) {
        QFile f(m_dir.filePath(name));
        if (!f.open(QIODevice::WriteOnly)) return {};
        f.write(d);
        return f.fileName();
    }
    QJsonObject cli(const QStringList& a, int* code) {
        QProcess p;
        p.start(CLI_PATH, a);
        p.waitForFinished(60000);
        *code = p.exitCode();
        return QJsonDocument::fromJson(p.readAllStandardOutput()).object();
    }
private slots:
    void readsBothForms_data() {
        QTest::addColumn<QByteArray>("data");
        QTest::newRow("BIFF2") << biff2(report());
        QTest::newRow("xlsx") << xlsx(report());
        const double k = 101.325 / 760;
        QTest::newRow("kPa") << biff2(report("kPa", k));
    }
    void readsBothForms() {
        QFETCH(QByteArray, data);
        Sample s;
        QString e;
        QVERIFY2(tristarreport::parse(data, &s, &e), qPrintable(e));
        QCOMPARE(s.name, QString("Synthetic"));
        QCOMPARE(s.instrument, QString("TriStar 3000 V0.00 A S/N 000"));
        QCOMPARE(s.port, 2);
        QCOMPARE(s.mass(), 0.25);
        QCOMPARE(s.warmFs, 8.0);
        QCOMPARE(s.coldFs, 24.0);
        QCOMPARE(s.method.equilS, 10);
        QCOMPARE(s.method.gas.name, QString("Nitrogen"));
        QVERIFY(std::abs(s.method.gas.bathK - 77.3) < 1e-9);
        QCOMPARE(s.start, QDateTime(QDate(2020, 12, 31), QTime(23, 58, 22)));
        QCOMPARE(s.end, QDateTime(QDate(2021, 1, 1), QTime(0, 30, 57)));
        QVERIFY(s.status == Status::Complete);
        QCOMPARE(int(s.degas.stages.size()), 2);
        QCOMPARE(s.degas.stages[1].temp, 150.0);
        QCOMPARE(s.degas.stages[1].rate, 5.0);
        QCOMPARE(s.degas.stages[1].soak, 120.0);
        QCOMPARE(int(s.points.size()), 14);
        QCOMPARE(s.points[9].desorption, false);
        QCOMPARE(s.points[10].desorption, true);
        QVERIFY(std::abs(s.points[0].p - 37.5) < 1e-6);
        QVERIFY(std::abs(s.points[0].p0 - 750) < 1e-6);
        QCOMPARE(s.points[0].t, 31.0);
        QCOMPARE(int(s.p0Readings.size()), 1);
        QVERIFY(std::abs(s.p0Readings[0].y() - 750) < 1e-6);
        // the stated results beside ours, over the same points
        const Report r = computeReport(s);
        QCOMPARE(r.bet.fit.n, 5);
        QVERIFY(std::abs(r.bet.area - kArea) < 1e-3);
        const QVector<Stated> v = compareStated(s, r);
        QVERIFY(v.size() >= 4);
        QCOMPARE(v[0].key, QString("bet.area_m2_g"));
        QVERIFY(v[0].same && std::abs(v[0].difference()) < 0.01);
        bool said = false;
        for (const Report::Advice& a : r.assessment) said = said || a.text.contains("as here");
        QVERIFY(said);
        // another range: said, not called a disagreement
        Sample other = Sample::fromJson(s.toJson());
        QCOMPARE(other.stated, s.stated);
        other.report.betHi = 0.16;
        const Report o = computeReport(other);
        QVERIFY(!compareStated(other, o)[0].same);
        for (const Report::Advice& a : o.assessment) QVERIFY(!a.text.contains("other values with the same settings"));
        QVERIFY(reportCsv(s, r).contains("BET area in the instrument's report,"));
    }
    void differentResultIsSaid() {
        Grid g = report();
        g[18][12] = QStringLiteral("30.0000 ± 0.0100 m²/g");
        Sample s;
        QString e;
        QVERIFY2(tristarreport::parse(biff2(g), &s, &e), qPrintable(e));
        bool warned = false;
        for (const Report::Advice& a : computeReport(s).assessment) warned = warned || (a.warn && a.text.contains("BET area (report 30, here"));
        QVERIFY(warned);
    }
    void refuses_data() {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<QString>("says");
        const QByteArray b = biff2(report()), x = xlsx(report());
        QTest::newRow("BIFF2 cut short") << b.left(b.size() / 2) << "cut short";
        QTest::newRow("BIFF2 without its end") << b.left(b.size() - 4) << "cut short";
        QTest::newRow("xlsx cut short") << x.left(x.size() / 2) << "damaged";
        QByteArray bad = x;
        bad[int(bad.indexOf("<sheetData>")) + 20] = '#';
        QTest::newRow("xlsx with a wrong byte") << bad << "damaged";
        QTest::newRow("other zip") << zip({{"readme.txt", "hello"}}) << "not an Excel workbook";
        QTest::newRow("empty workbook") << xlsx({}) << "no isotherm found";
        QTest::newRow("Excel 97") << QByteArray("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8) + QByteArray(512, 0) << "Save it as .xlsx";
        QTest::newRow("other table") << biff2({{0, {{0, "Name"}, {1, "Value"}}}, {1, {{0, "a"}, {1, 1.5}}}}) << "no isotherm found";
        auto with = [&](const char* name, const char* says, const std::function<void(Grid&)>& change) {
            Grid g = report();
            change(g);
            QTest::newRow(name) << biff2(g) << says;
        };
        with("another language", "no isotherm found", [](Grid& g) { g[16][0] = "Isothermentabelle"; });
        with("mmol/g", "cm³/g STP", [](Grid& g) {
            for (Row& r : g)
                for (QVariant& v : r)
                    if (v.toString().startsWith("Quantity Adsorbed")) v = "Quantity Adsorbed (mmol/g)";
        });
        QTest::newRow("bar") << biff2(report("bar", 1 / 750.062)) << "mmHg or in kPa";
        with("two pressure units", "mmHg or in kPa", [](Grid& g) { g[20][27] = "140.00 kPa"; });
        with("columns exchanged", "do not fit together", [](Grid& g) { for (int r = 20; r < 34; ++r) std::swap(g[r][1], g[r][2]); });
        with("a value missing", "row 25", [](Grid& g) { g[24].remove(2); });
        with("decimal commas", "text where numbers", [](Grid& g) { for (int c : {0, 1, 2}) g[22][c] = "0,15"; });
        with("no numbers", "no numbers", [](Grid& g) { for (int r = 19; r < 34; ++r) for (int c = 0; c < 5; ++c) g[r].remove(c); });
        with("mass in mg", "stated in g", [](Grid& g) { g[8][3] = "250.0 mg"; });
        with("bath in °F", "°C or K", [](Grid& g) { g[7][3] = QStringLiteral("-320.5 °F"); });
        with("unknown gas", "cross-section", [](Grid& g) { g[6][3] = "Xx"; });
        with("two tables", "more than one", [](Grid& g) { g[16][16] = "Isotherm Tabular Report"; });
    }
    void refuses() {
        QFETCH(QByteArray, data);
        QFETCH(QString, says);
        Sample s;
        QString e;
        QVERIFY(!tristarreport::parse(data, &s, &e));
        QVERIFY2(e.contains(says), qPrintable(e));
    }
    void everyCutIsRefused() {   // no length of a damaged file is read, or read outside the data
        const QByteArray b = biff2(report()), x = xlsx(report());
        for (const QByteArray& d : {b, x})
            for (int n = 0; n < d.size(); n += 97) {
                Sample s;
                QString e;
                QVERIFY(!tristarreport::parse(d.left(n), &s, &e) && !e.isEmpty());
            }
    }
    void datesOfAnotherOrderAreLeftOut() {
        Grid g = report();
        g[6][1] = "31.12.2020 23:58:22";
        Sample s;
        QString e;
        QVERIFY2(tristarreport::parse(biff2(g), &s, &e), qPrintable(e));
        QVERIFY(!s.start.isValid() && !s.log.isEmpty());
    }
    void neverOkWithoutPoints_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<bool>("ok");
        QTest::newRow("report") << "a.XLS" << biff2(report()) << true;
        QTest::newRow("report, xlsx") << "a.xlsx" << xlsx(report()) << true;
        QTest::newRow("report, other name") << "a.txt" << biff2(report()) << true;
        QTest::newRow("text") << "a.csv" << QByteArray("P/P0,Q\n0.05,1\n0.1,1.2\n0.2,1.4\n0.3,1.6\n") << true;
        QTest::newRow("empty") << "b.csv" << QByteArray() << false;
        QTest::newRow("prose") << "c.txt" << QByteArray("hello\nworld and more\n") << false;
        QTest::newRow("decimal commas") << "d.csv" << QByteArray("0,05;1,1\n0,10;1,2\n") << false;
        QTest::newRow("not numbers") << "e.csv" << QByteArray("0.05,nan\n0.1,inf\n") << false;
        QTest::newRow("only desorption") << "f.csv" << QByteArray("0.3,2,d\n0.2,1.5,d\n") << false;
        QTest::newRow("binary") << "g.dat" << QByteArray(2000, '\x01') << false;
        QTest::newRow("text called xls") << "h.xls" << QByteArray("0.05 1\n") << false;
        QTest::newRow("other json") << "i.json" << QByteArray("{\"a\":1}") << false;
        Sample s;
        s.name = "planned";
        QTest::newRow("sample not measured") << "j.json" << QJsonDocument(s.toJson()).toJson() << false;
        QTest::newRow("smp, damaged") << "k.smp" << QByteArray("^vMIC##&&FS") + QByteArray(100, 0) << false;
    }
    void neverOkWithoutPoints() {
        QFETCH(QString, name);
        QFETCH(QByteArray, data);
        QFETCH(bool, ok);
        int code = -1;
        const QJsonObject o = cli({"calc", file(name, data)}, &code);
        QCOMPARE(o["ok"].toBool(), ok);
        QCOMPARE(code, ok ? 0 : 1);
        if (ok) QVERIFY(o["points"].toInt() > 0);
        else QVERIFY(!o["error"].toString().isEmpty());
    }
};

QTEST_MAIN(TestTristarReport)
#include "test_tristarreport.moc"
