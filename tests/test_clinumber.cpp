// Numbers on the command line: a point or one comma as the decimal sign; anything else stops the command with
// a message naming the option. Synthetic values only.
#include "core/clinumber.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QtTest>

class TestCliNumber : public QObject {
    Q_OBJECT
    QJsonObject cli(const QStringList& a, int* code) {
        QProcess p;
        p.start(CLI_PATH, a);
        p.waitForFinished(60000);
        *code = p.exitCode();
        return QJsonDocument::fromJson(p.readAllStandardOutput()).object();
    }
private slots:
    void parse_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("ok");
        QTest::addColumn<double>("value");
        QTest::newRow("point") << "0.05" << true << 0.05;
        QTest::newRow("comma") << "0,05" << true << 0.05;
        QTest::newRow("negative comma") << "-1,5" << true << -1.5;
        QTest::newRow("spaces") << " 2,5 " << true << 2.5;
        QTest::newRow("exponent") << "1e-3" << true << 1e-3;
        QTest::newRow("whole") << "7" << true << 7.0;
        QTest::newRow("empty") << "" << false << 0.0;
        QTest::newRow("both signs") << "1,234.5" << false << 0.0;
        QTest::newRow("two commas") << "1,2,3" << false << 0.0;
        QTest::newRow("comma first") << ",5" << true << 0.5;   // as ".5" and "5."
        QTest::newRow("negative comma first") << "-,5" << true << -0.5;
        QTest::newRow("comma last") << "5," << true << 5.0;
        QTest::newRow("comma last, exponent") << "5,e1" << true << 50.0;
        QTest::newRow("comma alone") << "," << false << 0.0;
        QTest::newRow("comma exponent") << "1,5e3" << true << 1500.0;
        QTest::newRow("comma exponent sign") << "-2,5E-1" << true << -0.25;
        QTest::newRow("two decimals") << "2,50" << true << 2.5;
        QTest::newRow("four decimals") << "2,5000" << true << 2.5;
        QTest::newRow("three decimals, exponent") << "2,500e0" << true << 2.5;
        QTest::newRow("thousands?") << "2,500" << false << 0.0;
        QTest::newRow("thousands? negative") << "-1,000" << false << 0.0;
        QTest::newRow("leading zero, three decimals") << "0,005" << true << 0.005;   // a leading 0 is never thousands
        QTest::newRow("leading zero negative") << "-0,250" << true << -0.25;
        QTest::newRow("no whole part, three decimals") << ",500" << true << 0.5;
        QTest::newRow("four digits, three decimals") << "1234,500" << true << 1234.5;
        QTest::newRow("thousands? 999") << "999,999" << false << 0.0;
        QTest::newRow("no exponent digits") << "2,5e" << false << 0.0;
        QTest::newRow("word") << "abc" << false << 0.0;
        QTest::newRow("unit") << "0.1g" << false << 0.0;
        QTest::newRow("nan") << "nan" << false << 0.0;
        QTest::newRow("inf") << "inf" << false << 0.0;
    }
    void parse() {
        QFETCH(QString, text);
        QFETCH(bool, ok);
        QFETCH(double, value);
        double v = -99;
        QCOMPARE(clinum::parseNumber(text, &v), ok);
        if (ok) QCOMPARE(v, value);
        else QCOMPARE(v, -99.0);
    }
    void ranges() {
        double v = 0;
        int n = 0;
        QString why;
        QVERIFY(clinum::number("--bet", "0,3", &v, &why, 0, 1));
        QCOMPARE(v, 0.3);
        QVERIFY(!clinum::number("--bet", "1,3", &v, &why, 0, 1));
        QVERIFY2(why.contains("--bet") && why.contains("1,3"), qPrintable(why));
        QVERIFY(!clinum::positive("--mass", "0", &v, &why));
        QVERIFY2(why.contains("--mass"), qPrintable(why));
        QVERIFY(!clinum::positive("--mass", "0.1.2", &v, &why));
        QVERIFY(clinum::integer("--station", "6", &n, &why, 1, 6));
        QCOMPARE(n, 6);
        QVERIFY(!clinum::integer("--station", "7", &n, &why, 1, 6));
        QVERIFY(!clinum::integer("--station", "1,5", &n, &why, 1, 6));
        QVERIFY2(why.contains("--station") && why.contains("1,5"), qPrintable(why));
        QVERIFY(clinum::integer("--station", "6,0", &n, &why, 1, 6));   // whole, never rounded
        QCOMPARE(n, 6);
        QVERIFY(!clinum::integer("--station", "4294967297", &n, &why, 1, 6));
        // a JSON infinity or NaN is not a number, not "outside" the range
        for (double d : {std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
            QVERIFY(!clinum::jsonInteger("--station", QJsonValue(d), &n, &why, 1, 6));
            QVERIFY2(why.startsWith("--station: ") && why.contains("not a number") && !why.contains("outside"), qPrintable(why));
        }
    }
    void ambiguous() {   // a comma and exactly three digits: 2.5 or 2500?
        double v = 0;
        int n = 0;
        QString why;
        QVERIFY(!clinum::number("--x", "2,500", &v, &why));
        QCOMPARE(why, QString("--x: \"2,500\" is ambiguous: write 2.5 or 2500"));
        QVERIFY(!clinum::positive("--mass", "-1,000", &v, &why));
        QCOMPARE(why, QString("--mass: \"-1,000\" is ambiguous: write -1 or -1000"));
        QVERIFY(!clinum::integer("--station", "1,000", &n, &why, 1, 6));
        QVERIFY2(why.contains("ambiguous"), qPrintable(why));
        int code = -1;
        const QJsonObject o = cli({"shadow", "degas", "--stages", "60 10 1,000", "--station", "1"}, &code);
        QCOMPARE(code, 2);
        QCOMPARE(o["error"].toString(), QString("--stages: \"1,000\" is ambiguous: write 1 or 1000"));
    }
    void degasStagesOnTheCommandLine() {   // the same command with a decimal comma; a mistyped number stops it
        int code = -1;
        QJsonObject o = cli({"shadow", "degas", "--stages", "60 10 150; 120 5 45", "--station", "2"}, &code);
        QCOMPARE(code, 0);
        const QString plain = o["command"].toString();
        QCOMPARE(plain, QString("DEG1260 10 150 120 5 45 "));
        o = cli({"shadow", "degas", "--stages", "60 10 150; 120 5,0 45", "--station", "2"}, &code);
        QCOMPARE(code, 0);
        QCOMPARE(o["command"].toString(), plain);
        o = cli({"shadow", "degas", "--stages", "60 10 150; 120 5.0,0 45", "--station", "2"}, &code);
        QVERIFY(code != 0);
        QVERIFY(!o["ok"].toBool());
        QVERIFY2(o["error"].toString().contains("--stages") && o["error"].toString().contains("5.0,0"), qPrintable(o["error"].toString()));
        o = cli({"shadow", "degas", "--stages", "60 10 150", "--station", "x"}, &code);
        QVERIFY(code != 0);
        QVERIFY(o["error"].toString().contains("--station"));
    }
    void betRangeOnTheCommandLine() {   // a synthetic BET isotherm (vm 100 cm³/g, C 80)
        QTemporaryDir dir;
        QFile f(dir.filePath("iso.csv"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("P/P0,Q\n");
        for (double x = 0.02; x < 0.9; x += 0.04) f.write(QByteArray::number(x) + ',' + QByteArray::number(100 * 80 * x / ((1 - x) * (1 - x + 80 * x))) + '\n');
        f.close();
        int code = -1;
        const QJsonObject point = cli({"calc", f.fileName(), "--bet", "0.06", "0.26", "--mass", "0.25"}, &code);
        QCOMPARE(code, 0);
        const QJsonObject comma = cli({"calc", f.fileName(), "--bet", "0,06", "0,26", "--mass", "0,25"}, &code);
        QCOMPARE(code, 0);
        QCOMPARE(comma, point);
        QJsonObject o = cli({"calc", f.fileName(), "--bet", "0,06", "0,2,6"}, &code);
        QVERIFY(code != 0);
        QVERIFY2(o["error"].toString().contains("--bet") && o["error"].toString().contains("0,2,6"), qPrintable(o["error"].toString()));
        o = cli({"calc", f.fileName(), "--bet", "0.3", "0.1"}, &code);
        QVERIFY(code != 0);
        o = cli({"calc", f.fileName(), "--mass", "abc"}, &code);
        QVERIFY(code != 0);
        QVERIFY(o["error"].toString().contains("--mass"));
    }
    // every option is checked before a folder is made, a file read or written, or the simulator connected
    void optionsCheckedFirst() {
        QTemporaryDir dir;
        const QString root = dir.filePath("data"), out = dir.filePath("start.bin"), smp = dir.filePath("none.json");
        const QList<QStringList> refused{
            {"simulate", "--data-root", root, "--mass", "abc"},
            {"simulate", "--data-root", root, "--mass"},
            {"simulate", "--data-root", root, "--mass", "--name", "x"},
            {"simulate", "--data-root", root, "--mass", "0.1", "--mass", "0.2"},
            {"simulate", "--data-root", root, "--method", "fast"},
            {"simulate", "--data-root", root, "--mass", "1e-50"},
            {"simulate", "--data-root", root, "--mass", "1e40"},
            {"simulate", "--data-root", root, "--nmae", "x"},
            {"simulate", "--data-root", root, "--name", ""},
            {"version", "--unknown"},
            {"--version", "--unknown"},
            {"shadow", "build", "--smp", "", "--out", out},
            {"shadow", "build", "--smp", smp, "--out", out, "--al"},
            {"shadow", "degas", "--stages", "450 0 10000", "--station", "1"},
            {"shadow", "degas", "--stages", "450 10 10", "--station", "1"},
            {"shadow", "degas", "--stages", "60 0 10", "--station", "1"},
            {"shadow", "degas", "--stages", "60 60 10", "--station", "1"},
            {"shadow", "degas", "--stages", "60 10 10000", "--station", "1"},
            {"shadow", "degas", "--stages", "60 10 10", "--station"},
            {"shadow", "degas", "--stages", "60 10 10", "--stages", "60 10 10"},
            {"shadow", "build", "--smp", smp, "--mass", "0.1", "--mass", "abc", "--out", out},
            {"shadow", "build", "--smp", smp, "--mass", "1e-50", "--out", out},
            {"shadow", "build", "--smp", smp, "--port", "--out", out},
            {"shadow", "build", "--smp", smp, "--out", out, "--port"},
            {"shadow", "build", "--smp", smp, "--port", "4", "--out", out},
            {"calc", smp, "--bet", "0.05", "--mass", "1"},
            {"calc", smp, "--mass", "-1"},
            {"calc", smp, "--mass", "0.1", "--mass", "0.2"}};
        for (const QStringList& a : refused) {
            int code = -1;
            const QJsonObject o = cli(a, &code);
            QVERIFY2(code == 2 && !o["ok"].toBool() && o["error"].toString().startsWith("--"), qPrintable(a.join(' ') + ": " + QString::number(code) + " " + o["error"].toString()));
            QVERIFY2(!QFileInfo::exists(root) && !QFileInfo::exists(out), qPrintable(a.join(' ') + ": something was made"));
        }
        // the limits themselves are still taken; a valid simulated run still runs
        int code = -1;
        QCOMPARE(cli({"shadow", "degas", "--stages", "20 50 9999; 400 0,5 0", "--station", "6"}, &code)["ok"].toBool(), true);
        QCOMPARE(code, 0);
        QCOMPARE(cli({"version"}, &code)["ok"].toBool(), true);
        QCOMPARE(code, 0);
        // a negative number is a value, not an option: refused by its own limit, naming --mass
        const QJsonObject neg = cli({"calc", smp, "--mass", "-0,5"}, &code);
        QVERIFY2(code == 2 && neg["error"].toString().contains("--mass") && !neg["error"].toString().contains("missing"), qPrintable(neg["error"].toString()));
    }
};

QTEST_GUILESS_MAIN(TestCliNumber)
#include "test_clinumber.moc"
