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

static QVector<QStringList> parseCsv(const QString& text) {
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
        } else if (c == '"') quoted = true;
        else if (c == ',') row << cur, cur.clear();
        else if (c == '\n') {
            row << cur;
            cur.clear();
            rows << row;
            row.clear();
        } else if (c != '\r') cur += c;
    }
    if (!cur.isEmpty() || !row.isEmpty()) rows << (row << cur);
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

QVector<UsageRow> read(const QString& root) {
    QVector<UsageRow> v;
    QFile f(csvFile(root));
    if (!f.open(QIODevice::ReadOnly)) return v;
    const QVector<QStringList> rows = parseCsv(QString::fromUtf8(f.readAll()));
    if (rows.isEmpty()) return v;
    const QStringList head = rows[0];
    for (int i = 1; i < rows.size(); ++i) {
        auto get = [&](const char* k) {
            const int c = head.indexOf(k);
            return c >= 0 && c < rows[i].size() ? rows[i][c] : QString();
        };
        UsageRow r;
        r.start = QDateTime::fromString(get("start"), Qt::ISODate);
        r.end = QDateTime::fromString(get("end"), Qt::ISODate);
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
    }
    return v;
}

bool upsert(const QString& root, const UsageRow& row, QString* error) {
    QVector<UsageRow> rows = read(root);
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
