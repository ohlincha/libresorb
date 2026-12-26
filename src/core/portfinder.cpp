#include "core/portfinder.h"

#include "core/smartprep.h"
#include "core/tristar.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QSerialPort>
#include <QSerialPortInfo>

namespace sorb {

namespace {

bool openPort(QSerialPort& p, const QString& name) {
    p.setPortName(name);
    p.setBaudRate(19200);
    p.setDataBits(QSerialPort::Data8);
    p.setParity(QSerialPort::NoParity);
    p.setStopBits(QSerialPort::OneStop);
    p.setFlowControl(QSerialPort::NoFlowControl);
    if (!p.open(QIODevice::ReadWrite)) return false;
    p.setDataTerminalReady(false);
    p.setRequestToSend(false);
    p.clear();
    return true;
}

// reads until accept() says yes or the time is up
template <typename F>
bool answer(QSerialPort& p, int timeoutMs, F accept) {
    QByteArray got;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        if (p.waitForReadyRead(50)) {
            got += p.readAll();
            if (accept(got)) return true;
            if (got.size() > 4096) return false;
        }
    }
    return false;
}

bool isTriStar(QSerialPort& p, int timeoutMs) {
    p.write(tristar::frame(0x03E0));   // link reset: the driver's first word
    p.waitForBytesWritten(500);
    return answer(p, timeoutMs, [](const QByteArray& b) {
        tristar::Deframer d;
        for (const QByteArray& body : d.feed(b)) {
            const tristar::Frame f = tristar::parseBody(body);
            if (f.crcOk && ((f.ns == 31 && f.nr == 31) || (f.ns == 31 && f.nr == 0))) return true;
        }
        return false;
    });
}

bool isSmartPrep(QSerialPort& p, int timeoutMs) {
    p.write(smartprep::frame('0', "GSN"));   // serial number: the driver's first question
    p.waitForBytesWritten(500);
    return answer(p, timeoutMs, [](const QByteArray& b) {
        // the answer: "0<serial>;" (printable, digits among them)
        for (const QByteArray& a : b.split(';')) {
            const QByteArray s = a.trimmed();
            if (s.size() < 2 || s[0] != '0') continue;
            bool printable = true, digit = false;
            for (char c : s.mid(1)) {
                printable = printable && c >= 0x20 && c < 0x7f;
                digit = digit || (c >= '0' && c <= '9');
            }
            if (printable && digit) return true;
        }
        return false;
    });
}

}  // namespace

QStringList serialPorts() {
    QStringList names;
    if (qEnvironmentVariableIsSet("LIBRESORB_PORTS")) {
        for (const QString& n : QString::fromLocal8Bit(qgetenv("LIBRESORB_PORTS")).split(';'))
            if (!n.isEmpty()) names << n;
        return names;
    }
    for (const QSerialPortInfo& i : QSerialPortInfo::availablePorts()) {
        // RS-232 only (built-in ports and USB-RS232 adapters): not USB CDC devices (ttyACM, usbmodem: boards,
        // modems) nor Bluetooth ports, which can hang on opening
        const QString n = i.portName();
        if (n.contains("Bluetooth", Qt::CaseInsensitive) || i.description().contains("Bluetooth", Qt::CaseInsensitive) ||
            n.startsWith("ttyACM") || n.contains("usbmodem"))
            continue;
        names << n;
    }
    return names;
}

QString portIdentity(const QString& name) {
    const QSerialPortInfo i(name);
    if (!i.hasVendorIdentifier() || !i.hasProductIdentifier()) return {};
    return QStringLiteral("%1:%2:%3").arg(i.vendorIdentifier(), 4, 16, QChar('0')).arg(i.productIdentifier(), 4, 16, QChar('0')).arg(i.serialNumber());
}

FoundPorts findInstrumentPorts(const QStringList& candidates, int timeoutMs) {
    FoundPorts r;
    const QStringList names = candidates.isEmpty() ? serialPorts() : candidates;
    for (const QString& n : names) {
        if (!r.tristar.isEmpty() && !r.smartprep.isEmpty()) {
            r.answers << n + ": not asked";
            continue;
        }
        QSerialPort p;
        if (!openPort(p, n)) {   // in use or gone
            r.answers << n + ": not asked, in use by another program or gone";
            continue;
        }
        r.checked << n;
        if (r.tristar.isEmpty() && isTriStar(p, timeoutMs)) r.tristar = n;
        else if (r.smartprep.isEmpty()) {
            p.clear();
            if (isSmartPrep(p, timeoutMs)) r.smartprep = n;
        }
        p.close();
        r.answers << n + (r.tristar == n ? ": TriStar 3000" : r.smartprep == n ? ": SmartPrep" : ": no answer from a TriStar 3000 or SmartPrep");
    }
    return r;
}

QString findCalibrationFile(const QString& dataRoot, const QStringList& folders) {
    QStringList where = folders;
    if (where.isEmpty()) where = QStringList{QStringLiteral("C:/win3000/hardware"), dataRoot, dataRoot + QStringLiteral("/calibration")};
    for (const QStringList& pattern : {QStringList{QStringLiteral("cal*.dat"), QStringLiteral("CAL*.DAT")},
                                       QStringList{QStringLiteral("*.cal"), QStringLiteral("*.CAL")}}) {
        QFileInfoList files;
        for (const QString& w : where)
            if (!w.isEmpty()) files += QDir(w).entryInfoList(pattern, QDir::Files, QDir::Time);
        std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) { return a.lastModified() > b.lastModified(); });
        for (const QFileInfo& f : files) {
            QString e;
            if (!tristar::calibrationFromFile(f.absoluteFilePath(), &e).isEmpty()) return f.absoluteFilePath();
        }
    }
    return {};
}

}  // namespace sorb
