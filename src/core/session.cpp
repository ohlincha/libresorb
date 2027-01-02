#include "core/session.h"

#include "core/simulator.h"
#include "core/smartprep.h"
#include "core/smp.h"
#include "core/tristarreport.h"
#include "core/tristar.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QTimer>

namespace sorb {

Session::Session(const QString& dataRoot, QObject* parent) : QObject(parent), m_root(dataRoot) {
    QDir().mkpath(m_root);
}

Session::~Session() {
    disconnectInstruments();
}

void Session::setDataRoot(const QString& dir) {
    if (dir.isEmpty()) return;
    m_root = dir;
    m_traffic.reset();
    QDir().mkpath(m_root);
}

void Session::setUser(const QString& name, const QString& slug, bool admin) {
    m_user = name;
    m_slug = slug;
    m_admin = admin;
}

void Session::clearUser() {
    m_user.clear();
    m_slug.clear();
    m_admin = false;
}

bool Session::simulated() const { return m_analyser && m_analyser->simulated(); }

void Session::setSimSpeed(double s) {
    m_speed = s;
    if (auto* a = qobject_cast<SimAnalyser*>(m_analyser.data())) a->setSpeed(s);
    if (auto* d = qobject_cast<SimDegasser*>(m_degasser.data())) d->setSpeed(s);
}

void Session::advanceSimulation(double seconds) {
    if (auto* d = qobject_cast<SimDegasser*>(m_degasser.data())) d->advance(seconds);
    if (auto* a = qobject_cast<SimAnalyser*>(m_analyser.data())) a->advance(seconds);
}

void Session::setControl(bool on) {
    m_control = on;
    if (auto* a = qobject_cast<tristar::SerialAnalyser*>(m_analyser.data())) a->setControl(on);
    if (auto* d = qobject_cast<smartprep::SerialDegasser*>(m_degasser.data())) d->setControl(on);
}

bool Session::connectInstruments(const QString& aPort, const QString& dPort, QString* error) {
    disconnectInstruments();
    QStringList errors;
    if (aPort == "sim") {
        auto* a = new SimAnalyser(this);
        a->setSpeed(m_speed);
        m_analyser = a;
    } else if (!aPort.isEmpty()) {
        auto* a = new tristar::SerialAnalyser(aPort, this);
        a->setCalibration(m_calibration);
        a->setControl(m_control);
        a->setSignOffGate([this] { return saveUnsaved(); });
        connect(a, &tristar::SerialAnalyser::traffic, this, [this](bool out, const QByteArray& b) { onTraffic("tristar", out, b); });
        connect(a, &tristar::SerialAnalyser::shadow, this, [this](const QString& what, const QByteArray& b) { onShadow("tristar", what, b); });
        QString e;
        if (!a->open(&e)) errors << e + " (retrying in the background)";
        m_analyser = a;   // keeps trying to open the port
    }
    if (dPort == "sim") {
        auto* d = new SimDegasser(this);
        d->setSpeed(m_speed);
        m_degasser = d;
    } else if (!dPort.isEmpty()) {
        auto* d = new smartprep::SerialDegasser(dPort, this);
        d->setControl(m_control);
        connect(d, &smartprep::SerialDegasser::traffic, this, [this](bool out, const QByteArray& b) { onTraffic("smartprep", out, b); });
        connect(d, &smartprep::SerialDegasser::shadow, this, [this](const QString& what, const QByteArray& b) { onShadow("smartprep", what, b); });
        QString e;
        if (!d->open(&e)) errors << e + " (retrying in the background)";
        m_degasser = d;
    }
    if (m_analyser) {
        connect(m_analyser, &Analyser::pointMeasured, this, &Session::onPoint);
        connect(m_analyser, &Analyser::p0Measured, this, &Session::onP0);
        connect(m_analyser, &Analyser::freeSpace, this, &Session::onFreeSpace);
        connect(m_analyser, &Analyser::uncertain, this, &Session::onUncertain);
        connect(m_analyser, &Analyser::step, this, &Session::onStep);
        connect(m_analyser, &Analyser::finished, this, &Session::onAnalysisFinished);
        connect(m_analyser, &Analyser::message, this, [this](const QString& t, bool err) {
            emit message(t, err);
            emit event({{"kind", "message"}, {"text", t}, {"error", err}});
        });
    }
    if (m_degasser) {
        connect(m_degasser, &Degasser::temperature, this, &Session::onTemperature);
        connect(m_degasser, &Degasser::finished, this, &Session::onDegasFinished);
        connect(m_degasser, &Degasser::cooled, this, &Session::onStationCooled);
        connect(m_degasser, &Degasser::message, this, [this](const QString& t, bool err) {
            emit message(t, err);
            emit event({{"kind", "message"}, {"text", t}, {"error", err}});
        });
    }
    if (m_analyser || m_degasser)
        emit event({{"kind", "connect"},
                    {"text", (aPort == "sim" || dPort == "sim") ? QStringLiteral("simulator")
                                                                : QStringLiteral("TriStar %1, SmartPrep %2").arg(aPort, dPort)}});
    closeStaleRuns();
    emit instrumentsChanged();
    if (!errors.isEmpty()) {
        if (error) *error = errors.join("\n");
        return m_analyser || m_degasser;
    }
    return true;
}

void Session::disconnectInstruments() {
    // running simulated samples end here (the simulator stops with the connection); on the real instruments the runs
    // go on and are taken up again when LibreSorb connects
    for (auto it = m_live.begin(); it != m_live.end(); ++it) {
        Sample& s = it.value();
        // by the sample's own instrument: one kept from an earlier connection, not saved yet, is no simulated run
        const bool real = s.status == Status::Analysing ? s.instrument != "simulator" : s.degasInstrument != "simulator";
        if ((s.status == Status::Analysing || s.status == Status::Degassing) && real) {
            s.note(s.status == Status::Analysing ? "LibreSorb disconnected. Analysis continues in the TriStar"
                                                 : "LibreSorb disconnected: the degas goes on in the SmartPrep");
            s.save();
        } else if (s.status == Status::Analysing || s.status == Status::Degassing) {
            s.status = s.status == Status::Analysing ? Status::Stopped : (s.hasData() ? Status::Stopped : Status::New);
            s.note(s.status == Status::Stopped ? "Analysis ended: TriStar disconnected" : "Degas ended: SmartPrep disconnected");
            s.save();
        }
    }
    // what could not be saved stays, for the next try; a run is taken up again with it (closeStaleRuns)
    saveUnsaved();
    for (auto it = m_live.begin(); it != m_live.end();) {
        if (m_unsaved.contains(it.key())) ++it;
        else it = m_live.erase(it);
    }
    m_portSample.clear();
    m_stationSample.clear();
    if (m_analyser) {
        m_analyser->close();
        delete m_analyser;
    }
    if (m_degasser) {
        m_degasser->close();
        delete m_degasser;
    }
    m_traffic.reset();
    emit instrumentsChanged();
}

bool Session::runsToTakeUp(bool tristar, bool smartprep) const {
    for (const Sample& s : listSamples(m_root, {})) {
        if (tristar && s.status == Status::Analysing && s.instrument != "simulator" && s.port >= 1 && s.port <= kPorts) return true;
        if (smartprep && s.status == Status::Degassing && !s.degasInstrument.isEmpty() && s.degasInstrument != "simulator" && s.station >= 1 &&
            s.station <= kStations)
            return true;
    }
    return false;
}

void Session::closeStaleRuns() {
    // A sample marked as running that no instrument runs now was left by a program that closed. On the real
    // instruments the run goes on without the PC: it is taken up again (the driver ends it if the instrument is idle).
    const bool realA = m_analyser && !m_analyser->simulated(), realD = m_degasser && !m_degasser->simulated();
    for (Sample s : listSamples(m_root, {})) {
        if (m_live.contains(s.id)) {   // from before a disconnection, not saved: newer than the file
            s = m_live[s.id];
            if (s.status != Status::Analysing && s.status != Status::Degassing) continue;
        }
        if (s.status == Status::Analysing && realA && s.instrument != "simulator" && s.port >= 1 && s.port <= kPorts &&
            !m_portSample.contains(s.port)) {
            s.note("Taken up again after LibreSorb reconnected");
            m_live[s.id] = s;
            m_portSample[s.port] = s.id;
            persist(s.id);
            m_analyser->adopt(s.port, s);
            continue;
        }
        if (s.status == Status::Degassing && realD && s.degasInstrument != "simulator" && s.station >= 1 &&
            s.station <= kStations && !m_stationSample.contains(s.station)) {
            s.note("Taken up again after LibreSorb reconnected");
            m_live[s.id] = s;
            m_stationSample[s.station] = s.id;
            m_lastSave[s.id] = 0;
            persist(s.id);
            m_degasser->adopt(s.station, s);
            continue;
        }
        // a real run while the simulator (or nothing) is connected: left as it is, for the next real connection
        if (s.status == Status::Analysing && s.instrument != "simulator" && !realA) continue;
        if (s.status == Status::Degassing && !s.degasInstrument.isEmpty() && s.degasInstrument != "simulator" && !realD) continue;
        if (s.status == Status::Analysing || s.status == Status::Degassing) {
            const bool degas = s.status == Status::Degassing;
            s.status = degas ? Status::New : Status::Stopped;
            s.note(degas ? "Degas record closed: LibreSorb was closed during the degas"
                         : "Analysis record closed: the program was closed during the analysis");
            s.save();
        }
    }
}

bool Session::setCalibrationFile(const QString& path, QString* error) {
    m_calibration.clear();
    bool ok = true;
    if (!path.isEmpty()) {
        m_calibration = tristar::calibrationFromFile(path, error);
        ok = !m_calibration.isEmpty();
    }
    // sent by the driver when connected, control is on and the instrument is idle
    if (auto* a = qobject_cast<tristar::SerialAnalyser*>(m_analyser.data())) a->setCalibration(m_calibration);
    return ok;
}

// ---------------------------------------------------------------- samples

Sample Session::newSample(const QString& name) const {
    Sample s;
    s.name = name.trimmed();
    s.owner = m_user.isEmpty() ? QStringLiteral("Guest") : m_user;
    s.ownerSlug = userSlug();
    s.created = QDateTime::currentDateTime();
    s.method = AnalysisMethod::fullIsotherm();
    // the user's last sample's methods, if any
    const QVector<Sample> mine = listSamples(m_root, userSlug());
    if (!mine.isEmpty()) {
        s.degas = mine.first().degas;
        s.method = mine.first().method;
        s.report = ReportSettings();
    }
    return s;
}

bool Session::saveSample(Sample& s, QString* error) {
    if (s.id.isEmpty()) s.id = newSampleId(m_root);
    if (s.ownerSlug.isEmpty()) s.ownerSlug = userSlug();
    if (s.path.isEmpty()) s.path = samplesDir(m_root, s.ownerSlug) + "/" + s.id + ".json";
    if (m_live.contains(s.id)) {   // keep the running copy's data; take the edits that are allowed
        Sample& l = m_live[s.id];
        l.name = s.name;
        l.comment = s.comment;
        l.report = s.report;
        if (!std::isnan(s.massDegassed)) l.massDegassed = s.massDegassed;
        if (l.status == Status::Degassing) l.method = s.method;
        s = l;
    }
    const bool ok = s.save(error);
    if (ok) emit sampleChanged(s.id);
    return ok;
}

bool Session::findSample(const QString& id, Sample* s) const {
    if (liveSample(id, s)) return true;
    for (const Sample& x : listSamples(m_root, {}))
        if (x.id == id) {
            *s = x;
            return true;
        }
    return false;
}

bool Session::liveSample(const QString& id, Sample* s) const {
    auto it = m_live.find(id);
    if (it == m_live.end()) return false;
    *s = it.value();
    return true;
}

QVector<Sample> Session::samples(bool everyone) const {
    QVector<Sample> v = listSamples(m_root, everyone ? QString() : userSlug());
    for (Sample& s : v)
        if (m_live.contains(s.id)) s = m_live[s.id];
    return v;
}

bool Session::importSmp(const QString& path, Sample* s, QString* error, const ReadChoices& choices, OpenQuestion* q) {
    if (!(isImportedKind(fileKind(path)) ? readIsotherm(path, s, error, choices, q) : readInstrumentFile(path, s, error))) return false;
    if (s->status == Status::Imported && s->owner.isEmpty()) s->owner = userName();
    s->ownerSlug = userSlug();
    s->note("Imported from " + s->source);
    if (!saveSample(*s, error)) return false;
    emit event({{"kind", "import"}, {"file", s->source}, {"sample", s->name}, {"id", s->id}});
    return true;
}

bool Session::copyInSample(Sample* s, const QString& fileName, QString* error) {
    s->id.clear();
    s->path.clear();
    s->ownerSlug = userSlug();
    s->owner = userName();
    s->report.fRatioRef.clear();
    if (s->status == Status::Degassing) s->status = Status::New;
    if (s->status == Status::Analysing) s->status = Status::Stopped;
    if (s->source.isEmpty()) s->source = fileName;
    s->note("Opened from " + fileName);
    if (!saveSample(*s, error)) return false;
    emit event({{"kind", "import"}, {"file", fileName}, {"sample", s->name}, {"id", s->id}});
    return true;
}

Sample* Session::live(const QString& id) {
    auto it = m_live.find(id);
    return it == m_live.end() ? nullptr : &it.value();
}

bool Session::persist(const QString& id) {
    Sample* s = live(id);
    if (!s) return false;
    QString e;
    const bool ok = s->save(&e);
    if (ok) {
        m_unsaved.remove(id);
    } else if (!m_unsaved.contains(id)) {   // said once; saved again with the next change or before the sign-off
        m_unsaved.insert(id);
        emit message(e + ". Saving is tried again every 30 s; the points stay in the instrument", true);
        QTimer::singleShot(kSaveAgain, this, &Session::saveAgain);
    }
    emit sampleChanged(id);
    return ok;
}

void Session::saveAgain() {
    if (!saveUnsaved()) QTimer::singleShot(kSaveAgain, this, &Session::saveAgain);
}

bool Session::saveUnsaved() {
    for (const QString& id : QSet<QString>(m_unsaved)) {
        Sample* s = live(id);
        if (s && !s->save()) continue;
        m_unsaved.remove(id);
        if (s) emit sampleChanged(id);
        const bool runs = s && (s->status == Status::Analysing || s->status == Status::Degassing);
        if (!runs || !(m_portSample.values().contains(id) || m_stationSample.values().contains(id))) m_live.remove(id);   // it had ended, or is not followed now
    }
    return m_unsaved.isEmpty();
}

// ---------------------------------------------------------------- degas

bool Session::startDegas(Sample& s, int station, QString* error) {
    if (!m_degasser) {
        if (error) *error = "The degasser is not connected.";
        return false;
    }
    if (s.name.trimmed().isEmpty()) {
        if (error) *error = "Give the sample a name.";
        return false;
    }
    if (s.status == Status::Analysing || s.status == Status::Degassing) {
        if (error) *error = "This sample is already running.";
        return false;
    }
    if (!s.degas.check(error)) return false;
    if (!saveSample(s, error)) return false;
    const DegasserState before = m_degasser->state();
    if (!m_degasser->start(station, s, error)) return false;
    s.degasOldFlag = before.stations[station - 1].flag == 'K';
    s.station = station;
    s.status = Status::Degassing;
    s.degasStart = QDateTime::currentDateTime();
    s.degasEnd = {};
    s.degasTrace.clear();
    s.degasSkipped = false;
    s.degasSkipAt = {};
    s.degasSkipTo = 0;
    s.degasSkipTemp = NAN;
    s.degasInstrument = m_degasser->simulated() ? QStringLiteral("simulator") : m_degasser->state().model;
    s.note(QStringLiteral("Degas started on station %1: %2").arg(station).arg(s.degas.summary()));
    m_live[s.id] = s;
    m_stationSample[station] = s.id;
    m_lastSave[s.id] = 0;
    persist(s.id);
    emit event({{"kind", "degas_start"}, {"sample", s.name}, {"id", s.id}, {"station", station}, {"method", s.degas.summary()}});
    return true;
}

bool Session::skipDegas(int station, QString* error) {
    if (!m_degasser) return false;
    const QString id = m_stationSample.value(station);
    Sample before;
    const bool had = live(id);
    if (had) {   // noted first: skipping the last stage ends the heating
        Sample* s = live(id);
        before = *s;
        s->degasSkipped = true;
        // for Degasser::adopt: a second skip may come before the status shows the next stage
        const StationState st = m_degasser->state().stations[station - 1];
        s->degasSkipAt = QDateTime::currentDateTime();
        s->degasSkipTo = std::max(st.stage, s->degasSkipTo + 1);
        s->degasSkipTemp = st.temp;
        s->note("Degas stage skipped");
    }
    if (!m_degasser->skip(station, error)) {
        if (Sample* s = live(id); s && had) *s = before;
        return false;
    }
    if (live(id)) persist(id);
    emit event({{"kind", "skip"}, {"text", QStringLiteral("Degas stage skipped on station %1").arg(station)}});
    return true;
}

bool Session::stopDegas(int station, QString* error) {
    return m_degasser && m_degasser->stop(station, error);   // onDegasFinished records it
}

bool Session::clearStation(int station, QString* error) {
    if (!m_degasser || !m_degasser->clear(station, error)) return false;
    m_stationSample.remove(station);
    return true;
}

void Session::onTemperature(int station, double minutes, double temp) {
    Sample* s = live(m_stationSample.value(station));
    if (!s || s->status != Status::Degassing) return;
    const bool first = s->degasTrace.isEmpty();   // seen heating: saved at once (Degasser::adopt relies on it)
    s->degasTrace << QPointF(minutes, temp);
    if (first || minutes - m_lastSave.value(s->id) >= 5) {
        m_lastSave[s->id] = minutes;
        persist(s->id);
    } else {
        emit sampleChanged(s->id);
    }
}

void Session::onDegasFinished(int station, bool complete, const QString& text) {
    const QString id = m_stationSample.value(station);
    Sample* s = live(id);
    if (!s) return;
    s->degasEnd = QDateTime::currentDateTime();
    s->status = complete ? Status::Degassed : Status::New;
    s->note(text + QStringLiteral(" (station %1)").arg(station));
    persist(id);
    emit event({{"kind", "degas_end"}, {"sample", s->name}, {"id", id}, {"station", station},
                {"result", complete ? "complete" : "stopped"}, {"text", text}});
    m_live.remove(id);
}

void Session::onStationCooled(int station) {
    Sample s;
    if (!findSample(m_stationSample.value(station), &s)) return;   // taken off while it cooled
    emit event({{"kind", "degas_cooled"}, {"sample", s.name}, {"id", s.id}, {"station", station}});
}

// ---------------------------------------------------------------- analysis

bool Session::checkAnalysis(const Sample& s, QString* error) const {
    auto fail = [&](const QString& e) {
        if (error) *error = s.name.isEmpty() ? e : s.name + ": " + e;
        return false;
    };
    if (s.name.trimmed().isEmpty()) return fail("Give the sample a name.");
    if (!(s.mass() > 0)) return fail("Enter the sample mass.");
    if (s.status == Status::Analysing || s.status == Status::Degassing) return fail("This sample is already running.");
    // also a stopped analysis: its points are kept, never overwritten
    if (s.hasData()) return fail("This sample already has an analysis. Make a new sample to measure again.");
    const QString bad = s.method.check();
    if (!bad.isEmpty()) return fail(bad);
    return true;
}

bool Session::startAnalysis(Sample& s, int port, QString* error) { return startAnalyses({{&s, port}}, error); }

bool Session::startAnalyses(const QVector<QPair<Sample*, int>>& runs, QString* error) {
    if (!m_analyser) {
        if (error) *error = "The analyser is not connected.";
        return false;
    }
    QSet<QString> ids;
    QSet<int> ports;
    for (const auto& r : runs) {
        if (!checkAnalysis(*r.first, error)) return false;
        if (ports.contains(r.second)) {
            if (error) *error = QStringLiteral("Port %1 is chosen twice.").arg(r.second);
            return false;
        }
        ports.insert(r.second);
        const Sample& s = *r.first;
        if (s.id.isEmpty()) continue;
        if (ids.contains(s.id)) {   // one sample, one tube: its points would mix
            if (error) *error = s.name + " is loaded on two ports.";
            return false;
        }
        ids.insert(s.id);
        // the saved sample as it is now (a copy loaded earlier may be stale: measured meanwhile, or another user's)
        Sample now;
        if (findSample(s.id, &now)) {
            if (now.status == Status::Analysing || now.status == Status::Degassing || now.hasData()) {
                if (error) *error = s.name + " has changed since it was loaded (it has an analysis now or is running).";
                return false;
            }
            if (!now.ownerSlug.isEmpty() && now.ownerSlug != userSlug() && !m_admin) {
                if (error) *error = s.name + " belongs to another user.";
                return false;
            }
        }
    }
    QVector<Sample*> created;   // new samples: their files go again if the start fails
    for (const auto& r : runs) {
        const bool fresh = r.first->id.isEmpty();
        if (!saveSample(*r.first, error)) return false;
        if (fresh) created << r.first;
    }
    QVector<QPair<int, Sample>> list;
    for (const auto& r : runs) list << qMakePair(r.second, *r.first);
    if (!m_analyser->startPorts(list, error)) {
        for (Sample* s : created) {
            QFile::remove(s->path);
            s->id.clear();
            s->path.clear();
        }
        return false;
    }
    for (const auto& r : runs) {
        Sample& s = *r.first;
        const int port = r.second;
        s.port = port;
        s.status = Status::Analysing;
        s.start = QDateTime::currentDateTime();
        s.end = {};
        s.points.clear();
        s.p0Readings.clear();
        s.uncertain.clear();
        s.instrument = m_analyser->simulated() ? QStringLiteral("simulator") : m_analyser->state().model;
        s.note(QStringLiteral("Analysis started on port %1: %2, %3").arg(port).arg(s.method.name, s.method.pointsSummary()));
        m_live[s.id] = s;
        m_portSample[port] = s.id;
        persist(s.id);
        emit event({{"kind", "analysis_start"}, {"sample", s.name}, {"id", s.id}, {"port", port}, {"method", s.method.name}});
    }
    return true;
}

bool Session::skipAnalysis(int port, QString* error) {
    if (!m_analyser || !m_analyser->skip(port, error)) return false;
    if (Sample* s = live(m_portSample.value(port))) {
        s->note("Analysis: wait skipped");
        persist(s->id);
    }
    emit event({{"kind", "skip"}, {"text", QStringLiteral("Wait skipped on port %1").arg(port)}});
    return true;
}

bool Session::stopAnalysis(int port, QString* error) { return m_analyser && m_analyser->stop(port, error); }

bool Session::clearPort(int port, QString* error) {
    if (!m_analyser) {
        if (error) *error = "No instrument connected.";
        return false;
    }
    if (!m_analyser->clear(port, error)) return false;
    m_portSample.remove(port);
    return true;
}

bool Session::finishAnalysis(int port, QString* error) {
    if (!m_analyser || !m_analyser->finish(port, error)) return false;
    if (Sample* s = live(m_portSample.value(port))) {
        s->note(QStringLiteral("Analysis finished early after %1 points").arg(s->points.size()));
        persist(s->id);
    }
    emit event({{"kind", "finish"}, {"text", QStringLiteral("Analysis finished early on port %1").arg(port)}});
    return true;
}

bool Session::pauseAnalysis(int port, QString* error) {
    if (!m_analyser || !m_analyser->pause(port, error)) return false;
    if (Sample* s = live(m_portSample.value(port))) {
        s->note("Analysis paused");
        persist(s->id);
    }
    emit event({{"kind", "pause"}, {"text", QStringLiteral("Analysis paused on port %1").arg(port)}});
    return true;
}

bool Session::resumeAnalysis(int port, QString* error) {
    if (!m_analyser || !m_analyser->resume(port, error)) return false;
    if (Sample* s = live(m_portSample.value(port))) {
        s->note("Analysis resumed");
        persist(s->id);
    }
    emit event({{"kind", "resume"}, {"text", QStringLiteral("Analysis resumed on port %1").arg(port)}});
    return true;
}

void Session::onPoint(int port, const Point& p) {
    Sample* s = live(m_portSample.value(port));
    if (!s) return;
    s->points << p;
    persist(s->id);
}

void Session::onP0(int port, double minutes, double p0) {
    Sample* s = live(m_portSample.value(port));
    if (!s) return;
    s->p0Readings << QPointF(minutes, p0);
    s->note(QStringLiteral("P₀ measured: %1 mmHg").arg(p0, 0, 'f', 2));
    persist(s->id);
}

void Session::onFreeSpace(int port, double warm, double cold) {
    Sample* s = live(m_portSample.value(port));
    if (!s) return;
    s->warmFs = warm;
    s->coldFs = cold;
    persist(s->id);
}

void Session::onUncertain(int port, const QString& why) {
    Sample* s = live(m_portSample.value(port));
    if (!s) return;
    if (!why.isEmpty() && s->uncertain != why) s->note(why);
    else if (why.isEmpty() && !s->uncertain.isEmpty()) s->note("The points are this sample's");
    s->uncertain = why;
    persist(s->id);
    if (!why.isEmpty()) emit message(QStringLiteral("Port %1: %2. Choose Whose points?").arg(port).arg(why), true);
}

QVector<int> Session::inDoubtWith(int port) const {
    QVector<int> ports;
    if (!m_analyser) return ports;
    const AnalyserState st = m_analyser->state();
    Sample s, o;
    if (port < 1 || port > kPorts || st.ports[port - 1].uncertain.isEmpty() || !liveSample(m_portSample.value(port), &s)) return ports;
    for (int k = 1; k <= kPorts; ++k)
        if (!st.ports[k - 1].uncertain.isEmpty() && liveSample(m_portSample.value(k), &o) &&
            (k == port || (s.start.isValid() && o.start.isValid() && std::abs(s.start.secsTo(o.start)) <= 60)))
            ports << k;
    return ports;
}

bool Session::confirmRun(int port, bool own, QString* error) {
    const QVector<int> group = inDoubtWith(port);
    if (group.isEmpty()) {
        if (error) *error = "There is no analysis in doubt on this port.";
        return false;
    }
    QStringList names;
    QVector<QString> others;   // samples whose points are now known not to be theirs
    const AnalyserState st = m_analyser->state();
    for (int k = 1; k <= kPorts; ++k) {
        if (st.ports[k - 1].uncertain.isEmpty()) continue;
        if (group.contains(k)) names << st.ports[k - 1].sampleName;
        if (group.contains(k) != own) others << m_portSample.value(k);
    }
    // first of all those points go into a record of their own: a wrong answer loses nothing
    QVector<Sample> kept;
    const auto giveUp = [&] {
        for (const Sample& k : kept) QFile::remove(k.path);
        return false;
    };
    for (const QString& id : others) {
        Sample s;
        if (!liveSample(id, &s) || !s.hasData()) continue;   // without points: its P₀ and free space go to the log, below
        Sample k;
        k.name = QStringLiteral("Points not from %1, port %2, %3").arg(s.name).arg(s.port).arg(QDate::currentDate().toString("d MMM yyyy"));
        k.owner = s.owner;
        k.ownerSlug = s.ownerSlug;
        k.created = k.end = QDateTime::currentDateTime();
        k.status = Status::Stopped;
        k.instrument = s.instrument;
        k.port = s.port;
        k.method = s.method;
        k.massBefore = s.mass();
        k.points = s.points;
        k.p0Readings = s.p0Readings;
        k.warmFs = s.warmFs;
        k.coldFs = s.coldFs;
        k.uncertain = QStringLiteral("They were answered to be not from %1 (%2), but P/P₀ and the quantities are calculated with its method "
                                     "and mass, %3 g. %4").arg(s.name, s.id, QString::number(s.mass(), 'f', 4), s.uncertain);
        k.note(k.uncertain);
        QString why;
        if (!saveSample(k, &why)) {
            if (error) *error = why + "\nThe points could not be put aside: nothing was changed.";
            return giveUp();
        }
        kept << k;
    }
    if (!m_analyser->confirmRun(port, own, error)) return giveUp();
    for (const Sample& k : kept) emit message("The points are kept as \"" + k.name + "\" in Results", false);
    for (const QString& id : others) {
        Sample s;
        if (!findSample(id, &s) || s.status == Status::Analysing) continue;
        if (std::any_of(kept.begin(), kept.end(), [&](const Sample& k) { return k.port == s.port; })) s.note(QStringLiteral("The points received are not this sample's: kept as \"Points not from %1\"").arg(s.name));
        for (const QPointF& q : s.p0Readings) s.note(QStringLiteral("Not this sample's: P₀ %1 mmHg, %2 min after the start of the analysis").arg(QString::number(q.y(), 'g', 9)).arg(QString::number(q.x(), 'g', 9)));
        if (s.method.freeSpace == "measured" && std::isfinite(s.coldFs))
            s.note("Not this sample's: " + freeSpaceLine(QString::number(s.warmFs, 'g', 9), QString::number(s.coldFs, 'g', 9), true,
                                                          0));   // not this sample's: its bath is not known, so none is named
        s.points.clear();
        s.p0Readings.clear();
        s.warmFs = s.coldFs = NAN;
        s.uncertain.clear();
        m_live[id] = s;   // not saved: said, kept, and saved as soon as it can be (saveUnsaved)
        if (persist(id)) m_live.remove(id);
    }
    emit event({{"kind", "confirm_run"}, {"text", (own ? QStringLiteral("The TriStar's analysis is of ") : QStringLiteral("The TriStar's analysis is not of ")) + names.join(", ")}});
    return true;
}

void Session::onStep(int port, const QString& text) {
    emit step(port, text);
    Sample* s = live(m_portSample.value(port));
    if (!s) return;
    if (text.startsWith("Adsorption:") || text.startsWith("Desorption:")) return;   // one line per point is too much
    s->note(text);
    persist(s->id);
}

void Session::onAnalysisFinished(int port, bool complete, const QString& text) {
    const QString id = m_portSample.value(port);
    Sample* s = live(id);
    if (!s) return;
    s->end = QDateTime::currentDateTime();
    s->status = complete ? Status::Complete : Status::Stopped;
    s->note(text);
    const bool saved = persist(id);
    emit event({{"kind", "analysis_end"}, {"sample", s->name}, {"id", id}, {"port", port},
                {"result", complete ? "complete" : "stopped"}, {"points", int(s->points.size())}});
    if (saved) m_live.remove(id);   // not saved: kept, and saved before the sign-off (saveUnsaved)
}

// ---------------------------------------------------------------- misc

void Session::problem(const QString& note) { emit event({{"kind", "problem"}, {"note", note}}); }

void Session::onTraffic(const QString& device, bool out, const QByteArray& bytes) {
    emit traffic(device, out ? QStringLiteral("out") : QStringLiteral("in"), bytes);
    log().add(device, out, bytes, QDateTime::currentMSecsSinceEpoch());
}

// A command built but not sent (monitoring only): in the traffic log as dir "shadow", for comparison with recordings
// of the instrument's own software (LibreSorbCLI shadow compare).
void Session::onShadow(const QString& device, const QString& what, const QByteArray& message) {
    emit traffic(device, QStringLiteral("shadow"), message);
    log().shadow(device, what, message, QDateTime::currentMSecsSinceEpoch());
}

TrafficLog& Session::log() {
    if (!m_traffic) m_traffic.reset(new TrafficLog(m_root + "/logs/traffic"));
    return *m_traffic;
}

}  // namespace sorb
