#pragma once
// TriStar 3000 over RS-232 (19200 8N1, no handshake lines). Protocol: protocols/tristar-3000.md.
//
// Link: frames 10 02 <body> 10 03, a 0x10 in the body sent as 10 32; body = CRC-16/XMODEM (little-endian) over the
// rest, then the 16-bit word W (bits 0–4 NR, 5–9 NS mod 31, 10–14 channel, 15 compressed), then the payload.
// RESET is W=03E0, its answer W=03FF. Payloads over 128 bytes are compressed with a predictor (RFC 1978 style).
// Messages over 1024 data bytes: first part = type, u32 total length, 1024 bytes; then raw 1024-byte parts.
//
// Monitoring sends the link reset, the version query (channel 0, type 04), the status poll (channel 1, type 00) and
// the read-backs: a point (1E), a log entry (12), the measured free space (15) and the measured P0 (1C, port, u16 0;
// answer 70: port, u16, f32 P0 mmHg, u16: recorded 2026-12-11 in a real LN2 run). With control on (the Control
// setting) it also sends what the manufacturer's software sends to run an analysis (recorded 2026-12-10): the
// calibration on connecting (0E, from the lab's calibration file), the conditions (0F, one message for all ports that
// start), start (10), skip (1F), suspend (20), resume (21), cancel (22) and the sign-off at the end (11).
// checkMessage() refuses everything else (single valves, the dewar on its own, servo).
//
// The analysis runs inside the instrument: the PC only polls, fetches the points and log entries as their counts in
// the status grow, and signs off (11) when the instrument reports the run finished. A broken link or a closed program
// does not stop it: LibreSorb reconnects, takes the run up again (adopt) and fetches the points it missed.
// Another program may have ended that run and started its own meanwhile. After every new link the last point held is
// read again: the same point, the same run; another, another run. With no point held the start decides: the status
// counts the seconds since the last start, and the run is the samples' own if that start is theirs. If not (another
// run, or the PC's clock was changed) it is uncertain: the points are kept and marked, and the sign-off waits for the
// operator (confirmRun).
#include "core/instruments.h"
#include "core/portkeeper.h"

#include <QByteArray>
#include <QMap>
#include <QTimer>
#include <functional>

class QSerialPort;

namespace sorb {
namespace tristar {

quint16 crc16(const QByteArray& data);
QByteArray frame(quint16 w, const QByteArray& payload = {});
QByteArray compress(const QByteArray& data);                     // one pass
QByteArray decompress(const QByteArray& data, int passes);       // passes of the decoder
inline quint16 word(int channel, int ns, int nr, bool compressed = false) {
    return quint16((compressed ? 0x8000 : 0) | (channel << 10) | (ns << 5) | nr);
}
bool checkMessage(int channel, quint8 type, QString* why, bool control = false);   // the allowlist
bool checkMessage(int channel, const QByteArray& msg, QString* why, bool control = false);   // the allowlist, whole
                                                                  // message (1C only as the recorded read: 1C k 00 00)
// a message as frame bodies: compressed when longer than 128 bytes, in parts when longer than 1024 data bytes,
// as the manufacturer's software sends the analysis conditions (word without NS/NR: the caller numbers them)
QVector<QPair<bool, QByteArray>> messageParts(const QByteArray& msg);   // (compressed, payload)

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

struct PortStatus {    // one port's block in the status (40 bytes from 126, 166, 206)
    int state = 0;       // 0 idle (or cancelled while others run), 3 running, 4 finished
    int phase = 0;       // low nibble: 0x0E isotherm, 0x0C terminating, 0x0F/1 suspended; bit 0x10 set once P0 is
                         // measured (0x12, 0x1E on the isotherm, 0x1C terminating: real run 2026-12-11).
                         // A port that finishes while others go on: state 0 with phase 0x1C (a cancelled one: 0)
    int step = 0;        // the instrument's step number (27 leak test, 18 end evacuation, …)
    int points = 0;      // points measured so far (u16 at 264, 268, 272)
    int adsorption = 0;  // of which adsorption points (u16 at 266, …)
};
struct Status {        // channel 1 type 64, 276 bytes
    unsigned valves = 0;
    float temperature = NAN, manifold = NAN, port[3] = {NAN, NAN, NAN}, servo = NAN;
    int logCount = 0, step = 0;   // step: port 1's step number (kept for older callers)
    bool ok = false;
    int run = 0;                  // byte 100: 0 idle, 1 running, 3 terminating, 4 finished (the PC signs off with 11)
    quint32 seconds = 0;          // since the last start (10), counted on after the end too (u32 at 108; one count for
                                  // all ports; within 2 s of the PC's clock over 10 recorded starts, 2026-12-10/11)
    PortStatus ports[3];
};
Status parseStatus(const QByteArray& msg);   // msg starts with the type byte 64
QByteArray makeStatus(const Status& s);      // for tests

struct PointReply {    // 72: a measured point
    int port = 0;      // 1–3
    int index = 0;     // 0-based
    float p = NAN;     // mmHg
    float dosed = NAN; // total gas dosed into the tube, cm³ STP
    quint32 minutes = 0;   // since the start
    bool ok = false;
};
PointReply parsePoint(const QByteArray& msg);
struct LogReply {      // 66: an entry of the instrument's log
    int index = 0, a = 0, code = 0;
    double seconds = 0;          // since the start (the instrument counts 0.01 s)
    float values[4] = {0, 0, 0, 0};
    bool ok = false;
};
LogReply parseLog(const QByteArray& msg);
struct P0Reply {       // 70: the measured P0 of a port
    int port = 0;      // 1–3
    float p0 = NAN;    // mmHg
    bool ok = false;
};
P0Reply parseP0(const QByteArray& msg);
QByteArray makeP0(int port, float p0);   // for tests
QString logText(const LogReply& l);   // "Free space measured: …" or "Instrument log entry 0x17 …"
// The calibration the analyser needs after every connect (0E): 67 bytes from the lab's calibration file
// (the manufacturer's .CAL / cal<serial>.dat: the block after "SUBSET1024"); empty with the reason if not found.
QByteArray calibrationFromFile(const QString& path, QString* error);

class SerialAnalyser : public Analyser {
    Q_OBJECT
public:
    explicit SerialAnalyser(const QString& portName, QObject* parent = nullptr);
    ~SerialAnalyser() override;
    bool simulated() const override { return false; }
    bool canControl() const override { return m_control; }
    bool startsTogether() const override { return true; }
    void setControl(bool on);   // off: each command is built, logged (shadow) and refused
    // the 67-byte calibration block sent after each connect (control on); empty: none, starts are refused
    void setCalibration(const QByteArray& block);
    // asked before the sign-off (11) that frees the instrument's copy of the points: false holds it (the points are
    // not all saved on the PC yet); asked again at every status
    void setSignOffGate(std::function<bool()> gate) { m_signOffGate = std::move(gate); }
    AnalyserState state() const override { return m_st; }
    bool start(int port, const Sample& sample, QString* error) override;
    bool startPorts(const QVector<QPair<int, Sample>>& runs, QString* error) override;
    bool skip(int port, QString* error) override;
    bool stop(int port, QString* error) override;
    bool clear(int port, QString* error) override;
    bool finish(int port, QString* error) override;
    bool pause(int port, QString* error) override;
    bool resume(int port, QString* error) override;
    void adopt(int port, const Sample& sample) override;
    bool confirmRun(int port, bool own, QString* error) override;
    void close() override;
    bool open(QString* error);

signals:
    void traffic(bool out, const QByteArray& bytes);
    void shadow(const QString& what, const QByteArray& message);   // built, not sent

private:
    void sendRaw(quint16 w, const QByteArray& payload = {});
    bool sendMessage(int channel, const QByteArray& msg);
    void reset();
    void onRead();
    void onFrame(const Frame& f);
    void onMessage(int channel, const QByteArray& msg);
    void onStatus(const Status& s);
    void onPoint(const PointReply& r);
    void nextQuery();
    void tick();
    PortKeeper* m_keep = nullptr;
    QSerialPort* m_port = nullptr;   // m_keep's
    Deframer m_deframer;
    int m_badFrames = 0;             // CRC failures in a row
    qint64 m_haltedAt = 0;
    void lostLink(const QString& note);
    QTimer m_timer;
    int m_ns = 0, m_nr = 30;
    enum class Stage { Reset, Info, Calibration, Poll, Halted } m_stage = Stage::Reset;
    int m_tries = 0;
    qint64 m_lastSent = 0, m_lastHeard = 0;
    struct Partial { quint8 type; QByteArray data; quint32 total; };
    QMap<int, Partial> m_partial;
    AnalyserState m_st;
    bool m_control = false;
    QByteArray m_calibration;
    bool m_calibrated = false;       // 0E sent and answered since the link was (re)established
    bool controlReady(QString* error) const;
    bool runningOn(int port, QString* error) const;
    // a run LibreSorb started or took up again: what it needs to fetch and compute the points
    struct Run {
        bool active = false, seen = false, cancelled = false;
        bool adopted = false;        // taken up again after a reconnection (not started in this connection)
        enum { Own, Compare, Pending, Uncertain } whose = Own;   // Compare: the last point held is being read again;
                                                                 // Pending: another port's comparison comes first
        enum Evidence { None, Same, Different } evidence = None;   // the point read again
        QString doubt;               // Uncertain: why, as shown
        bool wasUncertain = false;   // the points held were uncertain already: they prove nothing
        double lastP = NAN, lastDosed = NAN;   // the last point held
        double lastX = NAN;          // its P/P0
        bool lastDesorption = false;
        qint64 startedAt = 0;        // the start was sent (ms); an idle status within kStartGrace is not the end
        qint64 fsRetryAt = 0;        // a free space read back unusable: asked again from then
        QString sampleId, sampleName;
        QStringList steps;
        AnalysisMethod method;
        double mass = NAN;
        int fetched = 0;             // points received
        double warm = NAN, cold = NAN;
        bool p0Noted = false;
        double p0 = NAN;             // P0 read back from the instrument (1C), mmHg; NAN: not yet
        qint64 p0At = 0;             // when it was read (ms)
        qint64 p0AskedAt = 0;        // when it was last asked (ms): asked again after 30 s at the earliest
        int p0Tries = 0;             // asked without a usable answer since the last usable one
        bool p0BadNoted = false;     // an unusable answer is noted once
        double lastMinutes = 0;      // the instrument's time of the latest point (min)
    };
    static bool atLastTarget(const Run& r);
    void endRun(int i, const Status& s);
    Run m_run[kPorts];
    Status m_last;
    bool m_statusSeen = false;       // a status read since the link was (re)established
    int m_logFetched = -1;           // log entries read (-1: not known yet: the old ones are not read)
    QByteArray m_query;              // the read-back waiting for its answer (1E, 12, 15, 1C), empty: none
    qint64 m_queryAt = 0;
    bool m_verify = false;           // a new link or a run taken up again: is the instrument's run ours?
    qint64 m_ownStart = 0;           // when the run of m_ownRun started (ms)
    qint64 m_statusAt = 0;           // when m_last came (ms)
    bool startedThen(qint64 at) const;   // the instrument's last start was at that time
    void verifyRuns();
    void replaced(int i);           // port i's run, and those started with it, ended: the instrument runs another
    QString replacedText(int i) const;
    void decide();                  // once no comparison is left
    void claim(int i);               // port i's run is the instrument's: so are those started with it, and no others
    void doubt(int i);
    bool m_ownRun = false;           // the instrument's run is one LibreSorb started or took up (11 is ours to send)
    qint64 m_signOffAt = 0;          // 11 sent (ms); sent again if the instrument still shows the end later
    std::function<bool()> m_signOffGate;
    void sendCalibration();
    void finishRun(int port, bool complete, const QString& text);
};

}  // namespace tristar
}  // namespace sorb