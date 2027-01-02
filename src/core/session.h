#pragma once
// One LibreSorb session: the two instruments (simulator or serial ports), the data folder, who is signed in, and the
// samples on the degas stations and analysis ports. Every change to a running sample is saved at once (after each
// point, each degas minute is kept in memory and saved every few minutes and at the end).
#include "core/instruments.h"
#include "core/fileread.h"
#include "core/sample.h"
#include "core/trafficlog.h"

#include <QHash>
#include <QSet>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <memory>

class QFile;

namespace sorb {

class SimAnalyser;
class SimDegasser;

class Session : public QObject {
    Q_OBJECT
public:
    explicit Session(const QString& dataRoot, QObject* parent = nullptr);
    ~Session() override;

    // instruments: "sim" for the simulator, or serial port names ("COM3", "/dev/ttyUSB0"); empty = not connected
    bool connectInstruments(const QString& analyserPort, const QString& degasserPort, QString* error);
    // real instruments: send start, skip, pause and stop (true), or only log the commands (false, monitoring)
    void setControl(bool on);
    bool control() const { return m_control; }
    // the TriStar's calibration file (the manufacturer's .CAL / cal<serial>.dat), sent after each connect with control
    // on; empty: none (monitoring works, runs cannot start). Returns false with the reason if it cannot be read.
    bool setCalibrationFile(const QString& path, QString* error = nullptr);
    void disconnectInstruments();
    // runs left on the real instruments, with a record to go on with: on the TriStar, on the SmartPrep (nothing connected needed)
    bool runsToTakeUp(bool tristar, bool smartprep) const;
    Analyser* analyser() const { return m_analyser; }
    Degasser* degasser() const { return m_degasser; }
    bool simulated() const;
    void setSimSpeed(double s);
    double simSpeed() const { return m_speed; }
    void advanceSimulation(double seconds);   // the simulator only (tests, the demo)

    QString dataRoot() const { return m_root; }
    void setDataRoot(const QString& dir);
    void setUser(const QString& name, const QString& slug, bool admin);
    void clearUser();
    QString userName() const { return m_user; }
    QString userSlug() const { return m_slug.isEmpty() ? QStringLiteral("guest") : m_slug; }
    bool isAdmin() const { return m_admin; }
    QString methodsDir() const { return m_root + "/" + userSlug() + "/methods"; }
    QString labMethodsDir() const { return m_root + "/methods"; }

    // samples
    Sample newSample(const QString& name) const;     // with the user's last methods, not yet saved
    bool saveSample(Sample& s, QString* error = nullptr);   // sets the path if new
    bool findSample(const QString& id, Sample* s) const;
    QVector<Sample> samples(bool everyone = false) const;
    // an instrument file, or a text or AIF file as an imported sample (with the answers to what it leaves open)
    bool importSmp(const QString& path, Sample* s, QString* error, const ReadChoices& choices = {}, OpenQuestion* q = nullptr);
    // a LibreSorb sample from elsewhere (another PC's .json): saved for the signed-in user under a new id; a run that was
    // going on there is closed as when the program is closed during it; the f-ratio reference (an id there) is dropped
    bool copyInSample(Sample* s, const QString& fileName, QString* error = nullptr);

    bool startDegas(Sample& s, int station, QString* error);
    bool startAnalysis(Sample& s, int port, QString* error);
    // several ports in one go (the TriStar starts all its ports together): (sample, port) pairs
    bool startAnalyses(const QVector<QPair<Sample*, int>>& runs, QString* error);
    bool checkAnalysis(const Sample& s, QString* error) const;   // the sample can be analysed (name, mass, method)
    bool skipDegas(int station, QString* error);
    bool stopDegas(int station, QString* error);
    bool clearStation(int station, QString* error);
    bool skipAnalysis(int port, QString* error);
    bool stopAnalysis(int port, QString* error);
    bool clearPort(int port, QString* error);   // a finished or stopped port becomes free (the sample stays in Results)
    bool finishAnalysis(int port, QString* error);
    bool pauseAnalysis(int port, QString* error);
    bool resumeAnalysis(int port, QString* error);
    // the analyser's run, taken up again, may be somebody else's (PortState::uncertain). own: the points are the
    // samples'; otherwise the points received are moved from them to a record of their own ("Points not from X, port N, date")
    // Answered for the port's sample and those started with it (inDoubtWith)
    bool confirmRun(int port, bool own, QString* error);
    QVector<int> inDoubtWith(int port) const;
    // the sample on a port or station (running or finished there), or empty
    QString sampleOnPort(int port) const { return m_portSample.value(port); }
    QString sampleOnStation(int station) const { return m_stationSample.value(station); }
    bool liveSample(const QString& id, Sample* s) const;   // the in-memory copy of a running sample

    void problem(const QString& note);
    void emitEvent(const QJsonObject& e) { emit event(e); }

signals:
    void instrumentsChanged();   // connected or disconnected
    void sampleChanged(const QString& id);
    void event(const QJsonObject& e);
    void message(const QString& text, bool error);
    void step(int port, const QString& text);   // what the analyser is doing on a port
    void traffic(const QString& device, const QString& dir, const QByteArray& bytes);   // dir: out, in, shadow

private:
    void onPoint(int port, const Point& p);
    void onP0(int port, double minutes, double p0);
    void onFreeSpace(int port, double warm, double cold);
    void onUncertain(int port, const QString& why);
    void onStep(int port, const QString& text);
    void onAnalysisFinished(int port, bool complete, const QString& text);
    void onTemperature(int station, double minutes, double temp);
    void onDegasFinished(int station, bool complete, const QString& text);
    void onStationCooled(int station);
    void onTraffic(const QString& device, bool out, const QByteArray& bytes);
    void onShadow(const QString& device, const QString& what, const QByteArray& message);
    Sample* live(const QString& id);
    bool persist(const QString& id);
    static constexpr int kSaveAgain = 30000;   // ms
    void saveAgain();
    bool saveUnsaved();                     // saves again the live samples whose last save failed; true: all saved
    QSet<QString> m_unsaved;                // live samples whose last save failed (the instrument keeps its copy)
    void closeStaleRuns();   // samples left running by a closed program: taken up again on the real instruments

    QString m_root, m_user, m_slug;
    bool m_admin = false;
    QPointer<Analyser> m_analyser;
    QPointer<Degasser> m_degasser;
    double m_speed = 60;
    QHash<QString, Sample> m_live;          // running samples by id
    QHash<int, QString> m_portSample, m_stationSample;
    QHash<QString, double> m_lastSave;     // trace minute of the last save, by id
    std::unique_ptr<TrafficLog> m_traffic;
    TrafficLog& log();
    bool m_control = true;
    QByteArray m_calibration;
};

}  // namespace sorb
