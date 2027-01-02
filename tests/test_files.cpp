// Reading and writing files, on synthetic data only: text isotherms in other encodings, line ends and layouts (column
// names, units), LibreSorb's own CSV export read back, and the sample file (.json) saved and opened again.
#include "core/report.h"
#include "core/tristarreport.h"
#include "core/usage.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>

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
// a synthetic AIF (the layout of the AIF dictionary's examples): adsorption and desorption loops, p in Pa, P0 101325 Pa.
// head: the lines above the loops (units, gas, sample); amountScale: the amounts written are quantityAt / amountScale.
QString aifFile(const QString& head, double amountScale, bool p0 = true) {
    QString t = "# synthetic isotherm\n\ndata_synthetic_n2\n\n    _audit_aif_version  \"1.0.0\"\n" + head + "\n";
    for (bool des : {false, true}) {
        const QString pre = des ? "_desorp_" : "_adsorp_";
        t += "    loop_\n        " + pre + "index\n        " + pre + "pressure\n" + (p0 ? "        " + pre + "p0\n" : QString()) + "        " + pre + "amount\n";
        for (int i = 0; i < kN; ++i) {
            if ((i > kTop) != des) continue;
            t += QStringLiteral("        %1  %2  %3%4\n").arg(i + 1).arg(kX[i] * (p0 ? 101325.0 : 1), 0, 'f', p0 ? 3 : 4)
                     .arg(p0 ? QStringLiteral("101325.0  ") : QString()).arg(quantityAt(i) / amountScale, 0, 'f', 6);
        }
        t += "\n";
    }
    return t;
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
    // ---------------------------------------------------------------- File ▸ Open: text and AIF as imported samples
    void ownCsvExportImported() {   // the program's own CSV export opens again as an imported sample, name and mass kept
        Sample s;
        s.name = "Synthetic, exported";
        s.massBefore = 0.25;
        for (int i = 0; i < kN; ++i) {
            Point p;
            p.x = kX[i], p.p0 = 750, p.p = p.x * 750, p.n = quantityAt(i), p.desorption = i > kTop;
            s.points << p;
        }
        Sample r;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(file("export.csv", reportCsv(s, computeReport(s))), &r, &e, ReadChoices(), &q), qPrintable(e));
        QVERIFY(!q.any() && q.taken.isEmpty());   // its units are named: nothing to ask
        QCOMPARE(r.status, Status::Imported);
        QCOMPARE(r.source, QString("export.csv"));
        QCOMPARE(r.name, s.name);
        QCOMPARE(r.massBefore, 0.25);
        QVERIFY(r.degas.stages.isEmpty());   // no degas of 120 °C made up
        isTheIsotherm(r);
        // marked imported in the export and the report; the export opens again
        const QByteArray again = reportCsv(r, computeReport(r));
        QVERIFY(again.contains("imported from,\"export.csv\","));
        QCOMPARE(reportJson(r, computeReport(r))["imported_from"].toString(), QString("export.csv"));
        QVERIFY(!reportCsv(s, computeReport(s)).contains("imported from"));   // a sample measured here is not
        Sample r2;
        QVERIFY2(readIsotherm(file("export2.csv", again), &r2, &e), qPrintable(e));
        isTheIsotherm(r2);
        QCOMPARE(r2.name, s.name);
    }
    void genericCsvUnits_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("asks");
        QTest::addColumn<int>("likely");     // AmountUnit
        QTest::addColumn<double>("scale");   // the file's values are quantityAt / scale
        QTest::addColumn<QString>("heading");
        auto tableScaled = [](const QString& head, const QString& sep, double scale, bool branch = false) {
            QString t = head.isEmpty() ? QString() : head + "\n";
            for (int i = 0; i < kN; ++i)
                t += QString::number(kX[i], 'f', 2) + sep + QString::number(quantityAt(i) / scale, 'f', 6) + (branch ? sep + (i > kTop ? "d" : "a") : QString()) + "\n";
            return t;
        };
        QTest::newRow("two columns, no unit") << tableScaled("P/P0,Q", ",", 1) << true << int(AmountUnit::Cm3Stp) << 1.0 << "Q";
        QTest::newRow("two columns, n, mmol-sized") << tableScaled("P/P0\tn", "\t", 22.414) << true << int(AmountUnit::MmolPerG) << 22.414 << "n";
        QTest::newRow("three columns, no unit") << tableScaled("P/P0;Quantity adsorbed;branch", ";", 1, true) << true << int(AmountUnit::Cm3Stp) << 1.0 << "Quantity adsorbed";
        QTest::newRow("three columns, uptake") << tableScaled("P/P0;uptake;branch", ";", 22.414, true) << true << int(AmountUnit::MmolPerG) << 22.414 << "uptake";
        QTest::newRow("no heading") << tableScaled({}, "\t", 1) << true << int(AmountUnit::Cm3Stp) << 1.0 << "";
        QTest::newRow("unit named: cm3/g") << tableScaled("P/P0,Quantity adsorbed (cm3/g STP)", ",", 1) << false << 0 << 1.0 << "";
        QTest::newRow("unit named: mmol/g") << tableScaled("P/P0,Quantity adsorbed (mmol/g)", ",", 22.414) << false << 0 << 1.0 << "";
        QTest::newRow("three columns, unit named") << tableScaled("P/P0;Quantity adsorbed (mmol/g);branch", ";", 22.414, true) << false << 0 << 1.0 << "";
    }
    void genericCsvUnits() {   // a unit that is not named: stated as a question with the likely unit; as before (cm³/g STP) until answered
        QFETCH(QString, text);
        QFETCH(bool, asks);
        QFETCH(int, likely);
        QFETCH(double, scale);
        QFETCH(QString, heading);
        const QString f = file("generic.csv", text.toUtf8());
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(f, &s, &e, ReadChoices(), &q), qPrintable(e));
        QCOMPARE(s.status, Status::Imported);
        QCOMPARE(q.amount, asks);
        QVERIFY(!q.pressure);
        if (!asks) {
            isTheIsotherm(s);
            QVERIFY(q.taken.isEmpty());
            return;
        }
        QCOMPARE(int(q.likelyAmount), likely);
        QCOMPARE(q.amountHeading, heading);
        QVERIFY(!q.massOffered);   // a text file names no gas
        QCOMPARE(q.files, QStringList{"generic.csv"});
        QCOMPARE(int(q.taken.size()), 1);
        QVERIFY2(q.taken[0].contains("taken as cm³/g STP"), qPrintable(q.taken[0]));
        QCOMPARE(q.taken[0].contains("look like mmol/g"), likely == int(AmountUnit::MmolPerG));
        isTheIsotherm(s, 1 / scale);   // as the file reads
        for (AmountUnit u : {AmountUnit::MmolPerG, AmountUnit::MolPerKg, AmountUnit::Cm3Stp}) {   // answered
            ReadChoices c;
            c.amount = u;
            Sample a;
            OpenQuestion qa;
            QVERIFY2(readIsotherm(f, &a, &e, c, &qa), qPrintable(e));
            isTheIsotherm(a, amountFactor(u) / scale);
            QVERIFY2(qa.taken.value(0).contains("read as " + amountUnitName(u) + ", as chosen"), qPrintable(qa.taken.value(0)));
        }
        ReadChoices mass;
        mass.amount = AmountUnit::MgPerG;
        Sample m;
        QVERIFY(!readIsotherm(f, &m, &e, mass, nullptr));
        QVERIFY2(e.contains("mg/g needs the molar mass"), qPrintable(e));
    }
    void textPressureQuestion() {   // "P" without a unit, values below 1: P/P₀ or a pressure in bar? asked; P/P₀ until answered
        QString t = "P\tV\n";
        for (int i = 0; i < kN; ++i) t += QString::number(kX[i], 'f', 2) + "\t" + QString::number(quantityAt(i), 'f', 4) + "\n";
        const QString f = file("pressure.txt", t.toUtf8());
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(f, &s, &e, ReadChoices(), &q), qPrintable(e));
        QVERIFY(q.pressure && q.likelyPressure == PressureKind::Relative);
        QVERIFY(q.amount);
        isTheIsotherm(s);
        QVERIFY(q.taken.join(' ').contains("taken as P/P₀"));
        ReadChoices c;
        c.pressure = PressureKind::Relative;
        c.amount = AmountUnit::Cm3Stp;
        QVERIFY2(readIsotherm(f, &s, &e, c, &q), qPrintable(e));
        QVERIFY(!q.taken.join(' ').contains("taken as P/P₀"));
        c.pressure = PressureKind::Bar;   // a pressure: without P₀, P/P₀ is not known
        QVERIFY(!readIsotherm(f, &s, &e, c, &q));
        QVERIFY2(e.contains("no saturation pressure"), qPrintable(e));
        // a file with P/P0 named is not asked
        QVERIFY(readIsotherm(file("rel.txt", ("P/P0\tV (cm3/g STP)\n" + t.section('\n', 1)).toUtf8()), &s, &e, ReadChoices(), &q));
        QVERIFY(!q.any());
    }
    void aifBranchesAndUnits() {   // AIF: both branches, pressure in Pa with P0, mmol/g, mass in mg, temperature, degas
        const QString head = "    _exptl_temperature  77.35\n    _exptl_date  2027-01-02T10:00:00Z\n    _exptl_instrument  'Synthetic bench'\n"
                             "    _adsnt_material_name  \"Synthetic silica\"\n    _adsnt_sample_name  \"Synthetic AIF sample\"\n"
                             "    _adsnt_sample_mass  101.5\n    _adsnt_degas_temperature  150\n    _adsnt_degas_time  3\n"
                             "    _adsorptive_name  \"Nitrogen\"\n    _units_temperature  \"C\"\n    _units_pressure  \"Pa\"\n"
                             "    _units_mass  \"mg\"\n    _units_time  \"h\"\n    _units_sorbed_amount  \"mmol/g\"\n";
        // temperatures in °C here: 77.35 °C would not be a bath; use K for the bath and °C for the degas in a second file
        QString kelvin = head;
        kelvin.replace("_units_temperature  \"C\"", "_units_temperature  \"K\"").replace("_adsnt_degas_temperature  150", "_adsnt_degas_temperature  423.15");
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(file("iso.aif", aifFile(kelvin, 22.414).toUtf8()), &s, &e, ReadChoices(), &q), qPrintable(e));
        QVERIFY(!q.any());
        isTheIsotherm(s);
        QCOMPARE(s.status, Status::Imported);
        QCOMPARE(s.source, QString("iso.aif"));
        QCOMPARE(s.name, QString("Synthetic AIF sample"));
        QCOMPARE(s.comment, QString("Material: Synthetic silica"));
        QVERIFY(std::abs(s.massBefore - 0.1015) < 1e-9);
        QVERIFY(std::abs(s.method.gas.bathK - 77.35) < 1e-9);
        QCOMPARE(s.method.gas.formula, QString("N2"));
        QCOMPARE(s.instrument, QString("Synthetic bench"));
        QCOMPARE(s.end.date(), QDate(2027, 1, 2));
        QCOMPARE(int(s.degas.stages.size()), 1);
        QVERIFY(std::abs(s.degas.stages[0].temp - 150) < 1e-6 && std::abs(s.degas.stages[0].soak - 180) < 1e-6);
        QVERIFY(std::abs(s.points[3].p0 - 760.0) < 0.01 && std::abs(s.points[3].p - 0.30 * 760.0) < 0.01);   // Pa → mmHg
        QCOMPARE(int(s.method.table.size()), kN);
        // earlier files: _units_loading, _exptl_adsorptive, _adsnt_sample_id; cm³/g STP; kPa; argon at 87 K
        const QString old = "    _exptl_temperature  87.3\n    _exptl_adsorptive  argon\n    _adsnt_sample_id  old-style\n"
                            "    _units_pressure  kPa\n    _units_loading  'cm3(STP)/g'\n";
        QString oldFile = aifFile(old, 1);
        oldFile.replace("101325.0", "101.325");
        for (int i = 0; i < kN; ++i) oldFile.replace(QString::number(kX[i] * 101325.0, 'f', 3), QString::number(kX[i] * 101.325, 'f', 6));
        QVERIFY2(readIsotherm(file("old.aif", oldFile.toUtf8()), &s, &e, ReadChoices(), &q), qPrintable(e));
        isTheIsotherm(s);
        QCOMPARE(s.name, QString("old-style"));
        QCOMPARE(s.method.gas.formula, QString("Ar"));
        QCOMPARE(s.method.gas.csa, 0.142);
        // mg/g with the gas named: converted with its molar mass
        QVERIFY2(readIsotherm(file("mass.aif", aifFile("    _adsorptive_name  Nitrogen\n    _units_pressure  Pa\n    _units_sorbed_amount  mg/g\n",
                                                        22.414 / 28.014).toUtf8()), &s, &e, ReadChoices(), &q), qPrintable(e));
        isTheIsotherm(s);
        // relative pressures without P0
        QVERIFY2(readIsotherm(file("rel.aif", aifFile("    _units_pressure  relative\n    _units_sorbed_amount  mmol/g\n", 22.414, false).toUtf8()), &s, &e,
                              ReadChoices(), &q), qPrintable(e));
        isTheIsotherm(s);
        QVERIFY(!q.any());
    }
    void aifQuestions() {   // AIF without units: the amount (mg/g offered: the gas is named) and, without P0, the pressure
        const QString f = file("nounit.aif", aifFile("    _adsorptive_name  Nitrogen\n    _units_pressure  Pa\n", 22.414).toUtf8());
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(f, &s, &e, ReadChoices(), &q), qPrintable(e));
        QVERIFY(q.amount && q.massOffered && !q.pressure);
        QCOMPARE(q.likelyAmount, AmountUnit::MmolPerG);   // "amount", values below 60
        QVERIFY(q.taken.value(0).contains("taken as cm³/g STP"));
        ReadChoices c;
        c.amount = AmountUnit::MmolPerG;
        QVERIFY2(readIsotherm(f, &s, &e, c, &q), qPrintable(e));
        isTheIsotherm(s);
        c.amount = AmountUnit::MgPerG;
        QVERIFY2(readIsotherm(f, &s, &e, c, &q), qPrintable(e));
        isTheIsotherm(s, 1 / 28.014);
        // no pressure unit and no P0, values below 1: asked; P/P₀ until answered
        const QString g = file("nop0.aif", aifFile("    _units_sorbed_amount  mmol/g\n", 22.414, false).toUtf8());
        QVERIFY2(readIsotherm(g, &s, &e, ReadChoices(), &q), qPrintable(e));
        QVERIFY(q.pressure && !q.amount);
        isTheIsotherm(s);
        c = ReadChoices();
        c.pressure = PressureKind::KPa;
        QVERIFY(!readIsotherm(g, &s, &e, c, &q));
        QVERIFY2(e.contains("no saturation pressure"), qPrintable(e));
        // a pressure unit without P0: refused, not guessed
        QVERIFY(!readIsotherm(file("pa.aif", aifFile("    _units_pressure  Pa\n    _units_sorbed_amount  mmol/g\n", 22.414, false).toUtf8()), &s, &e));
        QVERIFY2(e.startsWith("pa.aif: ") && e.contains("saturation pressure"), qPrintable(e));
        // broken tables are refused with the place
        QString cut = aifFile("    _units_pressure  Pa\n    _units_sorbed_amount  mmol/g\n", 22.414);
        cut.replace(QStringLiteral("101325.0  ") + QString::number(quantityAt(2) / 22.414, 'f', 6), "101325.0");
        QVERIFY(!readIsotherm(file("cut.aif", cut.toUtf8()), &s, &e));
        QVERIFY2(e.contains("whole number of rows"), qPrintable(e));
        QCOMPARE(fileKind(file("named.txt", aifFile("    _units_pressure  Pa\n", 1).toUtf8())), FileKind::Aif);   // by content
    }
    void oneQuestionForSeveralFiles() {   // merged: the unit most files suggest; mg/g only if every file names its gas
        OpenQuestion a, b, c, none;
        a.amount = b.amount = c.amount = true;
        a.files = {"a.csv"}, b.files = {"b.csv"}, c.files = {"c.aif"}, none.files = {"d.csv"};
        a.likelyAmount = AmountUnit::Cm3Stp, b.likelyAmount = c.likelyAmount = AmountUnit::MmolPerG;
        c.massOffered = true;
        a.amountHeading = b.amountHeading = "Q";
        none.taken = {"x"};
        OpenQuestion m = mergeQuestions({a, b, c, none});
        QVERIFY(m.amount && !m.pressure);
        QCOMPARE(m.likelyAmount, AmountUnit::MmolPerG);
        QCOMPARE(m.files, (QStringList{"a.csv", "b.csv", "c.aif"}));
        QVERIFY(!m.massOffered);
        QVERIFY(m.amountHeading.isEmpty());   // different names
        QCOMPARE(m.taken, QStringList{"x"});
        QCOMPARE(amountChoices(m.massOffered).size(), 3);
        QVERIFY(questionText(m, false).startsWith("3 files: the quantity adsorbed has no unit"));
        m = mergeQuestions({a, b});   // a tie: the first file's
        QCOMPARE(m.likelyAmount, AmountUnit::Cm3Stp);
        QVERIFY(questionText(m, false).contains("(\"Q\")"));
        m = mergeQuestions({c});
        QVERIFY(m.massOffered);
        QCOMPARE(amountChoices(true).last(), AmountUnit::MgPerG);
        QVERIFY(!mergeQuestions({none}).any());
        AmountUnit u;
        PressureKind p;
        QVERIFY(amountUnitFromText("mmol/g", &u) && u == AmountUnit::MmolPerG);
        QVERIFY(amountUnitFromText("cm³/g", &u) && u == AmountUnit::Cm3Stp);
        QVERIFY(!amountUnitFromText("m3/t", &u));
        QVERIFY(pressureKindFromText("P/P0", &p) && p == PressureKind::Relative);
        QVERIFY(pressureKindFromText("kPa", &p) && p == PressureKind::KPa);
    }
    void cliAmountUnitOption() {   // the command line asks nothing: --amount-unit, else cm³/g STP, said in "notes"
        QString t = "P/P0,n\n";
        for (int i = 0; i < kN; ++i) t += QString::number(kX[i], 'f', 2) + "," + QString::number(quantityAt(i) / 22.414, 'f', 6) + "\n";
        const QString f = file("cli.csv", t.toUtf8());
        auto cli = [](const QStringList& a, int* code) {
            QProcess p;
            p.start(CLI_PATH, a);
            p.waitForFinished(60000);
            *code = p.exitCode();
            return QJsonDocument::fromJson(p.readAllStandardOutput()).object();
        };
        int code = 0;
        const QJsonObject plain = cli({"calc", f}, &code);
        QCOMPARE(code, 0);
        QVERIFY2(plain["notes"].toArray().first().toString().contains("taken as cm³/g STP. The values look like mmol/g."), qPrintable(QJsonDocument(plain).toJson()));
        QCOMPARE(plain["imported_from"].toString(), QString("cli.csv"));
        const QJsonObject mmol = cli({"calc", f, "--amount-unit", "mmol/g"}, &code);
        QCOMPARE(code, 0);
        QVERIFY(mmol["notes"].toArray().first().toString().contains("read as mmol/g, as chosen"));
        const double vm = mmol["bet"].toObject()["monolayer_cm3_g"].toDouble(), vm1 = plain["bet"].toObject()["monolayer_cm3_g"].toDouble();
        QVERIFY2(std::abs(vm / vm1 - 22.414) < 1e-3, qPrintable(QString::number(vm / vm1)));
        cli({"calc", f, "--amount-unit", "kg"}, &code);
        QCOMPARE(code, 2);
        cli({"calc", f, "--pressure-unit", "psi"}, &code);
        QCOMPARE(code, 2);
        const QJsonObject imp = cli({"import", file("cli.aif", aifFile("    _units_pressure  Pa\n    _units_sorbed_amount  mmol/g\n", 22.414).toUtf8())}, &code);
        QCOMPARE(code, 0);
        QCOMPARE(imp["status"].toString(), QString("Imported"));
        QCOMPARE(imp["source"].toString(), QString("cli.aif"));
    }
    // ---------------------------------------------------------------- review 2027-01-02 (codex), synthetic inputs
    void reviewUnitNamedOnce_data() {   // (1) one recogniser: a unit in the name is found and converted once, never asked
        QTest::addColumn<QString>("head");
        QTest::addColumn<double>("scale");
        QTest::addColumn<QString>("tail");
        QTest::newRow("Amount mmol g-1, branch") << "P/P0,Amount mmol g-1,branch" << 22.414 << ",a";
        QTest::newRow("Amount mmol g-1") << "P/P0,Amount mmol g-1" << 22.414 << "";
        QTest::newRow("mmol/g") << "P/P0,mmol/g,branch" << 22.414 << ",a";
        QTest::newRow("(mmol g^-1)") << "P/P0,n (mmol g^-1),branch" << 22.414 << ",a";
        QTest::newRow("cm3/g STP") << "P/P0,V cm3/g STP,branch" << 1.0 << ",a";
        QTest::newRow("Quantity cm3/g STP") << "P/P0,Quantity cm3/g STP" << 1.0 << "";   // two columns, a unit without brackets
        QTest::newRow("cm³ g⁻¹") << QStringLiteral("P/P0,Quantity cm³ g⁻¹,branch") << 1.0 << ",a";
    }
    void reviewUnitNamedOnce() {
        QFETCH(QString, head);
        QFETCH(double, scale);
        QFETCH(QString, tail);
        QString t = head + "\n";
        for (int i = 0; i <= kTop; ++i) t += QString::number(kX[i], 'f', 2) + "," + QString::number(quantityAt(i) / scale, 'f', 8) + tail + "\n";
        for (const ReadChoices& c : {ReadChoices(), ReadChoices{AmountUnit::MmolPerG, PressureKind::Unset}}) {
            Sample s;
            QString e;
            OpenQuestion q;
            QVERIFY2(readIsotherm(file("unit.csv", t.toUtf8()), &s, &e, c, &q), qPrintable(e));
            QVERIFY2(!q.amount, qPrintable(head));
            QCOMPARE(int(s.points.size()), kTop + 1);
            QVERIFY2(std::abs(s.points[3].n - quantityAt(3)) < 1e-4, qPrintable(head + ": " + QString::number(s.points[3].n)));
        }
    }
    void reviewPressureWithP0() {   // (2) absolute pressure with a P₀ column: P/P₀ row by row; a unit chosen applies to both
        QString t = "P,P0,Amount\n";
        for (int i = 0; i <= kTop; ++i) t += QStringLiteral("%1,%2,%3\n").arg(kX[i] * (0.9 + 0.01 * i), 0, 'f', 6).arg(0.9 + 0.01 * i, 0, 'f', 2).arg(quantityAt(i), 0, 'f', 6);
        const QString f = file("abs.csv", t.toUtf8());
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(f, &s, &e, ReadChoices(), &q), qPrintable(e));
        QCOMPARE(int(s.points.size()), kTop + 1);
        for (int i = 0; i <= kTop; ++i) {
            QVERIFY2(std::abs(s.points[i].x - kX[i]) < 1e-5, qPrintable(QString::number(s.points[i].x)));
            QVERIFY(std::abs(s.points[i].n - quantityAt(i)) < 1e-4);
        }
        QVERIFY(q.taken.join(" ").contains("divided by the saturation pressure of each row"));
        ReadChoices bar;
        bar.pressure = PressureKind::Bar;
        QVERIFY2(readIsotherm(f, &s, &e, bar, &q), qPrintable(e));
        QVERIFY(std::abs(s.points[2].x - kX[2]) < 1e-5);
        QVERIFY2(std::abs(s.points[2].p0 - 0.92 * 750.0617) < 0.01 && std::abs(s.points[2].p - kX[2] * 0.92 * 750.0617) < 0.01, qPrintable(QString::number(s.points[2].p0)));
        // units in the names: kPa
        t.replace("P,P0,Amount", "P (kPa),P0 (kPa),Quantity adsorbed (cm3/g STP)");
        QVERIFY2(readIsotherm(file("abskpa.csv", t.toUtf8()), &s, &e, ReadChoices(), &q), qPrintable(e));
        QVERIFY(std::abs(s.points[2].x - kX[2]) < 1e-5 && std::abs(s.points[2].p0 - 0.92 * 7.500617) < 1e-3);
        // a pressure column and a unit chosen, no P₀: refused with the reason
        QString noP0 = "P,Amount\n";
        for (int i = 0; i <= kTop; ++i) noP0 += QStringLiteral("%1,%2\n").arg(kX[i], 0, 'f', 2).arg(quantityAt(i), 0, 'f', 6);
        QVERIFY(!readIsotherm(file("nop0.csv", noP0.toUtf8()), &s, &e, bar, &q));
        QVERIFY2(e.contains("no saturation pressure"), qPrintable(e));
    }
    void reviewHeaderlessWithPressureUnit() {   // (7) no names, a pressure unit chosen: no P₀, so refused, not read as P/P₀
        const QString f = file("bare.csv", "0.1,1\n0.2,2\n0.3,3\n");
        Sample s;
        QString e;
        OpenQuestion q;
        ReadChoices bar;
        bar.pressure = PressureKind::Bar;
        QVERIFY(!readIsotherm(f, &s, &e, bar, &q));
        QVERIFY2(e.startsWith("bare.csv: ") && e.contains("no saturation pressure, so P/P₀ is not known"), qPrintable(e));
        QVERIFY2(readIsotherm(f, &s, &e, ReadChoices(), &q), qPrintable(e));   // without the option: P/P₀, as before
        ReadChoices rel;
        rel.pressure = PressureKind::Relative;
        QVERIFY2(readIsotherm(f, &s, &e, rel, &q), qPrintable(e));
    }
    void reviewArgonKryptonPoreVolume() {   // (3) Ar: its own liquid density (1.395 g/cm³ at 87.3 K); Kr: no pore volume, said
        auto gasAif = [&](const QString& gas, double k) {
            return file(gas + ".aif", aifFile(QStringLiteral("    _adsorptive_name  %1\n    _exptl_temperature  %2\n    _units_pressure  Pa\n    _units_sorbed_amount  'cm3/g'\n")
                                                  .arg(gas).arg(k), 1).toUtf8());
        };
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(gasAif("argon", 87.3), &s, &e, ReadChoices(), &q), qPrintable(e));
        QVERIFY(std::abs(s.method.gas.density - 39.948 / (1.395 * 22414)) < 1e-9);
        QVERIFY2(q.taken.join(" ").contains("liquid density of argon, 1.395 g/cm³"), qPrintable(q.taken.join(" | ")));
        s.report.tpvAt = 0.99;
        Report r = computeReport(s);
        QVERIFY(r.tpv.ok);
        QVERIFY2(std::abs(r.tpv.volume - quantityAt(kTop) * 39.948 / (1.395 * 22414)) < 1e-9, qPrintable(QString::number(r.tpv.volume)));
        QVERIFY2(readIsotherm(gasAif("krypton", 77.3), &s, &e, ReadChoices(), &q), qPrintable(e));
        QCOMPARE(s.method.gas.density, 0.0);
        QVERIFY(q.taken.join(" ").contains("no pore volumes"));
        s.report.tpvAt = 0.99;
        r = computeReport(s);
        QVERIFY(!r.tpv.ok && !r.dr.ok);
        QVERIFY(r.bet.valid);   // the area stays
        // the note in calc's output
        QProcess p;
        p.start(CLI_PATH, {"calc", gasAif("argon", 87.3)});
        p.waitForFinished(60000);
        const QJsonObject o = QJsonDocument::fromJson(p.readAllStandardOutput()).object();
        QVERIFY2(o["notes"].toArray().first().toString().contains("liquid density of argon"), qPrintable(QJsonDocument(o).toJson()));
    }
    void reviewAifMissingP0() {   // (4) a row without P₀: the P₀ of the nearest row, never the whole table as P/P₀
        const QString head = "data_x\n_units_sorbed_amount cm3/g\nloop_\n_adsorp_pressure _adsorp_p0 _adsorp_amount\n";
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(file("gap.aif", (head + "0.1 0.5 2\n0.2 ? 3\n0.3 . 4\n").toUtf8()), &s, &e, ReadChoices(), &q), qPrintable(e));
        QCOMPARE(int(s.points.size()), 3);
        QVERIFY(std::abs(s.points[0].x - 0.2) < 1e-12 && std::abs(s.points[1].x - 0.4) < 1e-12 && std::abs(s.points[2].x - 0.6) < 1e-12);
        QVERIFY2(q.taken.join(" ").contains("2 point(s) have no saturation pressure"), qPrintable(q.taken.join(" | ")));
        QVERIFY(readIsotherm(file("gapfirst.aif", (head + "0.1 ? 2\n0.2 0.5 3\n").toUtf8()), &s, &e, ReadChoices(), &q));
        QVERIFY(std::abs(s.points[0].x - 0.2) < 1e-12);   // the row after
        QVERIFY(!readIsotherm(file("nonep0.aif", (head + "0.1 ? 2\n0.2 ? 3\n").toUtf8()), &s, &e, ReadChoices(), &q));   // truly none: said
        QVERIFY2(e.contains("no value in it"), qPrintable(e));
        QVERIFY2(readIsotherm(file("global.aif", ("data_x\n_units_sorbed_amount cm3/g\n_exptl_p0 0.5\n" + head.section('\n', 2) + "0.1 ? 2\n0.2 ? 3\n").toUtf8()),
                              &s, &e, ReadChoices(), &q), qPrintable(e));   // the file's own P₀ item
        QVERIFY(std::abs(s.points[1].x - 0.4) < 1e-12);
    }
    void reviewAifPressureUnitOption() {   // (5) --pressure-unit for an AIF without _units_pressure: pressures and P₀ in that unit
        const QString f = file("kpa.aif", "data_x\n_units_sorbed_amount cm3/g\nloop_\n_adsorp_pressure _adsorp_p0 _adsorp_amount\n10 50 2\n20 50 3\n");
        Sample s;
        QString e;
        OpenQuestion q;
        ReadChoices c;
        c.pressure = PressureKind::KPa;
        QVERIFY2(readIsotherm(f, &s, &e, c, &q), qPrintable(e));
        QVERIFY2(std::abs(s.points[0].p - 75.00617) < 1e-3 && std::abs(s.points[0].p0 - 375.03085) < 1e-3, qPrintable(QString::number(s.points[0].p)));
        QVERIFY(std::abs(s.points[0].x - 0.2) < 1e-12);
        // a unit the file names stays, and the notes say the option was not used
        const QString g = file("pa.aif", "data_x\n_units_pressure Pa\n_units_sorbed_amount cm3/g\nloop_\n_adsorp_pressure _adsorp_p0 _adsorp_amount\n10000 50000 2\n");
        QVERIFY2(readIsotherm(g, &s, &e, c, &q), qPrintable(e));
        QVERIFY(std::abs(s.points[0].p - 75.00617) < 1e-3);
        QVERIFY2(q.taken.join(" ").contains("read so, not as kPa"), qPrintable(q.taken.join(" | ")));
    }
    void reviewAifLoopByAnyTag() {   // (6) a loop whose first tag is not _adsorp_/_desorp_: found by its other tags
        const QString f = file("idx.aif", "data_x\n_units_pressure relative\n_units_sorbed_amount cm3/g\nloop_\n_adsorp_pressure _adsorp_amount\n0.1 1\n0.5 2\n"
                                          "loop_\n_idx _desorp_pressure _desorp_amount\n1 0.3 1.8\n2 0.05 0.9\n");
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(f, &s, &e, ReadChoices(), &q), qPrintable(e));
        QCOMPARE(int(s.points.size()), 4);
        QVERIFY(!s.points[1].desorption && s.points[2].desorption && s.points[3].desorption);
        QCOMPARE(s.points[3].x, 0.05);
    }
    void reviewOpenedKey() {   // (8) a changed file has another key (every point counts), the same name key
        Sample a;
        a.source = "x.csv", a.name = "x";
        for (int i = 0; i < kN; ++i) {
            Point p;
            p.x = kX[i], p.n = quantityAt(i), p.desorption = i > kTop;
            a.points << p;
        }
        Sample b = a;
        QCOMPARE(openedKey(a), openedKey(b));
        b.points[0].n = 9;   // the first value changed, count and last value the same
        QVERIFY(openedKey(a) != openedKey(b));
        QCOMPARE(openedNameKey(a), openedNameKey(b));
    }
    // ---------------------------------------------------------------- review 2027-01-02 (agy), synthetic inputs
    void reviewP0InheritsUnit() {   // (1) only P or only P₀ names a unit: the other has it; a chosen unit does not mix in
        struct Case {
            QString head;
            double fp, fp0, factor;
        };
        const Case cases[] = {{"Pressure (kPa),P0,Quantity (cm3/g STP)", 101.325, 101.325, 7.500617}, {"P,P0 (bar),Quantity (cm3/g STP)", 1.01325, 1.01325, 750.0617}};
        for (const auto& [head, fp, fp0, factor] : cases) {
            QString t = head + "\n";
            for (int i = 0; i <= kTop; ++i) t += QStringLiteral("%1,%2,%3\n").arg(kX[i] * fp, 0, 'f', 8).arg(fp0, 0, 'f', 5).arg(quantityAt(i), 0, 'f', 6);
            const QString f = file("onep.csv", t.toUtf8());
            for (PressureKind k : {PressureKind::Unset, PressureKind::Bar, PressureKind::KPa}) {
                ReadChoices c;
                c.pressure = k;
                Sample s;
                QString e;
                OpenQuestion q;
                QVERIFY2(readIsotherm(f, &s, &e, c, &q), qPrintable(head + ": " + e));
                QCOMPARE(int(s.points.size()), kTop + 1);
                QVERIFY2(std::abs(s.points[3].x - kX[3]) < 1e-6, qPrintable(head + ": " + QString::number(s.points[3].x)));
                QVERIFY2(std::abs(s.points[3].p0 - fp0 * factor) < 1e-3, qPrintable(head + ": " + QString::number(s.points[3].p0)));
            }
        }
    }
    void reviewTwoColumnsUnitNamed() {   // (2) "P/P0,Amount mmol g-1": read by name, converted once, with or without a unit chosen
        QString t = "P/P0,Amount mmol g-1\n";
        for (int i = 0; i <= kTop; ++i) t += QString::number(kX[i], 'f', 2) + "," + QString::number(quantityAt(i) / 22.414, 'f', 8) + "\n";
        const QString f = file("twomm.csv", t.toUtf8());
        for (AmountUnit a : {AmountUnit::Unset, AmountUnit::MmolPerG, AmountUnit::Cm3Stp}) {
            Sample s;
            QString e;
            OpenQuestion q;
            QVERIFY2(readIsotherm(f, &s, &e, ReadChoices{a, PressureKind::Unset}, &q), qPrintable(e));
            QVERIFY(!q.amount);
            QVERIFY2(std::abs(s.points[3].n - quantityAt(3)) < 1e-4, qPrintable(QString::number(s.points[3].n)));
        }
    }
    void reviewAifRelativeKeepsP0() {   // (3) "relative" chosen: a file with saturation pressures still divides by them
        const QString head = "data_x\n_units_sorbed_amount cm3/g\nloop_\n_adsorp_pressure _adsorp_p0 _adsorp_amount\n";
        ReadChoices rel;
        rel.pressure = PressureKind::Relative;
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(file("barp0.aif", (head + "0.10132 1.0132 2\n0.5066 1.0132 3\n").toUtf8()), &s, &e, rel, &q), qPrintable(e));
        QVERIFY2(std::abs(s.points[0].x - 0.1) < 1e-9 && std::abs(s.points[1].x - 0.5) < 1e-9, qPrintable(QString::number(s.points[0].x)));
        QVERIFY2(q.taken.join(" ").contains("divided by them"), qPrintable(q.taken.join(" | ")));
        QVERIFY2(readIsotherm(file("mmp0.aif", (head + "76 760 2\n380 760 3\n").toUtf8()), &s, &e, rel, &q), qPrintable(e));   // not refused
        QVERIFY(std::abs(s.points[1].x - 0.5) < 1e-9);
        // no saturation pressure at all: the pressures are P/P₀, as chosen
        QVERIFY2(readIsotherm(file("relnop0.aif", "data_x\n_units_sorbed_amount cm3/g\nloop_\n_adsorp_pressure _adsorp_amount\n0.1 2\n0.5 3\n"), &s, &e, rel, &q), qPrintable(e));
        QVERIFY(std::abs(s.points[1].x - 0.5) < 1e-12);
    }
    void reviewAifGlobalP0ForLoopWithout() {   // (4) a desorption table without P₀ beside an adsorption table with it: the file's P₀
        const QString loops = "loop_\n_adsorp_pressure _adsorp_p0 _adsorp_amount\n10 100 2\n50 100 3\n"
                              "loop_\n_desorp_pressure _desorp_amount\n40 2.9\n20 2.2\n";
        Sample s;
        QString e;
        OpenQuestion q;
        QVERIFY2(readIsotherm(file("mixp0.aif", ("data_x\n_units_pressure kPa\n_units_sorbed_amount cm3/g\n_exptl_p0 80\n" + loops).toUtf8()), &s, &e, ReadChoices(), &q),
                 qPrintable(e));
        QCOMPARE(int(s.points.size()), 4);
        QVERIFY(std::abs(s.points[1].x - 0.5) < 1e-12);   // the table's own P₀ stays
        QVERIFY2(s.points[2].desorption && std::abs(s.points[2].x - 0.5) < 1e-12 && std::abs(s.points[3].x - 0.25) < 1e-12, qPrintable(QString::number(s.points[2].x)));
        // no P₀ of the file's own: refused, and the reason is the table without P₀, not an empty column
        QVERIFY(!readIsotherm(file("mixnop0.aif", ("data_x\n_units_pressure kPa\n_units_sorbed_amount cm3/g\n" + loops).toUtf8()), &s, &e, ReadChoices(), &q));
        QVERIFY2(!e.contains("no value in it") && e.contains("_desorp_p0"), qPrintable(e));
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
