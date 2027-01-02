#pragma once
// Who used the instrument and when. One row per sign-in in <data>/logs/usage.csv (written at sign-in and updated as
// the session goes on, so a crash leaves the row with its last activity), and one log per session next to it:
// <data>/logs/sessions/<start>-<user>.jsonl (sign-in/out, degas and analysis starts and ends, imports, errors, problem
// notes).
#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QVector>
#include <algorithm>

namespace sorb {

class Session;

struct UsageRow {
    QDateTime start, end;     // end: the last activity
    QString user, slug, group;
    int runs = 0;             // degas and analysis runs started
    QStringList problems;     // notes from Report a problem
    int errors = 0;
    int warnings = 0;         // entries marked as warnings (see usage::level)
    int worst = 0;            // the worst entry in the whole session log (with traffic), set at sign-out
    QStringList notes;        // samples run
    QString ended;            // "signed out", "auto sign-out", "program closed", "" (still on, or the program stopped)
    QString log;              // the session log's file name (in logs/sessions)
    bool flagged() const { return !problems.isEmpty(); }
    // 0 normal, 1 warnings, 2 errors (the traffic light in the usage log)
    int level() const { return std::max(worst, errors ? 2 : (warnings || flagged()) ? 1 : 0); }
    int minutes() const { return start.isValid() && end.isValid() ? int(start.secsTo(end) / 60) : 0; }
};

namespace usage {
QString logsDir(const QString& dataRoot);        // <data>/logs
QString sessionsDir(const QString& dataRoot);    // <data>/logs/sessions
QString csvFile(const QString& dataRoot);        // <data>/logs/usage.csv
QVector<UsageRow> read(const QString& dataRoot, bool* readable = nullptr); // oldest first; readable false: the file is there but can't be read (never overwritten)
QString unreadableText(const QString& dataRoot);  // what to tell the user then
bool upsert(const QString& dataRoot, const UsageRow& row, QString* error = nullptr);   // by log file name
QByteArray toCsv(const QVector<UsageRow>& rows);
// one session's log: {"t", "kind", "text", ...}
QVector<QJsonObject> readSession(const QString& dataRoot, const QString& logName);
QString describe(const QJsonObject& event);      // one readable line
// 0 normal, 1 warning (a problem note, a stopped run), 2 error
int level(const QJsonObject& event);
int worstLevel(const QVector<QJsonObject>& events);
}  // namespace usage

// Follows a Session while a user is signed in and writes the usage row and the session log.
class UsageRecorder : public QObject {
    Q_OBJECT
public:
    explicit UsageRecorder(Session* session, QObject* parent = nullptr);
    ~UsageRecorder() override;
    bool signIn(const QString& name, const QString& slug, const QString& group, bool admin, QString* error = nullptr);
    void signOut(const QString& how);   // "signed out", "auto sign-out", "program closed"
    void problem(const QString& note);
    void activity() { if (active()) m_row.end = QDateTime::currentDateTime(); }   // input in the window
    bool active() const { return !m_row.log.isEmpty(); }
    UsageRow row() const { return m_row; }

private:
    void onEvent(const QJsonObject& e);
    void write(QJsonObject e);
    void update();

    Session* m_session;
    UsageRow m_row;
    QString m_root;
};

}  // namespace sorb
