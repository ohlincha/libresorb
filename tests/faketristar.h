#pragma once
// A TriStar played on the other end of a virtual cable (test_reconnect, test_window).
#include "core/commands.h"
#include "core/tristar.h"

#include <QDateTime>
#include <QMap>
#include <QSerialPort>
#include <QTimer>
#include <QtEndian>
#include <cstring>

using namespace sorb;

// a TriStar link layer: answers link resets, the version request and status polls; can go silent, restart (ask for
// a reset itself) or send corrupted frames. It also plays a run the way the instrument did on 2026-12-10: takes the
// calibration (0E → 65) and the conditions (0F, long and compressed) and start (10), counts points and log entries
// in the status, answers the read-backs (1E → 72, 12 → 66, 15 → 69), cancels ports (22 <mask>) and waits for the
// sign-off (11) when finished (status byte 100 = 4).
class FakeTriStar : public QObject {
public:
    bool answer = true;
    int step = 0;                    // port 1's step number
    int run = 0;                     // status byte 100
    QDateTime started = QDateTime::currentDateTime();   // the last start (10): the status counts the seconds since
    int state[3] = {0, 0, 0};
    struct Pt { float p, q; quint32 min; };
    QVector<Pt> pts[3];
    struct Log { quint16 a, code; float v[4]; };
    QVector<Log> log;
    float warm[3] = {7.5f, 7.6f, 7.7f}, cold[3] = {23.0f, 23.5f, 24.0f};
    int adsorption[3] = {0, 0, 0};   // the status's count of adsorption points
    float p0[3] = {0, 0, 0};         // P0 measured in the P0 tube (> 0: status phase bit 0x10 set, 1C answered)
    bool p0Answer[3] = {true, true, true};   // false: 1C goes unanswered
    int phase[3] = {-1, -1, -1};     // >= 0: the status's phase byte as given (else from state and points)
    int startDelay = 0;              // ms from 10 until the status shows the run
    int dropSignOff = 0;             // sign-offs (11) lost on the line
    QByteArray calibration, conditions;
    QVector<QByteArray> received;    // every whole message from the PC on channel 1, but status polls
    QSerialPort port;
    tristar::Deframer deframer;
    int ns = 0, nr = 30;
    QMap<int, QPair<quint8, QByteArray>> partial;
    quint32 partialTotal = 0;
    explicit FakeTriStar(const QString& path) {
        port.setPortName(path);
        port.setBaudRate(19200);
        connect(&port, &QSerialPort::readyRead, this, [this] {
            for (const QByteArray& body : deframer.feed(port.readAll())) {
                const tristar::Frame f = tristar::parseBody(body);
                if (!f.crcOk || !answer) continue;
                if (f.ns == 31 && f.nr == 0) {   // reset request
                    ns = 0, nr = 30;
                    port.write(tristar::frame(0x03FF));
                    continue;
                }
                if (f.payload.isEmpty()) continue;
                nr = f.ns;
                QByteArray m = f.payload;
                if (partial.contains(f.channel)) {
                    auto& pp = partial[f.channel];
                    pp.second += m;
                    if (quint32(pp.second.size()) < partialTotal) continue;
                    m = QByteArray(1, char(pp.first)) + pp.second;
                    partial.remove(f.channel);
                } else if (m.size() == 1029 && qFromLittleEndian<quint32>(m.constData() + 1) > 1024) {
                    partialTotal = qFromLittleEndian<quint32>(m.constData() + 1);
                    partial[f.channel] = {quint8(m[0]), m.mid(5)};
                    continue;
                }
                handle(f.channel, m);
            }
        });
    }
    void handle(int channel, const QByteArray& m) {
        const quint8 t = quint8(m[0]);
        if (channel == 0 && t == 0x04) {
            QByteArray info(1 + 81, 0);
            info[0] = 0x05;
            info[1] = 1;   // ready
            info[2] = 1;   // application
            info.replace(1 + 49, 5, "V6.06");
            send(0, info);
            return;
        }
        if (channel != 1) return;
        if (t != 0x00) received << m;
        if (t == 0x00) {
            tristar::Status st;
            st.temperature = 27.5f, st.manifold = 0.01f;
            for (float& p : st.port) p = 0.01f;
            st.servo = 0;
            st.step = step;
            st.run = run;
            st.seconds = quint32(started.secsTo(QDateTime::currentDateTime()));
            st.logCount = int(log.size());
            for (int i = 0; i < 3; ++i) {
                st.ports[i].state = state[i];
                st.ports[i].phase = phase[i] >= 0 ? phase[i] : state[i] == 4 ? 0x0C   // ended by itself
                                                  : (state[i] == 3 && !pts[i].isEmpty() ? 0x0E : 0) | (state[i] == 3 && p0[i] > 0 ? 0x10 : 0);
                st.ports[i].points = int(pts[i].size());
                st.ports[i].adsorption = adsorption[i];
            }
            send(1, tristar::makeStatus(st));
        } else if (t == 0x0E) {
            calibration = m.mid(1);
            send(1, QByteArray(1, 0x65));
        } else if (t == 0x0F) {
            conditions = m;
        } else if (t == 0x10) {
            auto go = [this] {
                run = 1;
                started = QDateTime::currentDateTime();
                for (int p : cmd::scriptPorts(conditions)) state[p - 1] = 3;
            };
            if (startDelay) QTimer::singleShot(startDelay, this, go);
            else go();
        } else if (t == 0x1E && m.size() == 4) {
            const int i = quint8(m[1]), n = qFromLittleEndian<quint16>(m.constData() + 2);
            if (i > 2 || n >= pts[i].size()) return;
            QByteArray r(16, 0);
            r[0] = 0x72;
            r[1] = char(i);
            qToLittleEndian(quint16(n), r.data() + 2);
            std::memcpy(r.data() + 4, &pts[i][n].p, 4);
            std::memcpy(r.data() + 8, &pts[i][n].q, 4);
            qToLittleEndian(quint32(pts[i][n].min | 47u << 16), r.data() + 12);   // the time and two other bytes, as recorded
            send(1, r);
        } else if (t == 0x12 && m.size() == 3) {
            const int n = qFromLittleEndian<quint16>(m.constData() + 1);
            if (n >= log.size()) return;
            QByteArray r(27, 0);
            r[0] = 0x66;
            qToLittleEndian(quint16(n), r.data() + 1);
            qToLittleEndian(log[n].a, r.data() + 3);
            qToLittleEndian(log[n].code, r.data() + 5);
            std::memcpy(r.data() + 11, log[n].v, 16);
            send(1, r);
        } else if (t == 0x1C && m.size() == 4) {   // as recorded 2026-12-11: 1C <port> 00 00 -> 70 <port> 00 00 f32 u16
            const int i = quint8(m[1]);
            if (i > 2 || p0[i] <= 0 || !p0Answer[i] || m[2] || m[3]) return;
            send(1, tristar::makeP0(i + 1, p0[i]));
        } else if (t == 0x15 && m.size() == 2) {
            const int i = quint8(m[1]);
            QByteArray r(14, 0);
            r[0] = 0x69;
            r[1] = char(i);
            std::memcpy(r.data() + 2, &warm[i], 4);
            std::memcpy(r.data() + 8, &cold[i], 4);
            send(1, r);
        } else if (t == 0x22 && m.size() == 3) {
            const int mask = quint8(m[1]);
            for (int i = 0; i < 3; ++i)
                if (mask & (1 << i)) state[i] = 0;
            log << Log{7, 0x11, {0, 0, 0, 0}};
            if (!state[0] && !state[1] && !state[2]) finishAll();
        } else if (t == 0x11) {
            if (dropSignOff > 0) {
                --dropSignOff;
                return;
            }
            run = 0;
            for (int i = 0; i < 3; ++i) state[i] = 0, phase[i] = -1, pts[i].clear();
        }
    }
    void finishAll() {
        run = 4;
        for (int i = 0; i < 3; ++i)
            if (state[i] == 3) {   // ended by itself: phase C, terminating
                state[i] = 4;
                if (phase[i] < 0) phase[i] = 0x0C;
            }
    }
    void send(int channel, const QByteArray& msg) {
        const auto parts = tristar::messageParts(msg);
        for (const auto& p : parts) {
            port.write(tristar::frame(tristar::word(channel, ns, nr, p.first), p.second));
            ns = (ns + 1) % 31;
        }
    }
    void restart() {   // power-cycled: asks the PC for a link reset
        ns = 0, nr = 30;
        port.write(tristar::frame(0x03E0));
    }
    void noise() {
        for (int i = 0; i < 6; ++i) {
            QByteArray f = tristar::frame(tristar::word(1, ns, nr), QByteArray(10, 'x'));
            f[3] = char(f[3] ^ 0x5a);   // CRC no longer matches
            port.write(f);
        }
    }
    bool open() { return port.open(QIODevice::ReadWrite); }
};
