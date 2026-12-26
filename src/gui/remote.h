// Driving the window from outside: LibreSorbCLI --remote COMMAND [arguments], for people, scripts and AI agents.
// Local socket of the same user (libresorb-<user>, or $LIBRESORB_REMOTE), one JSON object per line:
//   {"cmd":"results","args":["bet_from","0.05"],"cwd":"/data"}  ->  {"ok":true,...}  or {"ok":false,"error":"...","choices":[...]}
// Commands use the window's own controls, so a refusal in the window is a refusal here. Every control has a name on its
// page: property "command" ("degas start-degas"), set by bind(); the window test fails when one has none.
// A question the program asks stays open in the window and is sent as the answer; "dialog BUTTON" answers it.
#pragma once
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>

class MainWindow;
class QAction;
class QLocalServer;
class QLocalSocket;
class QLockFile;
class QTimer;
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
    QStringList unnamed(QWidget* dialog) const;   // controls of a dialog that only a number tells apart
    QJsonObject shown(QWidget* dialog) const { return question(dialog); }   // the answer while a dialog is open
    QStringList uncovered();     // controls and menu entries without a command

private:
    struct Pending { QPointer<QLocalSocket> to; QPointer<QWidget> before; bool sent = false; };
    struct Named { QString name; QWidget* w; };
    void add(const char* name, const char* args, const char* help, const char* example, Run run);
    void bind();
    void read(QLocalSocket* s);
    QJsonObject handle(const QJsonObject& q);
    QVector<Named> controls(QWidget* scope, bool all = false) const;   // all: the hidden ones, too
    QVector<QPair<QString, QAction*>> entries() const;
    QJsonObject use(const QString& command, QWidget* scope, QStringList a);
    QJsonObject put(const QString& what, QWidget* w, const QString& t) const;
    QJsonObject list(QWidget* scope) const;
    QJsonObject state() const;
    QJsonObject question(QWidget* d) const;
    QJsonObject target(QStringList a, const QString& command, const QString& end, QString* file) const;
    void later(int ms, std::function<QJsonObject()> answer);   // the command is answered after this time
    QString path(const QString& p) const;

    MainWindow* m_w;
    QVector<Command> m_commands;
    QVector<std::shared_ptr<Pending>> m_pending;
    QTimer* m_watch;
    QString m_cwd;
    std::unique_ptr<QLockFile> m_lock;
    QLocalServer* m_server = nullptr;
};
