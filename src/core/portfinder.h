#pragma once
// Finds the TriStar 3000 and the SmartPrep on the computer's serial ports by themselves: on each free port, the
// message each driver sends first anyway (the TriStar's link reset, the SmartPrep's serial-number request); a port
// is the instrument's only if the answer is that instrument's (the TriStar: a checked reset acknowledgement).
#include <QString>
#include <QStringList>

namespace sorb {

struct FoundPorts {
    QString tristar, smartprep;
    QStringList checked;   // the ports tried
};

// candidates: the ports to try (empty: every serial port on the computer); timeoutMs per question
FoundPorts findInstrumentPorts(const QStringList& candidates = {}, int timeoutMs = 1200);

// the TriStar's calibration file without asking: the manufacturer's software's current copy (hardware\cal*.dat)
// first, then .CAL files; in folders, else LibreSorb's data folder and C:\win3000\hardware. Newest that reads wins.
QString findCalibrationFile(const QString& dataRoot, const QStringList& folders = {});

}  // namespace sorb
