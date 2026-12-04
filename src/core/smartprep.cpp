#include "core/smartprep.h"

#include <QSerialPort>

namespace sorb::smartprep {

QByteArray frame(char address, const QByteArray& command) { return ";" + QByteArray(1, address) + command + ";"; }

bool checkCommand(const QByteArray& c, QString* why) {
    if (c == "STT" || c == "QRY" || c == "GSN") return true;
    if (why) *why = "refused: " + QString::fromLatin1(c.left(3)) + " is not allowed (this version only reads the degasser)";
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
    m_port = new QSerialPort(portName, this);
    m_st.model = "SmartPrep";
    m_st.note = "Monitoring only";
    connect(m_port, &QSerialPort::readyRead, this, &SerialDegasser::onRead);
    m_poll.setInterval(1000);
    connect(&m_poll, &QTimer::timeout, this, &SerialDegasser::poll);
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(3000);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        m_pending.clear();
        if (++m_misses >= 3 && m_st.connected) {
            m_st.connected = false;
            m_st.note = "No answer from the degasser";
            emit message("No answer from the SmartPrep", true);
            emit changed();
        }
    });
}

SerialDegasser::~SerialDegasser() { close(); }

bool SerialDegasser::open(QString* error) {
    m_port->setBaudRate(19200);
    m_port->setDataBits(QSerialPort::Data8);
    m_port->setParity(QSerialPort::NoParity);
    m_port->setStopBits(QSerialPort::OneStop);
    m_port->setFlowControl(QSerialPort::NoFlowControl);
    if (!m_port->open(QIODevice::ReadWrite)) {
        if (error) *error = m_port->portName() + ": " + m_port->errorString();
        return false;
    }
    m_port->setDataTerminalReady(false);
    m_port->setRequestToSend(false);
    m_queue << "GSN" << "QRY";
    poll();
    m_poll.start();
    return true;
}

void SerialDegasser::close() {
    m_poll.stop();
    m_timeout.stop();
    if (m_port && m_port->isOpen()) m_port->close();
    m_st.connected = false;
}

bool SerialDegasser::refuse(QString* error) {
    if (error) *error = "The degasser is connected for monitoring only.";
    return false;
}

void SerialDegasser::send(const QByteArray& c) {
    QString why;
    if (!checkCommand(c, &why)) {
        emit message(why, true);
        return;
    }
    const QByteArray f = frame('0', c);
    m_pending = c;
    m_port->write(f);
    emit traffic(true, f);
    m_timeout.start();
}

void SerialDegasser::poll() {
    if (!m_pending.isEmpty() || !m_port->isOpen()) return;
    send(m_queue.isEmpty() ? QByteArray("STT") : m_queue.takeFirst());
}

void SerialDegasser::onRead() {
    m_buf += m_port->readAll();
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
            m_st.note = "Monitoring only";
        }
        if (cmd == "GSN") m_st.serial = QString::fromLatin1(body);
        else if (cmd == "QRY") {
            QString boot, app;
            parseVersions(body, &boot, &app);
            m_st.firmware = app.isEmpty() ? "boot " + boot : app;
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
                s.soakLeft = r.soaking ? r.soakLeft + 1 : NAN;
                s.phase = r.heater == 'D' ? (r.soaking ? StationPhase::Soak : StationPhase::Ramp)
                        : r.heater == 'C' ? StationPhase::Cool : StationPhase::Free;
            }
        }
        emit changed();
        if (!m_queue.isEmpty()) QTimer::singleShot(50, this, &SerialDegasser::poll);
    }
}

}  // namespace sorb::smartprep
