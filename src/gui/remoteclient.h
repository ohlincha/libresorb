// The client of --remote, for LibreSorbCLI --remote: one command to the open window, its answer as JSON.
// Exit code: 0 done, 1 refused or a question, 2 no window. Needs a QCoreApplication.
#pragma once
#include "qtcompat.h"

#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <cmath>
#include <cstdio>

#include "gui/remotename.h"

// the full server name (remotename.h), the same for the window and its clients; empty (and why) if there is no private place
inline QString sorbSocketName(QString* error = nullptr, bool create = false) {
    return remoteSocketName(QStringLiteral("LibreSorb"), error, create);
}
inline int sorbRemote(const QStringList& args) {
    const auto none = [](const QString& why) {
        std::fputs((QJsonDocument(QJsonObject{{"ok", false}, {"error", why}}).toJson()).constData(), stdout);
        return 2;
    };
    QString why;
    const QString name = sorbSocketName(&why);
    if (name.isEmpty()) return none(QStringLiteral("No LibreSorb window is open (%1).").arg(why));
    QLocalSocket s;
    s.connectToServer(name);
    if (!s.waitForConnected(3000)) return none(QStringLiteral("No LibreSorb window is open."));
    const QJsonObject q{{"cmd", args.value(0, "help")}, {"args", QJsonArray::fromStringList(args.mid(1))}, {"cwd", QDir::currentPath()}};
    s.write(QJsonDocument(q).toJson(QJsonDocument::Compact) + '\n');
    QElapsedTimer t;
    t.start();
    // wait SECONDS: the window answers when the runs are done, or after SECONDS (read as the window reads it: any case, a decimal comma)
    const bool wait = args.value(0).compare(QLatin1String("wait"), Qt::CaseInsensitive) == 0;
    bool number = false;
    double secs = args.size() > 1 ? QString(args[1]).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&number) : 600;
    if (args.size() > 1 && (!number || !std::isfinite(secs) || secs < 0 || secs > 86400)) secs = 0;   // refused by the window at once
    const qint64 most = wait ? qint64(1000 * secs) + 30000 : 300000;
    while (!s.canReadLine() && t.elapsed() < most && s.state() == QLocalSocket::ConnectedState) s.waitForReadyRead(1000);
    const QJsonObject a = QJsonDocument::fromJson(s.readLine()).object();
    if (a.isEmpty()) return none(QStringLiteral("The window gave no answer."));
    std::fputs(QJsonDocument(a).toJson().constData(), stdout);
    return a["ok"].toBool() ? 0 : 1;
}
