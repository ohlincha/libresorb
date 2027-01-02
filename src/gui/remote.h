// Driving the window from outside: LibreSorbCLI --remote COMMAND [arguments], for people, scripts and AI agents.
// The window listens from the start on a local socket of this user (same computer): in a private folder of the user on Linux and
// macOS, a pipe for this user only on Windows (remotename.h); $LIBRESORB_REMOTE names another. Only the window opened first listens
// (it holds a lock as long as it lives). At most 8 connections at once; a command must arrive whole within 10 s. One JSON object per line:
//   {"cmd":"results","args":["bet_from","0.05"],"cwd":"/data"}  ->  {"ok":true,...}  or {"ok":false,"error":"...","choices":[...]}
// Commands use the window's own controls, so a refusal in the window is a refusal here. Every control has a name on its
// page: property "command" ("degas start-degas"), set by bind(); the window test fails when one has none.
// What may open a question of the program is carried out after the answer to the command has been promised (act): the
// question then is the answer, it stays open in the window, and "dialog BUTTON" answers it. One command at a time: no
// command starts inside another one; while one is carried out, or the window closes, only state and help.
#pragma once
#include "qtcompat.h"

#include <QJsonObject>
#include <QLockFile>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <functional>
#include <memory>

class MainWindow;
class TestWindow;
class QAction;
class QLocalServer;
class QLocalSocket;
class QTableWidget;
class QWidget;

class Remote : public QObject {
    Q_OBJECT
public:
    using Run = std::function<QJsonObject(QStringList)>;
    struct Command { QString name, args, help, example; Run run; };
    explicit Remote(MainWindow* w);
    ~Remote() override;
    const QVector<Command>& commands() const { return m_commands; }
    bool listen(QString* why);   // false: another window has the socket
    static QString socketName();   // the full name (remoteclient.h), the same for LibreSorbCLI
    QStringList unnamed(QWidget* dialog) const;   // controls of a dialog that only a number tells apart
    QJsonObject shown(QWidget* dialog) const { return question(dialog); }   // the answer while a dialog is open
    QStringList uncovered();     // controls and menu entries without a command

protected:
    friend class ::TestWindow;
    bool eventFilter(QObject* o, QEvent* e) override;   // notes the modal dialogs shown (busy)

private:
    // a command carried out after its answer was promised: answered when it is done, or with the question it opens
    struct Act {
        QPointer<QLocalSocket> to;
        QVector<QPointer<QWidget>> before;   // the modal dialogs shown when it was given
        QPointer<QWidget> modal;             // the dialog in front when it was given: still in front when it runs, else refused
        bool hadModal = false;
        std::function<QJsonObject()> run;
        QJsonObject result;
        bool started = false, done = false, sent = false;
    };
    struct Named { QString name; QWidget* w; };
    void add(const char* name, const char* args, const char* help, const char* example, Run run);
    void bind();
    void read(QLocalSocket* s);
    QJsonObject handle(const QJsonObject& q);
    QJsonObject refused(const QString& cmd, const QStringList& a);   // empty: the command may be carried out now
    bool busy();                 // a modal dialog is shown, or its window action has not returned yet
    bool running() const;        // degas or analysis runs in progress
    bool closing() const;        // a quit accepted, or the window closing (its own question open, or closed)
    QJsonObject act(std::function<QJsonObject()> run);   // {}: the answer comes later
    void settle();               // sends the answers of the acts that are done or ask
    void answered(QLocalSocket* s);   // a command of s answered: its clock again
    QVector<Named> controls(QWidget* scope, bool all = false) const;   // all: the hidden ones, too
    QVector<QPair<QString, QAction*>> entries() const;
    QJsonObject use(const QString& command, QWidget* scope, QStringList a);
    QJsonObject put(const QString& what, QWidget* w, const QString& t) const;
    QJsonObject check(const QString& what, QWidget* w, const QString& t) const;
    QJsonObject valueCheck(QWidget* scope, const QStringList& a) const;
    QJsonObject cell(const QString& name, const QTableWidget* t, const QStringList& a, int* r, int* c) const;
    QJsonObject list(QWidget* scope) const;
    QJsonObject state() const;
    QJsonObject question(QWidget* d) const;
    // FILE [--replace]: empty when it may be written; a folder or a link is refused, an existing file is a question
    QJsonObject target(QStringList a, const QString& command, const QString& end, QString* file, bool* replace) const;
    // writes data to f, never through a link: replaced atomically with replace, else made new (never over a file that appeared meanwhile)
    static bool place(const QString& f, bool replace, const QByteArray& data, QString* why);
    QJsonObject write(const QString& command, const QString& f, bool replace, const QByteArray& data);
    QString path(const QString& p) const;
    void scheduleWait();
    void answerWaiting();
    bool waitsOn(const QLocalSocket* s) const;

    MainWindow* m_w;
    QVector<Command> m_commands;
    QVector<std::shared_ptr<Act>> m_acts;
    QTimer m_watch;              // the acts open: their dialogs and their end
    QVector<QPair<QPointer<QWidget>, int>> m_modal;   // with the event-loop level it was shown at
    QPointer<QLocalSocket> m_from;   // the connection of the command carried out
    QString m_cwd;
    int m_depth = 0;             // a command is carried out (a nested event loop must not start another)
    int m_clients = 0;           // connections open
    bool m_quitting = false;     // quit was accepted, the window closes in a moment
    QString m_quitWhy;           // why a quit that was accepted did not close the window
    std::unique_ptr<QLockFile> m_lock;
    QLocalServer* m_server = nullptr;
    struct Waiting { QPointer<QLocalSocket> socket; qtcompat::Deadline until; };
    QVector<Waiting> m_waiting;
    QTimer m_waitTimer;          // the soonest end of the waits open
    QTimer m_runsTimer;          // while waits are open: have the runs ended?
};
