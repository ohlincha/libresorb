#include "core/tristar.h"

#include "core/commands.h"
#include "core/smp.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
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

bool checkMessage(int channel, const QByteArray& msg, QString* why, bool control) {
    if (msg.isEmpty()) {
        if (why) *why = QStringLiteral("refused: empty message");
        return false;
    }
    if (channel == 1 && quint8(msg[0]) == 0x1C && !(msg.size() == 4 && quint8(msg[1]) < 3 && !msg[2] && !msg[3])) {
        if (why) *why = QStringLiteral("refused: 1C only as the recorded read (1C <port> 00 00)");
        return false;
    }
    return checkMessage(channel, quint8(msg[0]), why, control);
}

bool checkMessage(int channel, quint8 type, QString* why, bool control) {
    if (channel == 0 && type == 0x04) return true;
    if (channel == 1)
        for (quint8 t : {0x00, 0x1E, 0x12, 0x15, 0x1C})   // status and read-backs
            if (type == t) return true;
    if (control && channel == 1)
        for (quint8 t : {0x0E, 0x0F, 0x10, 0x1F, 0x20, 0x21, 0x22, 0x11})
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
    if (msg.size() < 276 || quint8(msg[0]) != 0x64) return s;
    s.valves = qFromLittleEndian<quint16>(msg.constData() + 1);
    s.temperature = f32(msg, 3);
    s.manifold = f32(msg, 7);
    for (int i = 0; i < 3; ++i) s.port[i] = f32(msg, 11 + 4 * i);
    s.servo = f32(msg, 23);
    s.run = quint8(msg[100]);
    s.seconds = qFromLittleEndian<quint32>(msg.constData() + 108);
    s.logCount = qFromLittleEndian<quint16>(msg.constData() + 124);
    for (int i = 0; i < 3; ++i) {
        PortStatus& p = s.ports[i];
        p.state = quint8(msg[126 + 40 * i]);
        p.phase = quint8(msg[127 + 40 * i]);
        p.step = quint8(msg[128 + 40 * i]);
        p.points = qFromLittleEndian<quint16>(msg.constData() + 264 + 4 * i);
        p.adsorption = qFromLittleEndian<quint16>(msg.constData() + 266 + 4 * i);
    }
    s.step = s.ports[0].step;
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
    d[100] = char(s.run);
    qToLittleEndian(s.seconds, d.data() + 108);
    qToLittleEndian(quint16(s.logCount), d.data() + 124);
    for (int i = 0; i < 3; ++i) {
        const PortStatus& p = s.ports[i];
        d[126 + 40 * i] = char(p.state);
        d[127 + 40 * i] = char(p.phase);
        d[128 + 40 * i] = char(p.step);
        qToLittleEndian(quint16(p.points), d.data() + 264 + 4 * i);
        qToLittleEndian(quint16(p.adsorption), d.data() + 266 + 4 * i);
    }
    if (s.step && !s.ports[0].step) d[128] = char(s.step);
    return d;
}

PointReply parsePoint(const QByteArray& msg) {
    PointReply r;
    if (msg.size() < 16 || quint8(msg[0]) != 0x72) return r;
    r.port = quint8(msg[1]) + 1;
    r.index = qFromLittleEndian<quint16>(msg.constData() + 2);
    r.p = f32(msg, 4);
    r.dosed = f32(msg, 8);
    r.minutes = qFromLittleEndian<quint16>(msg.constData() + 12);   // the two bytes after it are no part of the time
    r.ok = r.port >= 1 && r.port <= 3;
    return r;
}

LogReply parseLog(const QByteArray& msg) {
    LogReply l;
    if (msg.size() < 27 || quint8(msg[0]) != 0x66) return l;
    l.index = qFromLittleEndian<quint16>(msg.constData() + 1);
    l.a = qFromLittleEndian<quint16>(msg.constData() + 3);
    l.code = qFromLittleEndian<quint16>(msg.constData() + 5);
    l.seconds = qFromLittleEndian<quint32>(msg.constData() + 7) / 100.0;
    for (int i = 0; i < 4; ++i) l.values[i] = f32(msg, 11 + 4 * i);
    l.ok = true;
    return l;
}

P0Reply parseP0(const QByteArray& msg) {
    P0Reply r;
    if (msg.size() < 10 || quint8(msg[0]) != 0x70 || msg[2] || msg[3]) return r;   // selector 0 (the read sent)
    r.port = quint8(msg[1]) + 1;
    r.p0 = f32(msg, 4);
    r.ok = r.port >= 1 && r.port <= 3;
    return r;
}

QByteArray makeP0(int port, float p0) {
    QByteArray d(10, 0);
    d[0] = char(0x70);
    d[1] = char(port - 1);
    qToLittleEndian(p0, d.data() + 4);
    qToLittleEndian(quint16(40), d.data() + 8);   // as recorded (meaning unknown)
    return d;
}

QString logText(const LogReply& l) {
    const QString at = QStringLiteral("%1:%2").arg(int(l.seconds / 60)).arg(int(l.seconds) % 60, 2, 10, QChar('0'));
    switch (l.code) {
    case 0x0F: return QStringLiteral("Free space measured (instrument log, %1 min)").arg(at);
    case 0x11: return QStringLiteral("Cancelled (instrument log, %1 min)").arg(at);
    case 0x12: return QStringLiteral("Suspended (instrument log, %1 min)").arg(at);
    case 0x13: return QStringLiteral("Resumed (instrument log, %1 min)").arg(at);
    case 0x14: return QStringLiteral("Skipped (instrument log, %1 min)").arg(at);
    default:
        return QStringLiteral("Instrument log entry %1/%2 at %3 min: %4, %5, %6, %7")
            .arg(l.a).arg(l.code, 2, 16, QChar('0')).arg(at)
            .arg(l.values[0]).arg(l.values[1]).arg(l.values[2]).arg(l.values[3]);
    }
}

QByteArray calibrationFromFile(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = "can't read " + path;
        return {};
    }
    const QByteArray d = f.readAll();
    const int i = int(d.lastIndexOf("SUBSET1024"));
    // "SUBSET1024", 9 header bytes, then the block the software sends (verified against the cold start, 2026-12-10)
    if (i < 0 || i + 19 + 67 > d.size() || quint8(d[i + 18]) != 0x01) {
        if (error) *error = QFileInfo(path).fileName() + " is not a TriStar calibration file";
        return {};
    }
    return d.mid(i + 19, 67);
}

// ---------------------------------------------------------------- driver

namespace {
constexpr qint64 kStartGrace = 30000;     // ms after a start in which an idle status may predate the start
constexpr qint64 kSameStart = 60000;      // ms: two starts this close are one (ending a run and starting another takes longer)
constexpr qint64 kSignOffRetry = 20000;   // ms: 11 sent again if the instrument still shows the end
// The instrument's step numbers as seen in one run on port 1 (2026-12-10); unknown ones are shown as numbers
Phase phaseOf(const PortStatus& p, bool measuredFs, bool desorbing) {
    const int ph = p.phase & 0x0F;   // bit 0x10: P0 measured
    if (ph == 0x0E) return desorbing ? Phase::Desorption : Phase::Adsorption;
    if (ph == 0x0C || p.step == 18) return Phase::Finishing;
    if (p.step == 27) return Phase::LeakTest;
    if (p.step >= 21 && p.step <= 31) return Phase::Evacuating;
    if (p.step >= 5 && p.step <= 12 && measuredFs) return Phase::FreeSpace;
    return Phase::Evacuating;
}
}  // namespace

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

// The runs stay: the instrument goes on with them, and the points are fetched once the link is back
void SerialAnalyser::lostLink(const QString& note) {
    const bool was = m_st.connected;
    m_st.connected = false;
    m_st.note = note;
    m_statusSeen = false;
    m_verify = true;   // whose run it is when the link is back
    m_stage = Stage::Reset;
    m_tries = 0;
    m_lastSent = 0;
    m_partial.clear();
    m_query.clear();
    for (Run& r : m_run) r.p0AskedAt = 0;   // a P0 read lost with the link is asked again at once
    if (was) emit message("TriStar: " + note, true);
    emit changed();
}

// Control on while connected: the calibration goes out at the next status that shows the instrument idle (never
// during a run); control off: nothing more is written, a calibration waiting for its answer included
void SerialAnalyser::setControl(bool on) {
    m_control = on;
    if (!on && m_stage == Stage::Calibration) {
        m_stage = Stage::Poll;
        m_tries = 0;
    }
    if (m_st.connected && m_stage == Stage::Poll) m_st.note = on ? QString() : "Monitoring only";
    emit changed();
}

void SerialAnalyser::setCalibration(const QByteArray& block) {
    const QByteArray b = block.size() == 67 ? block : QByteArray();
    if (b != m_calibration) m_calibrated = false;   // the same block once accepted needs no new 0E
    m_calibration = b;
}

void SerialAnalyser::sendCalibration() {
    m_stage = Stage::Calibration;
    m_tries = 0;
    sendMessage(1, QByteArray(1, 0x0E) + m_calibration);
    m_st.note = "Sending the calibration";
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

// skip/pause/resume/stop: a real port, and a run on it (one LibreSorb started, or the instrument busy there)
bool SerialAnalyser::runningOn(int port, QString* error) const {
    if (port < 1 || port > kPorts) {
        if (error) *error = "There is no port " + QString::number(port) + ".";
        return false;
    }
    if (!m_run[port - 1].active && !(m_statusSeen && m_last.ports[port - 1].state == 3)) {
        if (error) *error = QStringLiteral("Nothing is running on port %1.").arg(port);
        return false;
    }
    return true;
}

bool SerialAnalyser::start(int port, const Sample& sample, QString* error) { return startPorts({{port, sample}}, error); }

bool SerialAnalyser::startPorts(const QVector<QPair<int, Sample>>& runs, QString* error) {
    QVector<cmd::PortRun> pr;
    QStringList ports;
    for (const auto& r : runs) {
        pr << cmd::PortRun{r.first, r.second.method, r.second.mass()};
        ports << QString::number(r.first);
    }
    const QString which = (ports.size() > 1 ? "ports " : "port ") + ports.join(", ");
    const QByteArray cond = cmd::conditionsMessage(pr);
    if (!m_control) {
        emit shadow("start analysis, " + which + ": conditions", cond);
        emit shadow("start analysis, " + which, cmd::startMessage());
    }
    if (!controlReady(error)) return false;
    if (!m_statusSeen) {
        if (error) *error = "Waiting for the TriStar's status: try again in a few seconds.";
        return false;
    }
    // one script for all ports: never while the instrument runs (started here or elsewhere)
    bool busy = m_last.run != 0;
    for (const Run& r : m_run) busy = busy || r.active;
    if (busy) {
        if (error) *error = "The TriStar is already running an analysis: ports cannot be added to it. Start when it has finished.";
        return false;
    }
    const QString bad = cmd::checkStart(pr);
    if (!bad.isEmpty()) {
        if (error) *error = bad;
        return false;
    }
    if (m_calibration.isEmpty() || !m_calibrated) {
        if (error)
            *error = m_calibration.isEmpty() ? "No TriStar calibration file was found (Instrument ▸ Calibration file…): the TriStar needs it before a run."
                                             : "The calibration has not been accepted by the TriStar yet: try again in a few seconds.";
        return false;
    }
    if (!sendMessage(1, cond) || !sendMessage(1, cmd::startMessage())) {
        if (error) *error = "The start was not sent.";
        return false;
    }
    m_ownRun = true;
    m_verify = false;
    m_signOffAt = 0;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_ownStart = now;
    for (const auto& x : runs) {
        const int port = x.first;
        const Sample& sample = x.second;
        Run& r = m_run[port - 1];
        r = Run();
        r.active = true;
        r.startedAt = now;
        r.sampleId = sample.id;
        r.sampleName = sample.name;
        r.steps = sample.method.stepNames();
        r.method = sample.method;
        r.mass = sample.mass();
        if (sample.method.freeSpace == "entered") r.warm = sample.method.warmFs, r.cold = sample.method.coldFs;
        m_st.p0 = NAN;
        PortState& p = m_st.ports[port - 1];
        p = PortState();
        p.sampleId = sample.id;
        p.sampleName = sample.name;
        p.total = int(sample.method.table.size());
        p.steps = r.steps;
        p.phase = Phase::Evacuating;
        p.step = "Started: waiting for the instrument";
        p.canSkip = true;
        emit step(port, p.step);
    }
    emit message("TriStar: analysis started on " + which, false);
    emit changed();
    return true;
}

void SerialAnalyser::adopt(int port, const Sample& sample) {
    if (port < 1 || port > kPorts) return;
    Run& r = m_run[port - 1];
    r = Run();
    r.active = true;
    r.adopted = true;
    m_verify = true;   // whose run it is: at the next status
    r.startedAt = sample.start.isValid() ? sample.start.toMSecsSinceEpoch() : 0;
    r.wasUncertain = !sample.uncertain.isEmpty();
    r.sampleId = sample.id;
    r.sampleName = sample.name;
    r.steps = sample.method.stepNames();
    r.method = sample.method;
    r.mass = sample.mass();
    r.fetched = int(sample.points.size());
    if (!sample.p0Readings.isEmpty()) {   // measured earlier in this run: kept, and read again before the next point
        r.p0 = sample.p0Readings.last().y();
        r.p0At = 0;
    }
    if (!sample.points.isEmpty()) {
        r.lastMinutes = sample.points.last().t;
        r.lastP = sample.points.last().p;
        r.lastDosed = sample.points.last().dosed;
        r.lastX = sample.points.last().x;
        r.lastDesorption = sample.points.last().desorption;
    }
    r.warm = sample.warmFs;
    r.cold = sample.coldFs;
    if (sample.method.freeSpace == "entered") r.warm = sample.method.warmFs, r.cold = sample.method.coldFs;
    PortState& p = m_st.ports[port - 1];
    p = PortState();
    p.sampleId = sample.id;
    p.sampleName = sample.name;
    p.total = int(sample.method.table.size());
    p.steps = r.steps;
    p.phase = Phase::Evacuating;
    p.step = "Taken up again: waiting for the instrument";
    p.canSkip = true;
    // paused from here before the program closed: Resume, not Pause (the status does not show it)
    for (int k = int(sample.log.size()) - 1; k >= 0; --k) {
        const QString& t = sample.log[k].text;   // up to 0.9.20 without "Analysis"
        const bool paused = t == "Analysis paused" || t == "Paused";
        if (paused || t == "Analysis resumed" || t == "Resumed") {
            p.paused = paused;
            break;
        }
    }
    emit message(QStringLiteral("TriStar: following the analysis on port %1 again (%2)").arg(port).arg(sample.name), false);
    emit changed();
}

bool SerialAnalyser::startedThen(qint64 at) const {   // by the clock when the status came: its count stands still since
    const qint64 age = qint64(m_last.seconds) * 1000;
    return at > 0 && std::abs(m_statusAt - age - at) <= kSameStart + age / 2000;   // the clocks drift by some seconds a day
}

// The first status of a run after a new link: LibreSorb's own run, or one started elsewhere meanwhile?
void SerialAnalyser::verifyRuns() {
    if (m_ownRun && !startedThen(m_ownStart)) m_ownRun = false;
    for (Run& r : m_run) {
        if (!r.active) continue;
        r.evidence = Run::None;
        r.whose = r.fetched > 0 && std::isfinite(r.lastP) ? Run::Compare : Run::Pending;
    }
    decide();
}

static bool together(qint64 a, qint64 b) { return a > 0 && b > 0 && std::abs(a - b) <= kSameStart; }

QString SerialAnalyser::replacedText(int i) const {
    return QStringLiteral("The TriStar runs another analysis now: the run on port %1 ended earlier (%2 points received)")
        .arg(i + 1).arg(m_run[i].fetched);
}

void SerialAnalyser::replaced(int i) {
    const qint64 started = m_run[i].startedAt;
    m_ownRun = false;
    for (int k = 0; k < kPorts; ++k)
        if (k == i || (m_run[k].active && together(m_run[k].startedAt, started)))
            finishRun(k + 1, false, replacedText(k));
}

// Once every point held has been read again. A point that differs: the instrument runs another analysis, and that record
// is closed with the points it has (never mixed with others). The same point: the run is ours, unless a point of a port
// started with it differs, which cannot be: then the operator is asked. With no point to compare, the start decides
void SerialAnalyser::decide() {
    for (const Run& r : m_run)
        if (r.active && r.whose == Run::Compare) return;
    bool contradicted[kPorts] = {};
    for (int i = 0; i < kPorts; ++i) {
        const Run r = m_run[i];
        if (!r.active || r.whose != Run::Pending || r.evidence != Run::Different) continue;
        bool same = false;
        for (int k = 0; k < kPorts; ++k)
            if (k != i && m_run[k].active && m_run[k].evidence == Run::Same && together(m_run[k].startedAt, r.startedAt)) same = true;
        for (int k = 0; k < kPorts; ++k)
            if (same && k != i && m_run[k].active && together(m_run[k].startedAt, r.startedAt)) contradicted[k] = true;
        if (same) finishRun(i + 1, false, replacedText(i));
        else replaced(i);
    }
    const auto open = [&](int i) { return m_run[i].active && m_run[i].whose == Run::Pending && !m_run[i].wasUncertain && !contradicted[i]; };
    for (int i = 0; i < kPorts; ++i)
        if (open(i) && m_run[i].evidence == Run::Same) return claim(i);
    for (int i = 0; i < kPorts; ++i)
        if (open(i) && startedThen(m_run[i].startedAt)) return claim(i);
    for (int i = 0; i < kPorts; ++i)
        if (m_run[i].active && m_run[i].whose == Run::Pending) doubt(i);
}

void SerialAnalyser::claim(int i) {
    const qint64 started = m_run[i].startedAt;
    m_ownRun = true;
    m_ownStart = m_statusAt - qint64(m_last.seconds) * 1000;
    for (int k = 0; k < kPorts; ++k) {
        Run& r = m_run[k];
        if (!r.active) continue;
        if (k != i && !together(r.startedAt, started)) {   // all ports of a run start together
            finishRun(k + 1, false, QStringLiteral("The run on port %1 ended earlier: the TriStar's analysis was started "
                                                   "later (%2 points received)").arg(k + 1).arg(r.fetched));
            continue;
        }
        r.whose = Run::Own;
        r.startedAt = m_ownStart;   // by the PC's clock as it is now
        if (!r.doubt.isEmpty() || r.wasUncertain) emit uncertain(k + 1, {});
        r.doubt.clear();
        r.wasUncertain = false;
        m_st.ports[k].uncertain.clear();
    }
}

void SerialAnalyser::doubt(int i) {
    Run& r = m_run[i];
    r.whose = Run::Uncertain;
    r.wasUncertain = true;   // until the operator has said whose: the points received from now on prove nothing
    m_ownRun = false;
    const auto when = [](qint64 t) { return t > 0 ? QDateTime::fromMSecsSinceEpoch(t).toString("d MMM HH:mm") : QStringLiteral("an unknown time"); };
    r.doubt = startedThen(r.startedAt)
                  ? QStringLiteral("The points of a sample started with %1 are not the ones in the TriStar: its analysis may be another sample's").arg(r.sampleName)
                  : QStringLiteral("The TriStar's analysis was started %1, not %2 as %3 was: it may be another sample's")
                  .arg(when(m_statusAt - qint64(m_last.seconds) * 1000), when(r.startedAt), r.sampleName);
    m_st.ports[i].uncertain = r.doubt;
    m_st.ports[i].uncertainStart = m_statusAt - qint64(m_last.seconds) * 1000;
    emit uncertain(i + 1, r.doubt);
}

bool SerialAnalyser::confirmRun(int port, bool own, QString* error) {
    const bool doubted = port >= 1 && port <= kPorts && m_run[port - 1].active && m_run[port - 1].whose == Run::Uncertain;
    if (!doubted || !m_st.connected || !m_statusSeen || m_verify) {
        if (error) *error = doubted ? "The TriStar is not connected." : "There is no analysis in doubt on this port.";
        return false;
    }
    if (own) {
        claim(port - 1);
    } else {
        const qint64 started = m_run[port - 1].startedAt;
        for (int i = 0; i < kPorts; ++i)
            if (m_run[i].active && m_run[i].whose == Run::Uncertain &&
                (i == port - 1 || together(m_run[i].startedAt, started)))
                finishRun(i + 1, false, QStringLiteral("The TriStar's analysis on port %1 is not this sample's").arg(i + 1));
    }
    emit changed();
    return true;
}

bool SerialAnalyser::skip(int port, QString* error) {
    if (!m_control) emit shadow(QStringLiteral("skip, port %1").arg(port), cmd::portMessage(cmd::kSkip, port));
    if (!controlReady(error) || !runningOn(port, error)) return false;
    if (!sendMessage(1, cmd::portMessage(cmd::kSkip, port))) return false;
    emit step(port, "Analysis: skip sent to the TriStar");
    return true;
}

bool SerialAnalyser::pause(int port, QString* error) {
    if (!m_control) emit shadow(QStringLiteral("suspend, port %1").arg(port), cmd::portMessage(cmd::kSuspend, port));
    if (!controlReady(error) || !runningOn(port, error)) return false;
    if (!sendMessage(1, cmd::portMessage(cmd::kSuspend, port))) return false;
    m_st.ports[port - 1].paused = true;
    emit step(port, "Analysis paused");
    emit changed();
    return true;
}

bool SerialAnalyser::resume(int port, QString* error) {
    if (!m_control) emit shadow(QStringLiteral("resume, port %1").arg(port), cmd::portMessage(cmd::kResume, port));
    if (!controlReady(error) || !runningOn(port, error)) return false;
    if (!sendMessage(1, cmd::portMessage(cmd::kResume, port))) return false;
    m_st.ports[port - 1].paused = false;
    emit step(port, "Analysis resumed");
    emit changed();
    return true;
}

bool SerialAnalyser::finish(int port, QString* error) {
    Q_UNUSED(port);
    // the manufacturer's software has not been recorded ending an isotherm early: nothing is built or sent
    if (error) *error = "Finish now is not available on the TriStar yet; use Stop (the points are kept).";
    return false;
}

// Cancel, as the manufacturer's software: 22 <port mask>; the instrument evacuates and backfills the port, and the
// run ends when the status says so (11 is sent once the instrument reports all ports finished)
bool SerialAnalyser::clear(int port, QString* error) {
    if (port < 1 || port > kPorts || m_run[port - 1].active || m_st.ports[port - 1].busy()) {
        if (error) *error = "The port is in use.";
        return false;
    }
    PortState& p = m_st.ports[port - 1];
    const double pressure = p.pressure;
    const bool elsewhere = p.elsewhere;
    p = PortState();
    p.pressure = pressure;
    p.elsewhere = elsewhere;
    emit changed();
    return true;
}

bool SerialAnalyser::stop(int port, QString* error) {
    if (!m_control) emit shadow(QStringLiteral("cancel, port %1").arg(port), cmd::portMessage(cmd::kCancel, port));
    if (!controlReady(error) || !runningOn(port, error)) return false;
    if (!sendMessage(1, cmd::portMessage(cmd::kCancel, port))) return false;
    m_run[port - 1].cancelled = true;
    PortState& p = m_st.ports[port - 1];
    p.step = "Stopping: the instrument evacuates the port";
    p.canSkip = p.paused = false;
    emit step(port, "Analysis: stop sent to the TriStar");
    emit changed();
    return true;
}

void SerialAnalyser::finishRun(int port, bool complete, const QString& text) {
    Run& r = m_run[port - 1];
    if (!r.active) return;
    r.active = false;
    PortState& p = m_st.ports[port - 1];
    p.phase = complete ? Phase::Done : Phase::Stopped;
    p.step = complete ? "Complete" : "Stopped";
    p.uncertain.clear();
    p.canSkip = p.paused = false;
    emit finished(port, complete, text);
}

// The last point measured belongs to the last target of the method. The instrument passes over a target the pressure is
// already beyond (real run 2026-12-21: 75, 77 and 76 points of 77), so the number of points does not tell
bool SerialAnalyser::atLastTarget(const Run& r) {
    const QVector<TablePoint>& t = r.method.table;
    if (t.isEmpty() || !r.fetched) return false;
    const TablePoint& last = t.last();
    if (last.desorption != r.lastDesorption || !std::isfinite(r.lastX)) return false;
    if (t.size() < 2 || t[t.size() - 2].desorption != last.desorption) return true;
    const double half = (last.x + t[t.size() - 2].x) / 2;   // nearer to the last than to the one before, or beyond it
    return last.desorption ? r.lastX <= half : r.lastX >= half;
}

// The run on a port has ended, with all its points here: complete when the instrument ended it itself (phase C,
// terminating; a cancelled port: phase 0) at the last target
void SerialAnalyser::endRun(int i, const Status& s) {
    const Run& r = m_run[i];
    const int planned = int(r.method.table.size()), missed = planned - r.fetched;
    const bool itself = (s.ports[i].phase & 0x0F) == 0x0C;
    const bool complete = !r.cancelled && atLastTarget(r) && (itself || s.run == 0);   // (idle already: signed off elsewhere, with all of it measured)
    QString t;
    if (complete) {
        t = QStringLiteral("Analysis complete on port %1 (%2 points)").arg(i + 1).arg(r.fetched);
        if (missed > 0)
            t += QStringLiteral(". The instrument passed %1 of the %2 targets without measuring: the pressure was already beyond %3")
                     .arg(missed).arg(planned).arg(missed == 1 ? "it" : "them");
    } else if (r.cancelled || !itself) {
        t = QStringLiteral("Analysis stopped on port %1 (%2 of %3 points)").arg(i + 1).arg(r.fetched).arg(planned);
    } else {
        t = QStringLiteral("Analysis ended on port %1 before the last target (%2 of %3 points)").arg(i + 1).arg(r.fetched).arg(planned);
    }
    finishRun(i + 1, complete, t);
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
    if (!checkMessage(channel, msg, &why, m_control)) {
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
    m_verify = true;
    m_calibrated = false;
    m_signOffAt = 0;
    m_partial.clear();
    m_query.clear();
    for (Run& r : m_run) r.p0AskedAt = 0;   // a P0 read lost with the link is asked again at once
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
                emit message("No answer from the TriStar. Asked again every 15 s", true);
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
    } else if (m_stage == Stage::Calibration) {
        if (now - m_lastSent > 3000) {
            if (++m_tries > 3) lostLink("No answer to the calibration: resetting the link");
            else sendMessage(1, QByteArray(1, 0x0E) + m_calibration);
        }
    } else if (m_stage == Stage::Poll) {
        if (m_lastHeard && now - m_lastHeard > 6000) {
            lostLink("No status for 6 s: resetting the link");
            return;
        }
        if (!m_query.isEmpty() && now - m_queryAt > 3000) m_query.clear();   // unanswered: asked again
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
        m_statusSeen = false;
        m_verify = true;
        m_stage = Stage::Info;
        sendMessage(0, QByteArray(1, 0x04));
        return;
    }
    if (f.ns == 31 && f.nr == 0) {    // the instrument asks for a reset (it restarted)
        sendRaw(0x03FF);
        m_ns = 0;
        m_nr = 30;
        m_tries = 0;
        m_statusSeen = false;
        m_verify = true;
        m_signOffAt = 0;
        m_partial.clear();
        m_query.clear();
        for (Run& r : m_run) r.p0AskedAt = 0;
        m_calibrated = false;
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

// The read-back a reply answers: only the reply to the one waiting releases it (a late reply to a read-back that timed
// out is still used, but does not release another's place)
static bool answers(const QByteArray& query, quint8 reply, int portIndex) {
    if (query.size() < 2) return false;
    const quint8 q = quint8(query[0]);
    const bool type = (q == 0x1E && reply == 0x72) || (q == 0x12 && reply == 0x66) || (q == 0x15 && reply == 0x69) ||
                      (q == 0x1C && reply == 0x70);
    return type && (q == 0x12 || quint8(query[1]) == portIndex);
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
            m_tries = 0;
            m_st.connected = true;
            emit message("TriStar " + i.application + ", BIOS " + i.bios, false);
            // Polling first: the calibration is written once the status says the instrument is idle (onStatus), never
            // into a run, LibreSorb's own or one started elsewhere
            m_stage = Stage::Poll;
            m_st.note = !m_control               ? QStringLiteral("Monitoring only")
                        : m_calibration.isEmpty() ? QStringLiteral("No calibration file: runs cannot be started")
                                                  : QString();
        } else if (i.state == 2) {
            if (m_stage != Stage::Halted) emit message("TriStar start-up failed (state 2)", true);
            m_stage = Stage::Halted;
            m_haltedAt = QDateTime::currentMSecsSinceEpoch();
            m_st.note = "The instrument reports a start-up failure";
        }
        emit changed();
        return;
    }
    if (channel != 1) return;
    if (type == 0x65) {   // calibration accepted
        m_calibrated = true;
        if (m_stage == Stage::Calibration) {
            m_stage = Stage::Poll;
            m_tries = 0;
            m_st.note.clear();
            emit message("TriStar: calibration sent", false);
            emit changed();
        }
        return;
    }
    if (type == 0x64) {
        const Status s = parseStatus(msg);
        if (s.ok) onStatus(s);
        return;
    }
    if (type == 0x72) {
        if (msg.size() >= 2 && answers(m_query, type, quint8(msg[1]))) m_query.clear();
        onPoint(parsePoint(msg));
        nextQuery();
        return;
    }
    if (type == 0x66) {
        if (answers(m_query, type, 0)) m_query.clear();
        const LogReply l = parseLog(msg);
        if (l.ok) {
            m_logFetched = std::max(m_logFetched, l.index + 1);
            const QString t = logText(l);
            emit message("TriStar: " + t, false);
            for (int i = 0; i < kPorts; ++i)
                if (m_run[i].active) emit step(i + 1, t);
        }
        nextQuery();
        return;
    }
    if (type == 0x70) {   // measured P0
        if (msg.size() >= 2 && answers(m_query, type, quint8(msg[1]))) m_query.clear();
        const P0Reply r = parseP0(msg);
        const auto known = [this](int i) { return m_run[i].whose != Run::Compare && m_run[i].whose != Run::Pending; };
        if (r.ok && !m_verify && m_run[r.port - 1].active && known(r.port - 1)) {
            Run& run = m_run[r.port - 1];
            if (r.p0 > 100 && r.p0 < 2000 && std::isfinite(r.p0)) {
                run.p0At = QDateTime::currentMSecsSinceEpoch();
                run.p0Tries = 0;
                run.p0BadNoted = false;
                if (!(std::abs(run.p0 - r.p0) < 0.005)) emit p0Measured(r.port, run.lastMinutes, r.p0);
                run.p0 = r.p0;
                m_st.p0 = r.p0;
                emit changed();
            } else if (!run.p0BadNoted) {   // asked again after 30 s
                run.p0BadNoted = true;
                emit step(r.port, "P₀ from the TriStar not usable yet, asked again");
            }
        }
        nextQuery();
        return;
    }
    if (type == 0x69 && msg.size() >= 14) {   // free space: port index, f32 warm, u16, f32 cold, u16
        if (answers(m_query, type, quint8(msg[1]))) m_query.clear();
        const int i = quint8(msg[1]);
        const double warm = f32(msg, 2), cold = f32(msg, 8);
        if (m_verify || (i >= 0 && i < kPorts && (m_run[i].whose == Run::Compare || m_run[i].whose == Run::Pending))) return;
        if (i >= 0 && i < kPorts && m_run[i].active && !(warm > 0 && cold > 0 && std::isfinite(warm) && std::isfinite(cold))) {
            if (!m_run[i].fsRetryAt) emit step(i + 1, "Free space from the TriStar not usable yet, asked again");
            m_run[i].fsRetryAt = QDateTime::currentMSecsSinceEpoch() + 5000;
        } else if (i >= 0 && i < kPorts && m_run[i].active) {
            m_run[i].warm = warm;
            m_run[i].cold = cold;
            emit freeSpace(i + 1, m_run[i].warm, m_run[i].cold);
            emit step(i + 1, freeSpaceLine(QString::number(m_run[i].warm, 'f', 4), QString::number(m_run[i].cold, 'f', 4),
                                           m_run[i].method.freeSpace == "measured", m_run[i].method.gas.bathK));
        }
        nextQuery();
        return;
    }
}

void SerialAnalyser::onStatus(const Status& s) {
    const bool first = !m_statusSeen;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_statusSeen = true;
    m_statusAt = now;
    m_last = s;
    m_st.connected = true;
    m_st.valves = s.valves;
    m_st.temperature = s.temperature;
    m_st.manifold = s.manifold;
    m_st.servo = s.servo;
    if (first && m_logFetched < 0) m_logFetched = s.logCount;   // older entries belong to earlier runs
    if (s.logCount < m_logFetched) m_logFetched = 0;            // the instrument started its log afresh: all new
    // a port with fewer points than LibreSorb holds runs another analysis (the one followed ended and a new one was
    // started elsewhere meanwhile): its points are not this sample's, and the run is not LibreSorb's to sign off
    for (int i = 0; i < kPorts; ++i)
        if (m_run[i].active && s.run != 0 && s.ports[i].points < m_run[i].fetched) {
            m_ownRun = false;
            m_verify = true;   // records of another start: each by its own
            replaced(i);
        }
    if (m_verify && s.run != 0) {
        m_verify = false;
        verifyRuns();
    }
    for (int i = 0; i < kPorts; ++i) {
        PortState& p = m_st.ports[i];
        const PortStatus& ps = s.ports[i];
        p.pressure = s.port[i];
        Run& r = m_run[i];
        if (!r.active) {
            p.elsewhere = ps.state == 3 || ps.state == 4;
            if (p.phase != Phase::Stopped && p.phase != Phase::Done) {
                p.phase = Phase::Idle;
                p.step = p.elsewhere ? QStringLiteral("Analysis running (not started here)") : QString();
            }
            continue;
        }
        p.elsewhere = false;
        if (ps.state == 3) r.seen = true;
        const int adsorption = r.method.adsorptionPoints();
        const bool desorbing = ps.points >= adsorption && adsorption > 0;
        p.phase = phaseOf(ps, r.method.freeSpace == "measured", desorbing);
        p.point = std::min(ps.points + 1, std::max(1, p.total));
        const bool isotherm = (ps.phase & 0x0F) == 0x0E;
        if (isotherm && ps.points < r.method.table.size()) p.target = r.method.table[ps.points].x;
        p.stepIndex = -1;
        p.canSkip = ps.state == 3;
        QString t;
        if (r.whose == Run::Uncertain && s.run == 4) {
            t = "Finished: choose Whose points?";
        } else if (ps.state == 3) {
            if (isotherm)
                t = QStringLiteral("%1: point %2 of %3 (P/P₀ %4)").arg(phaseText(p.phase)).arg(ps.points + 1).arg(p.total).arg(p.target, 0, 'f', 3);
            else
                t = QStringLiteral("%1 (instrument step %2)").arg(phaseText(p.phase)).arg(ps.step);
        } else if (ps.state == 4) {
            t = "Finishing: the instrument evacuates and backfills";
        } else if (r.seen) {
            t = (ps.phase & 0x0F) == 0x0C ? "Finished: waiting for the other ports" : "Stopped on the instrument";
        } else {
            t = "Waiting for the instrument";
        }
        if (p.step != t) {
            p.step = t;
            emit step(i + 1, t);
        }
    }
    nextQuery();
    // the end: a port cancelled while others go on (state back to 0), or the whole run finished (byte 100 = 4);
    // the points are all fetched first
    bool allFetched = true, doubtful = false;
    for (int i = 0; i < kPorts; ++i) {
        if (m_run[i].active && m_run[i].fetched < s.ports[i].points) allFetched = false;
        if (m_run[i].active && m_run[i].whose != Run::Own) doubtful = true;
    }
    for (int i = 0; i < kPorts; ++i) {
        Run& r = m_run[i];
        if (!r.active || r.fetched < s.ports[i].points) continue;
        if (r.whose != Run::Own) continue;   // it ends when it is known whose run it is
        // all ports of a run are in state 3 from its start: 0 later (or after a reconnection) is a port that ended
        // while others go on: finished (phase 0x1C, terminating: real run 2026-12-11) or cancelled (phase 0)
        if (s.run == 1 && s.ports[i].state == 0 && (r.seen || r.adopted)) {
            endRun(i, s);
        }
    }
    if (s.run == 4 && allFetched && !doubtful) {   // in doubt: the instrument keeps its points until the operator has said whose
        // the sign-off frees the instrument's copy of the points: only for LibreSorb's own run, once they are saved
        const bool hold = m_ownRun && m_control && m_signOffGate && !m_signOffGate();
        if (hold) {
            m_st.note = "Saving the points before the sign-off";
        } else {
            if (m_st.note == "Saving the points before the sign-off") m_st.note.clear();
            if (m_ownRun && m_control && (!m_signOffAt || now - m_signOffAt > kSignOffRetry)) {
                sendMessage(1, QByteArray(1, 0x11));   // the sign-off, as the manufacturer's software does
                m_signOffAt = now;
            }
            for (int i = 0; i < kPorts; ++i) {
                if (m_run[i].active) endRun(i, s);
            }
        }
    } else if (s.run == 0) {
        m_signOffAt = 0;
        bool waiting = false;
        for (int i = 0; i < kPorts; ++i) {   // finished and signed off elsewhere, or not running when taken up again
            Run& r = m_run[i];
            if (!r.active) continue;
            // a status asked for before the start was sent (or the instrument still reading the script) shows idle
            const bool late = !r.adopted && now - r.startedAt > kStartGrace;
            if ((r.seen || (r.adopted && !first)) && !r.cancelled && r.whose == Run::Own && !m_verify && atLastTarget(r))
                endRun(i, s);
            else if (r.seen || (r.adopted && !first))
                finishRun(i + 1, false, QStringLiteral("The TriStar is idle: the run on port %1 ended (%2 points received)").arg(i + 1).arg(r.fetched));
            else if (late)
                finishRun(i + 1, false, QStringLiteral("The TriStar did not start the run on port %1").arg(i + 1));
            else
                waiting = true;
        }
        if (!waiting) m_ownRun = false;
    }
    // control on while connected (or a new calibration file): sent once the instrument is idle, never during a run
    bool active = false;
    for (const Run& r : m_run) active = active || r.active;
    if (m_control && m_stage == Stage::Poll && !m_calibrated && !m_calibration.isEmpty() && s.run == 0 && !active)
        sendCalibration();
    if (!m_control) m_st.note = s.run ? "Analysis running, monitoring only" : "Monitoring only";
    emit changed();
}

// One read-back at a time, as the manufacturer's software: free space before the points that need it, then the
// points, then the log entries
void SerialAnalyser::nextQuery() {
    if (!m_query.isEmpty() || m_stage != Stage::Poll || !m_statusSeen || m_verify) return;
    QByteArray q;
    for (int i = 0; i < kPorts && q.isEmpty(); ++i) {   // the last point held, once more: before anything else is read
        const Run& r = m_run[i];
        if (!r.active || r.whose != Run::Compare || m_last.ports[i].points < r.fetched) continue;
        q = QByteArray(4, 0);
        q[0] = 0x1E;
        q[1] = char(i);
        qToLittleEndian(quint16(r.fetched - 1), q.data() + 2);
    }
    for (int i = 0; i < kPorts && q.isEmpty(); ++i) {
        const Run& r = m_run[i];
        if (!r.active) continue;
        if (r.whose == Run::Compare || r.whose == Run::Pending) continue;
        const bool needFs = r.method.freeSpace == "measured" && std::isnan(r.cold);
        // asked once the port is on its isotherm (all its free space measured) or has points: the instrument's log
        // entry "free space measured" comes per measurement, not per port, and an earlier answer can be stale
        const PortStatus& ps = m_last.ports[i];
        // P0 from the P0 tube, as the manufacturer's software: asked when the port's status first shows it measured
        // (bit 0x10, the port running), and again before a point once the method's interval has passed (the tube is
        // refilled then). The points wait for the first P0 (three tries, 30 s apart); then the estimate is used
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const bool running = m_last.run != 0 && ps.state == 3;
        const bool p0Tube = r.method.p0Mode != "entered";
        const bool pointWaiting = ps.points > r.fetched;
        const bool needP0 = p0Tube && (std::isnan(r.p0) ? ((running && (ps.phase & 0x10)) || pointWaiting)
                                                       : (pointWaiting &&
                                                          now - r.p0At > qint64(std::max(1, r.method.p0IntervalMin)) * 60000));
        const bool holdPoints = p0Tube && std::isnan(r.p0) && r.p0Tries < 3;
        if (needP0 && now - r.p0AskedAt > 30000 && (std::isnan(r.p0) ? r.p0Tries < 3 : true)) {
            q = QByteArray(4, 0);
            q[0] = 0x1C;
            q[1] = char(i);   // u16 0: the recorded read (checkMessage refuses anything else)
            m_run[i].p0AskedAt = now;
            ++m_run[i].p0Tries;
            continue;
        }
        if (holdPoints && pointWaiting && r.p0Tries > 0) continue;   // waiting for P0's answer or its next try
        if (needFs && ((running && (ps.phase & 0x0F) == 0x0E) || ps.points > r.fetched)) {
            if (QDateTime::currentMSecsSinceEpoch() < r.fsRetryAt) continue;
            q = QByteArray(1, 0x15) + char(i);
        } else if (!needFs && m_last.ports[i].points > r.fetched) {
            q = QByteArray(4, 0);
            q[0] = 0x1E;
            q[1] = char(i);
            qToLittleEndian(quint16(r.fetched), q.data() + 2);
        }
    }
    if (q.isEmpty() && m_logFetched >= 0 && m_last.logCount > m_logFetched) {
        q = QByteArray(3, 0);
        q[0] = 0x12;
        qToLittleEndian(quint16(m_logFetched), q.data() + 1);
    }
    if (q.isEmpty()) return;
    if (sendMessage(1, q)) {
        m_query = q;
        m_queryAt = QDateTime::currentMSecsSinceEpoch();
    }
}

// A point: P and the gas dosed from the instrument; P/P0 and the quantity adsorbed computed here, as the
// manufacturer's software does (checked against its sample file, 2026-12-10)
void SerialAnalyser::onPoint(const PointReply& rp) {
    if (!rp.ok || !m_statusSeen || m_verify) return;   // not before it is known whose run it is
    const int i = rp.port - 1;
    Run& r = m_run[i];
    if (r.active && r.whose == Run::Compare && rp.index == r.fetched - 1) {
        // the sample file keeps the instrument's numbers in full: the same point is the same number
        const auto same = [](double held, double read) { return std::abs(held - read) <= 1e-6 * std::abs(held); };
        // (a sample saved without the gas dosed: another pressure still tells another run, the same one proves nothing)
        r.evidence = !same(r.lastP, rp.p) ? Run::Different : !std::isfinite(r.lastDosed) ? Run::None : same(r.lastDosed, rp.dosed) ? Run::Same : Run::Different;
        r.whose = Run::Pending;
        decide();
        emit changed();
        return;
    }
    if (!r.active || r.whose == Run::Compare || r.whose == Run::Pending || rp.index != r.fetched) return;
    ++r.fetched;
    r.lastP = rp.p;
    r.lastDosed = rp.dosed;
    const AnalysisMethod& m = r.method;
    // P0: the entered value, or the one measured in the P0 tube and read back (1C); the estimate only if the
    // instrument has not given one (P and the gas dosed are kept, so P/P0 can be recomputed)
    double p0 = m.p0 > 0 ? m.p0 : 760.0;
    if (m.p0Mode != "entered") {
        if (std::isfinite(r.p0)) {
            p0 = r.p0;
        } else if (!r.p0Noted) {
            r.p0Noted = true;
            emit step(rp.port, QStringLiteral("No P₀ from the TriStar: P/P₀ calculated with P₀ %1 mmHg").arg(p0));
        }
    }
    r.lastMinutes = rp.minutes;
    Point pt;
    pt.p = rp.p;
    pt.p0 = p0;
    pt.x = rp.p / p0;
    pt.t = rp.minutes;
    // the instrument's own count of adsorption points (more than planned with extra doses, fewer when it passed over a
    // target), else the method's
    const int adsorption = m_last.ports[i].adsorption;
    pt.desorption = rp.index >= (adsorption > 0 ? adsorption : m.adsorptionPoints());
    pt.n = smp::quantityAdsorbed(rp.p, rp.dosed, r.warm, r.cold, m.gas.bathK, m.gas.nonideality, r.mass);
    pt.dosed = rp.dosed;
    r.lastX = pt.x;
    r.lastDesorption = pt.desorption;
    emit pointMeasured(rp.port, pt);
    emit changed();
}

}  // namespace sorb::tristar
