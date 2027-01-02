// LibreSorbCLI: the calculations, .SMP import and a simulated analysis from the command line. Output is JSON.
//
//   LibreSorbCLI calc FILE [--bet LO HI] [--t-curve NAME] [--bjh adsorption|desorption] [--bjh-model halsey|harkins-jura|kjs] [--mass G]
//        FILE: a sample (.json), a TriStar sample file (.SMP), the TriStar software's report
//              saved as Excel file (.XLS, .xlsx) or a CSV with columns P/P0, quantity (cm³/g STP)
//              [, branch], or an AIF; prints BET, Langmuir, t-plot, total pore volume and BJH
//        [--nldft auto|carbon-slit-eq|carbon-slit-ads|silica-cyl-eq|silica-cyl-ads] [--nldft-branch adsorption|desorption]
//        [--material carbon|silica|oxide|zeolite|mof|clay|iron-oxide|mineral|cellulose|polymer|other]
//              adds the NLDFT pore-size distribution (also without --nldft when the isotherm suits it)
//        [--amount-unit cm3/g|mmol/g|mol/kg|mg/g] [--pressure-unit p/p0|mmHg|kPa|bar]
//              what a text or AIF file does not say (no unit: cm³/g STP and P/P₀ otherwise); "notes" says what was taken
//   LibreSorbCLI import FILE.SMP|REPORT.XLS|REPORT.xlsx|ISOTHERM.csv|FILE.aif [--out SAMPLE.json] [--amount-unit U] [--pressure-unit U]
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
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

using namespace sorb;

static int print(const QJsonObject& o) {
    std::fputs(QJsonDocument(o).toJson(QJsonDocument::Compact).constData(), stdout);
    std::fputs("\n", stdout);
    return o["ok"].toBool() ? 0 : 1;
}

static QJsonObject fail(const QString& e) { return {{"ok", false}, {"error", e}}; }

// A command's options, read and checked before anything is read, created, written or connected. An option that
// takes a value and has none (at the end, or followed by another option), a single option given twice, or an
// option the command does not know stops the command with exit 2 (usage()).
struct Opts {
    QStringList pos;                    // the words that are no option (after the command)
    QHash<QString, QStringList> val;    // the value(s) of each option given
    QSet<QString> flags;
    bool has(const QString& n) const { return val.contains(n) || flags.contains(n); }
    QString one(const QString& n, const QString& def = {}) const { return val.value(n).value(0, def); }
};
// an option name is "--" followed by a letter; "-1" or "-0,5" are values
static bool isOpt(const QString& w) { return w.size() > 2 && w.startsWith("--") && w[2].isLetter(); }
// spec: option -> number of values (0: a flag); lists: options that may be given more than once
static bool readOpts(const QStringList& a, int from, const QHash<QString, int>& spec, const QSet<QString>& lists, Opts* o, QString* e) {
    for (int i = from; i < a.size(); ++i) {
        const QString& w = a[i];
        if (!isOpt(w)) {
            o->pos << w;
            continue;
        }
        if (!spec.contains(w)) return *e = w + ": not an option of this command", false;
        if (o->has(w) && !lists.contains(w)) return *e = w + ": given twice", false;
        const int n = spec[w];
        if (n == 0) {
            o->flags << w;
            continue;
        }
        for (int k = 1; k <= n; ++k)
            if (i + k >= a.size() || isOpt(a[i + k]))
                return *e = n == 1 ? w + ": the value is missing" : QStringLiteral("%1: %2 values expected").arg(w).arg(n), false;
            else if (a[i + k].trimmed().isEmpty())
                return *e = w + ": the value is empty", false;
        o->val[w] += a.mid(i + 1, n);
        i += n;
    }
    return true;
}

// a wrong command line: the error as JSON, exit 2
static int usage(const QString& e) {
    print(fail(e));
    return 2;
}

// --amount-unit, --pressure-unit: the answers to what a text or AIF file leaves open (no question on the command line)
static bool readChoices(const Opts& op, ReadChoices* c, QString* e) {
    if (op.has("--amount-unit") && !amountUnitFromText(op.one("--amount-unit"), &c->amount))
        return *e = "--amount-unit: cm3/g, mmol/g, mol/kg or mg/g, not " + op.one("--amount-unit"), false;
    if (op.has("--pressure-unit") && !pressureKindFromText(op.one("--pressure-unit"), &c->pressure))
        return *e = "--pressure-unit: p/p0, mmHg, kPa or bar, not " + op.one("--pressure-unit"), false;
    return true;
}

// a mass that the start message carries as a 32-bit float: 0 or infinite there is refused here
static bool massAsSent(const QString& text, double* out, QString* e) {
    if (!clinum::positive("--mass", text, out, e)) return false;
    const float f = float(*out);
    if (!std::isnormal(f)) return *e = QStringLiteral("--mass: %1 g can't be sent (outside the instrument's number range)").arg(text), false;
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
    Opts op;
    QString e;
    if (sub == "degas") {
        if (!readOpts(a, 2, {{"--stages", 1}, {"--station", 1}}, {}, &op, &e)) return usage(e);
        if (!op.pos.isEmpty()) return usage(op.pos[0] + ": not an option of shadow degas");
        DegasMethod m;
        m.stages.clear();
        for (const QString& st : op.one("--stages").split(';', qtcompat::SkipEmpty)) {
            const QStringList v = st.simplified().split(' ');
            if (v.size() != 3) return usage("--stages: three numbers per stage (°C, °C/min, min)");
            DegasStage d{0, 0, 0};
            QString why;
            // the limits of DegasMethod::check(): 20–400 °C, a ramp above 0 up to 50 °C/min, soak 0–9999 min
            if (!clinum::number("--stages", v[0], &d.temp, &why, 20, 400) || !clinum::number("--stages", v[1], &d.rate, &why, 0, 50) ||
                !clinum::number("--stages", v[2], &d.soak, &why, 0, 9999))
                return usage(why);
            if (!(d.rate > 0)) return usage(QStringLiteral("--stages: the ramp %1 °C/min must be above 0").arg(v[1]));
            m.stages << d;
        }
        if (m.stages.isEmpty() || m.stages.size() > 5) return usage("--stages: 1 to 5 stages");
        if (!m.check(&e)) return usage("--stages: " + e);
        int station = 1;
        QString why;
        if (!clinum::integer("--station", op.one("--station", "1"), &station, &why, 1, 6)) return usage(why);
        const QByteArray c = cmd::degasCommand(station, m);
        return print({{"ok", true}, {"sent", false}, {"command", QString::fromLatin1(c)},
                      {"bytes", QString::fromLatin1(smartprep::frame('0', c))}});
    }
    if (sub == "build") {
        if (!readOpts(a, 2, {{"--smp", 1}, {"--port", 1}, {"--mass", 1}, {"--out", 1}}, {"--smp", "--port"}, &op, &e)) return usage(e);
    } else if (sub == "compare") {
        if (!readOpts(a, 2, {{"--smp", 1}, {"--mass", 1}, {"--script", 1}, {"--recording", 1}, {"--dir", 1}, {"--all", 0}}, {"--smp"}, &op, &e))
            return usage(e);
        if (op.has("--script") == op.has("--recording")) return usage("--script MSG.bin or --recording SESSION (one of them)");
    } else {
        return usage("shadow build | compare | degas");
    }
    if (!op.pos.isEmpty()) return usage(op.pos[0] + ": not an option of shadow " + sub);
    if (!op.has("--smp")) return usage("--smp FILE.SMP: the sample whose start is built");
    if (op.val["--smp"].size() > 3) return usage("at most three samples (ports 1–3)");
    double massOpt = 0;
    if (op.has("--mass") && !massAsSent(op.one("--mass"), &massOpt, &e)) return usage(e);
    QVector<int> ports;
    for (const QString& p : op.val.value("--port")) {
        int port = 0;
        if (!clinum::integer("--port", p, &port, &e, 1, 3)) return usage(e);
        ports << port;
    }
    if (!ports.isEmpty() && ports.size() != op.val["--smp"].size())
        return usage(QStringLiteral("give one --port per sample (%1 samples, %2 ports)").arg(op.val["--smp"].size()).arg(ports.size()));
    QVector<Sample> samples;
    for (const QString& f : op.val["--smp"]) {
        Sample one;
        if (!(f.endsWith(".json", Qt::CaseInsensitive) ? Sample::load(f, &one, &e) : readInstrumentFile(f, &one, &e, false))) return print(fail(e));
        samples << one;
    }
    const Sample& s = samples[0];
    auto runsFor = [&](const QVector<int>& ports) {
        QVector<cmd::PortRun> runs;
        for (int i = 0; i < samples.size(); ++i)
            runs << cmd::PortRun{ports.value(i, i + 1), samples[i].method, massOpt > 0 ? massOpt : samples[i].mass()};
        return runs;
    };
    if (sub == "build") {
        const QVector<cmd::PortRun> runs = runsFor(ports);
        const QString bad = cmd::checkStart(runs);
        const QVector<cmd::Record> r = cmd::buildScript(runs);
        const QByteArray msg = QByteArray(1, char(cmd::kConditions)) + cmd::scriptBytes(r);
        QJsonArray recs, portList;
        for (const cmd::Record& x : r)
            recs.append(QJsonObject{{"op", cmd::opName(x.op)}, {"length", x.data.size()}, {"hex", cmd::hex(x.data, 32)}});
        for (const cmd::PortRun& x : runs) portList.append(QJsonObject{{"port", x.port}, {"mass_g", x.mass}});
        if (op.has("--out")) {
            QFile f(op.one("--out"));
            if (!f.open(QIODevice::WriteOnly) || f.write(msg) != msg.size()) return print(fail("can't write " + op.one("--out")));
        }
        return print({{"ok", true}, {"sent", false}, {"ports", portList}, {"startable", bad.isEmpty()}, {"problem", bad},
                      {"length", msg.size()}, {"records", recs}, {"then", cmd::hex(cmd::startMessage())}});
    }
    const bool all = op.has("--all");
    QVector<QByteArray> scripts;
    QJsonArray others, degas;
    if (op.has("--script")) {
        QFile f(op.one("--script"));
        if (!f.open(QIODevice::ReadOnly)) return print(fail("can't read " + op.one("--script")));
        scripts << f.readAll();
    } else {
        const QString dir = op.one("--dir", "out");
        const auto tri = readRecording(op.one("--recording"), dir, "tristar", &e);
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
        const auto sp = readRecording(op.one("--recording"), dir, "smartprep", &e);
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
    if (cmd == "version" || cmd == "--version") {
        if (a.size() > 1) return usage(a[1] + ": not an option of version");
        return print({{"ok", true}, {"version", LIBRESORB_VERSION}});
    }
    Opts op;
    QString oe;
    if (cmd == "calc") {
        if (!readOpts(a, 1, {{"--bet", 2}, {"--t-curve", 1}, {"--bjh", 1}, {"--bjh-model", 1}, {"--mass", 1}, {"--nldft", 1},
                             {"--nldft-branch", 1}, {"--material", 1}, {"--amount-unit", 1}, {"--pressure-unit", 1}}, {}, &op, &oe))
            return usage(oe);
        if (op.pos.size() != 1) return usage("calc: one FILE");
        double lo = 0, hi = 0, mass = 0;
        if (op.has("--bet")) {
            const QStringList b = op.val["--bet"];
            if (!clinum::number("--bet", b[0], &lo, &oe, 0, 1) || !clinum::number("--bet", b[1], &hi, &oe, 0, 1)) return usage(oe);
            if (!(lo < hi)) return usage(QStringLiteral("--bet: LO (%1) must be below HI (%2)").arg(b[0], b[1]));
        }
        if (op.has("--mass") && !clinum::positive("--mass", op.one("--mass"), &mass, &oe)) return usage(oe);
        ReadChoices choices;
        if (!readChoices(op, &choices, &oe)) return usage(oe);
        Sample s;
        QString e;
        OpenQuestion q;
        if (!readIsotherm(op.pos[0], &s, &e, choices, &q)) return print(fail(e));
        if (op.has("--bet")) {
            s.report.betLo = lo;
            s.report.betHi = hi;
        }
        s.report.tCurve = op.one("--t-curve", s.report.tCurve);
        s.report.bjhBranch = op.one("--bjh", s.report.bjhBranch);
        s.report.bjhCurve = op.one("--bjh-model", s.report.bjhCurve);
        if (op.has("--mass")) {
            s.massBefore = mass;
            s.massDegassed = NAN;
        }
        s.report.nldftKernel = op.one("--nldft", s.report.nldftKernel);
        s.report.nldftBranch = op.one("--nldft-branch", s.report.nldftBranch);
        s.material = op.one("--material", s.material);
        const Report rep = computeReport(s);
        if (!rep.hasData()) return print(fail(op.pos[0] + ": no adsorption points. Expected is an isotherm with its adsorption branch."));
        QJsonObject o = reportJson(s, rep);
        if (op.has("--nldft") || rep.iupac.suited.contains("NLDFT")) o["nldft"] = nldftJson(computeNldft(s, rep));
        if (!q.taken.isEmpty()) o["notes"] = QJsonArray::fromStringList(q.taken);
        o["ok"] = true;
        return print(o);
    }
    if (cmd == "import") {
        if (!readOpts(a, 1, {{"--out", 1}, {"--amount-unit", 1}, {"--pressure-unit", 1}}, {}, &op, &oe)) return usage(oe);
        if (op.pos.size() != 1) return usage("import: one FILE");
        ReadChoices choices;
        if (!readChoices(op, &choices, &oe)) return usage(oe);
        Sample s;
        QString e;
        OpenQuestion q;
        if (!(isImportedKind(fileKind(op.pos[0])) ? readIsotherm(op.pos[0], &s, &e, choices, &q) : readInstrumentFile(op.pos[0], &s, &e)))
            return print(fail(e));
        const QString out = op.one("--out");
        if (!out.isEmpty()) {
            s.path = out;
            if (!s.save(&e)) return print(fail(e));
        }
        QJsonObject o = s.toJson();
        if (!q.taken.isEmpty()) o["notes"] = QJsonArray::fromStringList(q.taken);
        o["ok"] = true;
        return print(o);
    }
    if (cmd == "simulate") {   // every option checked before the data folder is made or the simulator connected
        if (!readOpts(a, 1, {{"--name", 1}, {"--mass", 1}, {"--method", 1}, {"--data-root", 1}}, {}, &op, &oe)) return usage(oe);
        if (!op.pos.isEmpty()) return usage(op.pos[0] + ": not an option of simulate");
        double mass = 0;
        if (!massAsSent(op.one("--mass", "0.1"), &mass, &oe)) return usage(oe);   // the same 32-bit check as shadow build
        const QString method = op.one("--method", "full");
        if (method != "bet" && method != "full") return usage("--method: bet or full, not " + method);
        QTemporaryDir tmp;
        const QString root = op.one("--data-root", tmp.path());
        Session session(root);
        QString e;
        if (!session.connectInstruments("sim", "sim", &e)) return print(fail(e));
        Sample s = session.newSample(op.one("--name", "simulated sample"));
        s.massBefore = mass;
        s.method = method == "bet" ? AnalysisMethod::betSixPoint() : AnalysisMethod::fullIsotherm();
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
               "                         [--amount-unit cm3/g|mmol/g|mol/kg|mg/g] [--pressure-unit p/p0|mmHg|kPa|bar]\n"
               "       LibreSorbCLI import FILE.SMP|REPORT.XLS|REPORT.xlsx|ISOTHERM.csv|FILE.aif [--out SAMPLE.json] [--amount-unit U] [--pressure-unit U]\n"
               "       LibreSorbCLI simulate [--name NAME] [--mass G] [--method bet|full] [--data-root DIR]\n"
               "       LibreSorbCLI shadow build --smp FILE.SMP [--smp …] [--port 1-3 …] [--mass G] [--out MSG.bin]\n"
               "       LibreSorbCLI shadow compare --smp FILE.SMP [--smp …] (--script MSG.bin | --recording SESSION) [--dir out] [--all]\n"
               "       LibreSorbCLI shadow degas --stages \"60 10 150; 120 5 45\" --station 1-6\n"
               "       LibreSorbCLI version\n"
               "  Numbers: a point or one comma as the decimal sign (0.05 or 0,05; 2,500 is ambiguous); --stages: stages separated by ';',\n"
               "  numbers in a stage by spaces. Anything that is not a number stops the command.\n"
               "       LibreSorbCLI --remote COMMAND   (drives the open window; --remote help lists the commands)\n",
               stderr);
    return 2;
}
