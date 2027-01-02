// Reading and writing files, on synthetic data only: text isotherms in other encodings, line ends and layouts (column
// names, units), LibreSorb's own CSV export read back, and the sample file (.json) saved and opened again.
#include "core/report.h"
#include "core/tristarreport.h"
#include "core/usage.h"

#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

using namespace sorb;

namespace {
// a BET-like isotherm with C = 80, Qm = 5 cm³/g STP up to 0.35, then desorption (invented values)
const double kX[] = {0.05, 0.10, 0.20, 0.30, 0.50, 0.70, 0.90, 0.99, 0.80, 0.60, 0.40};
constexpr int kN = 11, kTop = 7;
double quantityAt(int i) {
    const double x = kX[i];
    return 5 * 80 * x / ((1 - x) * (1 + 79 * x)) + (i > kTop ? 0.5 : 0);
}
QByteArray utf16(const QString& s, bool bigEndian, bool bom) {
    QByteArray b;
    auto put = [&](ushort u) {
        if (bigEndian) b.append(char(u >> 8)).append(char(u & 0xFF));
        else b.append(char(u & 0xFF)).append(char(u >> 8));
    };
    if (bom) put(0xFEFF);
    for (const QChar c : s) put(c.unicode());
    return b;
}
// the plain table: header, then x<sep>n per line
QString table(const QString& head, const QString& sep, const QString& eol, int decimals = 4) {
    QString t = head.isEmpty() ? QString() : head + eol;
    for (int i = 0; i < kN; ++i) t += QString::number(kX[i], 'f', 2) + sep + QString::number(quantityAt(i), 'f', decimals) + eol;
    return t;
}
}  // namespace

class TestFiles : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    QString file(const QString& name, const QByteArray& d) {
        QFile f(m_dir.filePath(name));
        if (!f.open(QIODevice::WriteOnly)) return {};
        f.write(d);
        return f.fileName();
    }
    static void isTheIsotherm(const Sample& s, double factor = 1) {
        QCOMPARE(int(s.points.size()), kN);
        for (int i = 0; i < kN; ++i) {
            QCOMPARE(s.points[i].x, kX[i]);
            QVERIFY2(std::abs(s.points[i].n - quantityAt(i) * factor) < 1e-3 * factor, qPrintable(QString::number(s.points[i].n)));
            QCOMPARE(s.points[i].desorption, i > kTop);
        }
    }
private slots:
    // ---------------------------------------------------------------- encodings and line ends
    void textEncodings_data() {
        QTest::addColumn<QByteArray>("data");
        const QString t = table(QStringLiteral("P/P₀\tQuantity adsorbed (cm³/g STP)"), "\t", "\r\n");
        QTest::newRow("UTF-8") << t.toUtf8();
        QTest::newRow("UTF-8, BOM") << QByteArray("\xEF\xBB\xBF") + t.toUtf8();
        QTest::newRow("UTF-16 LE, BOM") << utf16(t, false, true);
        QTest::newRow("UTF-16 BE, BOM") << utf16(t, true, true);
        QTest::newRow("UTF-16 LE") << utf16(t, false, false);
        QTest::newRow("UTF-16 BE") << utf16(t, true, false);
        QTest::newRow("Latin-1") << table(QStringLiteral("P/P0\tQuantity adsorbed (cm³/g STP)"), "\t", "\n").toLatin1();
        QTest::newRow("UTF-16 LE, no header") << utf16(table({}, "\t", "\r\n"), false, false);
    }
    void textEncodings() {
        QFETCH(QByteArray, data);
        Sample s;
        QString e;
        QVERIFY2(readIsotherm(file("enc.txt", data), &s, &e), qPrintable(e));
        isTheIsotherm(s);
    }
    void textLineEnds_data() {
        QTest::addColumn<QByteArray>("data");
        QTest::newRow("LF") << table("P/P0,Q", ",", "\n").toUtf8();
        QTest::newRow("CRLF") << table("P/P0,Q", ",", "\r\n").toUtf8();
        QTest::newRow("CR") << table("P/P0,Q", ",", "\r").toUtf8();
        QTest::newRow("CR, no header") << table({}, " ", "\r").toUtf8();
        QTest::newRow("trailing blank lines") << (table("P/P0,Q", ",", "\r\n") + "\r\n \r\n\t\r\n\r\n").toUtf8();
        QTest::newRow("no end of line at the end") << table("P/P0;Q", ";", "\n").chopped(1).toUtf8();
    }
    void textLineEnds() {
        QFETCH(QByteArray, data);
        Sample s;
        QString e;
        QVERIFY2(readIsotherm(file("eol.csv", data), &s, &e), qPrintable(e));
        isTheIsotherm(s);
    }

    // ---------------------------------------------------------------- columns and units
    // A copy of the instrument's isotherm table: P/P0, absolute pressure, quantity. The pressure is not the quantity.
    void textPressureColumn_data() {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<double>("perMmHg");   // 0: refused
        auto three = [](const QString& head, const QString& sep, double perMmHg, bool comma = false) {
            QString t = head.isEmpty() ? QString() : head + "\n";
            for (int i = 0; i < kN; ++i) {
                QString l = QString::number(kX[i], 'f', 6) + sep + QString::number(kX[i] * 750 * perMmHg, 'f', 4) + sep + QString::number(quantityAt(i), 'f', 4);
                t += (comma ? l.replace('.', ',') : l) + "\n";
            }
            return t.toUtf8();
        };
        QTest::newRow("tabs, mmHg") << three(QStringLiteral("Relative Pressure (P/Po)\tAbsolute Pressure (mmHg)\tQuantity Adsorbed (cm³/g STP)"), "\t", 1) << 1.0;
        QTest::newRow("semicolons, kPa, decimal commas") << three(QStringLiteral("P/P0;P (kPa);Quantity adsorbed (cm3/g STP)"), ";", 0.133322, true) << 0.133322;
        QTest::newRow("commas, Torr") << three(QStringLiteral("p/p0,p (Torr),V (cm3/g STP)"), ",", 1) << 1.0;
        QTest::newRow("no header") << three({}, "\t", 1) << 0.0;
    }
    void textPressureColumn() {
        QFETCH(QByteArray, data);
        QFETCH(double, perMmHg);
        Sample s;
        QString e;
        const bool ok = readIsotherm(file("p.txt", data), &s, &e);
        if (perMmHg == 0) {
            QVERIFY2(!ok, "the pressure column was read as the quantity");
            QVERIFY2(e.contains("pressure"), qPrintable(e));
            return;
        }
        QVERIFY2(ok, qPrintable(e));
        isTheIsotherm(s);
        QVERIFY2(std::abs(s.points[3].p - 0.3 * 750) < 0.05, qPrintable(QString::number(s.points[3].p)));
        QVERIFY2(std::abs(s.points[3].p0 - 750) < 0.1, qPrintable(QString::number(s.points[3].p0)));
    }
    void textQuantityUnits_data() {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<double>("factor");   // to cm³/g STP; 0: refused
        const double mmol = 1 / 22.414;
        auto scaled = [](const QString& head, const QString& sep, double f) {
            QString t = head + "\n";
            for (int i = 0; i < kN; ++i) t += QString::number(kX[i], 'f', 2) + sep + QString::number(quantityAt(i) * f, 'f', 6) + "\n";
            return t.toUtf8();
        };
        QTest::newRow("mmol/g, tabs") << scaled("P/P0\tQuantity adsorbed (mmol/g)", "\t", mmol) << 1.0;
        QTest::newRow("mmol/g, spaces") << scaled("P/P0 n(mmol/g)", " ", mmol) << 1.0;
        QTest::newRow("mol/kg, commas") << scaled("P/P0,Amount adsorbed [mol/kg]", ",", mmol) << 1.0;
        QTest::newRow("mg/g") << scaled("P/P0;Uptake (mg/g)", ";", 1.25) << 0.0;
        QTest::newRow("cm3/g, spaces") << scaled("P/P0 V(cm3/g STP)", " ", 1) << 1.0;
        QTest::newRow("two units above") << scaled("Loaded with 2 mmol/g\nP/P0 V(cm3/g STP)", " ", 1) << 0.0;
        QTest::newRow("kPa, first column") << scaled("P (kPa)\tQuantity adsorbed (cm3/g STP)", "\t", 1) << 0.0;
    }
    void textQuantityUnits() {
        QFETCH(QByteArray, data);
        QFETCH(double, factor);
        Sample s;
        QString e;
        const bool ok = readIsotherm(file("u.txt", data), &s, &e);
        if (factor == 0) {
            QVERIFY2(!ok, "read without the unit");
            return;
        }
        QVERIFY2(ok, qPrintable(e));
        isTheIsotherm(s, factor);
    }

    void textNamedColumnsEdges_data() {   // a table with column names: nothing left out or misread without a word
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<QString>("says");   // empty: read as 3 points 0.05 12.3, 0.5 80.25, 0.3 60 (the last desorption)
        const QByteArray h = "P/P0\tP (mmHg)\tQuantity adsorbed (cm3/g STP)\n";
        QTest::newRow("plain") << h + "0.05\t37.5\t12.3\n0.5\t375\t80.25\n0.3\t225\t60\n" << "";
        QTest::newRow("units line, remark, empty line") << h + "\t(mmHg)\t(cm3/g)\n0.05\t37.5\t12.3\n\n0.5\t375\t80.25\nremark\n0.3\t225\t60\n\n" << "";
        QTest::newRow("pressure cell empty") << h + "0.05\t\t12.3\n0.5\t375\t80.25\n0.3\t225\t60\n" << "";
        QTest::newRow("quantity missing") << h + "0.05\t37.5\t12.3\n0.5\t375\t\n0.3\t225\t60\n" << "line 3";
        QTest::newRow("quantity not a number") << h + "0.05\t37.5\t12.3\n0.5\t375\tNaN\n0.3\t225\t60\n" << "line 3";
        QTest::newRow("P/P0 text") << h + "0.05\t37.5\t12.3\nn/a\t375\t80.25\n0.3\t225\t60\n" << "line 3";
        QTest::newRow("columns do not fit") << QByteArray("P/P0;P (mmHg);P0 (mmHg);n (cm3/g STP)\n0.05;37.5;750;12.3\n0.5;80.25;750;375\n") << "do not fit";
        QTest::newRow("pressure unit not known") << QByteArray("P/P0,P (inHg),Quantity (cm3/g STP)\n0.05,1.1,12.3\n") << "not known";
        QTest::newRow("quantity unit not known") << QByteArray("P/P0,Quantity (m3/t)\n0.05,12.3\n") << "not known";
        QTest::newRow("names with tabs, points with spaces") << QByteArray("P/P0\tQuantity adsorbed (cm3/g STP)\n0.05 12.3\n0.5 80.25\n0.3 60\n") << "";
        QTest::newRow("branch column") << QByteArray("branch,P/P0,quantity (cm3/g STP)\nads,0.05,12.3\na,0.5,80.25\nd,0.3,60\n") << "";
    }
    void textNamedColumnsEdges() {
        QFETCH(QByteArray, data);
        QFETCH(QString, says);
        Sample s;
        QString e;
        const bool ok = readIsotherm(file("edge.txt", data), &s, &e);
        if (!says.isEmpty()) {
            QVERIFY(!ok);
            QVERIFY2(e.contains(says), qPrintable(e));
            return;
        }
        QVERIFY2(ok, qPrintable(e));
        QCOMPARE(int(s.points.size()), 3);
        QCOMPARE(s.points[0].x, 0.05);
        QCOMPARE(s.points[0].n, 12.3);
        QCOMPARE(s.points[1].n, 80.25);
        QCOMPARE(s.points[2].n, 60.0);
        QVERIFY(!s.points[1].desorption && s.points[2].desorption);
    }

    // ---------------------------------------------------------------- LibreSorb's own files
    // codex review 01-02: each must be refused, or read as stated
    void codexRefused_data() {
        QTest::addColumn<QByteArray>("data");
        QTest::newRow("two quantity units") << QByteArray("P/P0,Quantity (mmol/g),Quantity (cm3/g)\n0.1,2,50\n0.2,3,70\n");
        QTest::newRow("nameless, pressure in bar") << QByteArray("0.1 0.1 12\n0.2 0.2 20\n0.3 0.3 28\n");
        QTest::newRow("unknown unit, no brackets") << QByteArray("P/P0 Quantity m3/t\n0.1 12\n0.2 20\n0.3 28\n");
        QTest::newRow("units row with a mass") << QByteArray("P/P0,Pressure,Quantity Adsorbed\n,mmHg,mg/g\n0.05,38.0,1.0\n0.10,76.0,2.0\n");
        QTest::newRow("unknown unit after a slash") << QByteArray("P/P0,Pressure (mmHg),Quantity / m3/t\n0.05,38.0,10.0\n0.10,76.0,20.0\n");
    }
    void codexRefused() {
        QFETCH(QByteArray, data);
        Sample s;
        QString e;
        QVERIFY2(!readIsotherm(file("bad.txt", data), &s, &e), "read instead of refused");
    }
    void codexRead() {
        Sample s;
        QString e;
        QVERIFY2(readIsotherm(file("kg.txt", "P/P0,Quantity (mmol/kg)\n0.1,1\n0.2,2\n"), &s, &e), qPrintable(e));   // mmol/kg: 0.022414 per unit
        QVERIFY(std::abs(s.points[0].n - 0.022414) < 1e-9);
        QVERIFY2(readIsotherm(file("dead.txt", "P/P0,Dead volume (cm3),Quantity adsorbed (cm3/g)\n0.1,15,42\n0.2,15,50\n"), &s, &e), qPrintable(e));
        QCOMPARE(s.points[0].n, 42.0);
        QVERIFY2(readIsotherm(file("br.txt", "P/P0,Quantity (cm3/g)\n0.1,10,a\n0.5,30,a\n0.4,25,a\n"), &s, &e), qPrintable(e));   // the letters kept
        QVERIFY(!s.points[2].desorption);
        QVERIFY2(readIsotherm(file("sp.txt", "P/P0\tQuantity (cm3/g)\n0.1 12 a\n0.5 30 a\n0.3 20 d\n"), &s, &e), qPrintable(e));   // points with spaces, letters
        QCOMPARE(int(s.points.size()), 3);
        QVERIFY(s.points[2].desorption);
        // agy 01-02
        QVERIFY2(readIsotherm(file("bom.txt", "\xEF\xBB\xBFQ (mmol/g),P/P0\n0.5,0.05\n1.0,0.10\n"), &s, &e), qPrintable(e));   // BOM before the first name
        QVERIFY(std::abs(s.points[0].x - 0.05) < 1e-12 && std::abs(s.points[0].n - 0.5 * 22.414) < 1e-9);
        QVERIFY2(readIsotherm(file("units.txt", "P/P0,Pressure,Quantity Adsorbed\n,mmHg,mmol/g\n0.05,38.0,1.0\n0.10,76.0,2.0\n"), &s, &e), qPrintable(e));
        QVERIFY(std::abs(s.points[0].n - 22.414) < 1e-9);
        QVERIFY2(readIsotherm(file("kgv.txt", "P/P0,Quantity Adsorbed (cm3/kg STP)\n0.05,1000\n0.10,2000\n"), &s, &e), qPrintable(e));
        QVERIFY(std::abs(s.points[0].n - 1.0) < 1e-9);
        QVERIFY2(readIsotherm(file("carry.txt", "P/P0,Quantity (cm3/g)\n0.10,1.0,a\n0.50,2.0\n0.90,3.0,d\n0.50,2.5\n"), &s, &e), qPrintable(e));
        QVERIFY(!s.points[1].desorption && s.points[3].desorption);
        for (const char* t : {"# N2 at 77 K, P0 = 760 mmHg\n0.05 10.2\n0.10 15.3\n0.20 18.0\n", "# Sample A/B\n0.05 10.2\n0.10 15.3\n0.20 18.0\n"})
            QVERIFY2(readIsotherm(file("plain.txt", t), &s, &e), qPrintable(e));   // a remark above plain points: read as before
    }
    void ownCsvExportReadBack() {   // File ▸ Export results (CSV): the isotherm in it is read, with its branches and exclusions
        Sample s;
        s.name = "Synthetic, exported";
        s.massBefore = 0.25;
        for (int i = 0; i < kN; ++i) {
            Point p;
            p.x = kX[i];
            p.p0 = 750 + i * 0.1;
            p.p = p.x * p.p0;
            p.n = quantityAt(i);
            p.t = 10 + i * 7.5;
            p.desorption = i > kTop;
            s.points << p;
        }
        s.points[9].desorption = true;   // a branch as marked, not guessed
        s.report.excluded = {2, 9};
        for (const QByteArray& csv : {isothermCsv(s), reportCsv(s, computeReport(s))}) {
            Sample r;
            QString e;
            QVERIFY2(readIsotherm(file("export.csv", csv), &r, &e), qPrintable(e));
            QCOMPARE(int(r.points.size()), kN);
            for (int i = 0; i < kN; ++i) {
                QCOMPARE(r.points[i].x, s.points[i].x);
                QVERIFY(std::abs(r.points[i].n - s.points[i].n) < 1e-5);
                QVERIFY(std::abs(r.points[i].p - s.points[i].p) < 1e-4);
                QVERIFY(std::abs(r.points[i].p0 - s.points[i].p0) < 1e-3);
                QVERIFY(std::abs(r.points[i].t - s.points[i].t) < 0.06);
                QCOMPARE(r.points[i].desorption, s.points[i].desorption);
            }
            QCOMPARE(r.report.excluded, s.report.excluded);
        }
    }
    void sampleFileRoundTrip() {   // save, open, save again: the same data, settings and bytes
        Sample s;
        s.id = "2701-001";
        s.name = QStringLiteral("Silica \"A\", 5 µm; ½ g");
        s.owner = QStringLiteral("Guest Ö");
        s.ownerSlug = "guest";
        s.comment = "line one\nline two\ttab";
        s.source = "a.SMP";
        s.material = "silica";
        s.created = QDateTime(QDate(2027, 1, 2), QTime(10, 11, 12));
        s.status = Status::Complete;
        s.tubeMass = 20.123456789;
        s.massBefore = 0.2512;
        s.massDegassed = 0.2498;
        s.degas.name = "Two stages";
        s.degas.stages = {{90, 10, 60}, {300, 5, 480}};
        s.station = 3;
        s.plannedPort = 2;
        s.degasStart = s.created.addSecs(60);
        s.degasEnd = s.created.addSecs(7200);
        s.degasTrace = {{0, 25}, {5.5, 80.25}};
        s.degasSkipped = true;
        s.degasSkipAt = s.created.addSecs(3600);
        s.degasSkipTo = 1;
        s.degasSkipTemp = 88.5;
        s.degasOldFlag = true;
        s.degasInstrument = "SmartPrep";
        s.method = AnalysisMethod::micropores();
        s.method.note = "note";
        s.method.gas.name = "Argon";
        s.method.gas.bathK = 87.3;
        s.method.table[0].calcMask = 0x201;
        s.method.freeSpace = "calculated";
        s.port = 2;
        s.start = s.created.addSecs(8000);
        s.end = s.created.addSecs(30000);
        for (int i = 0; i < kN; ++i) {
            Point p;
            p.x = kX[i];
            p.p0 = 750.125;
            p.p = p.x * p.p0;
            p.n = quantityAt(i) + 1e-9 * i;
            p.t = 12.5 + i;
            p.desorption = i > kTop;
            p.dosed = i == 3 ? NAN : 40.0 + i;
            s.points << p;
        }
        s.points[0].p0 = NAN;   // not known (an imported point at P/P0 0)
        s.points[1].t = NAN;
        s.p0Readings = {{0, 750.1}, {120, 750.3}};
        s.warmFs = 8.1234;
        s.coldFs = 24.5678;
        s.uncertain = "taken up again";
        s.instrument = "TriStar 3000";
        s.note("first", s.created);
        s.note(QStringLiteral("second, µ and ³"), s.created.addSecs(1));
        s.report.betLo = 0.07;
        s.report.betHi = 0.25;
        s.report.tCurve = "halsey";
        s.report.bjhBranch = "adsorption";
        s.report.dubKind = "astakhov";
        s.report.daOptimise = false;
        s.report.nldftKernel = "silica-cyl-eq";
        s.report.fRatioRef = "2612-003";
        s.report.excluded = {4, 1};
        s.stated = QJsonObject{{"bet_area_m2_g", 123.4}};
        s.path = m_dir.filePath("round.json");
        QString e;
        QVERIFY2(s.save(&e), qPrintable(e));
        QFile f1(s.path);
        QVERIFY(f1.open(QIODevice::ReadOnly));
        const QByteArray first = f1.readAll();
        f1.close();
        Sample r;
        QVERIFY2(Sample::load(s.path, &r, &e), qPrintable(e));
        QVERIFY(std::isnan(r.points[0].p0));
        QVERIFY(std::isnan(r.points[1].t));
        QVERIFY(std::isnan(r.points[3].dosed));
        QCOMPARE(r.points[5].n, s.points[5].n);
        QCOMPARE(QJsonDocument(r.toJson()).toJson(), QJsonDocument(s.toJson()).toJson());
        r.path = m_dir.filePath("round2.json");
        QVERIFY2(r.save(&e), qPrintable(e));
        QFile f2(r.path);
        QVERIFY(f2.open(QIODevice::ReadOnly));
        QCOMPARE(f2.readAll(), first);
        // edited in a text editor that writes a byte order mark (and CRLF): the same sample
        QFile f3(m_dir.filePath("bom.json"));
        QVERIFY(f3.open(QIODevice::WriteOnly));
        f3.write("\xEF\xBB\xBF" + QByteArray(first).replace("\n", "\r\n"));
        f3.close();
        Sample b;
        QVERIFY2(Sample::load(f3.fileName(), &b, &e), qPrintable(e));
        QCOMPARE(QJsonDocument(b.toJson()).toJson(), QJsonDocument(s.toJson()).toJson());
        QVERIFY2(readIsotherm(f3.fileName(), &b, &e), qPrintable(e));
    }
    void usageLogRoundTrip() {   // logs/usage.csv: rows kept through an update, also after a spreadsheet added a BOM and CRLF
        QTemporaryDir root;
        UsageRow a;
        a.start = QDateTime(QDate(2027, 1, 2), QTime(9, 0, 0));
        a.end = a.start.addSecs(3600);
        a.user = QStringLiteral("Guest, \"Ö\"");
        a.slug = "guest";
        a.group = "lab";
        a.runs = 2;
        a.problems = {"valve, slow", "second"};
        a.notes = {"2701-001", "2701-002"};
        a.ended = "signed out";
        a.log = "a.jsonl";
        UsageRow b = a;
        b.log = "b.jsonl";
        b.user = "Other";
        QVERIFY(usage::upsert(root.path(), a));
        QVERIFY(usage::upsert(root.path(), b));
        const QByteArray written = usage::toCsv({a, b});
        QFile f(usage::csvFile(root.path()));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), written);
        f.close();
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("\xEF\xBB\xBF" + QByteArray(written).replace("\n", "\r\n"));
        f.close();
        const QVector<UsageRow> r = usage::read(root.path());
        QCOMPARE(int(r.size()), 2);
        QCOMPARE(usage::toCsv(r), written);
    }
    void usageLogSemicolons() {   // saved again by a spreadsheet: ';', Windows-1252, dates with a space; read, and the next row added
        QTemporaryDir root;
        QDir().mkpath(usage::logsDir(root.path()));
        QFile f(usage::csvFile(root.path()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("start;end;user;folder;group;runs;problems;errors;notes;ended;log\r\n"
                "2027-01-02 09:00;2027-01-02 10:00;G\xf6ran;goran;lab;2;;0;\"a; b\";signed out;a.jsonl\r\n");
        f.close();
        bool readable = false;
        QVector<UsageRow> r = usage::read(root.path(), &readable);
        QVERIFY(readable);
        QCOMPARE(int(r.size()), 1);
        QCOMPARE(r[0].user, QStringLiteral("G\u00f6ran"));
        QCOMPARE(r[0].start, QDateTime(QDate(2027, 1, 2), QTime(9, 0)));
        QCOMPARE(r[0].runs, 2);
        UsageRow b = r[0];
        b.log = "b.jsonl";
        QVERIFY(usage::upsert(root.path(), b));
        QCOMPARE(int(usage::read(root.path()).size()), 2);
    }
    void usageLogUnreadableKept() {   // a log that can't be read is never overwritten
        QTemporaryDir root;
        QDir().mkpath(usage::logsDir(root.path()));
        const QList<QByteArray> bad = {"Date;Who\n02/01/2027;X\n",
                                       "start,end,user,folder,group,runs,problems,errors,notes,ended,log\n02/01/2027 09:00,,X,x,,0,,0,,,a.jsonl\n"};
        for (const QByteArray& b : bad) {
            QFile f(usage::csvFile(root.path()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(b);
            f.close();
            UsageRow n;
            n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
            n.log = "n.jsonl";
            QString e;
            QVERIFY(!usage::upsert(root.path(), n, &e));
            QVERIFY(e.contains("kept as it is"));
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), b);
            f.close();
            bool readable = true;
            usage::read(root.path(), &readable);
            QVERIFY(!readable);
        }
    }
    void usageLogKeptWhenUnsure() {   // review: open quote, short or shifted row, a column added, a name twice: kept as it is
        QTemporaryDir tmp;
        QDir().mkpath(sorb::usage::logsDir(tmp.path()));
        const QList<QByteArray> bad = {"start,user,log\n2027-01-02 09:00,\"Alice,a.jsonl\n2027-01-02 10:00,Bob,b.jsonl\n",
                                       "start;user;log\n2027-01-02 09:00;Alice\n",
                                       "start;user;log\n2027-01-02 09:00;Alice;Smith;a.jsonl\n",
                                       "start;log;invoice\n2027-01-02 09:00;a.jsonl;4711\n",
                                       "start;log;log\n2027-01-02 09:00;a.jsonl;b\n"};
        for (const QByteArray& b : bad) {
            QFile f(sorb::usage::csvFile(tmp.path()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(b);
            f.close();
            sorb::UsageRow n;
            n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
            n.log = "n.jsonl";
            QVERIFY2(!sorb::usage::upsert(tmp.path(), n), b.constData());
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), b);
            f.close();
        }
        // Windows-1252 punctuation; a ';' header whose names are not split by commas
        QFile f(sorb::usage::csvFile(tmp.path()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("start;user;log\n2027-01-02 09:00;O\x92" "Brien \x80" ";a.jsonl\n");
        f.close();
        const QVector<sorb::UsageRow> r = sorb::usage::read(tmp.path());
        QCOMPARE(int(r.size()), 1);
        QCOMPARE(r[0].user, QStringLiteral("O\u2019Brien \u20ac"));
    }
    void usageLogReviewTwo() {   // review: BOM with ';', a lone quote, a bad date keeps no rows, Windows-1252 beside U+FFFD text
        QTemporaryDir tmp;
        QDir().mkpath(sorb::usage::logsDir(tmp.path()));
        QFile f(sorb::usage::csvFile(tmp.path()));
        auto put = [&](const QByteArray& b) { QVERIFY(f.open(QIODevice::WriteOnly)); f.write(b); f.close(); };
        put("\xEF\xBB\xBFstart;user;log\r\n2027-01-02 09:00;Alice;a.jsonl\r\n");
        bool readable = false;
        QCOMPARE(int(sorb::usage::read(tmp.path(), &readable).size()), 1);
        QVERIFY(readable);
        for (const QByteArray& b : {QByteArray("\""), QByteArray("\"\n")}) {
            put(b);
            sorb::UsageRow n;
            n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
            n.log = "n.jsonl";
            QVERIFY(!sorb::usage::upsert(tmp.path(), n));
        }
        put("start,end,log\n2027-01-02T09:00:00,,a.jsonl\n02/01/2027 09:00,,b.jsonl\n");
        QVERIFY(sorb::usage::read(tmp.path(), &readable).isEmpty());
        QVERIFY(!readable);
        put("start;user;log\n2027-01-02 09:00;M\xFC" "ller \xEF\xBF\xBD;a.jsonl\n");
        QCOMPARE(sorb::usage::read(tmp.path()).value(0).user, QStringLiteral("M\u00fcller \u00ef\u00bf\u00bd"));
    }
    void usageLogQuoteInsideACell() {   // review: a quote inside an unquoted cell is a character, not the start of a quoted cell
        QTemporaryDir tmp;
        QDir().mkpath(sorb::usage::logsDir(tmp.path()));
        QFile f(sorb::usage::csvFile(tmp.path()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("start,user,log\n2027-01-02 09:00,Al\"ice,a.jsonl\n2027-01-02 10:00,Bo\"b,b.jsonl\n");
        f.close();
        const QVector<sorb::UsageRow> r = sorb::usage::read(tmp.path());
        QCOMPARE(int(r.size()), 2);
        QCOMPARE(r[0].user, QStringLiteral("Al\"ice"));
        QCOMPARE(r[1].log, QStringLiteral("b.jsonl"));
    }
    void usageLogEndUnreadableKept() {   // review: an end time that can't be read keeps the file as it is
        QTemporaryDir tmp;
        QDir().mkpath(sorb::usage::logsDir(tmp.path()));
        QFile f(sorb::usage::csvFile(tmp.path()));
        const QByteArray b = "start,end,log\n2027-01-02 09:00,02/01/2027 10:00,a.jsonl\n";
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(b);
        f.close();
        sorb::UsageRow n;
        n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
        n.log = "n.jsonl";
        QVERIFY(!sorb::usage::upsert(tmp.path(), n));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), b);
    }
};

QTEST_MAIN(TestFiles)
#include "test_files.moc"
