#pragma once
// A serial port that stays connected: it reopens by itself after the cable or USB adapter is pulled, the adapter
// re-enumerates under another name (found again by its USB serial number or vendor/product id), or the port is
// busy at start. The drivers restart their link protocol on opened() and mark the instrument lost on lost().
#include <QSerialPort>
#include <QTimer>

namespace sorb {

class PortKeeper : public QObject {
    Q_OBJECT
public:
    PortKeeper(const QString& name, qint32 baud, QObject* parent = nullptr);
    QSerialPort* port() const { return m_port; }
    QString name() const { return m_name; }
    // Opens now if it can; otherwise keeps trying in the background (every 2 s, slowing to every 10 s).
    // Returns false with the reason when the first attempt fails.
    bool open(QString* error = nullptr);
    void close();                    // stops retrying
    void reopen(const QString& why); // close and open again (e.g. an adapter that stopped passing data)
    bool isOpen() const { return m_port->isOpen(); }

signals:
    void opened();
    void lost(const QString& why);

private:
    bool tryOpen(QString* error);
    void onError(QSerialPort::SerialPortError e);
    void lose(const QString& why);
    QString findAgain() const;       // the port's current name, if the adapter came back under another
    QSerialPort* m_port;
    QString m_name, m_usbSerial;
    quint16 m_vid = 0, m_pid = 0;
    bool m_vidUnique = false;       // the only adapter of its vendor/product when opened
    qint32 m_baud;
    QTimer m_retry;
    int m_delay = 2000;
    bool m_wanted = false;
};

}  // namespace sorb
