// LibreSorbCLI: the calculations, .SMP import and a simulated analysis from the command line. Output is JSON.
//
//   LibreSorbCLI calc FILE [--bet LO HI] [--t-curve NAME] [--bjh adsorption|desorption] [--bjh-model halsey|harkins-jura|kjs] [--mass G]
//        FILE: a sample (.json), a TriStar sample file (.SMP) or a CSV with columns P/P0, quantity (cm³/g STP)
//              [, branch]; prints BET, Langmuir, t-plot, total pore volume and BJH
//        [--nldft auto|carbon-slit-eq|carbon-slit-ads|silica-cyl-eq|silica-cyl-ads] [--nldft-branch adsorption|desorption]
//        [--material carbon|silica|oxide|zeolite|mof|clay|iron-oxide|mineral|cellulose|polymer|other]
//              adds the NLDFT pore-size distribution (also without --nldft when the isotherm suits it)
//   LibreSorbCLI import FILE.SMP [--out SAMPLE.json]
//   LibreSorbCLI simulate [--name NAME] [--mass G] [--method bet|full] [--data-root DIR]
//        runs a whole analysis on the simulator (in simulated time) and prints its results
#include "core/report.h"
#include "core/session.h"
#include "core/smp.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cstdio>

using namespace sorb;

static int print(const QJsonObject& o) {
    std::fputs(QJsonDocument(o).toJson(QJsonDocument::Compact).constData(), stdout);
    std::fputs("\n", stdout);
    return o["ok"].toBool() ? 0 : 1;
}

static QJsonObject fail(const QString& e) { return {{"ok", false}, {"error", e}}; }

static QString opt(const QStringList& a, const QString& name, const QString& def = {}) {
    const int i = int(a.indexOf(name));
    return i >= 0 && i + 1 < a.size() ? a[i + 1] : def;
}

static bool loadAny(const QString& path, Sample* s, QString* e) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "smp") return smp::read(path, s, e);
    if (suffix == "json") return Sample::load(path, s, e);
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *e = "can't read " + path;
        return false;
    }
    *s = Sample();
    s->name = QFileInfo(path).completeBaseName();
    s->massBefore = NAN;   // not in the file: --mass
    bool des = false, marked = false;
    while (!f.atEnd()) {
        const QStringList c = QString::fromUtf8(f.readLine()).trimmed().split(QRegularExpression("[,;\t ]+"));
        bool ok1 = false, ok2 = false;
        if (c.size() < 2) continue;
        const double x = c[0].toDouble(&ok1), n = c[1].toDouble(&ok2);
        if (!ok1 || !ok2) continue;
        if (c.size() > 2) {
            des = c[2].startsWith("d", Qt::CaseInsensitive);
            marked = true;
        }
        Point p;
        p.x = x;
        p.n = n;
        p.p = x * 760.0;
        p.desorption = des;
        s->points << p;
    }
    if (!marked && !s->points.isEmpty()) {   // unmarked: desorption is everything after the highest P/P0
        int top = 0;
        for (int i = 1; i < s->points.size(); ++i)
            if (s->points[i].x > s->points[top].x) top = i;
        for (int i = 0; i < s->points.size(); ++i) s->points[i].desorption = i > top;
    }
    return true;
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("LibreSorb");
    QCoreApplication::setApplicationVersion(LIBRESORB_VERSION);
    const QStringList a = app.arguments().mid(1);
    const QString cmd = a.value(0);
    if (cmd == "version" || cmd == "--version") return print({{"ok", true}, {"version", LIBRESORB_VERSION}});
    if (cmd == "calc" && a.size() >= 2) {
        Sample s;
        QString e;
        if (!loadAny(a[1], &s, &e)) return print(fail(e));
        const int b = int(a.indexOf("--bet"));
        if (b >= 0 && b + 2 < a.size()) {
            s.report.betLo = a[b + 1].toDouble();
            s.report.betHi = a[b + 2].toDouble();
        }
        s.report.tCurve = opt(a, "--t-curve", s.report.tCurve);
        s.report.bjhBranch = opt(a, "--bjh", s.report.bjhBranch);
        s.report.bjhCurve = opt(a, "--bjh-model", s.report.bjhCurve);
        if (a.contains("--mass")) {
            s.massBefore = opt(a, "--mass").toDouble();
            s.massDegassed = NAN;
        }
        s.report.nldftKernel = opt(a, "--nldft", s.report.nldftKernel);
        s.report.nldftBranch = opt(a, "--nldft-branch", s.report.nldftBranch);
        s.material = opt(a, "--material", s.material);
        const Report rep = computeReport(s);
        QJsonObject o = reportJson(s, rep);
        if (a.contains("--nldft") || rep.iupac.suited.contains("NLDFT")) o["nldft"] = nldftJson(computeNldft(s, rep));
        o["ok"] = true;
        return print(o);
    }
    if (cmd == "import" && a.size() >= 2) {
        Sample s;
        QString e;
        if (!smp::read(a[1], &s, &e)) return print(fail(e));
        const QString out = opt(a, "--out");
        if (!out.isEmpty()) {
            s.path = out;
            if (!s.save(&e)) return print(fail(e));
        }
        QJsonObject o = s.toJson();
        o["ok"] = true;
        return print(o);
    }
    if (cmd == "simulate") {
        QTemporaryDir tmp;
        const QString root = opt(a, "--data-root", tmp.path());
        Session session(root);
        QString e;
        if (!session.connectInstruments("sim", "sim", &e)) return print(fail(e));
        Sample s = session.newSample(opt(a, "--name", "simulated sample"));
        s.massBefore = opt(a, "--mass", "0.1").toDouble();
        s.method = opt(a, "--method", "full") == "bet" ? AnalysisMethod::betSixPoint() : AnalysisMethod::fullIsotherm();
        if (!session.startAnalysis(s, 1, &e)) return print(fail(e));
        for (int i = 0; i < 2000 && session.sampleOnPort(1) == s.id; ++i) {
            session.advanceSimulation(600);
            Sample live;
            if (!session.liveSample(s.id, &live)) break;
        }
        Sample done;
        if (!session.findSample(s.id, &done) || done.status != Status::Complete) return print(fail("the simulated analysis did not finish"));
        QJsonObject o = reportJson(done, computeReport(done));
        o["ok"] = true;
        o["file"] = done.path;
        return print(o);
    }
    std::fputs("usage: LibreSorbCLI calc FILE [--bet LO HI] [--t-curve NAME] [--bjh adsorption|desorption] [--bjh-model halsey|harkins-jura|kjs] [--mass G]\n"
               "                         [--nldft auto|KERNEL] [--nldft-branch adsorption|desorption] [--material ID]\n"
               "       LibreSorbCLI import FILE.SMP [--out SAMPLE.json]\n"
               "       LibreSorbCLI simulate [--name NAME] [--mass G] [--method bet|full] [--data-root DIR]\n"
               "       LibreSorbCLI version\n",
               stderr);
    return 2;
}
