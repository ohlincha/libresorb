#include "core/smartprep.h"
#include <algorithm>
#include <cmath>
#include <QDateTime>

#include "core/commands.h"

#include <QSerialPort>

namespace sorb::smartprep {

QByteArray frame(char address, const QByteArray& command) { return ";" + QByteArray(1, address) + command + ";"; }

bool checkCommand(const QByteArray& c, QString* why, bool control) {
    if (c == "STT" || c == "QRY" || c == "GSN" || c == "EXE") return true;
    if (control)
        for (const char* k : {"DEG", "SKP", "CAN", "CLR", "TMP", "VAL"})
            if (c.startsWith(k)) return true;
    if (why) *why = "refused: " + QString::fromLatin1(c.left(3)) + " is not allowed";
    return false;
}

namespace {
// unsigned decimal integer at text[*i] (leading spaces skipped); false if none
bool readInt(const QByteArray& t, int* i, int* v) {
    while (*i < t.size() && t[*i] == ' ') ++*i;
    const int s = *i;
    while (*i < t.size() && t[*i] >= '0' && t[*i] <= '9') ++*i;
    if (*i == s || *i - s > 5) return false;
    *v = t.mid(s, *i - s).toInt();
    return true;
}

// minutes of heating from here on: the rest of stage k, then the later ones. margin: a soak starts this many °C
// before its temperature (5 on the SmartPrep)
double heatingLeft(const QVector<DegasStage>& stages, int k, bool soaking, double soakLeft, double temp, double margin) {
    double t = 0;
    for (int i = k; i < stages.size(); ++i) {
        const DegasStage& st = stages[i];
        if (i == k && soaking) t += soakLeft;
        else t += std::max(0.0, std::abs(st.temp - temp) - margin) / std::max(0.1, st.rate) + st.soak;
        temp = st.temp;
    }
    return t;
}
}  // namespace

Record parseRecord(const QByteArray& t) {
    Record r;
    int i = 0;
    if (!readInt(t, &i, &r.temp) || !readInt(t, &i, &r.setpoint) || i >= t.size()) return r;
    if (t[i] != 'O' && t[i] != 'C') return r;
    r.valveOpen = t[i++] == 'O';
    if (i >= t.size()) return r;
    r.heater = t[i++];
    if (r.heater == 'D') {
        if (!readInt(t, &i, &r.stage) || i >= t.size()) return r;
        const char k = t[i++];
        if (k == 'S') {
            r.soaking = true;
            if (!readInt(t, &i, &r.soakLeft)) return r;
        } else if (k != 'R') {
            return r;
        }
    } else if (r.heater != 'I' && r.heater != 'C') {
        return r;
    }
    if (i >= t.size() || t[i++] != 'M' || i >= t.size()) return r;
    r.mode = t[i];
    r.ok = true;
    return r;
}

QVector<Record> parseStatus(const QByteArray& answer) {
    QVector<Record> v;
    const QList<QByteArray> parts = answer.split(':');
    for (int i = 0; i + 1 < parts.size() && v.size() < kStations; ++i) v << parseRecord(parts[i]);
    return v;
}

void parseVersions(const QByteArray& a, QString* boot, QString* app) {
    for (const QByteArray& p : a.split(':')) {
        if (p.startsWith("Boot=")) *boot = QString::fromLatin1(p.mid(5));
        else if (p.startsWith("App=")) *app = QString::fromLatin1(p.mid(4));
    }
}

SerialDegasser::SerialDegasser(const QString& portName, QObject* parent) : Degasser(parent) {
    m_keep = new PortKeeper(portName, 19200, this);
    m_port = m_keep->port();
    m_st.model = "SmartPrep";
    m_st.note = "Monitoring only";
    connect(m_port, &QSerialPort::readyRead, this, &SerialDegasser::onRead);
    connect(m_keep, &PortKeeper::opened, this, [this] {
        m_buf.clear();
        m_pending.clear();
        m_misses = 0;
        m_queue = {"GSN", "QRY", "STT"};         // the stations' state before anything else is sent
        queueCancels();                          // a cancel lost with the old connection is sent again
        emit message("Serial port " + m_keep->name() + " open", false);
        poll();
    });
    connect(m_keep, &PortKeeper::lost, this, [this](const QString& why) {
        m_pending.clear();
        m_timeout.stop();
        const bool was = m_st.connected;
        m_st.connected = false;
        m_st.note = "Connection lost (" + why + "): reconnecting";
        if (was) emit message("SmartPrep: " + m_st.note, true);
        emit changed();
    });
    m_poll.setInterval(1000);
    connect(&m_poll, &QTimer::timeout, this, &SerialDegasser::poll);
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(3000);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        m_pending.clear();
        queueCancels();                          // an unanswered CAN is sent again
        m_buf.clear();
        ++m_misses;
        if (m_misses >= 3 && m_st.connected) {
            m_st.connected = false;
            m_st.note = "No answer: check the cable and that the degasser is on (retrying)";
            emit message("No answer from the SmartPrep", true);
            emit changed();
        }
        if (m_misses % 10 == 0) m_keep->reopen("no answer for 30 s");   // an adapter that stopped passing data
    });
}

SerialDegasser::~SerialDegasser() { close(); }

bool SerialDegasser::open(QString* error) {
    m_poll.start();
    if (m_keep->open(error)) return true;   // opened() asks for the serial number and versions
    m_st.note = "Port not available: retrying";
    return false;
}

void SerialDegasser::close() {
    m_poll.stop();
    m_timeout.stop();
    if (m_keep) m_keep->close();
    m_st.connected = false;
}

void SerialDegasser::setControl(bool on) {
    m_control = on;
    if (m_st.connected) m_st.note = on ? QString() : "Monitoring only";
    emit changed();
}

bool SerialDegasser::start(int station, const Sample& sample, QString* error) {
    if (!sample.degas.check(error)) return false;   // never a heater command outside the SmartPrep's range
    const QByteArray c = cmd::degasCommand(station, sample.degas);
    if (!m_control) {
        emit shadow(QStringLiteral("degas, station %1").arg(station), frame('0', c));
        return refuse(error);
    }
    if (station < 1 || station > kStations) {
        if (error) *error = "There is no station " + QString::number(station) + ".";
        return false;
    }
    if (!m_st.connected) {
        if (error) *error = "The SmartPrep is not connected.";
        return false;
    }
    if (m_st.stations[station - 1].busy() || m_prog[station - 1].active) {
        if (error) *error = QStringLiteral("Station %1 is in use.").arg(station);
        return false;
    }
    m_queue << c;
    Prog& p = m_prog[station - 1];
    p = Prog();
    p.active = true;
    p.command = c;
    p.sampleId = sample.id;
    p.sampleName = sample.name;
    p.start = QDateTime::currentMSecsSinceEpoch();
    StationState& s = m_st.stations[station - 1];
    const double from = std::isfinite(s.temp) ? s.temp : 25;
    p.stages = sample.degas.stages;
    p.plannedMin = heatingLeft(p.stages, 0, false, 0, from, 5);
    p.oldK = s.flag == 'K';
    p.oldF = s.flag == 'F';
    s.ended = StationPhase::Free;
    s.sampleId = sample.id;
    s.sampleName = sample.name;
    s.stages = int(sample.degas.stages.size());
    s.minutesLeft = s.minutesTotal = sample.degas.totalMinutes(from) + sample.degas.coolingMinutes();
    emit message(QStringLiteral("SmartPrep: degas started on station %1").arg(station), false);
    emit changed();
    return true;
}

bool SerialDegasser::stationReady(int station, QString* error) const {
    if (station < 1 || station > kStations) {
        if (error) *error = "There is no station " + QString::number(station) + ".";
        return false;
    }
    if (!m_st.connected || !m_port->isOpen()) {
        if (error) *error = "The SmartPrep is not connected.";
        return false;
    }
    if (!m_prog[station - 1].active && !m_st.stations[station - 1].busy()) {
        if (error) *error = QStringLiteral("Nothing is degassing on station %1.").arg(station);
        return false;
    }
    return true;
}

void SerialDegasser::queueCancels() {
    for (int i = 0; i < kStations; ++i) {
        if (!m_prog[i].cancel) continue;
        const QByteArray c = cmd::stationCommand("CAN", i + 1);
        if (!m_queue.contains(c)) m_queue.prepend(c);
    }
}

bool SerialDegasser::skip(int station, QString* error) {
    const QByteArray c = cmd::stationCommand("SKP", station);
    if (!m_control) {
        emit shadow(QStringLiteral("skip stage, station %1").arg(station), frame('0', c));
        return refuse(error);
    }
    if (!stationReady(station, error)) return false;
    if (m_st.stations[station - 1].phase == StationPhase::Cool) {
        if (error) *error = QStringLiteral("The heating on station %1 has ended.").arg(station);
        return false;
    }
    if (!m_queue.contains(c)) m_queue << c;
    return true;
}

// The station is stopped when the SmartPrep acknowledges CAN (onRead); until then CAN is sent again after a
// timeout or a reconnection.
bool SerialDegasser::stop(int station, QString* error) {
    const QByteArray c = cmd::stationCommand("CAN", station);
    if (!m_control) {
        emit shadow(QStringLiteral("cancel degas, station %1").arg(station), frame('0', c));
        return refuse(error);
    }
    if (!stationReady(station, error)) return false;
    Prog& p = m_prog[station - 1];
    if (!p.active && m_st.stations[station - 1].phase == StationPhase::Cool) return true;   // the heater is off already
    if (!p.cancel) p.canSent = false;
    p.cancel = true;
    m_queue.removeAll(cmd::stationCommand("SKP", station));
    if (!p.command.isEmpty()) m_queue.removeAll(p.command);   // a start not sent yet never follows its cancel
    queueCancels();
    emit message(QStringLiteral("SmartPrep: stopping the degas on station %1").arg(station), false);
    emit changed();
    return true;
}

bool SerialDegasser::clear(int station, QString* error) {
    if (station < 1 || station > kStations) return refuse(error);
    StationState& s = m_st.stations[station - 1];
    if (m_prog[station - 1].active || s.heating()) {
        if (error) *error = "The station is still in use.";
        return false;
    }
    if (s.gas) {
        if (error) *error = "Turn the gas off first.";
        return false;
    }
    if (s.phase != StationPhase::Cool) s.phase = StationPhase::Free;   // still cooling: free when the SmartPrep says so
    s.ended = StationPhase::Free;
    s.minutesTotal = NAN;
    s.sampleId.clear();
    s.sampleName.clear();
    m_prog[station - 1].ended = StationPhase::Free;
    emit changed();
    return true;
}

bool SerialDegasser::setGas(int station, bool open, QString* error) {
    const QByteArray c = QByteArray("VAL") + char('0' + std::clamp(station, 1, 6) - 1) + (open ? 'O' : 'C');
    if (!m_control) {
        emit shadow(QStringLiteral("gas %1, station %2").arg(open ? "on" : "off").arg(station), frame('0', c));
        return refuse(error);
    }
    if (station < 1 || station > kStations || !m_st.connected) {
        if (error) *error = !m_st.connected ? QStringLiteral("The SmartPrep is not connected.") : QStringLiteral("There is no such station.");
        return false;
    }
    if (m_prog[station - 1].active || m_st.stations[station - 1].heating()) {   // the degas sets its own gas flow
        if (error) *error = QStringLiteral("Station %1 is degassing.").arg(station);
        return false;
    }
    m_queue.removeAll(c.left(4) + (open ? 'C' : 'O'));   // the last choice counts
    if (!m_queue.contains(c)) m_queue << c;
    emit message(QStringLiteral("SmartPrep: gas flow %1 on station %2").arg(open ? "on" : "off").arg(station), false);
    return true;
}

bool SerialDegasser::setTemperature(int station, int celsius, QString* error) {
    const QByteArray c = QByteArray("TMP") + char('0' + std::clamp(station, 1, 6) - 1) + QByteArray::number(celsius);
    if (!m_control) {
        emit shadow(QStringLiteral("temperature %1 °C, station %2").arg(celsius).arg(station), frame('0', c));
        return refuse(error);
    }
    if (station < 1 || station > kStations || !m_st.connected) {
        if (error) *error = !m_st.connected ? QStringLiteral("The SmartPrep is not connected.") : QStringLiteral("There is no such station.");
        return false;
    }
    if (celsius < 20 || celsius > 400) {   // 20: the set-point after a degas (room temperature); 400: as degas methods
        if (error) *error = "Choose a temperature from 20 to 400 °C.";
        return false;
    }
    if (m_prog[station - 1].active || m_st.stations[station - 1].busy()) {
        if (error) *error = QStringLiteral("Station %1 is not free.").arg(station);
        return false;
    }
    m_queue << c;
    emit message(QStringLiteral("SmartPrep: station %1 set to %2 °C").arg(station).arg(celsius), false);
    return true;
}

void SerialDegasser::adopt(int station, const Sample& sample) {
    if (station < 1 || station > kStations) return;
    Prog& p = m_prog[station - 1];
    p = Prog();
    p.active = true;
    p.adopted = true;
    p.sampleId = sample.id;
    p.sampleName = sample.name;
    p.start = sample.degasStart.isValid() ? sample.degasStart.toMSecsSinceEpoch() : QDateTime::currentMSecsSinceEpoch();
    p.stages = sample.degas.stages;
    const double from = sample.degasTrace.isEmpty() ? 25 : sample.degasTrace.first().y();
    p.plannedMin = heatingLeft(p.stages, 0, false, 0, from, 5);
    p.oldK = sample.degasOldFlag || sample.degasSkipped;   // SKP sets the K flag as CAN does
    p.started = !sample.degasTrace.isEmpty();
    if (sample.degasSkipped && sample.degasSkipAt.isValid() && std::isfinite(sample.degasSkipTemp))
        skippedTo(p, sample.degasSkipTo, sample.degasSkipTemp, sample.degasSkipAt.toMSecsSinceEpoch());
    StationState& s = m_st.stations[station - 1];
    s.ended = StationPhase::Free;
    s.minutesTotal = sample.degas.totalMinutes(from) + sample.degas.coolingMinutes();
    s.sampleId = sample.id;
    s.sampleName = sample.name;
    s.stages = int(sample.degas.stages.size());
    emit message(QStringLiteral("SmartPrep: following the degas on station %1 again (%2)").arg(station).arg(sample.name), false);
    emit changed();
}

bool SerialDegasser::refuse(QString* error) {
    if (error) *error = "The degasser is connected for monitoring only.";
    return false;
}

void SerialDegasser::send(const QByteArray& c) {
    QString why;
    if (!checkCommand(c, &why, m_control)) {
        emit message(why, true);
        return;
    }
    if (!m_port->isOpen()) return;
    const QByteArray f = frame('0', c);
    if (c.startsWith("DEG") && c.size() > 3 && c[3] >= '0' && c[3] < '0' + kStations && m_prog[c[3] - '0'].command == c)
        m_prog[c[3] - '0'].sentAt = QDateTime::currentMSecsSinceEpoch();
    if (c.startsWith("CAN") && c.size() == 4 && c[3] >= '0' && c[3] < '0' + kStations) m_prog[c[3] - '0'].canSent = true;
    m_pending = c;
    m_port->write(f);
    emit traffic(true, f);
    m_timeout.start();
}

// The heater is off: did the programme run to its end, or was it cancelled elsewhere (on the degasser itself, or while
// LibreSorb was away)? The F flag says so when it is seen; it shows for one poll only, and not at all while a K flag of
// an earlier cancel stands there. Otherwise the time tells: a programme ends by itself only after its last soak.
bool SerialDegasser::heatingComplete(const Prog& g, const Record& r, qint64 now) {
    if (r.mode == 'F') return true;
    if (r.mode == 'K' && !g.oldK) return false;   // a new cancel
    if (g.lastSkipped) return true;
    if (g.adopted && !g.started && !g.seenHeating && r.heater == 'I') return false;   // no sign that it ever started
    // leftMin and plannedMin are lower limits (the SmartPrep gives the soak left in whole minutes, rounded up; S0 shows for
    // less than a second and is easily missed)
    if (g.heatedAt) return (now - g.heatedAt) / 60000.0 + 0.25 >= g.leftMin;
    return (now - g.start) / 60000.0 + 1 >= g.plannedMin;
}

void SerialDegasser::skippedTo(Prog& g, int stage, double temp, qint64 at) {
    g.stage = stage;
    g.heatedAt = at;
    g.leftMin = heatingLeft(g.stages, stage, false, 0, temp, 6);   // 6: as for the status
}

// The state may have changed since a command was queued: never a start or a temperature to a station that is not
// free, nor a gas command to one that heats
bool SerialDegasser::stillAllowed(const QByteArray& c) {
    const QByteArray k = c.left(3);
    if (c.size() < 4 || c[3] < '0' || c[3] >= '0' + kStations || (k != "DEG" && k != "TMP" && k != "VAL")) return true;
    const int i = c[3] - '0';
    const StationState& s = m_st.stations[i];
    if (k == "VAL" ? !s.heating() : !s.busy()) return true;
    if (k == "DEG" && m_prog[i].active && m_prog[i].command == c) {
        m_prog[i].active = false;
        m_queue.removeAll(cmd::stationCommand("SKP", i + 1));
        emit finished(i + 1, false, "The degas did not start: the station is in use");
    } else {
        emit message(QStringLiteral("SmartPrep: station %1 is in use, command not sent").arg(i + 1), true);
    }
    return false;
}

void SerialDegasser::poll() {
    if (!m_pending.isEmpty() || !m_port->isOpen()) return;
    while (!m_queue.isEmpty()) {
        const QByteArray c = m_queue.takeFirst();
        if (stillAllowed(c)) return send(c);
    }
    send("STT");
}

void SerialDegasser::onRead() {
    m_buf += m_port->readAll();
    if (m_buf.size() > 4096 && !m_buf.contains(';')) m_buf.clear();   // noise without a terminator
    int end;
    while ((end = m_buf.indexOf(';')) >= 0) {
        const QByteArray a = m_buf.left(end);
        m_buf.remove(0, end + 1);
        emit traffic(false, a + ";");
        if (a.isEmpty() || a[0] != '0' || m_pending.isEmpty()) continue;
        const QByteArray body = a.mid(1), cmd = m_pending;
        m_pending.clear();
        m_timeout.stop();
        m_misses = 0;
        if (!m_st.connected) {
            m_st.connected = true;
            m_st.note = m_control ? QString() : "Monitoring only";
        }
        if (cmd.startsWith("CAN") && cmd.size() == 4) {      // acknowledged: the programme is cancelled
            const int i = cmd[3] - '0';
            if (i >= 0 && i < kStations && m_prog[i].cancel) {
                Prog& g = m_prog[i];
                g.cancel = false;
                if (g.active) {
                    g.active = false;
                    g.ended = StationPhase::Stopped;
                    m_st.stations[i].ended = g.ended;
                    if (!m_st.stations[i].busy()) m_st.stations[i].phase = StationPhase::Stopped;
                    emit finished(i + 1, false, "Degas stopped");
                }
            }
        } else if (cmd.startsWith("DEG") && cmd.size() > 4) {
            const int i = cmd[3] - '0';
            if (i >= 0 && i < kStations && m_prog[i].command == cmd) m_prog[i].acked = true;
        } else if (cmd.startsWith("SKP") && cmd.size() == 4) {   // acknowledged: the SmartPrep shows K from now on
            const int i = cmd[3] - '0';
            if (i >= 0 && i < kStations && m_prog[i].active) {
                Prog& g = m_prog[i];
                g.oldK = true;
                if (g.heatedAt) {
                    g.lastSkipped = g.stage + 1 >= g.stages.size();
                    skippedTo(g, g.stage + 1, m_st.stations[i].temp, QDateTime::currentMSecsSinceEpoch());
                }
            }
        } else if (cmd == "GSN") m_st.serial = QString::fromLatin1(body);
        else if (cmd == "QRY") {
            QString boot, app;
            parseVersions(body, &boot, &app);
            m_st.firmware = app.isEmpty() ? "boot " + boot : app;
            // switched on, its program not started: start it as the manufacturer's software does, then ask again
            if (!boot.isEmpty() && app.isEmpty() && QDateTime::currentMSecsSinceEpoch() - m_exeAt > 15000) {   // not on a garbled answer
                m_exeAt = QDateTime::currentMSecsSinceEpoch();
                m_queue.prepend("EXE");
                emit message("SmartPrep: starting its program (EXE)", false);
                QTimer::singleShot(5000, this, [this] {
                    if (!m_queue.contains("QRY")) m_queue << "QRY";
                });
            }
        } else if (cmd == "STT") {
            const QVector<Record> rs = parseStatus(body);
            for (int i = 0; i < rs.size(); ++i) {
                const Record& r = rs[i];
                if (!r.ok) continue;
                StationState& s = m_st.stations[i];
                s.temp = r.temp;
                s.setpoint = r.setpoint;
                s.gas = r.valveOpen;
                s.stage = r.heater == 'D' ? r.stage + 1 : 0;
                s.soakLeft = r.soaking ? r.soakLeft : NAN;
                const StationPhase ph = r.heater == 'D' ? (r.soaking ? StationPhase::Soak : StationPhase::Ramp)
                                      : r.heater == 'C' ? StationPhase::Cool : StationPhase::Free;
                Prog& g = m_prog[i];
                const StationPhase was = s.phase;
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                s.flag = r.mode;
                if (r.heater == 'C') s.minutesLeft = stationCoolingMinutes(r.temp);
                else if (r.heater == 'D' && g.active)
                    s.minutesLeft = heatingLeft(g.stages, r.stage, r.soaking, r.soakLeft, r.temp, 0) +
                                    (g.stages.isEmpty() ? 0 : stationCoolingMinutes(g.stages.last().temp));
                else if (r.heater == 'D' || !g.active) s.minutesLeft = NAN;
                // the start and end flags: cleared as the manufacturer's software does (it never clears K)
                if (m_control && (r.mode == 'S' || r.mode == 'F')) {
                    const QByteArray clr = cmd::stationCommand("CLR", i + 1);
                    if (!m_queue.contains(clr)) m_queue << clr;
                }
                if (g.active && r.heater == 'D') {
                    g.heatedAt = now;
                    g.stage = r.stage;
                    // S1 stands until the soak is over: at least one minute less than shown is left
                    g.leftMin = heatingLeft(g.stages, r.stage, r.soaking, std::max(0, r.soakLeft - 1), r.temp, 6);   // 6: the soak starts at 5 °C, the temperature is in whole °C
                    g.oldK = r.mode == 'K';   // it heats: whatever set this K did not end the programme
                }
                // Stop pressed just as the heating ended: a cancel not sent yet is dropped
                if (g.active && g.cancel && !g.canSent && g.seenHeating && r.heater != 'D' && heatingComplete(g, r, now)) {
                    g.cancel = false;
                    m_queue.removeAll(cmd::stationCommand("CAN", i + 1));
                }
                // The heater went off without our cancel. A programme seen heating, taken up again, or (the link was
                // away) sent and already over
                if (g.active && !g.cancel && r.heater != 'D' &&
                    (g.seenHeating || g.adopted ||
                     (g.sentAt && (r.heater == 'C' || (r.mode == 'F' && !g.oldF) ||
                                   (g.acked && (now - g.start) / 60000.0 >= g.plannedMin))))) {
                    const bool complete = heatingComplete(g, r, now), away = g.adopted && !g.seenHeating;
                    g.active = false;
                    g.ended = s.ended = complete ? StationPhase::Done : StationPhase::Stopped;
                    s.phase = ph == StationPhase::Free ? g.ended : ph;   // cooling still shown as such
                    m_queue.removeAll(cmd::stationCommand("SKP", i + 1));
                    const QString when = away ? QStringLiteral(" while LibreSorb was disconnected") : QString();
                    emit finished(i + 1, complete,
                                  !complete ? QStringLiteral("Degas ended early") + when
                                  : ph == StationPhase::Cool ? QStringLiteral("Heating finished") + when + ", cooling"
                                                             : QStringLiteral("Degassed") + when);
                    continue;
                }
                // a start that never reached the degasser (dropped with the link, or lost on the line): the station
                // stays idle; it is not left "in use" for ever
                if (g.active && !g.adopted && !g.seenHeating && !g.cancel && r.heater == 'I' && r.mode != 'S' &&
                    !m_queue.contains(g.command) && m_pending != g.command && (!g.sentAt || now - g.sentAt > 30000)) {
                    g.active = false;
                    g.ended = StationPhase::Free;
                    s.phase = StationPhase::Free;
                    emit finished(i + 1, false, "The degas did not start (the start did not reach the SmartPrep)");
                    continue;
                }
                if (!g.active) {
                    // a finished or stopped programme stays on show (once the block is cool) until cleared
                    s.phase = ph == StationPhase::Free && g.ended != StationPhase::Free ? g.ended : ph;
                    if (was == StationPhase::Cool && s.phase == StationPhase::Done) emit cooled(i + 1);
                    continue;
                }
                s.phase = ph;
                if (ph != StationPhase::Free) g.seenHeating = true;
                const int minute = int((QDateTime::currentMSecsSinceEpoch() - g.start) / 60000);
                if (g.seenHeating && minute != g.lastMinute) {
                    g.lastMinute = minute;
                    emit temperature(i + 1, minute, r.temp);
                }
            }
        }
        emit changed();
        if (!m_queue.isEmpty()) QTimer::singleShot(50, this, &SerialDegasser::poll);
    }
}

}  // namespace sorb::smartprep
