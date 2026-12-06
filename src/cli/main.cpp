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
//   LibreSorbCLI shadow build --smp FILE.SMP [--port 1-3] [--mass G] [--layout pc|vm] [--out MSG.bin]
//        the start message LibreSorb would send for that sample (not sent: nothing here opens a port)
//   LibreSorbCLI shadow compare --smp FILE.SMP (--script MSG.bin | --recording SESSION) [--dir out] [--all]
//        compares it, field by field, with the one the instrument's own software sent (a recording: a LibreTap or
//        Tick session folder, its events.jsonl, or a LibreSorb traffic log); also lists the other control messages
//        and degas commands in the recording with LibreSorb's own version of each
//   LibreSorbCLI shadow degas --stages "60 10 150; 120 5 45" --station 1-6   (temperature °C, rate °C/min, soak min)
#include "core/commands.h"
#include "core/smartprep.h"
#include "core/report.h"
#include "core/session.h"
#include "core/smp.h"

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
        for (const QString& st : opt(a, "--stages").split(';', Qt::SkipEmptyParts)) {
            const QStringList v = st.simplified().split(' ');
            if (v.size() != 3) return print(fail("--stages: three numbers per stage (°C, °C/min, min)"));
            m.stages << DegasStage{v[0].toDouble(), v[1].toDouble(), v[2].toDouble()};
        }
        if (m.stages.isEmpty() || m.stages.size() > 5) return print(fail("--stages: 1 to 5 stages"));
        const int station = opt(a, "--station", "1").toInt();
        const QByteArray c = cmd::degasCommand(station, m);
        return print({{"ok", true}, {"sent", false}, {"command", QString::fromLatin1(c)},
                      {"bytes", QString::fromLatin1(smartprep::frame('0', c))}});
    }
    Sample s;
    QString e;
    if (opt(a, "--smp").isEmpty()) return print(fail("--smp FILE.SMP: the sample whose start is built"));
    if (!loadAny(opt(a, "--smp"), &s, &e)) return print(fail(e));
    double mass = opt(a, "--mass").isEmpty() ? s.mass() : opt(a, "--mass").toDouble();
    if (sub == "build") {
        const int port = opt(a, "--port", "1").toInt();
        const cmd::Layout layout = opt(a, "--layout") == "vm" ? cmd::kLayoutVm : cmd::kLayoutPc;
        const QVector<cmd::Record> r = cmd::buildScript(s.method, mass, port, layout);
        const QByteArray msg = QByteArray(1, char(cmd::kConditions)) + cmd::scriptBytes(r);
        QJsonArray recs;
        for (const cmd::Record& x : r)
            recs.append(QJsonObject{{"op", cmd::opName(x.op)}, {"length", x.data.size()}, {"hex", cmd::hex(x.data, 32)}});
        if (!opt(a, "--out").isEmpty()) {
            QFile f(opt(a, "--out"));
            if (!f.open(QIODevice::WriteOnly) || f.write(msg) != msg.size()) return print(fail("can't write " + opt(a, "--out")));
        }
        return print({{"ok", true}, {"sent", false}, {"port", port}, {"mass_g", mass}, {"length", msg.size()}, {"records", recs},
                      {"then", cmd::hex(cmd::startMessage())}});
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
                const QByteArray ours = cmd::portMessage(type, quint8(m.data[1]));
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
        int port = 1;   // the port the recorded start is for: its port-state record
        for (const cmd::Record& r : cmd::parseScript(theirs))
            if (r.op == 0x08 && r.data.size() == 3) {
                for (int i = 0; i < 3; ++i)
                    if (r.data[i] == 3) port = i + 1;
                break;
            }
        // both record layouts (instrument PC, virtual machine): the one that fits the recording better
        cmd::ScriptCompare best;
        QByteArray ours;
        for (cmd::Layout l : {cmd::kLayoutPc, cmd::kLayoutVm}) {
            const QByteArray o = cmd::conditionsMessage(s.method, mass, port, l);
            const cmd::ScriptCompare c = cmd::compareScripts(o, theirs, l);
            if (ours.isEmpty() || c.differences() < best.differences()) {
                best = c;
                ours = o;
            }
        }
        QJsonObject o = compareJson(best, all);
        o["layout"] = cmd::layoutName(best.layout);
        o["port"] = port;
        o["identical"] = ours == theirs;
        starts.append(o);
    }
    return print({{"ok", true}, {"sample", s.name}, {"mass_g", mass}, {"starts", starts}, {"other_commands", others},
                  {"degas_commands", degas}});
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("LibreSorb");
    QCoreApplication::setApplicationVersion(LIBRESORB_VERSION);
    const QStringList a = app.arguments().mid(1);
    const QString cmd = a.value(0);
    if (cmd == "shadow") return shadow(a);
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
               "       LibreSorbCLI shadow build --smp FILE.SMP [--port 1-3] [--mass G] [--layout pc|vm] [--out MSG.bin]\n"
               "       LibreSorbCLI shadow compare --smp FILE.SMP (--script MSG.bin | --recording SESSION) [--dir out] [--all]\n"
               "       LibreSorbCLI shadow degas --stages \"60 10 150; 120 5 45\" --station 1-6\n"
               "       LibreSorbCLI version\n",
               stderr);
    return 2;
}
