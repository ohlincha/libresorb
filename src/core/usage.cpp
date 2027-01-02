#include "core/usage.h"

#include "core/session.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace sorb {

static double nowEpoch() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }

namespace usage {

QString logsDir(const QString& root) { return root + "/logs"; }
QString sessionsDir(const QString& root) { return root + "/logs/sessions"; }
QString csvFile(const QString& root) { return root + "/logs/usage.csv"; }

static const QStringList kColumns = {"start", "end", "user", "folder", "group", "runs", "problems", "errors",
                                     "notes", "ended", "log", "duration_min", "warnings", "level"};

static QString field(QString s) {
    s.replace('\n', ' ').replace('\r', ' ');
    if (s.contains(',') || s.contains('"')) s = '"' + s.replace('"', "\"\"") + '"';
    return s;
}

static QVector<QStringList> parseCsv(const QString& text, QChar sep, bool* closed);

// The separator: ',' as written; ';' or a tab when a spreadsheet saved the file again: the one whose header has start and log
static QChar separatorOf(const QString& text) {
    const QString first = text.left(text.indexOf('\n') < 0 ? text.size() : text.indexOf('\n'));
    for (const QChar sep : {QChar(','), QChar(';'), QChar('\t')}) {
        bool closed = true;
        QStringList head = parseCsv(first, sep, &closed).value(0);
        for (QString& h : head) h = h.trimmed();
        if (head.contains("start") && head.contains("log")) return sep;
    }
    return ',';
}

// Text of the file: UTF-8 (as written); Windows-1252 when a spreadsheet saved it so (not valid UTF-8)
static QString decodeLog(const QByteArray& all) {
    const QByteArray raw = all.startsWith("\xEF\xBB\xBF") ? all.mid(3) : all;   // (a BOM from a spreadsheet)
    const QString s = QString::fromUtf8(raw);
    if (s.toUtf8() == raw) return s;   // valid UTF-8
    static const ushort k80[32] = {0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F,
                                   0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};
    QString out;
    out.reserve(raw.size());
    for (const char ch : raw) {
        const uchar b = uchar(ch);
        out += b >= 0x80 && b < 0xA0 ? QChar(k80[b - 0x80]) : QChar(b);
    }
    return out;
}

// A time as written (ISO) or as a spreadsheet writes it back ("2027-01-02 09:00"); invalid otherwise
static QDateTime timeOf(const QString& s) {
    QDateTime t = QDateTime::fromString(s.trimmed(), Qt::ISODate);
    if (!t.isValid()) t = QDateTime::fromString(QString(s.trimmed()).replace(' ', 'T'), Qt::ISODate);
    return t;
}

static QVector<QStringList> parseCsv(const QString& text, QChar sep = ',', bool* closed = nullptr) {
    QVector<QStringList> rows;
    QStringList row;
    QString cur;
    bool quoted = false;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (quoted) {
            if (c == '"' && i + 1 < text.size() && text[i + 1] == '"') cur += '"', ++i;
            else if (c == '"') quoted = false;
            else cur += c;
        } else if (c == '"' && cur.isEmpty()) quoted = true;   // a quote opens a cell only at its start
        else if (c == sep) row << cur, cur.clear();
        else if (c == '\n') {
            row << cur;
            cur.clear();
            rows << row;
            row.clear();
        } else if (c != '\r') cur += c;
    }
    if (!cur.isEmpty() || !row.isEmpty()) rows << (row << cur);
    if (closed) *closed = !quoted;   // false: a quote left open at the end
    return rows;
}

QByteArray toCsv(const QVector<UsageRow>& rows) {
    QString out = kColumns.join(',') + "\n";
    for (const UsageRow& r : rows) {
        const QStringList f = {r.start.toString(Qt::ISODate), r.end.toString(Qt::ISODate), r.user, r.slug, r.group,
                               QString::number(r.runs), r.problems.join(" | "), QString::number(r.errors), r.notes.join("; "), r.ended, r.log,
                               QString::number(r.minutes()), QString::number(r.warnings), QString::number(r.level())};
        QStringList q;
        for (const QString& s : f) q << field(s);
        out += q.join(',') + "\n";
    }
    return out.toUtf8();
}

QVector<UsageRow> read(const QString& root, bool* readableOut) {
    QVector<UsageRow> v;
    bool dummy = true;
    bool* readable = readableOut ? readableOut : &dummy;
    *readable = true;
    QFile f(csvFile(root));
    if (!f.exists()) return v;
    if (!f.open(QIODevice::ReadOnly)) { *readable = false; return v; }   // there, but not readable: never overwritten
    const QByteArray raw = f.readAll();
    if (raw.size() != f.size() || f.error() != QFileDevice::NoError) { *readable = false; return v; }   // read in part
    const QString text = decodeLog(raw);
    bool closed = true;
    const QVector<QStringList> rows = parseCsv(text, separatorOf(text), &closed);
    if (!closed) { *readable = false; return v; }   // a quote left open at the end
    if (rows.isEmpty()) return v;
    QStringList head = rows[0];
    for (QString& h : head) h = h.trimmed();
    if (!head.contains("start") || !head.contains("log")) {   // not the usage log's columns: kept as it is
        *readable = rows.size() == 1 && head.join(QString()).isEmpty();
        return v;
    }
    // only the log's own columns, each once, every row as wide as the header, no quote left open: else kept as it is
    // (a column a spreadsheet added would be lost, a shifted row would get another row's log name)
    QStringList once = head;
    once.removeDuplicates();
    if (once.size() != head.size()) { *readable = false; return v; }
    for (const QString& h : head)
        if (!kColumns.contains(h)) { *readable = false; return v; }
    for (int i = 1; i < rows.size(); ++i)
        if (rows[i].size() != head.size() && !rows[i].join(QString()).trimmed().isEmpty()) { *readable = false; return v; }
    for (int i = 1; i < rows.size(); ++i) {
        auto get = [&](const char* k) {
            const int c = head.indexOf(k);
            return c >= 0 && c < rows[i].size() ? rows[i][c] : QString();
        };
        UsageRow r;
        r.start = timeOf(get("start"));
        r.end = timeOf(get("end"));
        if (!r.end.isValid() && !get("end").trimmed().isEmpty()) *readable = false;   // an end time rewritten: keep the file
        r.user = get("user");
        r.slug = get("folder");
        r.group = get("group");
        r.runs = get("runs").toInt();
        if (!get("problems").isEmpty()) r.problems = get("problems").split(" | ");
        r.errors = get("errors").toInt();
        if (!get("notes").isEmpty()) r.notes = get("notes").split("; ");
        r.ended = get("ended");
        r.log = get("log");
        r.warnings = get("warnings").toInt();
        r.worst = get("level").toInt();
        if (r.start.isValid()) v << r;
        else if (!rows[i].join(QString()).trimmed().isEmpty()) *readable = false;   // a date rewritten ("02/01/2027 09:00"): keep the file
    }
    if (!*readable) v.clear();   // not a part of it either
    return v;
}

QString unreadableText(const QString& root) {
    return QDir::toNativeSeparators(csvFile(root)) +
           " could not be read (changed by another program?). It is kept as it is and this session is not added to it: "
           "save it again as CSV with its columns (start, ..., log), or move it away to start a new log.";
}

bool upsert(const QString& root, const UsageRow& row, QString* error) {
    bool readable = true;
    QVector<UsageRow> rows = read(root, &readable);
    if (!readable) {   // never replace a log that can't be read with the one new row
        if (error) *error = unreadableText(root);
        return false;
    }
    bool found = false;
    for (UsageRow& r : rows)
        if (!row.log.isEmpty() && r.log == row.log) {
            r = row;
            found = true;
        }
    if (!found) rows << row;
    QDir().mkpath(logsDir(root));
    QSaveFile f(csvFile(root));
    if (!f.open(QIODevice::WriteOnly) || f.write(toCsv(rows)) < 0 || !f.commit()) {
        if (error) *error = "can't write " + csvFile(root);
        return false;
    }
    return true;
}

QString describe(const QJsonObject& e) {
    const QString k = e["kind"].toString();
    const QString sample = e["sample"].toString() + (e["id"].toString().isEmpty() ? QString() : " (" + e["id"].toString() + ")");
    if (k == "sign_in")
        return "Signed in: " + e["user"].toString() + (e["group"].toString().isEmpty() ? QString() : " (" + e["group"].toString() + ")") +
               (e["admin"].toBool() ? " as administrator" : QString());
    if (k == "sign_out") return e["how"].toString().left(1).toUpper() + e["how"].toString().mid(1);
    if (k == "connect") return "Connected: " + e["text"].toString();
    if (k == "degas_start") return QStringLiteral("Degas started: %1 on station %2, %3").arg(sample).arg(e["station"].toInt()).arg(e["method"].toString());
    if (k == "degas_end") return QStringLiteral("Degas %1: %2, station %3").arg(e["result"].toString(), sample).arg(e["station"].toInt());
    if (k == "degas_cooled") return QStringLiteral("Degassed: %1, station %2 has cooled").arg(sample).arg(e["station"].toInt());
    if (k == "analysis_start") return QStringLiteral("Analysis started: %1 on port %2, %3").arg(sample).arg(e["port"].toInt()).arg(e["method"].toString());
    if (k == "analysis_end") return QStringLiteral("Analysis %1: %2, port %3, %4 points").arg(e["result"].toString(), sample).arg(e["port"].toInt()).arg(e["points"].toInt());
    if (k == "skip") return e["text"].toString();
    if (k == "import") return "Imported " + e["file"].toString() + " as " + sample;
    if (k == "error") return "Error: " + e["error"].toString();
    if (k == "problem") return "Problem reported: " + e["note"].toString();
    if (k == "message") return e["text"].toString();
    return k + " " + QString::fromUtf8(QJsonDocument(e).toJson(QJsonDocument::Compact));
}

int level(const QJsonObject& e) {
    const QString k = e["kind"].toString();
    if (k == "error" || (k == "message" && e["error"].toBool())) return 2;
    if (k == "problem" || ((k == "degas_end" || k == "analysis_end") && e["result"].toString() != "complete")) return 1;
    return 0;
}

int worstLevel(const QVector<QJsonObject>& events) {
    int w = 0;
    for (const QJsonObject& e : events) w = std::max(w, level(e));
    return w;
}

QVector<QJsonObject> readSession(const QString& root, const QString& logName) {
    QVector<QJsonObject> v;
    QFile f(sessionsDir(root) + "/" + logName);
    if (f.open(QIODevice::ReadOnly))
        while (!f.atEnd()) {
            const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
            if (!o.isEmpty()) v << o;
        }
    return v;
}

}  // namespace usage

UsageRecorder::UsageRecorder(Session* session, QObject* parent) : QObject(parent), m_session(session) {
    connect(session, &Session::event, this, &UsageRecorder::onEvent);
}

UsageRecorder::~UsageRecorder() {
    if (active()) signOut("program closed");
}

bool UsageRecorder::signIn(const QString& name, const QString& slug, const QString& group, bool admin, QString* error) {
    if (active()) signOut("signed out");
    m_root = m_session->dataRoot();
    if (!QDir().mkpath(usage::sessionsDir(m_root))) {
        if (error) *error = "can't create " + usage::sessionsDir(m_root);
        return false;
    }
    m_row = UsageRow();
    m_row.start = m_row.end = QDateTime::currentDateTime();
    m_row.user = name;
    m_row.slug = slug;
    m_row.group = group;
    m_row.log = m_row.start.toString("yyyy-MM-dd_HHmmss") + "-" + slug + ".jsonl";
    write({{"kind", "sign_in"}, {"user", name}, {"folder", slug}, {"group", group}, {"admin", admin}});
    QString e;
    if (!usage::upsert(m_root, m_row, &e)) {
        if (error) *error = e;
        return false;
    }
    return true;
}

void UsageRecorder::signOut(const QString& how) {
    if (!active()) return;
    m_row.ended = how;
    if (how == "signed out") m_row.end = QDateTime::currentDateTime();
    write({{"kind", "sign_out"}, {"how", how}});
    m_row.worst = usage::worstLevel(usage::readSession(m_root, m_row.log));
    usage::upsert(m_root, m_row);
    m_row = UsageRow();
}

void UsageRecorder::problem(const QString& note) {
    if (!active() || note.trimmed().isEmpty()) return;
    write({{"kind", "problem"}, {"note", note.simplified()}});
    m_row.problems << note.simplified();
    m_row.end = QDateTime::currentDateTime();
    usage::upsert(m_root, m_row);
}

void UsageRecorder::write(QJsonObject e) {
    e["t"] = nowEpoch();
    e["time"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    QFile f(usage::sessionsDir(m_root) + "/" + m_row.log);
    if (f.open(QIODevice::Append)) f.write(QJsonDocument(e).toJson(QJsonDocument::Compact) + "\n");
}

void UsageRecorder::onEvent(const QJsonObject& e) {
    if (!active()) return;
    write(e);
    const QString k = e["kind"].toString();
    if (k == "degas_start" || k == "analysis_start") {
        ++m_row.runs;
        const QString n = e["sample"].toString();
        if (!n.isEmpty() && !m_row.notes.contains(n)) m_row.notes << n;
    } else if (k == "error" || (k == "message" && e["error"].toBool())) {
        ++m_row.errors;
    }
    if (usage::level(e) == 1 && k != "problem") ++m_row.warnings;
    m_row.end = QDateTime::currentDateTime();
    usage::upsert(m_root, m_row);
}

}  // namespace sorb
