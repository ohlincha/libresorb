#pragma once
// Control commands for the TriStar 3000 and the SmartPrep, built but NOT sent ("shadow mode").
//
// The drivers only watch the instruments (status and log). This file builds the messages the instruments would
// need to start, skip, suspend, resume or cancel an analysis and to start, skip or cancel a degas, so that they can be
// logged when the operator presses the button and compared byte for byte with what the instrument's own software
// sends (recordings of that software at work). Nothing here writes to a port.
//
// TriStar analysis start: message 0x0F carries a script (records u16 op | u16 length | data), then message 0x10
// starts it. The record layouts are protocols/tristar-3000.md ("Analysis script"): verified fields come from the
// analysis method, the rest are fixed values seen in every recorded start. Some bytes vary between recorded starts
// with no setting behind them (left-over memory in the other program); the comparison ignores them.
#include "core/sample.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace sorb::cmd {

// ---------------------------------------------------------------- TriStar
enum : quint8 { kConditions = 0x0F, kStart = 0x10, kSkip = 0x1F, kSuspend = 0x20, kResume = 0x21, kCancel = 0x22 };

// The instrument PC's program and the copy in the virtual machine order two records differently
enum Layout { kLayoutPc = 0, kLayoutVm = 1 };
QString layoutName(Layout l);

struct Record {
    quint16 op = 0;
    QByteArray data;
};
QVector<Record> parseScript(const QByteArray& msg);    // msg = 0x0F message (type byte first) or the bare script
QByteArray scriptBytes(const QVector<Record>& r);      // without the type byte
QString opName(quint16 op);

// the start: 0x0F with the script for one port (1–3); mass in g
QVector<Record> buildScript(const AnalysisMethod& m, double mass, int port, Layout layout = kLayoutPc);
QByteArray conditionsMessage(const AnalysisMethod& m, double mass, int port, Layout layout = kLayoutPc);   // 0F + script
QByteArray startMessage();                                                       // 10
QByteArray portMessage(quint8 type, int port);   // 1F/20/21/22 <port> 00 (port 1 seen on the wire; 2 and 3 assumed)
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
    Layout layout = kLayoutPc;
    int differences() const;
};
ScriptCompare compareScripts(const QByteArray& ours, const QByteArray& theirs, Layout layout = kLayoutPc);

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

}  // namespace sorb::cmd
