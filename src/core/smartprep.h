#pragma once
// SmartPrep degasser over RS-232 (19200 8N1, ASCII). PC: ";<a><CMD><args>;", SmartPrep: "<a><answer>;", a = unit
// address digit ('0' for the first unit). Stations are 0–5 on the wire. Protocol: protocols/smartprep.md.
//
// Monitoring sends only STT (status of six stations), QRY (versions) and GSN (serial number). With control on
// (Administration ▸ Settings, since 0.8.2) it also sends DEG (start a programme), SKP (next stage) and CAN (cancel).
// checkCommand() refuses everything else (TMP, VAL: single temperatures and gas valves).
#include "core/instruments.h"
#include "core/portkeeper.h"

#include <QByteArray>
#include <QTimer>

class QSerialPort;

namespace sorb::smartprep {

QByteArray frame(char address, const QByteArray& command);   // ";0STT;"
bool checkCommand(const QByteArray& command, QString* why, bool control = false);   // the allowlist

struct Record {
    int temp = 0, setpoint = 0;
    bool valveOpen = false;
    char heater = 'I';          // I idle, D degassing (ramp or soak), C cooling
    int stage = 0;              // 0-based stage index (D<stage>R / D<stage>S<k>)
    bool soaking = false;
    int soakLeft = 0;           // minutes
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
    DegasserState state() const override { return m_st; }
    bool start(int station, const Sample& sample, QString* error) override;
    bool skip(int station, QString* error) override;
    bool stop(int station, QString* error) override;
    bool clear(int station, QString* error) override;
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
    };
    bool stationReady(int station, QString* error) const;   // a station, connected, a programme on it
    void queueCancels();                                     // (again) every cancel not acknowledged
    Prog m_prog[kStations];
    void send(const QByteArray& command);
    void onRead();
    void poll();
    sorb::PortKeeper* m_keep = nullptr;
    QSerialPort* m_port = nullptr;   // m_keep's
    QTimer m_poll, m_timeout;
    QByteArray m_buf, m_pending;
    QVector<QByteArray> m_queue;
    DegasserState m_st;
    int m_misses = 0;
};

}  // namespace sorb::smartprep
