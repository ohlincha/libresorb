#include "core/portkeeper.h"
#include "qtcompat.h"

#include <QSerialPortInfo>

namespace sorb {

PortKeeper::PortKeeper(const QString& name, qint32 baud, QObject* parent)
    : QObject(parent), m_port(new QSerialPort(this)), m_name(name), m_baud(baud) {
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, [this] {
        if (!m_wanted || m_port->isOpen()) return;
        if (tryOpen(nullptr)) {
            m_delay = 2000;
            emit opened();
        } else {
            m_delay = std::min(m_delay * 2, 10000);
            m_retry.start(m_delay);
        }
    });
    connect(m_port, LS_SERIAL_ERROR, this, &PortKeeper::onError);
}

bool PortKeeper::open(QString* error) {
    m_wanted = true;
    m_delay = 2000;
    QString e;
    if (tryOpen(&e)) {
        emit opened();
        return true;
    }
    if (error) *error = e;
    m_retry.start(m_delay);
    return false;
}

void PortKeeper::close() {
    m_wanted = false;
    m_retry.stop();
    if (m_port->isOpen()) m_port->close();
}

void PortKeeper::reopen(const QString& why) {
    if (!m_wanted) return;
    lose(why);
}

bool PortKeeper::tryOpen(QString* error) {
    const QString now = findAgain();
    const QString name = now.isEmpty() ? m_name : now;
    m_port->setPortName(name);
    m_port->setBaudRate(m_baud);
    m_port->setDataBits(QSerialPort::Data8);
    m_port->setParity(QSerialPort::NoParity);
    m_port->setStopBits(QSerialPort::OneStop);
    m_port->setFlowControl(QSerialPort::NoFlowControl);
    if (!m_port->open(QIODevice::ReadWrite)) {
        if (error) *error = name + ": " + m_port->errorString();
        m_port->clearError();
        return false;
    }
    m_name = name;                                // only once it opened
    m_port->setDataTerminalReady(false);
    m_port->setRequestToSend(false);
    m_port->clear();   // stale bytes from before
    // remember the adapter, to find it again after it re-enumerates
    const QList<QSerialPortInfo> all = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo& i : all)
        if (i.portName() == m_port->portName() || i.systemLocation() == m_name) {
            m_usbSerial = i.serialNumber();
            m_vid = i.hasVendorIdentifier() ? i.vendorIdentifier() : 0;
            m_pid = i.hasProductIdentifier() ? i.productIdentifier() : 0;
        }
    // Found again by vendor/product only if it is the only adapter of its kind: with two alike (TriStar and
    // SmartPrep on the same model of adapter) the other instrument's port could be taken.
    int same = 0;
    for (const QSerialPortInfo& i : all)
        if (m_vid && i.hasVendorIdentifier() && i.vendorIdentifier() == m_vid && i.productIdentifier() == m_pid) ++same;
    m_vidUnique = same == 1;
    return true;
}

QString PortKeeper::findAgain() const {
    const QList<QSerialPortInfo> all = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo& i : all)
        if (i.portName() == m_name || i.systemLocation() == m_name) return {};   // still there under its name
    if (!m_usbSerial.isEmpty())
        for (const QSerialPortInfo& i : all)
            if (i.serialNumber() == m_usbSerial) return i.systemLocation();
    if (m_vid && m_vidUnique) {   // the only adapter of that kind (also when it was opened)
        QString hit;
        int n = 0;
        for (const QSerialPortInfo& i : all)
            if (i.hasVendorIdentifier() && i.vendorIdentifier() == m_vid && i.productIdentifier() == m_pid) hit = i.systemLocation(), ++n;
        if (n == 1) return hit;
    }
    return {};
}

void PortKeeper::onError(QSerialPort::SerialPortError e) {
    switch (e) {
    case QSerialPort::ResourceError:
    case QSerialPort::DeviceNotFoundError:
    case QSerialPort::ReadError:
    case QSerialPort::WriteError:
    case QSerialPort::PermissionError:
        if (m_port->isOpen()) lose(m_port->errorString());
        break;
    default:
        break;
    }
}

void PortKeeper::lose(const QString& why) {
    if (m_port->isOpen()) m_port->close();
    m_port->clearError();
    emit lost(why);
    if (m_wanted) {
        m_delay = 2000;
        m_retry.start(m_delay);
    }
}

}  // namespace sorb
