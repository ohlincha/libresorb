#pragma once
// The traffic log on disk: logs/traffic/<date>.jsonl, one JSON object per line with t, device, dir (out, in, shadow) and
// hex (the bytes as on the wire). Whole frames, not the few bytes a read happened to bring.
//
// Kept: every command, every answer other than the status, every link reset, everything that is no proper frame (noise,
// a wrong checksum, text without an end), and every status in which something but a reading changed (run, steps, phases,
// points, valves, log count; for the SmartPrep: set point, gas, heater, stage, flag). Left out: the status requests, the
// link's acknowledgements, and statuses with nothing new, but for one every 10 s during a run and one a minute otherwise
// (the readings: pressures, temperatures). "left_out" on the next line kept says how many frames of that device were left
// out before it.
//
// A new file each day and after 50 MB; the oldest files go when all together exceed 300 MB.
#include <QByteArray>
#include <QDate>
#include <QFile>
#include <QHash>
#include <QString>
#include <QVector>
#include <memory>

namespace sorb {

class TrafficLog {
public:
    explicit TrafficLog(const QString& dir) : m_dir(dir) {}
    ~TrafficLog() { close(); }
    void add(const QString& device, bool out, const QByteArray& bytes, qint64 now);   // now: ms since 1970
    void shadow(const QString& device, const QString& what, const QByteArray& message, qint64 now);
    void close();   // bytes not yet a frame are written too
    void setLimits(qint64 file, qint64 total) { m_fileLimit = file, m_totalLimit = total; }   // bytes; for tests

private:
    struct Line {   // one direction of one device
        QByteArray buf;
        int more = 0;          // bytes of a long TriStar message still to come
    };
    struct Device {
        Line line[2];          // in, out
        QByteArray statusKey;  // what the last status kept said
        qint64 statusAt = 0;   // when it was kept
        bool statusAsked = false;
        int leftOut = 0;
    };
    void frames(const QString& device, bool out, qint64 now);
    bool wantedTriStar(Device& d, bool out, const QByteArray& frame, qint64 now);
    bool wantedSmartPrep(Device& d, bool out, const QByteArray& text, qint64 now);
    bool newStatus(Device& d, const QByteArray& key, bool running, qint64 now);
    void write(const QString& device, const QString& dir, const QByteArray& bytes, qint64 now, const QString& what = QString());
    bool open(qint64 now);
    void prune();

    QString m_dir;
    std::unique_ptr<QFile> m_file;
    QDate m_day;
    qint64 m_lastNow = 0;   // of the last bytes
    qint64 m_fileLimit = 50 * 1024 * 1024, m_totalLimit = 300 * 1024 * 1024;
    QHash<QString, Device> m_devices;
};

}  // namespace sorb
