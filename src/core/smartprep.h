#pragma once
// SmartPrep degasser over RS-232 (19200 8N1, ASCII). PC: ";<a><CMD><args>;", SmartPrep: "<a><answer>;", a = unit
// address digit ('0' for the first unit). Stations are 0–5 on the wire. Protocol: protocols/smartprep.md.
//
// Monitoring sends only STT (status of six stations), QRY (versions), GSN (serial number) and EXE (starts the
// degasser's own program after it was switched on, as the manufacturer's software does when QRY shows no "App=").
// With control on (the Control setting) it also sends DEG (start a programme) followed by CLR, SKP (next
// stage), CAN (cancel), CLR (clears a station's start or end flag, as that software does), TMP (a station's
// temperature: heats) and VAL (a station's gas flow; also while it cools). checkCommand() refuses everything else. All verified on the
// degasser on 2026-12-10.
#include "core/instruments.h"
#include "core/portkeeper.h"

#include <QByteArray>
#include <QTimer>

class QSerialPort;

namespace sorb {
namespace smartprep {

QByteArray frame(char address, const QByteArray& command);   // ";0STT;"
bool checkCommand(const QByteArray& command, QString* why, bool control = false);   // the allowlist

struct Record {
    int temp = 0, setpoint = 0;
    bool valveOpen = false;
    char heater = 'I';          // I idle, D degassing (ramp or soak), C cooling
    int stage = 0;              // 0-based stage index (D<stage>R / D<stage>S<k>)
    bool soaking = false;
    int soakLeft = 0;           // minutes
    // the flag after M: 0 none, S started, K skipped or cancelled, F finished (F<number>, for one poll). S and F are
    // cleared by CLR. K stays, also through a later degas, and then hides S and F
    char mode = '0';
    bool ok = false;
};
// "26 20CIM0" -> one record; an STT answer (after the address) holds six, each followed by ':'
Record parseRecord(const QByteArray& text);
QVector<Record> parseStatus(const QByteArray& answer);
void parseVersions(const QByteArray& answer, QString* boot, QString* app);   // "Boot=…:App=…"

class SerialDegasser : public Degasser {
    Q_OBJECT
public:
    explicit SerialDegasser(const QString& portName, QObject* parent = nullptr);
    ~SerialDegasser() override;
    bool simulated() const override { return false; }
    bool canControl() const override { return m_control; }
    void setControl(bool on);   // off: each command is built, logged (shadow) and refused
    DegasserState state() const override {
        DegasserState s = m_st;
        for (int i = 0; i < kStations; ++i) s.stations[i].pending = m_prog[i].active && !s.stations[i].heating();
        return s;
    }
    bool start(int station, const Sample& sample, QString* error) override;
    bool skip(int station, QString* error) override;
    bool stop(int station, QString* error) override;
    bool clear(int station, QString* error) override;
    bool setGas(int station, bool open, QString* error) override;
    bool setTemperature(int station, int celsius, QString* error) override;
    void adopt(int station, const Sample& sample) override;
    void close() override;
    bool open(QString* error);

signals:
    void traffic(bool out, const QByteArray& bytes);
    void shadow(const QString& what, const QByteArray& message);   // built, not sent

private:
    bool refuse(QString* error);
    bool m_control = false;
    struct Prog {
        bool active = false, seenHeating = false;
        bool cancel = false;                         // CAN sent or queued, not acknowledged yet (resent if lost)
        StationPhase ended = StationPhase::Free;     // Done/Stopped: shown once the block is cool, until cleared
        QString sampleId, sampleName;
        qint64 start = 0;
        int lastMinute = -1;
        bool adopted = false;
        QVector<DegasStage> stages;
        double plannedMin = 0;                       // the shortest time its heating takes
        // the last status seen while it heated: when, and the shortest time the heating still took from there
        qint64 heatedAt = 0;
        double leftMin = 0;
        int stage = 0;                               // 0-based
        bool oldK = false;                           // the K flag there is not a new cancel
        bool lastSkipped = false;                    // our SKP ended the last stage
        bool canSent = false;                        // the CAN has gone out
        bool acked = false;                          // DEG answered
        bool started = false;                        // taken up again: it had been seen heating
        bool oldF = false;                           // an F flag stood there before this start
        QByteArray command;                          // the DEG of this start
        qint64 sentAt = 0;                           // DEG written to the line (0: not yet, or dropped with the link)
    };
    bool stationReady(int station, QString* error) const;   // a station, connected, a programme on it
    static bool heatingComplete(const Prog& g, const Record& r, qint64 now);
    static void skippedTo(Prog& g, int stage, double temp, qint64 at);   // the heating left without the skipped rest
    void queueCancels();                                     // (again) every cancel not acknowledged
    Prog m_prog[kStations];
    void send(const QByteArray& command);
    void onRead();
    void poll();
    bool stillAllowed(const QByteArray& command);   // a queued command, against the latest status
    sorb::PortKeeper* m_keep = nullptr;
    QSerialPort* m_port = nullptr;   // m_keep's
    QTimer m_poll, m_timeout;
    QByteArray m_buf, m_pending;
    QVector<QByteArray> m_queue;
    DegasserState m_st;
    int m_misses = 0;
    qint64 m_exeAt = 0;                              // EXE sent (the degasser's program takes ~4 s to start)
};

}  // namespace smartprep
}  // namespace sorb