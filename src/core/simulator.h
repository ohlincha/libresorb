#pragma once
// The built-in simulator: a TriStar 3000 with three ports and a SmartPrep with six stations, run in simulated time
// (speed: simulated seconds per real second). Each sample gets its own made-up material (from its name), so
// different samples give different isotherms: a multilayer film (Harkins–Jura), some micropores, and mesopores that
// fill by capillary condensation on adsorption and empty at lower pressure on desorption (a hysteresis loop).
#include "core/instruments.h"

#include <QElapsedTimer>
#include "qtcompat.h"

class QTimer;

namespace sorb {

struct Material {
    double area = 20;        // m²/g of wall and external surface
    double microVolume = 0;  // cm³/g liquid
    double mesoVolume = 0;   // cm³/g liquid
    double modeNm = 8, sigma = 0.35;   // log-normal pore diameters
    static Material fromName(const QString& name);   // stable for a given name
    double adsorbed(double x, bool desorption, double density = 0.0015468) const;   // cm³/g STP
};

class SimAnalyser : public Analyser {
    Q_OBJECT
public:
    explicit SimAnalyser(QObject* parent = nullptr);
    bool simulated() const override { return true; }
    bool canControl() const override { return true; }
    AnalyserState state() const override { return m_st; }
    bool start(int port, const Sample& sample, QString* error) override;
    bool skip(int port, QString* error) override;
    bool stop(int port, QString* error) override;
    bool clear(int port, QString* error) override;
    bool finish(int port, QString* error) override;
    bool pause(int port, QString* error) override;
    bool resume(int port, QString* error) override;
    void setSpeed(double s) { m_speed = s; }
    double speed() const { return m_speed; }
    void advance(double seconds);   // run simulated time forward (tests, the demo)

private:
    struct Run {
        Sample sample;
        Material mat;
        QVector<TablePoint> table;
        int next = 0;            // next table point
        double phaseLeft = 0;    // s
        double phaseTotal = 0;   // s, the length of the phase on entry
        bool paused = false;
        double elapsed = 0;      // s since start
        double lastP0 = -1e9;    // s
        double p0 = 760;
        bool active = false;
    };
    void tick();
    void stepRun(int port, double dt);
    void enter(int port, Phase ph, double seconds, const QString& text);
    void measurePoint(int port);
    double pointSeconds(double x) const;
    void updateDerived();
    void updateStep(int port);   // step index, countdown, settling time, whether Skip wait may act
    AnalyserState m_st;
    Run m_run[kPorts];
    QTimer* m_timer = nullptr;
    QElapsedTimer m_clock;
    double m_speed = 60;
    QRandomGenerator m_rng{20261204};
};

class SimDegasser : public Degasser {
    Q_OBJECT
public:
    explicit SimDegasser(QObject* parent = nullptr);
    bool simulated() const override { return true; }
    bool canControl() const override { return true; }
    DegasserState state() const override { return m_st; }
    bool start(int station, const Sample& sample, QString* error) override;
    bool skip(int station, QString* error) override;
    bool stop(int station, QString* error) override;
    bool clear(int station, QString* error) override;
    bool setGas(int station, bool open, QString* error) override;
    bool setTemperature(int station, int celsius, QString* error) override;
    void setSpeed(double s) { m_speed = s; }
    void advance(double seconds);

private:
    struct Prog { QVector<DegasStage> stages; double minute = 0; double sinceTrace = 0; double hold = NAN; };
    void endHeating(int i, bool complete);
    void tick();
    void stepStation(int i, double dtMin);
    DegasserState m_st;
    Prog m_prog[kStations];
    QTimer* m_timer = nullptr;
    QElapsedTimer m_clock;
    double m_speed = 60;
};

}  // namespace sorb
