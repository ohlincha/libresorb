#pragma once
// SmartPrep degasser over RS-232 (19200 8N1, ASCII). PC: ";<a><CMD><args>;", SmartPrep: "<a><answer>;", a = unit
// address digit ('0' for the first unit). Stations are 0–5 on the wire. Protocol: protocols/smartprep.md.
//
// This version only watches the degasser: STT (status of six stations), QRY (versions) and GSN (serial number).
// checkCommand() refuses everything else, so nothing that heats, opens gas or changes a programme can be sent.
#include "core/instruments.h"
#include "core/portkeeper.h"

#include <QByteArray>
#include <QTimer>

class QSerialPort;

namespace sorb::smartprep {

QByteArray frame(char address, const QByteArray& command);   // ";0STT;"
bool checkCommand(const QByteArray& command, QString* why);    // the allowlist (read-only commands)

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
    bool canControl() const override { return false; }
    DegasserState state() const override { return m_st; }
    // monitoring only: each builds its command, logs it (shadow) and refuses (core/commands.h)
    bool start(int station, const Sample& sample, QString* error) override;
    bool skip(int station, QString* error) override;
    bool stop(int station, QString* error) override;
    bool clear(int, QString* error) override { return refuse(error); }
    void close() override;
    bool open(QString* error);

signals:
    void traffic(bool out, const QByteArray& bytes);
    void shadow(const QString& what, const QByteArray& message);   // built, not sent

private:
    bool refuse(QString* error);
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
