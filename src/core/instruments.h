#pragma once
// The two instruments as the program sees them: an analyser with three ports (TriStar 3000) and a degasser with six
// stations (SmartPrep). Each has a simulator (always available, offline) and a serial driver. Same calls and states
// for both, so the window works the same on the simulator and on the instrument.
#include "core/sample.h"

#include <QJsonObject>
#include <QObject>
#include <QString>

namespace sorb {

constexpr int kPorts = 3;
constexpr int kStations = 6;

enum class Phase { Idle, Evacuating, LeakTest, FreeSpace, Cooling, MeasuringP0, Adsorption, Desorption, Finishing, Done, Stopped };
QString phaseText(Phase p);

struct PortState {
    Phase phase = Phase::Idle;
    QString sampleId, sampleName, step;   // step: what happens now, in words
    int point = 0, total = 0;             // the point being measured (1-based) and the number planned
    double pressure = NAN;                // mmHg
    double target = NAN;                  // P/P0 aimed at
    double minutesLeft = NAN;
    // the planned steps (AnalysisMethod::stepNames) and where the run is: stepIndex 0-based, -1 before the start
    QStringList steps;
    int stepIndex = -1;
    double waitLeft = NAN;      // s left of a timed wait (evacuation, leak test, cooling); NaN: no countdown
    double settling = NAN;      // s since a point began to settle (its end is not known in advance); NaN: not settling
    bool canSkip = false;       // a wait that Skip wait may end now
    bool canFinish = false;     // Finish now may end the isotherm here (points measured, driver supports it)
    bool paused = false;
    QString uncertain;          // the points may not be this sample's: why (see Analyser::confirmRun); empty: they are
    qint64 uncertainStart = 0;  // when that analysis started (ms): the same within a minute is the same analysis
    bool elsewhere = false;     // an analysis on this port that LibreSorb does not follow (started by other software)
    bool busy() const { return phase != Phase::Idle && phase != Phase::Done && phase != Phase::Stopped; }
};

struct AnalyserState {
    bool connected = false;
    QString model = "TriStar 3000", firmware, serial, note;   // note: a short line under the status (errors, read-only)
    PortState ports[kPorts];
    double manifold = NAN, temperature = NAN, p0 = NAN, servo = NAN;   // mmHg, °C
    unsigned valves = 0;            // bit n = valve n+1
    bool dewarUp = false;
    double dewarLevel = NAN;        // 0–1, fraction of LN2 left (simulator)
};

class Analyser : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual bool simulated() const = 0;
    // false: the connection only watches (status and log); start, skip, pause and stop are refused
    virtual bool canControl() const = 0;
    virtual AnalyserState state() const = 0;
    virtual bool start(int port, const Sample& sample, QString* error) = 0;   // port 1–3
    // true: all ports start in one go and none can be added while a run goes on (the TriStar); startPorts() then
    // starts them together
    virtual bool startsTogether() const { return false; }
    virtual bool startPorts(const QVector<QPair<int, Sample>>& runs, QString* error) {
        for (const auto& r : runs)
            if (!start(r.first, r.second, error)) return false;
        return true;
    }
    // a run on the real instrument that LibreSorb was not connected to (program closed, cable pulled): take it up
    // again; the points it already has are not fetched again
    virtual void adopt(int port, const Sample& sample) { Q_UNUSED(port); Q_UNUSED(sample); }
    // the operator's answer for a run taken up again that may be somebody else's (PortState::uncertain): it is the
    // samples' own (true), or not (false: LibreSorb leaves it to the program that started it). For the port's sample
    // and those started with it
    virtual bool confirmRun(int port, bool own, QString* error) {
        Q_UNUSED(port);
        Q_UNUSED(own);
        if (error) *error = "There is no analysis in doubt.";
        return false;
    }
    virtual bool skip(int port, QString* error) = 0;
    virtual bool stop(int port, QString* error) = 0;
    virtual bool clear(int port, QString* error) = 0;   // a finished or stopped port becomes free
    // ends the isotherm after the points measured so far and finishes the run normally (complete, not stopped)
    virtual bool finish(int port, QString* error) = 0;
    virtual bool pause(int port, QString* error) = 0;    // suspend the run on the port; resume() continues it
    virtual bool resume(int port, QString* error) = 0;
    virtual void close() {}

signals:
    void changed();
    void pointMeasured(int port, const sorb::Point& p);
    void p0Measured(int port, double minutes, double p0);
    void freeSpace(int port, double warm, double cold);
    void uncertain(int port, const QString& why);   // the points from now on may not be the sample's; empty: they are
    void step(int port, const QString& text);
    void finished(int port, bool complete, const QString& text);
    void message(const QString& text, bool error);   // for the session log
};

enum class StationPhase { Free, Ramp, Soak, Cool, Done, Stopped };
QString stationPhaseText(StationPhase p);

struct StationState {
    StationPhase phase = StationPhase::Free;
    QString sampleId, sampleName;
    double temp = NAN, setpoint = NAN;   // °C
    int stage = 0, stages = 0;           // current stage, 1-based
    double soakLeft = NAN;               // minutes
    double minutesLeft = NAN;            // until the station is free (heating and cooling)
    double minutesTotal = NAN;           // heating and cooling of the whole programme, at its start
    // how the heating ended (Done, Stopped), also while the station still cools; Free: no programme of ours, or cleared
    StationPhase ended = StationPhase::Free;
    char flag = '0';                     // the SmartPrep's flag: 0 none, S started, F finished, K skipped or cancelled
    bool gas = false;                    // gas flow valve open
    bool pending = false;                // a degas of ours started (or taken up again) that has not heated yet
    bool heating() const { return phase == StationPhase::Ramp || phase == StationPhase::Soak; }
    bool busy() const { return phase == StationPhase::Ramp || phase == StationPhase::Soak || phase == StationPhase::Cool; }
};

struct DegasserState {
    bool connected = false;
    QString model = "SmartPrep", firmware, serial, note;
    StationState stations[kStations];
};

class Degasser : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual bool simulated() const = 0;
    virtual bool canControl() const = 0;
    virtual DegasserState state() const = 0;
    virtual bool start(int station, const Sample& sample, QString* error) = 0;   // station 1–6
    virtual bool skip(int station, QString* error) = 0;
    virtual bool stop(int station, QString* error) = 0;
    virtual bool clear(int station, QString* error) = 0;   // takes the sample off a station whose
                                                           // heating has ended (gas off; also while it cools)
    virtual void adopt(int station, const Sample& sample) { Q_UNUSED(station); Q_UNUSED(sample); }   // see Analyser::adopt
    // gas flow on/off, except while a degas heats; a free station: heat to a temperature (°C; 20 = heater down to room temperature, as after a degas)
    virtual bool setGas(int station, bool open, QString* error) = 0;
    virtual bool setTemperature(int station, int celsius, QString* error) = 0;
    virtual void close() {}

signals:
    void changed();
    void temperature(int station, double minutes, double temp);   // once a simulated or real minute
    void finished(int station, bool complete, const QString& text);   // the heating has ended (the station may still cool)
    void cooled(int station);                                         // after a complete degas: cooled down, free
    void message(const QString& text, bool error);
};

}  // namespace sorb
