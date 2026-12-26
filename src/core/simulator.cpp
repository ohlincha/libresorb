#include "core/simulator.h"
#include "qtcompat.h"

#include "core/calc.h"

#include <QCryptographicHash>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace sorb {

QString phaseText(Phase p) {
    switch (p) {
    case Phase::Idle: return "Free";
    case Phase::Evacuating: return "Evacuating";
    case Phase::LeakTest: return "Leak test";
    case Phase::FreeSpace: return "Free space";
    case Phase::Cooling: return "Cooling";
    case Phase::MeasuringP0: return "Measuring P₀";
    case Phase::Adsorption: return "Adsorption";
    case Phase::Desorption: return "Desorption";
    case Phase::Finishing: return "Finishing";
    case Phase::Done: return "Complete";
    case Phase::Stopped: return "Stopped";
    }
    return {};
}

QString stationPhaseText(StationPhase p) {
    switch (p) {
    case StationPhase::Free: return "Free";
    case StationPhase::Ramp: return "Ramp";
    case StationPhase::Soak: return "Soak";
    case StationPhase::Cool: return "Cooling";
    case StationPhase::Done: return "Degassed";
    case StationPhase::Stopped: return "Stopped";
    }
    return {};
}

// ---------------------------------------------------------------- material

Material Material::fromName(const QString& name) {
    const QByteArray h = QCryptographicHash::hash(name.trimmed().toLower().toUtf8(), QCryptographicHash::Md5);
    auto u = [&](int i) { return (quint8(h[i]) * 256 + quint8(h[i + 1])) / 65535.0; };
    Material m;
    // reference materials, one per IUPAC isotherm type (teaching and demonstration); other names get a material of
    // their own made from the name
    const QString lc = name.toLower();
    auto preset = [&](double area, double micro, double meso, double mode, double sigma) {
        m.area = area; m.microVolume = micro; m.mesoVolume = meso; m.modeNm = mode; m.sigma = sigma;
        return m;
    };
    if (lc.contains("zeolite")) return preset(600, 0.28, 0, 8, 0.3);       // Type Ia
    if (lc.contains("alumina")) return preset(12, 0, 0, 8, 0.3);          // Type II
    if (lc.contains("sba-15")) return preset(650, 0.05, 1.0, 7, 0.08);    // Type IVa, H1
    if (lc.contains("mcm-41")) return preset(1000, 0, 0.9, 3.2, 0.06);    // Type IVb
    m.area = std::exp(std::log(3.0) + u(0) * std::log(400.0 / 3.0));
    m.microVolume = m.area * 0.00018 * u(2) * u(2);
    m.modeNm = 3.0 + 25.0 * u(6) * u(6);
    // cylindrical pores of diameter D (nm) holding V (cm³/g) have a wall area of 4000 V / D (m²/g): the pores take
    // 15 to 75 % of the surface, so that BJH and BET agree as they do on real samples
    m.mesoVolume = m.area * (0.15 + 0.6 * u(4)) * m.modeNm / 4000.0;
    m.sigma = 0.2 + 0.3 * u(8);
    return m;
}

double Material::adsorbed(double x, bool desorption, double density) const {
    if (x <= 0) return 0;
    x = std::min(x, 0.9995);
    const double t = calc::thickness(calc::Curve::HarkinsJura, x);   // Å
    const double k = 3000.0;
    const double micro = microVolume / density * (k * x / (1 + k * x));
    // capillary condensation: a pore of diameter D (Å) fills when D <= 2 (rk/2 + t) (cylindrical meniscus) and, on
    // desorption, empties when D > 2 (rk + t) (hemispherical meniscus). Pores below 4 nm fill and empty reversibly,
    // so the loop closes by itself above P/P0 0.42 without a cavitation step.
    const double rk = -calc::kN2AdsorbateFactor / std::log(x);
    const double dAds = 2.0 * (rk / 2.0 + t), dDes = 2.0 * (rk + t);
    double filled = 0, total = 0, openWall = 0, wall = 0;   // wall: 1/D-weighted (a pore's wall area per volume)
    const int n = 160;
    for (int i = 0; i < n; ++i) {
        const double d = 10.0 * std::exp(std::log(1.5) + (std::log(300.0) - std::log(1.5)) * (i + 0.5) / n);   // Å
        const double z = (std::log(d / 10.0) - std::log(modeNm)) / sigma;
        const double w = std::exp(-0.5 * z * z);
        total += w;
        wall += w / d;
        if (d <= dAds || (desorption && d >= 40.0 && d <= dDes)) filled += w;
        else openWall += w / d;
    }
    const double meso = total > 0 ? mesoVolume / density * filled / total : 0;
    // the multilayer grows only on surface still open: the outer surface and the walls of pores not yet filled (a
    // filled pore, and the micropores, hold no film), so mesoporous solids level off at high P/P0 (Types I and IV)
    const double microArea = 2000.0 * microVolume;   // m²/g, slit micropores about 1 nm wide
    const double mesoArea = total > 0 ? 4000.0 * mesoVolume * (wall / total) * 10.0 : 0;   // 4000 V / D(nm)
    const double outer = std::max(area - microArea - mesoArea, 0.02 * area);
    const double open = outer + (wall > 0 ? mesoArea * openWall / wall : 0);
    const double film = open / (1e4 * density) * t;   // t-plot: slope = area / (1e4 D)
    return film + micro + meso;
}

// ---------------------------------------------------------------- analyser

SimAnalyser::SimAnalyser(QObject* parent) : Analyser(parent) {
    m_st.connected = true;
    m_st.model = "TriStar 3000";
    m_st.firmware = "simulator";
    m_st.serial = "SIM";
    m_st.manifold = 0.01;
    m_st.temperature = 27.3;
    m_st.p0 = 760.0;
    m_st.dewarLevel = 1.0;
    for (PortState& p : m_st.ports) p.pressure = 0.01;
    m_timer = new QTimer(this);
    m_timer->setInterval(250);
    connect(m_timer, &QTimer::timeout, this, &SimAnalyser::tick);
    m_clock.start();
    m_timer->start();
}

void SimAnalyser::tick() {
    const double dt = m_clock.restart() / 1000.0 * m_speed;
    advance(dt);
}

void SimAnalyser::advance(double seconds) {
    // big jumps run in steps of one simulated minute so no phase is skipped
    while (seconds > 0) {
        const double dt = std::min(seconds, 60.0);
        for (int i = 0; i < kPorts; ++i)
            if (m_run[i].active && !m_run[i].paused) stepRun(i, dt);
        seconds -= dt;
    }
    for (int i = 0; i < kPorts; ++i)
        if (m_run[i].active) updateStep(i);
    updateDerived();
    emit changed();
}

void SimAnalyser::updateDerived() {
    double top = 0.01;
    bool cold = false;
    for (int i = 0; i < kPorts; ++i) {
        const PortState& p = m_st.ports[i];
        if (!std::isnan(p.pressure)) top = std::max(top, p.pressure);
        cold |= p.phase == Phase::FreeSpace || p.phase == Phase::Cooling || p.phase == Phase::MeasuringP0 ||
                p.phase == Phase::Adsorption || p.phase == Phase::Desorption;
    }
    m_st.manifold = top * (top > 1 ? 1.03 : 1.0);
    m_st.dewarUp = cold;
    const double t = qtcompat::currentSecsSinceEpoch() / 600.0;
    m_st.temperature = 27.3 + 0.2 * std::sin(t);
    m_st.valves = cold ? 0x0219 : 0;
}

void SimAnalyser::enter(int port, Phase ph, double seconds, const QString& text) {
    PortState& p = m_st.ports[port];
    p.phase = ph;
    p.step = text;
    m_run[port].phaseLeft = seconds;
    m_run[port].phaseTotal = seconds;
    updateStep(port);
    emit step(port + 1, text);
}

// A point is dosed first (no wait to skip), then settles until the pressure is stable: its end is not known in
// advance, so the window shows the time it has settled, not a countdown. Evacuation, the leak test and cooling are
// timed waits with a countdown.
static constexpr double kDoseS = 20;

void SimAnalyser::updateStep(int port) {
    const Run& r = m_run[port];
    PortState& p = m_st.ports[port];
    const AnalysisMethod& m = r.sample.method;
    const int leak = m.leakTest ? 1 : 0, fs = m.freeSpace == "measured" ? 1 : 0;
    const int cool = 1 + leak + fs, first = cool + 1 + (m.p0Mode == "intervals" ? 1 : 0);
    p.waitLeft = NAN;
    p.settling = NAN;
    p.canSkip = false;
    p.paused = r.paused;
    p.canFinish = r.active && r.next > 0 && r.next < r.table.size() &&
                  (p.phase == Phase::MeasuringP0 || p.phase == Phase::Adsorption || p.phase == Phase::Desorption);
    switch (p.phase) {
    case Phase::Evacuating: p.stepIndex = 0; break;
    case Phase::LeakTest: p.stepIndex = 1; break;
    case Phase::FreeSpace: p.stepIndex = 1 + leak; break;
    case Phase::Cooling: p.stepIndex = cool; break;
    case Phase::MeasuringP0: p.stepIndex = r.next == 0 ? cool + 1 : first + r.next; break;
    case Phase::Adsorption:
    case Phase::Desorption: p.stepIndex = first + r.next; break;
    case Phase::Finishing: p.stepIndex = int(p.steps.size()) - 1; break;
    default: break;
    }
    if (p.phase == Phase::Evacuating || p.phase == Phase::LeakTest || p.phase == Phase::Cooling) {
        p.waitLeft = std::max(0.0, r.phaseLeft);
        p.canSkip = true;
    } else if ((p.phase == Phase::Adsorption || p.phase == Phase::Desorption) && r.next < r.table.size()) {
        const TablePoint& tp = r.table[r.next];
        const double in = r.phaseTotal - r.phaseLeft;
        const QString x = QString::number(tp.x, 'f', tp.x >= 0.99 ? 3 : 2);
        const QString branch = tp.desorption ? "Desorption" : "Adsorption";
        if (in < kDoseS) {
            p.step = QStringLiteral("%1: dosing to P/P₀ %2").arg(branch, x);
        } else {
            p.settling = in - kDoseS;
            p.canSkip = true;
            p.step = QStringLiteral("%1: settling at P/P₀ %2 (%3 s interval)").arg(branch, x).arg(m.equilS);
        }
    }
}

double SimAnalyser::pointSeconds(double x) const { return 140.0 + 260.0 * x + (x > 0.9 ? 200.0 : 0.0); }

bool SimAnalyser::start(int port, const Sample& s, QString* error) {
    if (port < 1 || port > kPorts) {
        if (error) *error = "There is no port " + QString::number(port) + ".";
        return false;
    }
    Run& r = m_run[port - 1];
    if (m_st.ports[port - 1].busy()) {
        if (error) *error = QStringLiteral("Port %1 is in use.").arg(port);
        return false;
    }
    const QString bad = s.method.check();
    if (!bad.isEmpty()) {
        if (error) *error = bad;
        return false;
    }
    r = Run();
    r.sample = s;
    r.mat = Material::fromName(s.name);
    r.table = s.method.table;
    r.active = true;
    r.p0 = s.method.p0Mode == "entered" ? s.method.p0 : 760.0;
    PortState& p = m_st.ports[port - 1];
    p = PortState();
    p.sampleId = s.id;
    p.sampleName = s.name;
    p.total = int(r.table.size());
    p.steps = s.method.stepNames();
    p.pressure = 760.0;
    const double pump = std::max(0.0, (760.0 - s.method.unrestrictedFrom) / std::max(0.1, s.method.evacRate));
    enter(port - 1, Phase::Evacuating, pump + s.method.evacTimeH * 3600.0,
          QStringLiteral("Evacuating at %1 mmHg/s, then unrestricted for %2 min")
              .arg(s.method.evacRate, 0, 'g', 3)
              .arg(s.method.evacTimeH * 60, 0, 'f', 0));
    emit changed();
    return true;
}

bool SimAnalyser::skip(int port, QString* error) {
    if (port < 1 || port > kPorts || !m_run[port - 1].active) {
        if (error) *error = "Nothing to skip.";
        return false;
    }
    updateStep(port - 1);
    if (!m_st.ports[port - 1].canSkip) {
        if (error) *error = "There is no wait to skip now.";
        return false;
    }
    m_run[port - 1].phaseLeft = 0;
    stepRun(port - 1, 0.001);
    updateStep(port - 1);
    emit changed();
    return true;
}

bool SimAnalyser::pause(int port, QString* error) {
    if (port < 1 || port > kPorts || !m_run[port - 1].active) {
        if (error) *error = "Nothing to pause.";
        return false;
    }
    m_run[port - 1].paused = true;
    m_st.ports[port - 1].paused = true;
    emit step(port, "Analysis paused");
    emit changed();
    return true;
}

bool SimAnalyser::resume(int port, QString* error) {
    if (port < 1 || port > kPorts || !m_run[port - 1].active || !m_run[port - 1].paused) {
        if (error) *error = "Nothing to resume.";
        return false;
    }
    m_run[port - 1].paused = false;
    m_st.ports[port - 1].paused = false;
    emit step(port, "Analysis resumed");
    emit changed();
    return true;
}

bool SimAnalyser::finish(int port, QString* error) {
    if (port < 1 || port > kPorts || !m_run[port - 1].active) {
        if (error) *error = "Nothing to finish.";
        return false;
    }
    updateStep(port - 1);
    Run& r = m_run[port - 1];
    PortState& p = m_st.ports[port - 1];
    if (!p.canFinish) {
        if (error) *error = r.next == 0 ? "No point has been measured yet." : "The isotherm has not started or is already ending.";
        return false;
    }
    // the planned points not measured leave the step list; the point being dosed is dropped
    const AnalysisMethod& m = r.sample.method;
    const int first = 2 + (m.leakTest ? 1 : 0) + (m.freeSpace == "measured" ? 1 : 0) + (m.p0Mode == "intervals" ? 1 : 0);
    const int drop = int(r.table.size()) - r.next;
    if (first + r.next + drop <= p.steps.size()) p.steps.erase(p.steps.begin() + first + r.next, p.steps.begin() + first + r.next + drop);
    r.table.resize(r.next);
    r.paused = false;
    p.paused = false;
    p.total = r.next;
    p.point = r.next;
    p.target = NAN;
    emit step(port, QStringLiteral("Analysis finished after %1 points").arg(r.next));
    enter(port - 1, Phase::Finishing, 240, "Lowering the dewar, warming the sample");
    updateStep(port - 1);
    emit changed();
    return true;
}

bool SimAnalyser::clear(int port, QString* error) {
    if (port < 1 || port > kPorts || m_run[port - 1].active || m_st.ports[port - 1].busy()) {
        if (error) *error = "The port is in use.";
        return false;
    }
    const double pressure = m_st.ports[port - 1].pressure;
    m_st.ports[port - 1] = PortState();
    m_st.ports[port - 1].pressure = pressure;
    emit changed();
    return true;
}

bool SimAnalyser::stop(int port, QString* error) {
    if (port < 1 || port > kPorts || !m_run[port - 1].active) {
        if (error) *error = "Nothing to stop.";
        return false;
    }
    m_run[port - 1].active = false;
    m_run[port - 1].paused = false;
    PortState& p = m_st.ports[port - 1];
    p.phase = Phase::Stopped;
    p.paused = false;
    p.canSkip = false;
    p.waitLeft = p.settling = NAN;
    p.step = "Stopped";
    p.pressure = 0.01;
    emit finished(port, false, "Analysis stopped");
    emit changed();
    return true;
}

void SimAnalyser::measurePoint(int port) {
    Run& r = m_run[port];
    PortState& p = m_st.ports[port];
    const TablePoint& tp = r.table[r.next];
    const double dev = (m_rng.generateDouble() - 0.5) * 0.008;
    const double x = std::clamp(tp.x * (1 + dev), 1e-4, 0.999);
    Point pt;
    pt.p0 = r.p0;
    pt.p = x * r.p0;
    pt.x = x;
    pt.desorption = tp.desorption;
    pt.n = r.mat.adsorbed(x, tp.desorption, r.sample.method.gas.density) * (1 + (m_rng.generateDouble() - 0.5) * 0.003);
    pt.t = r.elapsed / 60.0;
    p.pressure = pt.p;
    emit pointMeasured(port + 1, pt);
    ++r.next;
}

void SimAnalyser::stepRun(int port, double dt) {
    Run& r = m_run[port];
    PortState& p = m_st.ports[port];
    const AnalysisMethod& m = r.sample.method;
    r.elapsed += dt;
    r.phaseLeft -= dt;
    // pressures during the phase
    if (p.phase == Phase::Evacuating) p.pressure = std::max(0.005, p.pressure - m.evacRate * dt);
    if (r.phaseLeft > 0) {
        // time left: this phase, the points still to go, P0 readings and finishing
        double left = r.phaseLeft;
        for (int i = r.next + (p.phase == Phase::Adsorption || p.phase == Phase::Desorption ? 1 : 0); i < r.table.size(); ++i)
            left += pointSeconds(r.table[i].x);
        p.minutesLeft = left / 60.0 + 3.0;
        return;
    }
    switch (p.phase) {
    case Phase::Evacuating:
        if (m.leakTest) {
            enter(port, Phase::LeakTest, m.leakTestS, QStringLiteral("Leak test, %1 s").arg(m.leakTestS));
            break;
        }
        [[fallthrough]];
    case Phase::LeakTest:
        if (m.freeSpace == "measured") {
            enter(port, Phase::FreeSpace, 600 + m.fsEvacTimeH * 3600 + (m.outgasTest ? m.outgasTestS : 0),
                  "Measuring the free space with helium");
            break;
        }
        r.sample.warmFs = m.warmFs;
        r.sample.coldFs = m.coldFs;
        emit freeSpace(port + 1, m.warmFs, m.coldFs);
        enter(port, Phase::Cooling, 180, "Raising the dewar, cooling the sample");
        break;
    case Phase::FreeSpace: {
        const double warm = 7.6 + m_rng.generateDouble() * 0.2, cold = 23.6 + m_rng.generateDouble() * 0.6;
        emit freeSpace(port + 1, warm, cold);
        emit step(port + 1, QStringLiteral("Free space of the tube, cm³ STP at 760 mmHg: %1 warm (room temperature), %2 cold (bath temperature)").arg(warm, 0, 'f', 2).arg(cold, 0, 'f', 2));
        [[fallthrough]];
    }
    case Phase::Cooling:
        if (m.p0Mode == "intervals") {
            enter(port, Phase::MeasuringP0, 120, "Measuring P₀");
            break;
        }
        [[fallthrough]];
    case Phase::MeasuringP0:
        if (p.phase == Phase::MeasuringP0) {
            r.p0 = 755.5 + m_rng.generateDouble() * 3.0;
            r.lastP0 = r.elapsed;
            emit p0Measured(port + 1, r.elapsed / 60.0, r.p0);
            m_st.p0 = r.p0;
        }
        [[fallthrough]];
    case Phase::Adsorption:
    case Phase::Desorption:
        if ((p.phase == Phase::Adsorption || p.phase == Phase::Desorption) && r.next < r.table.size()) measurePoint(port);
        if (r.next >= r.table.size()) {
            p.point = int(r.table.size());
            enter(port, Phase::Finishing, 240, "Lowering the dewar, warming the sample");
            break;
        }
        if (m.p0Mode == "intervals" && r.elapsed - r.lastP0 > m.p0IntervalMin * 60.0 && p.phase != Phase::MeasuringP0) {
            enter(port, Phase::MeasuringP0, 120, "Measuring P₀");
            break;
        }
        {
            const TablePoint& tp = r.table[r.next];
            p.point = r.next + 1;
            p.target = tp.x;
            const double secs = pointSeconds(tp.x) + (tp.x >= 0.995 ? m.minDelayS : 0);
            enter(port, tp.desorption ? Phase::Desorption : Phase::Adsorption, secs,
                  QStringLiteral("%1: dosing to P/P₀ %2")
                      .arg(tp.desorption ? "Desorption" : "Adsorption")
                      .arg(tp.x, 0, 'f', tp.x >= 0.99 ? 3 : 2));
        }
        break;
    case Phase::Finishing:
        r.active = false;
        p.phase = Phase::Done;
        p.step = "Complete";
        p.pressure = 0.01;
        p.minutesLeft = 0;
        p.canSkip = false;
        p.waitLeft = p.settling = NAN;
        emit finished(port + 1, true, "Analysis complete");
        break;
    default: break;
    }
}

// ---------------------------------------------------------------- degasser

SimDegasser::SimDegasser(QObject* parent) : Degasser(parent) {
    m_st.connected = true;
    m_st.firmware = "simulator";
    m_st.serial = "SIM";
    for (int i = 0; i < kStations; ++i) {
        m_st.stations[i].temp = 25.0 - 0.3 * i;
        m_st.stations[i].setpoint = 20;
    }
    m_timer = new QTimer(this);
    m_timer->setInterval(250);
    connect(m_timer, &QTimer::timeout, this, &SimDegasser::tick);
    m_clock.start();
    m_timer->start();
}

void SimDegasser::tick() { advance(m_clock.restart() / 1000.0 * m_speed); }

void SimDegasser::advance(double seconds) {
    while (seconds > 0) {
        const double dt = std::min(seconds, 30.0);
        for (int i = 0; i < kStations; ++i) stepStation(i, dt / 60.0);
        seconds -= dt;
    }
    emit changed();
}

void SimDegasser::stepStation(int i, double dtMin) {
    StationState& s = m_st.stations[i];
    Prog& g = m_prog[i];
    const double ambient = 25.0 - 0.3 * i;
    if (s.phase == StationPhase::Ramp || s.phase == StationPhase::Soak) {
        const DegasStage st = g.stages[s.stage - 1];
        s.setpoint = st.temp;
        if (s.phase == StationPhase::Ramp) {
            const double d = st.rate * dtMin;
            s.temp = s.temp < st.temp ? std::min(st.temp, s.temp + d) : std::max(st.temp, s.temp - d);
            if (std::abs(s.temp - st.temp) < 1e-6) {
                s.phase = StationPhase::Soak;
                s.soakLeft = st.soak;
            }
        } else {
            s.temp = st.temp + 0.3 * std::sin(g.minute / 3.0);
            s.soakLeft -= dtMin;
            if (s.soakLeft <= 0) {
                if (s.stage < s.stages) {
                    ++s.stage;
                    s.phase = StationPhase::Ramp;
                } else {
                    endHeating(i, true);
                    return;
                }
            }
        }
    } else {
        const double target = std::isnan(g.hold) ? ambient : g.hold;   // a free station held at a temperature
        s.temp += (target - s.temp) * std::min(1.0, dtMin / (target < s.temp ? 46.0 : 8.0));   // as recorded: 150 -> 61 °C in 57 min
        if (s.phase == StationPhase::Cool && s.temp <= kStationFreeTemp) {
            s.phase = s.ended;   // Free if the sample was taken off meanwhile
            s.minutesLeft = NAN;
            if (s.phase == StationPhase::Done) emit cooled(i + 1);
        }
    }
    if (s.flag == 'S' || s.flag == 'F') s.flag = '0';   // shown for one poll, then cleared (K stays)
    if (s.phase == StationPhase::Cool) s.minutesLeft = stationCoolingMinutes(s.temp);
    if (s.heating()) {
        g.minute += dtMin;
        g.sinceTrace += dtMin;
        if (g.sinceTrace >= 1.0 || dtMin >= 1.0) {
            g.sinceTrace = 0;
            emit temperature(i + 1, g.minute, s.temp);
        }
        // time left: rest of this stage, later stages, cooling
        double left = 0, temp = s.temp;
        if (s.phase == StationPhase::Ramp || s.phase == StationPhase::Soak) {
            for (int k = s.stage - 1; k < s.stages; ++k) {
                const DegasStage& st = g.stages[k];
                if (k == s.stage - 1 && s.phase == StationPhase::Soak) {
                    left += s.soakLeft;
                } else {
                    left += std::abs(st.temp - temp) / std::max(0.1, st.rate) + st.soak;
                }
                temp = st.temp;
            }
        }
        s.minutesLeft = left + stationCoolingMinutes(temp);
    }
}

// the heater goes off; the gas stays on and the station cools, as on the SmartPrep
void SimDegasser::endHeating(int i, bool complete) {
    StationState& s = m_st.stations[i];
    s.setpoint = 20;
    s.stage = 0;
    s.soakLeft = NAN;
    if (!complete) s.flag = 'K';
    else if (s.flag != 'K') s.flag = 'F';   // an old K hides the end flag
    s.ended = complete ? StationPhase::Done : StationPhase::Stopped;
    const bool hot = s.temp > kStationFreeTemp;
    s.phase = hot ? StationPhase::Cool : s.ended;
    s.minutesLeft = hot ? stationCoolingMinutes(s.temp) : NAN;
    emit finished(i + 1, complete, !complete ? "Degas stopped" : hot ? "Heating finished, cooling" : "Degassed");
}

bool SimDegasser::setGas(int station, bool open, QString* error) {
    if (station < 1 || station > kStations) {
        if (error) *error = "There is no station " + QString::number(station) + ".";
        return false;
    }
    if (m_st.stations[station - 1].heating()) {
        if (error) *error = QStringLiteral("Station %1 is degassing.").arg(station);
        return false;
    }
    m_st.stations[station - 1].gas = open;
    emit changed();
    return true;
}

bool SimDegasser::setTemperature(int station, int celsius, QString* error) {
    if (station < 1 || station > kStations) {
        if (error) *error = "There is no station " + QString::number(station) + ".";
        return false;
    }
    if (celsius < 20 || celsius > 400) {
        if (error) *error = "Choose a temperature from 20 to 400 °C.";
        return false;
    }
    if (m_st.stations[station - 1].busy()) {
        if (error) *error = QStringLiteral("Station %1 is not free.").arg(station);
        return false;
    }
    m_prog[station - 1].hold = celsius <= 20 ? NAN : double(celsius);
    m_st.stations[station - 1].setpoint = celsius;
    emit changed();
    return true;
}

bool SimDegasser::start(int station, const Sample& sample, QString* error) {
    if (station < 1 || station > kStations) {
        if (error) *error = "There is no station " + QString::number(station) + ".";
        return false;
    }
    StationState& s = m_st.stations[station - 1];
    if (s.busy()) {
        if (error) *error = QStringLiteral("Station %1 is in use.").arg(station);
        return false;
    }
    if (!sample.degas.check(error)) return false;
    Prog& g = m_prog[station - 1];
    g = Prog();
    g.stages = sample.degas.stages;
    s.phase = StationPhase::Ramp;
    s.stage = 1;
    s.stages = int(g.stages.size());
    s.sampleId = sample.id;
    s.sampleName = sample.name;
    s.gas = true;
    s.setpoint = g.stages[0].temp;
    s.ended = StationPhase::Free;
    s.minutesLeft = s.minutesTotal = sample.degas.totalMinutes(s.temp) + sample.degas.coolingMinutes();
    if (s.flag != 'K') s.flag = 'S';
    emit temperature(station, 0, s.temp);
    emit changed();
    return true;
}

bool SimDegasser::skip(int station, QString* error) {
    if (station < 1 || station > kStations || !m_st.stations[station - 1].heating()) {
        if (error) *error = "Nothing to skip.";
        return false;
    }
    StationState& s = m_st.stations[station - 1];
    s.flag = 'K';
    if (s.stage < s.stages) {
        ++s.stage;
        s.phase = StationPhase::Ramp;
    } else {
        endHeating(station - 1, true);
    }
    emit changed();
    return true;
}

bool SimDegasser::stop(int station, QString* error) {
    if (station < 1 || station > kStations || !m_st.stations[station - 1].busy()) {
        if (error) *error = "Nothing to stop.";
        return false;
    }
    if (m_st.stations[station - 1].phase == StationPhase::Cool) return true;   // the heater is off already
    endHeating(station - 1, false);
    emit changed();
    return true;
}

bool SimDegasser::clear(int station, QString* error) {
    if (station < 1 || station > kStations || m_st.stations[station - 1].heating()) {
        if (error) *error = "The station is still in use.";
        return false;
    }
    StationState& s = m_st.stations[station - 1];
    if (s.gas) {
        if (error) *error = "Turn the gas off first.";
        return false;
    }
    if (s.phase != StationPhase::Cool) s.phase = StationPhase::Free;   // still cooling: free at its temperature
    s.ended = StationPhase::Free;
    s.sampleId.clear();
    s.sampleName.clear();
    s.minutesTotal = NAN;
    emit changed();
    return true;
}

}  // namespace sorb
