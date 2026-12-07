#include "core/tristar.h"

#include "core/commands.h"

#include <QDateTime>
#include <QSerialPort>
#include <QtEndian>
#include <cstring>

namespace sorb::tristar {

quint16 crc16(const QByteArray& data) {
    quint16 c = 0;
    for (char ch : data) {
        c ^= quint16(quint8(ch)) << 8;
        for (int k = 0; k < 8; ++k) c = (c & 0x8000) ? quint16((c << 1) ^ 0x1021) : quint16(c << 1);
    }
    return c;
}

QByteArray frame(quint16 w, const QByteArray& payload) {
    QByteArray body(2, 0);
    qToLittleEndian(w, body.data());
    body += payload;
    QByteArray crc(2, 0);
    qToLittleEndian(crc16(body), crc.data());
    body.prepend(crc);
    QByteArray out("\x10\x02", 2);
    for (char c : body) {
        if (quint8(c) == 0x10) out += QByteArray("\x10\x32", 2);
        else out += c;
    }
    out += QByteArray("\x10\x03", 2);
    return out;
}

QByteArray compress(const QByteArray& src) {
    quint8 tab[256] = {};
    quint8 h = 0;
    QByteArray out;
    for (int i = 0; i < src.size(); i += 8) {
        quint8 flags = 0;
        QByteArray lits;
        for (int k = 0; k < 8 && i + k < src.size(); ++k) {
            const quint8 b = quint8(src[i + k]);
            if (tab[h] == b) flags |= quint8(1 << k);
            else {
                tab[h] = b;
                lits += char(b);
            }
            h = quint8((h << 2) ^ b);
        }
        out += char(flags);
        out += lits;
    }
    return out;
}

static QByteArray unpred(const QByteArray& src) {
    quint8 tab[256] = {};
    quint8 h = 0;
    QByteArray out;
    int i = 0;
    const int n = int(src.size());
    while (i < n) {
        const quint8 flags = quint8(src[i++]);
        for (int k = 0; k < 8; ++k) {
            quint8 b;
            if (flags & (1 << k)) b = tab[h];
            else {
                if (i >= n) return out;
                b = quint8(src[i++]);
                tab[h] = b;
            }
            out += char(b);
            h = quint8((h << 2) ^ b);
        }
    }
    return out;
}

QByteArray decompress(const QByteArray& data, int passes) {
    QByteArray d = data;
    for (int i = 0; i < passes; ++i) d = unpred(d);
    return d;
}

bool checkMessage(int channel, quint8 type, QString* why, bool control) {
    if ((channel == 0 && type == 0x04) || (channel == 1 && type == 0x00)) return true;
    if (control && channel == 1)
        for (quint8 t : {0x0F, 0x10, 0x1F, 0x20, 0x21, 0x22, 0x11, 0x01})
            if (type == t) return true;
    if (why)
        *why = QStringLiteral("refused: channel %1 message %2 is not allowed")
                   .arg(channel)
                   .arg(type, 2, 16, QChar('0'));
    return false;
}

QVector<QPair<bool, QByteArray>> messageParts(const QByteArray& msg) {
    QVector<QByteArray> raw;
    if (msg.size() - 1 > 1024) {
        const QByteArray data = msg.mid(1);
        QByteArray first(1, msg[0]);
        quint8 len[4];
        qToLittleEndian<quint32>(quint32(data.size()), len);
        first += QByteArray(reinterpret_cast<const char*>(len), 4) + data.left(1024);
        raw << first;
        for (int i = 1024; i < data.size(); i += 1024) raw << data.mid(i, 1024);
    } else {
        raw << msg;
    }
    QVector<QPair<bool, QByteArray>> out;
    for (const QByteArray& r : raw) {
        if (r.size() > 128) out.append({true, QByteArray(1, 1) + compress(r)});
        else out.append({false, r});
    }
    return out;
}

QVector<QByteArray> Deframer::feed(const QByteArray& bytes) {
    m_buf += bytes;
    QVector<QByteArray> out;
    for (;;) {
        const int i = int(m_buf.indexOf("\x10\x02"));
        if (i < 0) {
            m_buf = m_buf.right(1);
            break;
        }
        int j = i + 2;
        bool found = false;
        while (j + 1 < m_buf.size()) {
            if (quint8(m_buf[j]) == 0x10) {
                if (quint8(m_buf[j + 1]) == 0x03) {
                    found = true;
                    break;
                }
                j += 2;
            } else {
                ++j;
            }
        }
        if (!found) {
            m_buf = m_buf.mid(i);
            if (m_buf.size() > 8192) {   // a start without an end (a lost 10 03): skip to the next start
                m_buf.remove(0, 2);
                continue;
            }
            break;
        }
        QByteArray body = m_buf.mid(i + 2, j - i - 2);
        body.replace(QByteArray("\x10\x32", 2), QByteArray("\x10", 1));
        out << body;
        m_buf = m_buf.mid(j + 2);
    }
    return out;
}

Frame parseBody(const QByteArray& body) {
    Frame f;
    if (body.size() < 4) return f;
    f.crcOk = crc16(body.mid(2)) == qFromLittleEndian<quint16>(body.constData());
    f.w = qFromLittleEndian<quint16>(body.constData() + 2);
    f.nr = f.w & 31;
    f.ns = (f.w >> 5) & 31;
    f.channel = (f.w >> 10) & 31;
    f.compressed = f.w & 0x8000;
    f.payload = body.mid(4);
    if (f.compressed && !f.payload.isEmpty()) f.payload = decompress(f.payload.mid(1), quint8(f.payload[0]) & 15);
    return f;
}

static QString cstr(const QByteArray& b, int off, int n) {
    const QByteArray s = b.mid(off, n);
    const int z = int(s.indexOf('\0'));
    return QString::fromLatin1(z >= 0 ? s.left(z) : s).trimmed();
}

Info parseInfo(const QByteArray& msg) {
    Info i;
    if (msg.size() < 1 + 81 || quint8(msg[0]) != 0x05) return i;
    const QByteArray d = msg.mid(1);
    i.state = quint8(d[0]);
    i.region = quint8(d[1]);
    i.bios = cstr(d, 17, 32);
    i.application = cstr(d, 49, 32);
    return i;
}

static float f32(const QByteArray& b, int off) {
    float v;
    const quint32 u = qFromLittleEndian<quint32>(b.constData() + off);
    std::memcpy(&v, &u, 4);
    return v;
}

Status parseStatus(const QByteArray& msg) {
    Status s;
    if (msg.size() < 140 || quint8(msg[0]) != 0x64) return s;
    s.valves = qFromLittleEndian<quint16>(msg.constData() + 1);
    s.temperature = f32(msg, 3);
    s.manifold = f32(msg, 7);
    for (int i = 0; i < 3; ++i) s.port[i] = f32(msg, 11 + 4 * i);
    s.servo = f32(msg, 23);
    s.logCount = quint8(msg[124]);
    s.step = quint8(msg[128]);
    s.ok = true;
    return s;
}

QByteArray makeStatus(const Status& s) {
    QByteArray d(276, 0);
    d[0] = char(0x64);
    qToLittleEndian(quint16(s.valves), d.data() + 1);
    const float v[6] = {s.temperature, s.manifold, s.port[0], s.port[1], s.port[2], s.servo};
    for (int i = 0; i < 6; ++i) {
        quint32 u;
        std::memcpy(&u, &v[i], 4);
        qToLittleEndian(u, d.data() + 3 + 4 * i);
    }
    d[124] = char(s.logCount);
    d[128] = char(s.step);
    return d;
}

// ---------------------------------------------------------------- driver

SerialAnalyser::SerialAnalyser(const QString& portName, QObject* parent) : Analyser(parent) {
    m_keep = new PortKeeper(portName, 19200, this);
    m_port = m_keep->port();
    m_st.note = "Connecting";
    connect(m_port, &QSerialPort::readyRead, this, &SerialAnalyser::onRead);
    connect(m_keep, &PortKeeper::opened, this, [this] {
        m_deframer = Deframer();
        m_tries = 0;
        m_badFrames = 0;
        m_lastHeard = 0;
        emit message("Serial port " + m_keep->name() + " open: resetting the link", false);
        reset();
    });
    connect(m_keep, &PortKeeper::lost, this, [this](const QString& why) {
        lostLink("Connection lost (" + why + "): reconnecting");
    });
    m_timer.setInterval(500);
    connect(&m_timer, &QTimer::timeout, this, &SerialAnalyser::tick);
}

SerialAnalyser::~SerialAnalyser() { close(); }

bool SerialAnalyser::open(QString* error) {
    m_timer.start();
    if (m_keep->open(error)) return true;   // opened() resets the link
    m_st.note = "Port not available: retrying";
    return false;
}

void SerialAnalyser::close() {
    m_timer.stop();
    if (m_keep) m_keep->close();
    m_st.connected = false;
}

void SerialAnalyser::lostLink(const QString& note) {
    const bool was = m_st.connected;
    m_st.connected = false;
    m_st.note = note;
    m_stage = Stage::Reset;
    m_tries = 0;
    m_lastSent = 0;
    m_partial.clear();
    if (was) emit message("TriStar: " + note, true);
    emit changed();
}

void SerialAnalyser::setControl(bool on) {
    m_control = on;
    if (m_st.connected && m_stage == Stage::Poll) m_st.note = on ? QString() : "Monitoring only";
    emit changed();
}

bool SerialAnalyser::controlReady(QString* error) const {
    if (!m_control) {
        if (error) *error = "The instrument is connected for monitoring only.";
        return false;
    }
    if (m_stage != Stage::Poll || !m_port->isOpen()) {
        if (error) *error = "The TriStar is not connected.";
        return false;
    }
    return true;
}

// skip/pause/resume/stop: a real port, and something running (a run LibreSorb started, or the instrument busy)
bool SerialAnalyser::runningOn(int port, QString* error) const {
    if (port < 1 || port > kPorts) {
        if (error) *error = "There is no port " + QString::number(port) + ".";
        return false;
    }
    if (!m_run[port - 1].active && !(m_statusSeen && m_lastStep != 0)) {
        if (error) *error = QStringLiteral("Nothing is running on port %1.").arg(port);
        return false;
    }
    return true;
}

bool SerialAnalyser::start(int port, const Sample& sample, QString* error) {
    const QByteArray cond = cmd::conditionsMessage(sample.method, sample.mass(), port);
    if (!m_control) {
        emit shadow(QStringLiteral("start analysis, port %1: conditions").arg(port), cond);
        emit shadow(QStringLiteral("start analysis, port %1").arg(port), cmd::startMessage());
    }
    if (port < 1 || port > kPorts) {
        if (error) *error = "There is no port " + QString::number(port) + ".";
        return false;
    }
    if (!controlReady(error)) return false;
    if (m_run[port - 1].active) {
        if (error) *error = QStringLiteral("Port %1 is in use.").arg(port);
        return false;
    }
    // The start script is for one port and sets the shared manifold, P0 tube and dewar: never while the
    // instrument runs an analysis (one LibreSorb started, or one started before LibreSorb connected).
    if (!m_statusSeen) {
        if (error) *error = "Waiting for the TriStar's status: try again in a few seconds.";
        return false;
    }
    for (const Run& r : m_run)
        if (r.active || m_lastStep != 0) {
            if (error) *error = "The TriStar is already running an analysis: start when it has finished.";
            return false;
        }
    const QString bad = sample.method.check();
    if (!bad.isEmpty()) {
        if (error) *error = bad;
        return false;
    }
    if (!sendMessage(1, cond) || !sendMessage(1, cmd::startMessage())) {
        if (error) *error = "The start was not sent.";
        return false;
    }
    Run& r = m_run[port - 1];
    r = Run();
    r.active = true;
    r.sampleId = sample.id;
    r.sampleName = sample.name;
    r.steps = sample.method.stepNames();
    PortState& p = m_st.ports[port - 1];
    p = PortState();
    p.sampleId = sample.id;
    p.sampleName = sample.name;
    p.total = int(sample.method.table.size());
    p.steps = r.steps;
    p.phase = Phase::Evacuating;
    p.step = "Started: waiting for the instrument";
    p.canSkip = true;
    emit message(QStringLiteral("TriStar: analysis started on port %1").arg(port), false);
    emit step(port, p.step);
    emit changed();
    return true;
}

bool SerialAnalyser::skip(int port, QString* error) {
    if (!m_control) emit shadow(QStringLiteral("skip, port %1").arg(port), cmd::portMessage(cmd::kSkip, port));
    if (!controlReady(error) || !runningOn(port, error)) return false;
    if (!sendMessage(1, cmd::portMessage(cmd::kSkip, port))) return false;
    emit step(port, "Wait skipped");
    return true;
}

bool SerialAnalyser::pause(int port, QString* error) {
    if (!m_control) emit shadow(QStringLiteral("suspend, port %1").arg(port), cmd::portMessage(cmd::kSuspend, port));
    if (!controlReady(error) || !runningOn(port, error)) return false;
    if (!sendMessage(1, cmd::portMessage(cmd::kSuspend, port))) return false;
    if (port >= 1 && port <= kPorts) m_st.ports[port - 1].paused = true;
    emit step(port, "Paused");
    emit changed();
    return true;
}

bool SerialAnalyser::resume(int port, QString* error) {
    if (!m_control) emit shadow(QStringLiteral("resume, port %1").arg(port), cmd::portMessage(cmd::kResume, port));
    if (!controlReady(error) || !runningOn(port, error)) return false;
    if (!sendMessage(1, cmd::portMessage(cmd::kResume, port))) return false;
    if (port >= 1 && port <= kPorts) m_st.ports[port - 1].paused = false;
    emit step(port, "Resumed");
    emit changed();
    return true;
}

bool SerialAnalyser::finish(int port, QString* error) {
    Q_UNUSED(port);
    // the manufacturer's software has not been recorded ending an isotherm early: nothing is built or sent
    if (error) *error = "Finish now is not available on the TriStar yet; use Stop (the points are kept).";
    return false;
}

bool SerialAnalyser::stop(int port, QString* error) {
    if (!m_control) emit shadow(QStringLiteral("cancel, port %1").arg(port), cmd::portMessage(cmd::kCancel, port));
    if (!controlReady(error) || !runningOn(port, error)) return false;
    // as the manufacturer's software: cancel, then 11 and close all valves (one analysis runs at a time)
    if (!sendMessage(1, cmd::portMessage(cmd::kCancel, port))) return false;
    sendMessage(1, QByteArray(1, 0x11));
    sendMessage(1, QByteArray::fromHex("01ff3f0000"));
    if (port >= 1 && port <= kPorts) {
        m_run[port - 1].active = false;
        PortState& p = m_st.ports[port - 1];
        p.phase = Phase::Stopped;
        p.step = "Stopped";
        p.canSkip = p.paused = false;
    }
    emit finished(port, false, "Analysis stopped");
    emit changed();
    return true;
}

void SerialAnalyser::sendRaw(quint16 w, const QByteArray& payload) {
    if (!m_port->isOpen()) return;
    const QByteArray f = frame(w, payload);
    m_port->write(f);
    emit traffic(true, f);
    m_lastSent = QDateTime::currentMSecsSinceEpoch();
}

bool SerialAnalyser::sendMessage(int channel, const QByteArray& msg) {
    QString why;
    if (msg.isEmpty() || !checkMessage(channel, quint8(msg[0]), &why, m_control)) {
        emit message(why, true);
        return false;
    }
    // the parts go out one after another, without waiting for acknowledgements, as the manufacturer's software does
    for (const auto& part : messageParts(msg)) {
        sendRaw(word(channel, m_ns, m_nr, part.first), part.second);
        m_ns = (m_ns + 1) % 31;
    }
    return true;
}

void SerialAnalyser::reset() {
    m_stage = Stage::Reset;
    m_statusSeen = false;
    m_partial.clear();
    sendRaw(0x03E0);
    ++m_tries;
}

// The link never gives up: three unanswered resets, a pause of 15 s, and again; silence while polling or a run of
// corrupted frames resets the link (the instrument keeps its analysis running meanwhile).
void SerialAnalyser::tick() {
    if (!m_port->isOpen()) return;   // the port keeper is reopening it
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_stage == Stage::Reset) {
        if (now - m_lastSent > 5000) {
            if (m_tries >= 3) {
                m_stage = Stage::Halted;
                m_haltedAt = now;
                m_st.connected = false;
                m_st.note = "No answer: check the cable and that the instrument is on (retrying)";
                emit message("No answer from the TriStar to a link reset; retrying every 15 s", true);
                emit changed();
            } else {
                reset();
            }
        }
    } else if (m_stage == Stage::Halted) {
        if (now - m_haltedAt > 15000) {
            m_tries = 0;
            reset();
        }
    } else if (m_stage == Stage::Info) {
        if (now - m_lastSent > 2000) {
            if (++m_tries > 5) lostLink("No answer to the version request: resetting the link");
            else sendMessage(0, QByteArray(1, 0x04));
        }
    } else if (m_stage == Stage::Poll) {
        if (m_lastHeard && now - m_lastHeard > 6000) {
            lostLink("No status for 6 s: resetting the link");
            return;
        }
        sendMessage(1, QByteArray(1, 0x00));
    }
}

void SerialAnalyser::onRead() {
    const QByteArray b = m_port->readAll();
    emit traffic(false, b);
    for (const QByteArray& body : m_deframer.feed(b)) {
        const Frame f = parseBody(body);
        if (f.crcOk) {
            m_badFrames = 0;
            onFrame(f);
        } else if (++m_badFrames >= 5) {   // noise or a wrong baud rate: start the link afresh
            m_badFrames = 0;
            m_deframer = Deframer();
            lostLink("Corrupted frames: resetting the link");
        }
    }
}

void SerialAnalyser::onFrame(const Frame& f) {
    m_lastHeard = QDateTime::currentMSecsSinceEpoch();
    if (f.ns == 31 && f.nr == 31) {   // RESET-ACK
        m_ns = 0;
        m_nr = 30;
        m_tries = 0;
        m_stage = Stage::Info;
        sendMessage(0, QByteArray(1, 0x04));
        return;
    }
    if (f.ns == 31 && f.nr == 0) {    // the instrument asks for a reset (it restarted)
        sendRaw(0x03FF);
        m_ns = 0;
        m_nr = 30;
        m_partial.clear();
        m_stage = Stage::Info;
        sendMessage(0, QByteArray(1, 0x04));
        return;
    }
    if (f.payload.isEmpty()) return;  // an acknowledgement
    if (f.ns != (m_nr + 1) % 31) {    // out of sequence: acknowledge what we have
        sendRaw(word(0, m_ns, m_nr));
        return;
    }
    m_nr = f.ns;
    sendRaw(word(0, m_ns, m_nr));
    QByteArray p = f.payload;
    if (m_partial.contains(f.channel)) {
        Partial& part = m_partial[f.channel];
        part.data += p;
        if (quint32(part.data.size()) < part.total) return;
        p = QByteArray(1, char(part.type)) + part.data;
        m_partial.remove(f.channel);
    } else if (p.size() == 1029) {
        const quint32 total = qFromLittleEndian<quint32>(p.constData() + 1);
        if (total > 1024) {
            m_partial[f.channel] = Partial{quint8(p[0]), p.mid(5), total};
            return;
        }
    }
    onMessage(f.channel, p);
}

void SerialAnalyser::onMessage(int channel, const QByteArray& msg) {
    const quint8 type = quint8(msg[0]);
    if (channel == 0 && type == 0x05) {
        const Info i = parseInfo(msg);
        m_st.firmware = i.application;
        if (i.region == 0) {
            if (m_stage != Stage::Halted) emit message("TriStar runs from its boot block; its control program is not loaded", true);
            m_stage = Stage::Halted;
            m_haltedAt = QDateTime::currentMSecsSinceEpoch();   // retried after 15 s, not at the next tick
            m_st.connected = false;
            m_st.note = "The instrument's control program is not loaded";
        } else if (i.state == 1) {
            m_stage = Stage::Poll;
            m_tries = 0;
            m_st.connected = true;
            m_st.note = m_control ? QString() : "Monitoring only";
            emit message("TriStar " + i.application + ", BIOS " + i.bios, false);
        } else if (i.state == 2) {
            if (m_stage != Stage::Halted) emit message("TriStar start-up failed (state 2)", true);
            m_stage = Stage::Halted;
            m_haltedAt = QDateTime::currentMSecsSinceEpoch();
            m_st.note = "The instrument reports a start-up failure";
        }
        emit changed();
        return;
    }
    if (channel == 1 && type == 0x64) {
        const Status s = parseStatus(msg);
        if (!s.ok) return;
        m_statusSeen = true;
        m_st.connected = true;
        m_st.valves = s.valves;
        m_st.temperature = s.temperature;
        m_st.manifold = s.manifold;
        m_st.servo = s.servo;
        // The status has one step number for the instrument, not one per port, and the points are not read back yet
        // (to be decoded from the recordings of 2026-12-07): a run LibreSorb started shows the instrument's step
        // number and ends when the instrument returns to step 0.
        for (int i = 0; i < kPorts; ++i) {
            PortState& p = m_st.ports[i];
            p.pressure = s.port[i];
            Run& r = m_run[i];
            if (!r.active) {
                if (p.phase != Phase::Stopped && p.phase != Phase::Done) {
                    p.phase = Phase::Idle;
                    p.step = s.step ? QStringLiteral("Analysis running (instrument step %1)").arg(s.step) : QString();
                }
                continue;
            }
            if (s.step) {
                r.seenStep = true;
                const QString t = QStringLiteral("Running: instrument step %1").arg(s.step);
                if (p.step != t) {
                    p.step = t;
                    emit step(i + 1, t);
                }
            } else if (r.seenStep) {
                r.active = false;
                p.phase = Phase::Done;
                p.step = "Complete";
                p.canSkip = false;
                emit finished(i + 1, true, "Analysis complete (the points are not read from the instrument yet)");
            }
        }
        if (s.step != m_lastStep) {
            emit message(QStringLiteral("TriStar step %1 → %2").arg(m_lastStep).arg(s.step), false);
            m_lastStep = s.step;
        }
        if (!m_control) m_st.note = s.step ? QStringLiteral("Analysis running (step %1), monitoring only").arg(s.step) : "Monitoring only";
        emit changed();
    }
}

}  // namespace sorb::tristar
