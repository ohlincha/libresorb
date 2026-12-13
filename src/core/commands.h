#pragma once
// Control commands for the TriStar 3000 and the SmartPrep, built but NOT sent ("shadow mode").
//
// The drivers only watch the instruments (status and log). This file builds the messages the instruments would
// need to start, skip, suspend, resume or cancel an analysis and to start, skip or cancel a degas, so that they can be
// logged when the operator presses the button and compared byte for byte with what the instrument's own software
// sends (recordings of that software at work). Nothing here writes to a port.
//
// TriStar analysis start: message 0x0F carries a script (records u16 op | u16 length | data) for every port that
// starts, then message 0x10 starts it. All ports start together; none can be added while a run goes on. The record
// layouts are protocols/tristar-3000.md ("Analysis script"): the fields come from the analysis method, the rest are
// fixed values seen in every recorded start. Several records hold one value per port; the manufacturer's software
// leaves the slots of unused ports as they were in its memory, LibreSorb writes zeros, and the comparison ignores them.
#include "core/sample.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace sorb {
namespace cmd {

// ---------------------------------------------------------------- TriStar
enum : quint8 { kConditions = 0x0F, kStart = 0x10, kSkip = 0x1F, kSuspend = 0x20, kResume = 0x21, kCancel = 0x22 };

struct Record {
    quint16 op = 0;
    QByteArray data;
};
QVector<Record> parseScript(const QByteArray& msg);    // msg = 0x0F message (type byte first) or the bare script
QByteArray scriptBytes(const QVector<Record>& r);      // without the type byte
QString opName(quint16 op);

// One port of a start: port 1–3, the sample's method and mass (g)
struct PortRun {
    int port = 1;
    AnalysisMethod method;
    double mass = 0;
};
// "" when these ports can start together on the real instrument, else why not (the settings the ports share must be
// the same; "calculated" free space is not supported)
QString checkStart(const QVector<PortRun>& runs);
// the start: 0x0F with the script for the ports (sorted by port), then 0x10
QVector<Record> buildScript(const QVector<PortRun>& runs);
QByteArray conditionsMessage(const QVector<PortRun>& runs);   // 0F + script
QVector<Record> buildScript(const AnalysisMethod& m, double mass, int port);   // one port
QByteArray conditionsMessage(const AnalysisMethod& m, double mass, int port);
QByteArray startMessage();                                                       // 10
quint8 portMask(int port);                       // 1, 2, 4 for ports 1–3 (verified on the instrument, 2026-12-10)
QByteArray portMessage(quint8 type, int port);   // 1F/20/21/22 <port mask> 00
quint16 calcMask(const TablePoint& p, bool topAdsorption);

// One compared field of a script
struct FieldDiff {
    QString where;      // "Evacuate (1st) +49"
    QString name;       // "evacuation time (s)"
    QString ours, theirs;
    enum Kind { Same, Different, Ignored, Missing } kind = Same;
};
struct ScriptCompare {
    bool sameSequence = false;
    QString oursSeq, theirsSeq;    // "0A 08 0B …"
    QVector<FieldDiff> fields;     // named fields
    int fixedSame = 0, fixedDifferent = 0;   // the other bytes
    QStringList fixedDiffs;        // "Terminate +5: 00 ≠ 01"
    int differences() const;
};
ScriptCompare compareScripts(const QByteArray& ours, const QByteArray& theirs);
// the ports a recorded start is for (its port-state record): 1–3
QVector<int> scriptPorts(const QByteArray& msg);

// Messages the PC sent, decoded from a byte stream (frames, sequence numbers, compression, long messages)
struct Message {
    double t = 0;
    int channel = 0;
    QByteArray data;   // type byte first
};
QVector<Message> decodeTristar(const QVector<QPair<double, QByteArray>>& chunks);

// ---------------------------------------------------------------- SmartPrep
QByteArray degasCommand(int station, const DegasMethod& m);   // "DEG<station 0–5><n><t r s >…" (station 1–6)
QByteArray stationCommand(const char* name, int station);     // "SKP0", "CAN0"
bool parseDegas(const QByteArray& command, int* station, DegasMethod* m);
struct Command {
    double t = 0;
    QByteArray text;   // without the address and the ';' around it: "DEG0260 10 150 ", "STT"
};
QVector<Command> decodeSmartprep(const QVector<QPair<double, QByteArray>>& chunks);

QString hex(const QByteArray& b, int max = 64);

}  // namespace cmd
}  // namespace sorb