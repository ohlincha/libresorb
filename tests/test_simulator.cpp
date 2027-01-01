// The built-in simulator through the session: degas, then a whole analysis, saved after each point; the results
// agree with the simulated material.
#include "core/material.h"
#include "core/report.h"
#include "core/session.h"
#include "core/simulator.h"

#include <QSignalSpy>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

using namespace sorb;

class TestSimulator : public QObject {
    Q_OBJECT
private slots:
    void freeSpaceWords() {   // "(helium)" only when measured; the bath named only when the program knows it
        QCOMPARE(freeSpaceLine("7.68", "22.10", true, 77.3),
                 QStringLiteral("Free space/dead space (helium): 7.68 cm³ STP at room temperature, 22.10 cm³ STP in liquid nitrogen"));
        QCOMPARE(freeSpaceLine("7.68", "22.10", false, 77.3),
                 QStringLiteral("Free space/dead space: 7.68 cm³ STP at room temperature, 22.10 cm³ STP in liquid nitrogen"));
        QCOMPARE(freeSpaceLine("7.68", "22.10", true, 87.3),
                 QStringLiteral("Free space/dead space (helium): 7.68 cm³ STP at room temperature, 22.10 cm³ STP in liquid argon"));
        QCOMPARE(freeSpaceLine("7.68", "22.10", true, 273.15),
                 QStringLiteral("Free space/dead space (helium): 7.68 cm³ STP at room temperature, 22.10 cm³ STP in the bath"));
    }
    void iupacReferences() {   // the reference materials are classified as the type they stand for
        const QList<QPair<QString, QString>> cases = {{"zeolite 13X", "Type Ia"}, {"alumina", "Type II"},
                                                      {"SBA-15", "Type IVa · H1"}, {"MCM-41", "Type IVb"}};
        for (const auto& c : cases) {
            const Material m = Material::fromName(c.first);
            Sample s;
            s.massBefore = 0.1;
            s.method = AnalysisMethod::fullIsotherm();
            for (const TablePoint& tp : s.method.table) {
                Point p;
                p.p0 = 760;
                p.x = tp.x;
                p.p = p.x * 760;
                p.n = m.adsorbed(p.x, tp.desorption);
                p.desorption = tp.desorption;
                s.points << p;
            }
            QCOMPARE(computeReport(s).iupac.summary(), c.second);
        }
    }
    void standardMethods() {   // the lab's tables (archive survey) are usable and recognised whatever their name
        const AnalysisMethod f = AnalysisMethod::fullIsotherm();
        QCOMPARE(f.adsorptionPoints(), 41);
        QCOMPARE(f.desorptionPoints(), 36);
        QCOMPARE(AnalysisMethod::betSixPoint().adsorptionPoints(), 11);
        QCOMPARE(AnalysisMethod::micropores().adsorptionPoints(), 45);
        for (const AnalysisMethod& m : AnalysisMethod::standards()) QVERIFY2(m.check().isEmpty(), qPrintable(m.name + ": " + m.check()));
        AnalysisMethod renamed = f;
        renamed.name = "mine";
        QVERIFY(sameMethod(renamed.toJson(), f.toJson()));
        renamed.equilS = 10;
        QVERIFY(!sameMethod(renamed.toJson(), f.toJson()));
        QCOMPARE(DegasMethod::standards().first().stages.first().temp, 120.0);
    }

    void materialKinds() {   // every proposed method is a standard one; unknown ids fall back to "not specified"
        QStringList degas, analysis;
        for (const DegasMethod& m : DegasMethod::standards()) degas << m.name;
        for (const AnalysisMethod& m : AnalysisMethod::standards()) analysis << m.name;
        for (const MaterialKind& m : materials()) {
            QVERIFY2(m.degasMethod.isEmpty() || degas.contains(m.degasMethod), qPrintable(m.id + ": " + m.degasMethod));
            QVERIFY2(m.analysisMethod.isEmpty() || analysis.contains(m.analysisMethod), qPrintable(m.id + ": " + m.analysisMethod));
        }
        QVERIFY(sorb::material("no-such").id.isEmpty());
        Sample s;
        s.material = "carbon";
        QCOMPARE(Sample::fromJson(s.toJson()).material, QString("carbon"));
    }

    void material() {
        const Material a = Material::fromName("sample-07"), b = Material::fromName("sample-07"), c = Material::fromName("reference-1");
        QCOMPARE(a.area, b.area);
        QVERIFY(a.area != c.area);
        // a hysteresis loop: desorption above adsorption in the condensation range, equal below 0.42
        double gap = 0;
        for (double x = 0.45; x < 0.99; x += 0.02) {
            QVERIFY(a.adsorbed(x, true) >= a.adsorbed(x, false) - 1e-9);
            gap = std::max(gap, a.adsorbed(x, true) - a.adsorbed(x, false));
        }
        QVERIFY(gap > 0);
        QCOMPARE(a.adsorbed(0.3, true), a.adsorbed(0.3, false));
        // BJH on the desorption branch stays near the BET area (no cavitation artefact)
        for (const char* name : {"film", "silica 1", "reference 1", "carbon 8", "silica 3", "test", "silica", "carbon"}) {
            const Material m = Material::fromName(name);
            Sample smp;
            smp.massBefore = 1;
            smp.method = AnalysisMethod::fullIsotherm();
            for (const TablePoint& tp : smp.method.table) {
                Point p;
                p.x = tp.x;
                p.p = tp.x * 760;
                p.p0 = 760;
                p.n = m.adsorbed(tp.x, tp.desorption);
                p.desorption = tp.desorption;
                smp.points << p;
            }
            const Report r = computeReport(smp);
            QVERIFY2(r.bjh.cumArea < 1.6 * r.bet.area && r.bjh.cumArea > 0.1 * r.bet.area,
                     qPrintable(QStringLiteral("%1: BET %2, BJH %3").arg(name).arg(r.bet.area).arg(r.bjh.cumArea)));
        }
    }

    void degasThenAnalysis() {
        QTemporaryDir dir;
        Session s(dir.path());
        s.setUser("Test User", "test-user", false);
        QString e;
        QVERIFY2(s.connectInstruments("sim", "sim", &e), qPrintable(e));
        Sample smp = s.newSample("silica 1");
        smp.massBefore = 0.1210;
        smp.degas.stages = {{60, 10, 30}, {120, 10, 60}};
        QVERIFY2(s.startDegas(smp, 2, &e), qPrintable(e));
        QVERIFY(!smp.id.isEmpty());
        QVERIFY(QFile::exists(smp.path));
        QVERIFY(!s.startDegas(smp, 3, &e));   // already running
        s.advanceSimulation(3 * 3600);
        Sample d;
        QVERIFY(s.findSample(smp.id, &d));
        QCOMPARE(d.status, Status::Degassed);
        QVERIFY(d.degasTrace.size() > 60);
        double top = 0;
        for (const QPointF& p : d.degasTrace) top = std::max(top, p.y());
        QVERIFY(top > 119 && top < 121);
        QVERIFY(!s.clearStation(2, &e));      // the gas stays on until it is turned off
        QVERIFY2(s.degasser()->setGas(2, false, &e), qPrintable(e));
        QVERIFY2(s.clearStation(2, &e), qPrintable(e));

        d.massDegassed = 0.1190;
        d.method = AnalysisMethod::fullIsotherm();
        QSignalSpy points(s.analyser(), &Analyser::pointMeasured);
        QVERIFY2(s.startAnalysis(d, 1, &e), qPrintable(e));
        QVERIFY(!s.startAnalysis(d, 2, &e));
        for (int i = 0; i < 100 && s.liveSample(d.id, &smp); ++i) s.advanceSimulation(1800);
        Sample done;
        QVERIFY(s.findSample(done.id = d.id, &done));
        QCOMPARE(done.status, Status::Complete);
        QCOMPARE(done.points.size(), d.method.table.size());
        QCOMPARE(points.size(), int(d.method.table.size()));
        QVERIFY(done.p0Readings.size() >= 1);
        QVERIFY(done.coldFs > done.warmFs);
        // the measured free space in the log, in plain words
        QVERIFY(std::any_of(done.log.begin(), done.log.end(), [&](const LogEntry& l) {
            return l.text == freeSpaceLine(QString::number(done.warmFs, 'f', 2), QString::number(done.coldFs, 'f', 2), true, 77.3);
        }));
        const Report r = computeReport(done);
        QVERIFY(r.bet.ok);
        // BET on the measured points agrees with BET on the material's noise-free isotherm within 2 %
        const Material m = Material::fromName("silica 1");
        QVector<double> bx, bn;
        for (const TablePoint& t : d.method.table)
            if (!t.desorption && t.x >= 0.05 && t.x <= 0.30) bx << t.x, bn << m.adsorbed(t.x, false);
        const double ref = calc::bet(bx, bn).area;
        QVERIFY2(std::abs(r.bet.area - ref) / ref < 0.02, qPrintable(QStringLiteral("%1 vs %2").arg(r.bet.area).arg(ref)));
        QVERIFY(r.bet.fit.r > 0.999);
        QVERIFY(r.tpv.ok);
        QVERIFY(r.bjh.ok);
        // reloaded from disk: the same points
        Sample again;
        QVERIFY(Sample::load(done.path, &again));
        QCOMPARE(again.points.size(), done.points.size());
        QCOMPARE(again.points.last().n, done.points.last().n);
    }

    // Starting several ports at once (review 2026-12-10): one sample on two ports, a stale loaded copy, another
    // user's sample and a failed start that would leave empty files behind are all refused
    void startChecks() {
        QTemporaryDir dir;
        Session s(dir.path());
        s.setUser("Test User", "test-user", false);
        QString e;
        QVERIFY(s.connectInstruments("sim", "sim", &e));
        Sample a = s.newSample("alumina");
        a.massBefore = 0.2;
        QVERIFY(s.saveSample(a, &e));
        Sample twin = a;
        QVERIFY(!s.startAnalyses({{&a, 1}, {&twin, 2}}, &e));
        QVERIFY2(e.contains("two ports"), qPrintable(e));
        QVERIFY(!s.analyser()->state().ports[0].busy());
        // a copy loaded earlier; meanwhile the sample was measured (saved with points): the copy must not overwrite it
        Sample stale = a;
        Point p;
        p.x = 0.1, p.p = 76, p.p0 = 760, p.n = 5;
        a.points << p;
        a.status = Status::Complete;
        QVERIFY(s.saveSample(a, &e));
        QVERIFY(!s.startAnalyses({{&stale, 1}}, &e));
        QVERIFY2(e.contains("changed"), qPrintable(e));
        Sample disk;
        QVERIFY(Sample::load(a.path, &disk));
        QCOMPARE(disk.points.size(), 1);
        // another user's sample (left loaded by the previous user)
        Sample other = s.newSample("silica");
        other.massBefore = 0.1;
        QVERIFY(s.saveSample(other, &e));
        s.setUser("Second User", "second-user", false);
        QVERIFY(!s.startAnalyses({{&other, 1}}, &e));
        QVERIFY2(e.contains("another user"), qPrintable(e));
        // a start the instrument refuses: the new sample's file is removed again (no empty copies on retries)
        Sample busy = s.newSample("busy");
        busy.massBefore = 0.1;
        QVERIFY2(s.startAnalysis(busy, 2, &e), qPrintable(e));
        Sample fresh = s.newSample("fresh");
        fresh.massBefore = 0.1;
        const int before = int(s.samples().size());
        QVERIFY(!s.startAnalyses({{&fresh, 2}}, &e));
        QVERIFY(fresh.id.isEmpty() && fresh.path.isEmpty());
        QCOMPARE(int(s.samples().size()), before);
    }

    void gasRefusedWhileDegassing() {
        QTemporaryDir dir;
        Session s(dir.path());
        QString e;
        QVERIFY(s.connectInstruments("sim", "sim", &e));
        Sample d = s.newSample("sample");
        d.massBefore = 0.1;
        QVERIFY2(s.startDegas(d, 1, &e), qPrintable(e));
        s.advanceSimulation(60);
        QVERIFY(!s.degasser()->setGas(1, false, &e));
        QVERIFY2(e.contains("degassing"), qPrintable(e));
        QVERIFY2(s.degasser()->setGas(2, true, &e), qPrintable(e));
    }

    // As recorded on the SmartPrep: the end flag for one poll, 150 -> 61 °C in about 57 min with the gas on; Stop then
    // changes nothing; with the gas off the sample can come off, the next degas waits for a free station
    void coolingAfterTheHeating() {
        QTemporaryDir dir;
        Session s(dir.path());
        QString e;
        QVERIFY(s.connectInstruments("sim", "sim", &e));
        QStringList kinds;
        connect(&s, &Session::event, this, [&](const QJsonObject& o) { kinds << o["kind"].toString(); });
        Sample a = s.newSample("sample");
        a.massBefore = 0.1;
        a.degas.stages = {{150, 20, 30}};
        QVERIFY2(s.startDegas(a, 1, &e), qPrintable(e));
        auto st = [&] { return s.degasser()->state().stations[0]; };
        QVERIFY(st().minutesLeft > 85 && st().minutesLeft < 100);   // 6 + 30 + 57
        for (int i = 0; i < 200 && st().heating(); ++i) s.advanceSimulation(30);
        QCOMPARE(st().phase, StationPhase::Cool);
        QCOMPARE(st().flag, 'F');
        QVERIFY(st().gas);
        Sample b;
        QVERIFY(s.findSample(a.id, &b));
        QCOMPARE(b.status, Status::Degassed);
        QVERIFY(QJsonDocument(b.toJson()).toJson().contains("Heating finished, cooling"));
        QVERIFY(s.stopDegas(1, &e));
        QVERIFY(s.findSample(a.id, &b));
        QCOMPARE(b.status, Status::Degassed);
        s.advanceSimulation(30);
        QCOMPARE(st().flag, '0');
        double minutes = 0.5;
        const double told = st().minutesLeft;
        for (; minutes < 200 && st().phase == StationPhase::Cool; minutes += 0.5) s.advanceSimulation(30);
        QVERIFY2(minutes > 50 && minutes < 64, qPrintable(QString::number(minutes)));
        QVERIFY(std::abs(told - minutes) < 4);
        QCOMPARE(st().phase, StationPhase::Done);
        QVERIFY(st().gas);
        QCOMPARE(kinds.count("degas_cooled"), 1);
        QVERIFY(s.degasser()->setGas(1, false, &e));
        QVERIFY(s.clearStation(1, &e));
        // the last stage skipped: complete, and noted
        Sample k = s.newSample("sample 3");
        k.massBefore = 0.1;
        k.degas.stages = {{150, 20, 30}};
        QVERIFY2(s.startDegas(k, 3, &e), qPrintable(e));
        s.advanceSimulation(20 * 60);
        QVERIFY(s.skipDegas(3, &e));
        QVERIFY(!s.skipDegas(3, &e));
        QVERIFY(s.findSample(k.id, &b));
        QCOMPARE(b.status, Status::Degassed);
        QVERIFY(b.degasSkipped);
        // stopped while hot; its flag stays through the next degas
        Sample c = s.newSample("sample 2");
        c.massBefore = 0.1;
        c.degas.stages = {{150, 20, 30}};
        QVERIFY2(s.startDegas(c, 1, &e), qPrintable(e));
        s.advanceSimulation(20 * 60);
        QVERIFY(s.stopDegas(1, &e));
        QCOMPARE(st().phase, StationPhase::Cool);
        QCOMPARE(st().ended, StationPhase::Stopped);
        QVERIFY(st().temp > 140);
        QVERIFY(s.findSample(c.id, &b));
        QCOMPARE(b.status, Status::New);
        QVERIFY(!s.clearStation(1, &e));
        QVERIFY(s.degasser()->setGas(1, false, &e));
        QVERIFY2(s.clearStation(1, &e), qPrintable(e));
        QCOMPARE(st().phase, StationPhase::Cool);
        QVERIFY(!s.startDegas(b, 1, &e));                // still hot
        s.advanceSimulation(70 * 60);
        QCOMPARE(st().phase, StationPhase::Free);
        QVERIFY2(s.startDegas(b, 1, &e), qPrintable(e));
        QCOMPARE(st().flag, 'K');
        for (int i = 0; i < 200 && st().heating(); ++i) s.advanceSimulation(30);
        QCOMPARE(st().flag, 'K');
        QVERIFY(s.findSample(b.id, &b));
        QCOMPARE(b.status, Status::Degassed);
        QVERIFY(b.degasOldFlag);
    }

    void stopAndSkip() {
        QTemporaryDir dir;
        Session s(dir.path());
        QString e;
        QVERIFY(s.connectInstruments("sim", "sim", &e));
        Sample a = s.newSample("glass beads");
        a.massBefore = 1.0;
        a.method = AnalysisMethod::betSixPoint();
        QVERIFY(s.startAnalysis(a, 3, &e));
        QVERIFY(s.skipAnalysis(3, &e));   // skip the evacuation
        QVERIFY(s.stopAnalysis(3, &e));
        Sample b;
        QVERIFY(s.findSample(a.id, &b));
        QCOMPARE(b.status, Status::Stopped);
        QVERIFY(!s.stopAnalysis(3, &e));
        // the stopped sample may be started again
        QVERIFY2(s.startAnalysis(b, 3, &e), qPrintable(e));
    }

    void finishNow() {   // ends the isotherm after the points so far; the sample is complete, not stopped
        QTemporaryDir dir;
        Session s(dir.path());
        QString e;
        QVERIFY(s.connectInstruments("sim", "sim", &e));
        Sample a = s.newSample("glass beads");
        a.massBefore = 1.0;
        a.method = AnalysisMethod::fullIsotherm();
        QVERIFY(s.startAnalysis(a, 2, &e));
        QVERIFY(!s.finishAnalysis(2, &e));   // no point yet
        Sample live;
        for (int i = 0; i < 2000 && s.liveSample(a.id, &live) && live.points.size() < 5; ++i) s.advanceSimulation(60);
        QVERIFY(live.points.size() >= 5);
        const int n = int(live.points.size());
        const int steps = int(s.analyser()->state().ports[1].steps.size());
        QVERIFY(s.analyser()->state().ports[1].canFinish);
        QVERIFY2(s.finishAnalysis(2, &e), qPrintable(e));
        const PortState p = s.analyser()->state().ports[1];
        QCOMPARE(p.phase, Phase::Finishing);
        QCOMPARE(p.total, n);
        QCOMPARE(int(p.steps.size()), steps - int(a.method.table.size()) + n);
        QCOMPARE(p.stepIndex, int(p.steps.size()) - 1);
        QVERIFY(!s.finishAnalysis(2, &e));   // already ending
        s.advanceSimulation(600);
        Sample b;
        QVERIFY(s.findSample(a.id, &b));
        QCOMPARE(b.status, Status::Complete);
        QCOMPARE(int(b.points.size()), n);
    }

    void excludedPoints() {   // excluded points stay in the data, are left out of the calculations and are saved
        Sample smp;
        smp.massDegassed = 1.0;
        const Material m = Material::fromName("glass beads");
        for (double x : {0.05, 0.08, 0.11, 0.14, 0.17, 0.20, 0.25, 0.30}) {
            Point p;
            p.x = x, p.p = x * 760, p.n = m.adsorbed(x, false);
            smp.points << p;
        }
        const Report clean = computeReport(smp);
        QVERIFY(clean.bet.ok);
        smp.points[3].n *= 1.5;   // an outlier
        const Report bad = computeReport(smp);
        QVERIFY(std::abs(bad.bet.area - clean.bet.area) / clean.bet.area > 0.01);
        smp.report.excluded = {3};
        const Report fixed = computeReport(smp);
        QCOMPARE(fixed.adsX.size(), 7);
        QCOMPARE(fixed.bet.fit.n, 7);
        QVERIFY(std::abs(fixed.bet.area - clean.bet.area) / clean.bet.area < 0.01);
        const Sample back = Sample::fromJson(smp.toJson());
        QCOMPARE(back.points.size(), smp.points.size());
        QCOMPARE(back.report.excluded, QVector<int>{3});
        QVERIFY(isothermCsv(smp).contains(",yes\n"));
    }

    void refusedWithoutMass() {
        QTemporaryDir dir;
        Session s(dir.path());
        QString e;
        QVERIFY(s.connectInstruments("sim", "sim", &e));
        Sample a = s.newSample("no mass");
        QVERIFY(!s.startAnalysis(a, 1, &e));
        QVERIFY(e.contains("mass"));
    }
};

QTEST_MAIN(TestSimulator)
#include "test_simulator.moc"
