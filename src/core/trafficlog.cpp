#include "core/trafficlog.h"

#include "core/smartprep.h"
#include "core/tristar.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <QtEndian>

namespace sorb {

namespace {
constexpr int kNoFrame = 8192;   // bytes without the end of a frame: written as they are
}

void TrafficLog::add(const QString& device, bool out, const QByteArray& bytes, qint64 now) {
    m_lastNow = now;
    m_devices[device].line[out].buf += bytes;
    frames(device, out, now);
}

void TrafficLog::frames(const QString& device, bool out, qint64 now) {
    Device& d = m_devices[device];
    QByteArray& buf = d.line[out].buf;
    const QString dir = out ? QStringLiteral("out") : QStringLiteral("in");
    const bool tristar = device == QLatin1String("tristar");
    const auto keep = [&](const QByteArray& b) { write(device, dir, b, now); };
    while (!buf.isEmpty()) {
        int end = -1;   // the length of the first frame
        if (tristar) {
            const int start = int(buf.indexOf("\x10\x02"));
            if (start != 0) {   // bytes outside a frame (the first half of a start may still come)
                const int n = start > 0 ? start : int(buf.size()) - (buf.endsWith('\x10') ? 1 : 0);
                if (n == 0) return;
                keep(buf.left(n));
                buf.remove(0, n);
                continue;
            }
            for (int j = 2; j + 1 < buf.size(); ++j) {
                if (buf[j] != '\x10') continue;
                if (buf[j + 1] == '\x03') {
                    end = j + 2;
                    break;
                }
                ++j;
            }
        } else {
            const int j = int(buf.indexOf(';', out && buf.startsWith(';') ? 1 : 0));   // ";0STT;" out, "0…;" in
            end = j < 0 ? -1 : j + 1;
        }
        if (end < 0) {
            if (buf.size() <= kNoFrame) return;
            keep(buf);
            buf.clear();
            return;
        }
        const QByteArray f = buf.left(end);
        buf.remove(0, end);
        if (tristar ? wantedTriStar(d, out, f, now) : wantedSmartPrep(d, out, f, now)) keep(f);
        else ++d.leftOut;
    }
}

bool TrafficLog::newStatus(Device& d, const QByteArray& key, bool running, qint64 now) {
    // (a clock set back does not stop the log)
    if (key == d.statusKey && now >= d.statusAt && now - d.statusAt < (running ? 10000 : 60000)) return false;
    d.statusKey = key;
    d.statusAt = now;
    return true;
}

bool TrafficLog::wantedTriStar(Device& d, bool out, const QByteArray& frame, qint64 now) {
    QByteArray body = frame.mid(2, frame.size() - 4);
    body.replace(QByteArray("\x10\x32", 2), QByteArray("\x10", 1));
    const tristar::Frame f = tristar::parseBody(body);
    if (!f.crcOk) return true;   // damaged
    if (f.ns == 31) {            // a link reset: a long message under way ends with it
        d.line[0].more = d.line[1].more = 0;
        return true;
    }
    if (f.payload.isEmpty()) return false;     // an acknowledgement
    int& more = d.line[out].more;
    if (more > 0) {   // a part of a long message
        more -= int(f.payload.size());
        return true;
    }
    if (f.payload.size() == 1029) {
        const quint32 total = qFromLittleEndian<quint32>(f.payload.constData() + 1);
        if (total > 1024 && total < 1000000) {
            more = int(total) - 1024;
            return true;
        }
    }
    if (f.channel != 1) return true;
    if (out) return !(f.payload.size() == 1 && f.payload[0] == '\0');   // the status request
    if (quint8(f.payload[0]) != 0x64) return true;
    const tristar::Status s = tristar::parseStatus(f.payload);
    if (!s.ok) return true;
    QByteArray key = QByteArray::number(s.run) + ' ' + QByteArray::number(s.valves) + ' ' + QByteArray::number(s.logCount);
    for (const tristar::PortStatus& p : s.ports)
        for (int v : {p.state, p.phase, p.step, p.points, p.adsorption}) key += ' ' + QByteArray::number(v);
    return newStatus(d, key, s.run != 0, now);
}

bool TrafficLog::wantedSmartPrep(Device& d, bool out, const QByteArray& text, qint64 now) {
    if (out) {
        d.statusAsked = text.contains("STT");
        return !d.statusAsked;
    }
    if (!d.statusAsked) return true;
    d.statusAsked = false;
    QByteArray answer = text;
    answer.chop(1);
    if (!answer.startsWith('0') || !answer.endsWith(':') || answer.count(':') != kStations) return true;   // damaged
    const QVector<smartprep::Record> records = smartprep::parseStatus(answer.mid(1));   // after the address
    if (records.size() != kStations) return true;
    QByteArray key;
    bool running = false;
    for (const smartprep::Record& r : records) {
        if (!r.ok) return true;
        key += QByteArray::number(r.setpoint) + (r.valveOpen ? 'O' : 'C') + r.heater + QByteArray::number(r.stage) + (r.soaking ? 'S' : 'R') + r.mode;
        running = running || r.heater != 'I';
    }
    return newStatus(d, key, running, now);
}

void TrafficLog::shadow(const QString& device, const QString& what, const QByteArray& message, qint64 now) {
    write(device, QStringLiteral("shadow"), message, now, what);
}

void TrafficLog::write(const QString& device, const QString& dir, const QByteArray& bytes, qint64 now, const QString& what) {
    if (!open(now)) return;
    QJsonObject o{{"t", double(now) / 1000.0}, {"device", device}, {"dir", dir}, {"hex", QString::fromLatin1(bytes.toHex())}};
    if (!what.isEmpty()) o["what"] = what;
    int& left = m_devices[device].leftOut;
    if (left) o["left_out"] = left;
    left = 0;
    m_file->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n");
    m_file->flush();
}

bool TrafficLog::open(qint64 now) {
    const QDate day = QDateTime::fromMSecsSinceEpoch(now).date();
    if (m_file && m_file->isOpen() && day == m_day && m_file->size() < m_fileLimit) return true;
    m_file.reset();
    if (!QDir().mkpath(m_dir)) return false;
    m_day = day;
    const QString name = m_dir + "/" + day.toString("yyyy-MM-dd");
    // the day's last part, or the next one: never a number used before (the first ones may have gone already)
    int part = 1;
    for (const QString& f : QDir(m_dir).entryList({day.toString("yyyy-MM-dd") + "-*.jsonl"}, QDir::Files))
        part = std::max(part, f.mid(11, int(f.size()) - 11 - 6).toInt());
    const auto path = [&](int k) { return k == 1 ? name + ".jsonl" : QStringLiteral("%1-%2.jsonl").arg(name).arg(k, 3, 10, QLatin1Char('0')); };
    if (QFileInfo(path(part)).size() >= m_fileLimit) ++part;
    m_file.reset(new QFile(path(part)));
    if (!m_file->open(QIODevice::Append)) return false;
    prune();
    return true;
}

// Only files of this log's own names, the oldest first; the one being written stays
void TrafficLog::prune() {
    QFileInfoList files = QDir(m_dir).entryInfoList({"????-??-??.jsonl", "????-??-??-*.jsonl"}, QDir::Files);
    static const QRegularExpression own(QStringLiteral("^(\\d{4}-\\d\\d-\\d\\d)(-\\d{3,6})?$"));
    files.erase(std::remove_if(files.begin(), files.end(), [](const QFileInfo& f) {
        const auto m = own.match(f.completeBaseName());
        return !m.hasMatch() || !QDate::fromString(m.captured(1), "yyyy-MM-dd").isValid();
    }), files.end());
    const auto rank = [](const QFileInfo& f) {
        const QString b = f.completeBaseName();
        return b.left(10) + QStringLiteral("%1").arg(b.size() == 10 ? 1 : b.mid(11).toInt(), 6, 10, QLatin1Char('0'));
    };
    std::sort(files.begin(), files.end(), [&](const QFileInfo& a, const QFileInfo& b) { return rank(a) < rank(b); });
    qint64 total = 0;
    const QString current = QFileInfo(m_file->fileName()).fileName();
    for (const QFileInfo& f : files) total += f.fileName() == current ? 0 : f.size();
    for (const QFileInfo& f : files) {
        if (total <= m_totalLimit - m_fileLimit) return;   // room for the one that is written now
        if (f.fileName() == current) continue;
        if (QFile::remove(f.filePath())) total -= f.size();
    }
}

void TrafficLog::close() {
    const qint64 now = m_lastNow;
    for (auto it = m_devices.begin(); it != m_devices.end(); ++it)
        for (int out : {0, 1})
            if (!it->line[out].buf.isEmpty()) {
                const QByteArray rest = it->line[out].buf;
                it->line[out].buf.clear();
                write(it.key(), out ? "out" : "in", rest, now);
            }
    m_devices.clear();
    m_file.reset();
}

}  // namespace sorb
