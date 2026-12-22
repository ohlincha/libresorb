// The traffic log on disk: what must stay stays, unchanged status polls go, files roll and are capped. Synthetic frames.
// TRAFFIC_LOG=file.jsonl (private): a real log through it; every command and answer but the status must come out again.
#include "core/smartprep.h"
#include "core/trafficlog.h"
#include "core/tristar.h"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace sorb;

class TestTrafficLog : public QObject {
    Q_OBJECT
    static QVector<QJsonObject> lines(const QString& dir) {
        QVector<QJsonObject> v;
        for (const QFileInfo& f : QDir(dir).entryInfoList({"*.jsonl"}, QDir::Files, QDir::Name)) {
            QFile file(f.filePath());
            if (!file.open(QIODevice::ReadOnly)) continue;
            while (!file.atEnd()) v << QJsonDocument::fromJson(file.readLine()).object();
        }
        return v;
    }
    static QByteArray status(int run, int points, float pressure = 1, int log = 5) {
        tristar::Status s;
        s.run = run, s.logCount = log, s.manifold = pressure;
        s.temperature = s.port[0] = s.port[1] = s.port[2] = s.servo = 0;
        s.ports[0].points = points;
        const auto parts = tristar::messageParts(tristar::makeStatus(s));
        return tristar::frame(tristar::word(1, 3, 4, parts[0].first), parts[0].second);
    }
    static QByteArray message(const char* hex) { return tristar::frame(tristar::word(1, 3, 4), QByteArray::fromHex(hex)); }
    const qint64 t0 = QDateTime(QDate(2026, 12, 21), QTime(12, 0)).toMSecsSinceEpoch();

private slots:
    void statusPolls() {
        QTemporaryDir dir;
        TrafficLog log(dir.path());
        const QByteArray ack = tristar::frame(tristar::word(0, 3, 4));
        const QByteArray poll = message("00"), point = message("7200000000009642000040402a002f00");
        qint64 t = t0;
        const auto round = [&](const QByteArray& answer) {
            log.add("tristar", true, poll, t);
            for (int k = 0; k < answer.size(); k += 14) log.add("tristar", false, answer.mid(k, 14), t + 20);   // as it arrives
            log.add("tristar", true, ack, t + 30);
            t += 500;
        };
        for (int k = 0; k < 240; ++k) round(status(0, 0, float(k)));   // two minutes idle: one status a minute
        QCOMPARE(lines(dir.path()).size(), 2);
        round(status(1, 0));                                           // changed
        for (int k = 0; k < 120; ++k) round(status(1, 0, float(k)));   // a minute of the run: every ten seconds
        const int before = int(lines(dir.path()).size());
        QVERIFY(before >= 8 && before <= 10);
        round(status(1, 1));
        log.add("tristar", true, message("1e000000"), t);
        log.add("tristar", false, point, t);
        log.add("tristar", true, message("11"), t);
        log.add("tristar", true, tristar::frame(0x03E0), t);
        QByteArray damaged = status(1, 1);
        damaged[20] = char(damaged[20] ^ 0x5a);
        log.add("tristar", false, damaged, t);
        log.add("tristar", false, "noise", t);
        log.add("tristar", false, message("70000000757440442800"), t);
        log.shadow("tristar", "start", "\x10", t);
        const auto v = lines(dir.path());
        QCOMPARE(v.size(), before + 9);
        QStringList hex;
        for (const auto& o : v) hex << o["hex"].toString();
        const QStringList kept{QString(message("1e000000").toHex()), QString(point.toHex()), QString(message("11").toHex()), QString(tristar::frame(0x03E0).toHex()),
                               QString(damaged.toHex()), QString(QByteArray("noise").toHex()), QString(message("70000000757440442800").toHex()), "10"};
        QCOMPARE(hex.mid(before + 1), kept);
        QVERIFY(v[1]["left_out"].toInt() > 300);
        QCOMPARE(v.last()["dir"].toString(), QString("shadow"));
    }

    // a long command whose parts look like a status request or an answer
    void longMessages() {
        QTemporaryDir dir;
        TrafficLog log(dir.path());
        QByteArray m(1, '\x0f');
        m += QByteArray(1024, 'a') + QByteArray(1, '\0');
        const auto parts = tristar::messageParts(m);
        QCOMPARE(parts.size(), 2);
        for (const auto& p : parts) log.add("tristar", true, tristar::frame(tristar::word(1, 0, 0, p.first), p.second), t0);
        QCOMPARE(lines(dir.path()).size(), 2);
    }

    void smartPrep() {
        QTemporaryDir dir;
        TrafficLog log(dir.path());
        const auto round = [&](const QByteArray& first, qint64 t) {
            log.add("smartprep", true, ";0STT;", t);
            log.add("smartprep", false, "0" + first + ":25 20CIM0:24 20CIM0:23 20CIM0:26 20CIM0:25 20CIM0:;", t + 60);
        };
        for (int k = 0; k < 60; ++k) round(k % 2 ? "26 20CIMK0 3" : "27 20CIMK0 3", t0 + k * 900);
        QCOMPARE(lines(dir.path()).size(), 1);
        log.add("smartprep", true, ";0STT;", t0 + 53000);   // the same with a damaged address
        log.add("smartprep", false, "926 20CIMK0 3:25 20CIM0:24 20CIM0:23 20CIM0:26 20CIM0:25 20CIM0:;", t0 + 53050);
        QCOMPARE(lines(dir.path()).size(), 2);
        log.add("smartprep", true, ";0DEG0120 10 5 ;", t0 + 54000);
        log.add("smartprep", false, "0;", t0 + 54050);
        round("26 120OD0RMS0 0", t0 + 55000);
        QCOMPARE(lines(dir.path()).size(), 5);
        log.add("smartprep", true, ";0QRY;", t0 + 56000);
        log.add("smartprep", false, "0Boot=1.00:App=1.04;", t0 + 56050);
        log.add("smartprep", false, "half an ans", t0 + 57000);
        log.close();
        const auto v = lines(dir.path());
        QCOMPARE(v.size(), 8);
        QCOMPARE(QByteArray::fromHex(v.last()["hex"].toString().toLatin1()), QByteArray("half an ans"));
    }

    void filesRollAndAreCapped() {
        QTemporaryDir dir;
        QFile other(dir.filePath("notes.jsonl"));
        QVERIFY(other.open(QIODevice::WriteOnly) && other.write(QByteArray(5000, 'x')) == 5000);
        other.close();
        QFile like(dir.filePath("test-ab-cd.jsonl"));
        QVERIFY(like.open(QIODevice::WriteOnly) && like.write("x") == 1);
        like.close();
        TrafficLog log(dir.path());
        log.setLimits(2000, 9000);
        for (int day = 0; day < 6; ++day)
            for (int k = 0; k < 40; ++k) log.add("tristar", true, message("1e000000"), t0 + day * 86400000LL + k * 1000);
        const QStringList files = QDir(dir.path()).entryList({"2026*.jsonl"}, QDir::Files, QDir::Name);
        qint64 total = 0;
        for (const QString& f : files) total += QFileInfo(dir.filePath(f)).size();
        QVERIFY2(total <= 9000 + 200, qPrintable(QString::number(total)));
        QVERIFY(!files.contains("2026-12-21.jsonl"));
        QVERIFY(files.contains("2026-12-26.jsonl") && files.contains("2026-12-26-002.jsonl"));
        QVERIFY(QFile::exists(like.fileName()));
        QVERIFY(QFile::exists(other.fileName()));   // not this log's
    }

    // one bad day beyond the cap: the newest parts stay, numbers are not used again
    void oneDayBeyondTheCap() {
        QTemporaryDir dir;
        TrafficLog log(dir.path());
        log.setLimits(1000, 5000);
        for (int k = 0; k < 400; ++k) log.shadow("tristar", QString::number(k), "x", t0 + k * 1000);
        const auto v = lines(dir.path());
        for (int k = 0; k < v.size(); ++k) QCOMPARE(v[k]["what"].toString().toInt(), 400 - int(v.size()) + k);   // the last ones, in order
        QVERIFY(v.size() > 20);
        qint64 total = 0;
        for (const QFileInfo& f : QDir(dir.path()).entryInfoList(QDir::Files)) total += f.size();
        QVERIFY(total <= 5200);
    }

    // a long command cut off by a link reset: the polls after it are left out as always; a stray ';' is kept
    void resetsAndStrayBytes() {
        QTemporaryDir dir;
        TrafficLog log(dir.path());
        const auto parts = tristar::messageParts(QByteArray(1, '\x0f') + QByteArray(5000, 'a'));
        log.add("tristar", true, tristar::frame(tristar::word(1, 0, 0, parts[0].first), parts[0].second), t0);
        log.add("tristar", true, tristar::frame(0x03E0), t0);
        for (int k = 0; k < 50; ++k) log.add("tristar", true, message("00"), t0 + k * 500);
        QCOMPARE(lines(dir.path()).size(), 2);
        log.add("smartprep", false, ";", t0);
        QCOMPARE(lines(dir.path()).size(), 3);
    }

    void realLog() {
        const QString path = qEnvironmentVariable("TRAFFIC_LOG");
        if (path.isEmpty()) QSKIP("TRAFFIC_LOG not set");
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QTemporaryDir dir;
        tristar::Deframer whole[2], kept[2];
        const auto wanted = [](const QByteArray& body, bool out) {   // independent of the log's own rule: all but 00 and 64
            const tristar::Frame fr = tristar::parseBody(body);
            return !fr.payload.isEmpty() && !(out && fr.payload == QByteArray(1, '\0')) && !(!out && quint8(fr.payload[0]) == 0x64);
        };
        QVector<QByteArray> before[2], after[2];
        qint64 lines0 = 0;
        QByteArray prep[2];
        {
            TrafficLog log(dir.path());
            while (!f.atEnd()) {
                const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
                const bool out = o["dir"].toString() == "out";
                const QByteArray b = QByteArray::fromHex(o["hex"].toString().toLatin1());
                ++lines0;
                if (o["dir"].toString() == "shadow") continue;
                log.add(o["device"].toString(), out, b, qint64(o["t"].toDouble() * 1000));
                if (o["device"].toString() == "tristar")
                    for (const QByteArray& body : whole[out].feed(b))
                        if (wanted(body, out)) before[out] << body;
                if (o["device"].toString() == "smartprep" && out && !b.contains("STT")) prep[0] += b;
            }
        }
        const auto v = lines(dir.path());
        qint64 size = 0;
        for (const QFileInfo& i : QDir(dir.path()).entryInfoList(QDir::Files)) size += i.size();
        for (const QJsonObject& o : v) {
            const bool out = o["dir"].toString() == "out";
            const QByteArray b = QByteArray::fromHex(o["hex"].toString().toLatin1());
            if (o["device"].toString() == "tristar")
                for (const QByteArray& body : kept[out].feed(b))
                    if (wanted(body, out)) after[out] << body;
            if (o["device"].toString() == "smartprep" && out) prep[1] += b;
        }
        qInfo() << "lines" << lines0 << "->" << v.size() << "bytes" << f.size() << "->" << size << "commands" << after[1].size() << "answers" << after[0].size();
        QVERIFY(before[0] == after[0]);
        QVERIFY(before[1] == after[1]);
        QVERIFY(prep[0] == prep[1]);
    }
};

QTEST_GUILESS_MAIN(TestTrafficLog)
#include "test_trafficlog.moc"
