// LibreSorbCLI: the calculations, .SMP import and a simulated analysis from the command line. Output is JSON.
//
//   LibreSorbCLI calc FILE [--bet LO HI] [--t-curve NAME] [--bjh adsorption|desorption] [--bjh-model halsey|harkins-jura|kjs] [--mass G]
//        FILE: a sample (.json), a TriStar sample file (.SMP), the TriStar software's report
//              saved as Excel file (.XLS, .xlsx) or a CSV with columns P/P0, quantity (cm³/g STP)
//              [, branch]; prints BET, Langmuir, t-plot, total pore volume and BJH
//        [--nldft auto|carbon-slit-eq|carbon-slit-ads|silica-cyl-eq|silica-cyl-ads] [--nldft-branch adsorption|desorption]
//        [--material carbon|silica|oxide|zeolite|mof|clay|iron-oxide|mineral|cellulose|polymer|other]
//              adds the NLDFT pore-size distribution (also without --nldft when the isotherm suits it)
//   LibreSorbCLI import FILE.SMP|REPORT.XLS|REPORT.xlsx [--out SAMPLE.json]
//   LibreSorbCLI simulate [--name NAME] [--mass G] [--method bet|full] [--data-root DIR]
//        runs a whole analysis on the simulator (in simulated time) and prints its results
//   LibreSorbCLI shadow build --smp FILE.SMP [--smp FILE2.SMP …] [--port 1-3 …] [--mass G] [--out MSG.bin]
//        the start message LibreSorb would send for the samples, one per port (ports 1, 2, 3 unless --port is given
//        once per file); not sent: nothing here opens a port
//   LibreSorbCLI shadow compare --smp FILE.SMP [--smp …] (--script MSG.bin | --recording SESSION) [--dir out] [--all]
//        compares it, field by field, with the one the instrument's own software sent (a recording: a LibreTap or
//        Tick session folder, its events.jsonl, or a LibreSorb traffic log); a start for several ports takes one
//        --smp per port, in port order; also lists the other control messages and degas commands in the recording
//        with LibreSorb's own version of each
//   LibreSorbCLI shadow degas --stages "60 10 150; 120 5 45" --station 1-6   (temperature °C, rate °C/min, soak min)
#include "core/tristarreport.h"
#include "core/clinumber.h"
#include "core/commands.h"
#include "qtcompat.h"
#include "core/smartprep.h"
#include "core/report.h"
#include "core/session.h"
#include "core/smp.h"

#include "gui/remoteclient.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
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

static QStringList opts(const QStringList& a, const QString& name) {
    QStringList v;
    for (int i = 0; i + 1 < a.size(); ++i)
        if (a[i] == name) v << a[i + 1];
    return v;
}

// Bytes from a recording: (time, bytes) of one direction. LibreTap/Tick sessions (events.jsonl, kind "data") and
// LibreSorb traffic logs (device, dir, hex) both have t, dir and hex.
static QVector<QPair<double, QByteArray>> readRecording(const QString& path0, const QString& dir, const QString& device,
                                                        QString* e) {
    QString path = path0;
    if (QFileInfo(path).isDir()) path += "/events.jsonl";
    QFile f(path);
    QVector<QPair<double, QByteArray>> out;
    if (!f.open(QIODevice::ReadOnly)) {
        *e = "can't read " + path;
        return out;
    }
    while (!f.atEnd()) {
        const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
        if (o.contains("kind") && o["kind"].toString() != "data") continue;
        if (!device.isEmpty() && o.contains("device") && o["device"].toString() != device) continue;
        if (o["dir"].toString() != dir) continue;
        out << qMakePair(o["t"].toDouble(), QByteArray::fromHex(o["hex"].toString().toLatin1()));
    }
    return out;
}

static QJsonObject compareJson(const cmd::ScriptCompare& c, bool all) {
    QJsonArray fields;
    for (const cmd::FieldDiff& f : c.fields) {
        if (!all && f.kind == cmd::FieldDiff::Same) continue;
        static const char* k[] = {"same", "different", "ignored", "missing"};
        fields.append(QJsonObject{{"where", f.where}, {"field", f.name}, {"libresorb", f.ours}, {"recorded", f.theirs}, {"result", k[f.kind]}});
    }
    int same = 0;
    for (const cmd::FieldDiff& f : c.fields) same += f.kind == cmd::FieldDiff::Same;
    return {{"same_sequence", c.sameSequence}, {"libresorb_sequence", c.oursSeq}, {"recorded_sequence", c.theirsSeq},
            {"fields_same", same}, {"fields", fields}, {"fixed_bytes_same", c.fixedSame},
            {"fixed_bytes_different", c.fixedDifferent}, {"fixed_byte_differences", QJsonArray::fromStringList(c.fixedDiffs)},
            {"differences", c.differences()}};
}

static int shadow(const QStringList& a) {
    const QString sub = a.value(1);
    if (sub == "degas") {
        DegasMethod m;
        m.stages.clear();
        for (const QString& st : opt(a, "--stages").split(';', qtcompat::SkipEmpty)) {
            const QStringList v = st.simplified().split(' ');
            if (v.size() != 3) return print(fail("--stages: three numbers per stage (°C, °C/min, min)"));
            DegasStage d{0, 0, 0};
            QString why;
            if (!clinum::number("--stages", v[0], &d.temp, &why, 0, 500) || !clinum::number("--stages", v[1], &d.rate, &why, 0, 100) ||
                !clinum::number("--stages", v[2], &d.soak, &why, 0, 100000))
                return print(fail(why));
            m.stages << d;
        }
        if (m.stages.isEmpty() || m.stages.size() > 5) return print(fail("--stages: 1 to 5 stages"));
        int station = 1;
        QString why;
        if (!clinum::integer("--station", opt(a, "--station", "1"), &station, &why, 1, 6)) return print(fail(why));
        const QByteArray c = cmd::degasCommand(station, m);
        return print({{"ok", true}, {"sent", false}, {"command", QString::fromLatin1(c)},
                      {"bytes", QString::fromLatin1(smartprep::frame('0', c))}});
    }
    QVector<Sample> samples;
    QString e;
    if (opt(a, "--smp").isEmpty()) return print(fail("--smp FILE.SMP: the sample whose start is built"));
    for (const QString& f : opts(a, "--smp")) {
        Sample one;
        if (!(f.endsWith(".json", Qt::CaseInsensitive) ? Sample::load(f, &one, &e) : readInstrumentFile(f, &one, &e, false))) return print(fail(e));
        samples << one;
    }
    if (samples.size() > 3) return print(fail("at most three samples (ports 1–3)"));
    const Sample& s = samples[0];
    double massOpt = 0;
    if (a.contains("--mass") && !clinum::positive("--mass", opt(a, "--mass"), &massOpt, &e)) return print(fail(e));
    auto runsFor = [&](const QVector<int>& ports) {
        QVector<cmd::PortRun> runs;
        for (int i = 0; i < samples.size(); ++i)
            runs << cmd::PortRun{ports.value(i, i + 1), samples[i].method, massOpt > 0 ? massOpt : samples[i].mass()};
        return runs;
    };
    if (sub == "build") {
        QVector<int> ports;
        for (const QString& p : opts(a, "--port")) {
            int port = 0;
            if (!clinum::integer("--port", p, &port, &e, 1, 3)) return print(fail(e));
            ports << port;
        }
        if (!ports.isEmpty() && ports.size() != samples.size())
            return print(fail(QStringLiteral("give one --port per sample (%1 samples, %2 ports)").arg(samples.size()).arg(ports.size())));
        const QVector<cmd::PortRun> runs = runsFor(ports);
        const QString bad = cmd::checkStart(runs);
        const QVector<cmd::Record> r = cmd::buildScript(runs);
        const QByteArray msg = QByteArray(1, char(cmd::kConditions)) + cmd::scriptBytes(r);
        QJsonArray recs, portList;
        for (const cmd::Record& x : r)
            recs.append(QJsonObject{{"op", cmd::opName(x.op)}, {"length", x.data.size()}, {"hex", cmd::hex(x.data, 32)}});
        for (const cmd::PortRun& x : runs) portList.append(QJsonObject{{"port", x.port}, {"mass_g", x.mass}});
        if (!opt(a, "--out").isEmpty()) {
            QFile f(opt(a, "--out"));
            if (!f.open(QIODevice::WriteOnly) || f.write(msg) != msg.size()) return print(fail("can't write " + opt(a, "--out")));
        }
        return print({{"ok", true}, {"sent", false}, {"ports", portList}, {"startable", bad.isEmpty()}, {"problem", bad},
                      {"length", msg.size()}, {"records", recs}, {"then", cmd::hex(cmd::startMessage())}});
    }
    if (sub != "compare") return print(fail("shadow build | compare | degas"));
    const bool all = a.contains("--all");
    QVector<QByteArray> scripts;
    QJsonArray others, degas;
    if (!opt(a, "--script").isEmpty()) {
        QFile f(opt(a, "--script"));
        if (!f.open(QIODevice::ReadOnly)) return print(fail("can't read " + opt(a, "--script")));
        scripts << f.readAll();
    } else if (!opt(a, "--recording").isEmpty()) {
        const QString dir = opt(a, "--dir", "out");
        const auto tri = readRecording(opt(a, "--recording"), dir, "tristar", &e);
        if (!e.isEmpty()) return print(fail(e));
        for (const cmd::Message& m : cmd::decodeTristar(tri)) {
            const quint8 type = quint8(m.data[0]);
            if (type == 0x00 || type == 0x12 || type == 0x04) continue;   // status, log and version requests
            if (type == cmd::kConditions) {
                scripts << m.data;
                continue;
            }
            QJsonObject o{{"t", m.t}, {"channel", m.channel}, {"recorded", cmd::hex(m.data)}};
            if (type >= cmd::kSkip && type <= cmd::kCancel && m.data.size() >= 2) {
                static const char* names[] = {"skip", "suspend", "resume", "cancel"};
                // the recorded byte is a port mask (1, 2, 4 and their sums): rebuilt from LibreSorb's mask per port
                const quint8 mask = quint8(m.data[1]);
                QByteArray ours = cmd::portMessage(type, 1);
                ours[1] = 0;
                for (int p = 1; p <= 3; ++p)
                    if (mask & cmd::portMask(p)) ours[1] = char(quint8(ours[1]) | cmd::portMask(p));
                o["command"] = names[type - cmd::kSkip];
                o["libresorb"] = cmd::hex(ours);
                o["same"] = ours == m.data;
            } else if (type == cmd::kStart) {
                o["command"] = "start";
                o["libresorb"] = cmd::hex(cmd::startMessage());
                o["same"] = m.data == cmd::startMessage();
            }
            others.append(o);
        }
        const auto sp = readRecording(opt(a, "--recording"), dir, "smartprep", &e);
        for (const cmd::Command& c : cmd::decodeSmartprep(sp)) {
            if (!c.text.startsWith("DEG") && !c.text.startsWith("SKP") && !c.text.startsWith("CAN")) continue;
            QJsonObject o{{"t", c.t}, {"recorded", QString::fromLatin1(c.text)}};
            int station = 0;
            DegasMethod dm;
            if (cmd::parseDegas(c.text, &station, &dm)) {
                const QByteArray ours = cmd::degasCommand(station, s.degas);
                o["station"] = station;
                o["libresorb_from_sample"] = QString::fromLatin1(ours);
                o["same"] = ours == c.text;
            } else {
                const QByteArray ours = cmd::stationCommand(c.text.left(3).constData(), c.text.mid(3, 1).toInt() + 1);
                o["libresorb"] = QString::fromLatin1(ours);
                o["same"] = ours == c.text;
            }
            degas.append(o);
        }
    } else {
        return print(fail("--script MSG.bin or --recording SESSION"));
    }
    QJsonArray starts;
    for (const QByteArray& theirs : scripts) {
        const QVector<int> ports = cmd::scriptPorts(theirs);   // the ports the recorded start is for
        QJsonArray pl;
        for (int p : ports) pl.append(p);
        if (ports.size() != samples.size()) {   // one sample file per recorded port, in port order
            starts.append(QJsonObject{{"ports", pl}, {"identical", false}, {"same_apart_from_unused_slots", false},
                                      {"problem", QStringLiteral("the recorded start is for %1 port(s); %2 sample file(s) given")
                                                      .arg(ports.size()).arg(samples.size())}});
            continue;
        }
        const QByteArray ours = cmd::conditionsMessage(runsFor(ports));
        const cmd::ScriptCompare c = cmd::compareScripts(ours, theirs);
        QJsonObject o = compareJson(c, all);
        o["ports"] = pl;
        o["identical"] = ours == theirs;
        o["same_apart_from_unused_slots"] = c.differences() == 0;
        starts.append(o);
    }
    return print({{"ok", true}, {"sample", s.name}, {"mass_g", s.mass()}, {"starts", starts}, {"other_commands", others},
                  {"degas_commands", degas}});
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("LibreSorb");
    QCoreApplication::setApplicationVersion(LIBRESORB_VERSION);
    if (QCoreApplication::arguments().value(1) == "--remote") return sorbRemote(QCoreApplication::arguments().mid(2));
    const QStringList a = app.arguments().mid(1);
    const QString cmd = a.value(0);
    if (cmd == "shadow") return shadow(a);
    if (cmd == "version" || cmd == "--version") return print({{"ok", true}, {"version", LIBRESORB_VERSION}});
    if (cmd == "calc" && a.size() >= 2) {
        Sample s;
        QString e;
        if (!readIsotherm(a[1], &s, &e)) return print(fail(e));
        const int b = int(a.indexOf("--bet"));
        if (b >= 0) {
            if (b + 2 >= a.size()) return print(fail("--bet: two numbers, LO and HI (P/P0)"));
            double lo = 0, hi = 0;
            if (!clinum::number("--bet", a[b + 1], &lo, &e, 0, 1) || !clinum::number("--bet", a[b + 2], &hi, &e, 0, 1)) return print(fail(e));
            if (!(lo < hi)) return print(fail(QStringLiteral("--bet: LO (%1) must be below HI (%2)").arg(a[b + 1], a[b + 2])));
            s.report.betLo = lo;
            s.report.betHi = hi;
        }
        s.report.tCurve = opt(a, "--t-curve", s.report.tCurve);
        s.report.bjhBranch = opt(a, "--bjh", s.report.bjhBranch);
        s.report.bjhCurve = opt(a, "--bjh-model", s.report.bjhCurve);
        if (a.contains("--mass")) {
            if (!clinum::positive("--mass", opt(a, "--mass"), &s.massBefore, &e)) return print(fail(e));
            s.massDegassed = NAN;
        }
        s.report.nldftKernel = opt(a, "--nldft", s.report.nldftKernel);
        s.report.nldftBranch = opt(a, "--nldft-branch", s.report.nldftBranch);
        s.material = opt(a, "--material", s.material);
        const Report rep = computeReport(s);
        if (!rep.hasData()) return print(fail(a[1] + ": no adsorption points. Expected is an isotherm with its adsorption branch."));
        QJsonObject o = reportJson(s, rep);
        if (a.contains("--nldft") || rep.iupac.suited.contains("NLDFT")) o["nldft"] = nldftJson(computeNldft(s, rep));
        o["ok"] = true;
        return print(o);
    }
    if (cmd == "import" && a.size() >= 2) {
        Sample s;
        QString e;
        if (!readInstrumentFile(a[1], &s, &e)) return print(fail(e));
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
        if (!clinum::positive("--mass", opt(a, "--mass", "0.1"), &s.massBefore, &e)) return print(fail(e));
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
               "       LibreSorbCLI import FILE.SMP|REPORT.XLS|REPORT.xlsx [--out SAMPLE.json]\n"
               "       LibreSorbCLI simulate [--name NAME] [--mass G] [--method bet|full] [--data-root DIR]\n"
               "       LibreSorbCLI shadow build --smp FILE.SMP [--smp …] [--port 1-3 …] [--mass G] [--out MSG.bin]\n"
               "       LibreSorbCLI shadow compare --smp FILE.SMP [--smp …] (--script MSG.bin | --recording SESSION) [--dir out] [--all]\n"
               "       LibreSorbCLI shadow degas --stages \"60 10 150; 120 5 45\" --station 1-6\n"
               "       LibreSorbCLI version\n"
               "  Numbers: a point or one comma as the decimal sign (0.05 or 0,05); --stages: stages separated by ';',\n"
               "  numbers in a stage by spaces. Anything that is not a number stops the command.\n"
               "       LibreSorbCLI --remote COMMAND   (drives the open window; --remote help lists the commands)\n",
               stderr);
    return 2;
}
