#pragma once
// TriStar 3000 over RS-232 (19200 8N1, no handshake lines). Protocol: protocols/tristar-3000.md.
//
// Link: frames 10 02 <body> 10 03, a 0x10 in the body sent as 10 32; body = CRC-16/XMODEM (little-endian) over the
// rest, then the 16-bit word W (bits 0–4 NR, 5–9 NS mod 31, 10–14 channel, 15 compressed), then the payload.
// RESET is W=03E0, its answer W=03FF. Payloads over 128 bytes are compressed with a predictor (RFC 1978 style).
// Messages over 1024 data bytes: first part = type, u32 total length, 1024 bytes; then raw 1024-byte parts.
//
// This version only watches the instrument: link reset, the version query (channel 0, type 04) and the status poll
// (channel 1, type 00). checkMessage() refuses every other message, so nothing that moves a valve, the dewar or the
// servo, or starts an analysis, can be sent.
#include "core/instruments.h"
#include "core/portkeeper.h"

#include <QByteArray>
#include <QTimer>

class QSerialPort;

namespace sorb::tristar {

quint16 crc16(const QByteArray& data);
QByteArray frame(quint16 w, const QByteArray& payload = {});
QByteArray compress(const QByteArray& data);                     // one pass
QByteArray decompress(const QByteArray& data, int passes);       // passes of the decoder
inline quint16 word(int channel, int ns, int nr, bool compressed = false) {
    return quint16((compressed ? 0x8000 : 0) | (channel << 10) | (ns << 5) | nr);
}
bool checkMessage(int channel, quint8 type, QString* why);      // the allowlist (read-only messages)

// Splits a byte stream into frame bodies (unescaped, without 10 02 / 10 03)
class Deframer {
public:
    QVector<QByteArray> feed(const QByteArray& bytes);
private:
    QByteArray m_buf;
};

struct Frame {
    bool crcOk = false;
    quint16 w = 0;
    int nr = 0, ns = 0, channel = 0;
    bool compressed = false;
    QByteArray payload;   // decompressed
};
Frame parseBody(const QByteArray& body);

struct Info {          // channel 0 type 05
    int state = -1;    // 0 initialising, 1 ready, 2 failed
    int region = -1;   // 0 boot block, 1 application
    QString bios, application;
};
Info parseInfo(const QByteArray& msg);   // msg starts with the type byte 05

struct Status {        // channel 1 type 64, 276 bytes
    unsigned valves = 0;
    float temperature = NAN, manifold = NAN, port[3] = {NAN, NAN, NAN}, servo = NAN;
    int logCount = 0, step = 0;
    bool ok = false;
};
Status parseStatus(const QByteArray& msg);   // msg starts with the type byte 64
QByteArray makeStatus(const Status& s);      // for tests

class SerialAnalyser : public Analyser {
    Q_OBJECT
public:
    explicit SerialAnalyser(const QString& portName, QObject* parent = nullptr);
    ~SerialAnalyser() override;
    bool simulated() const override { return false; }
    bool canControl() const override { return false; }
    AnalyserState state() const override { return m_st; }
    // monitoring only: each builds its command, logs it (shadow) and refuses (core/commands.h)
    bool start(int port, const Sample& sample, QString* error) override;
    bool skip(int port, QString* error) override;
    bool stop(int port, QString* error) override;
    void close() override;
    bool open(QString* error);

signals:
    void traffic(bool out, const QByteArray& bytes);
    void shadow(const QString& what, const QByteArray& message);   // built, not sent

private:
    bool refuse(QString* error);
    void sendRaw(quint16 w, const QByteArray& payload = {});
    bool sendMessage(int channel, const QByteArray& msg);
    void reset();
    void onRead();
    void onFrame(const Frame& f);
    void onMessage(int channel, const QByteArray& msg);
    void tick();
    PortKeeper* m_keep = nullptr;
    QSerialPort* m_port = nullptr;   // m_keep's
    Deframer m_deframer;
    int m_badFrames = 0;             // CRC failures in a row
    qint64 m_haltedAt = 0;
    void lostLink(const QString& note);
    QTimer m_timer;
    int m_ns = 0, m_nr = 30;
    enum class Stage { Reset, Info, Poll, Halted } m_stage = Stage::Reset;
    int m_tries = 0;
    qint64 m_lastSent = 0, m_lastHeard = 0;
    struct Partial { quint8 type; QByteArray data; quint32 total; };
    QMap<int, Partial> m_partial;
    AnalyserState m_st;
};

}  // namespace sorb::tristar
