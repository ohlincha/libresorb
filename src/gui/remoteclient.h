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
#include <cstdio>

inline QString sorbSocketName() {   // of this user only
    const QString set = QString::fromLocal8Bit(qgetenv("LIBRESORB_REMOTE"));
    if (!set.isEmpty()) return set;
    QByteArray user = qgetenv("USER");
    if (user.isEmpty()) user = qgetenv("USERNAME");
    return QStringLiteral("libresorb-") + QString::fromLocal8Bit(user);
}
inline int sorbRemote(const QStringList& args) {
    QLocalSocket s;
    s.connectToServer(sorbSocketName());
    if (!s.waitForConnected(3000)) {
        std::fputs("{\"ok\": false, \"error\": \"No LibreSorb window is open.\"}\n", stdout);
        return 2;
    }
    const QJsonObject q{{"cmd", args.value(0, "help")}, {"args", QJsonArray::fromStringList(args.mid(1))}, {"cwd", QDir::currentPath()}};
    s.write(QJsonDocument(q).toJson(QJsonDocument::Compact) + '\n');
    QElapsedTimer t;
    t.start();
    while (!s.canReadLine() && t.elapsed() < 300000 && s.state() == QLocalSocket::ConnectedState) s.waitForReadyRead(1000);
    const QJsonObject a = QJsonDocument::fromJson(s.readLine()).object();
    if (a.isEmpty()) {
        std::fputs("{\"ok\": false, \"error\": \"The window gave no answer.\"}\n", stdout);
        return 2;
    }
    std::fputs(QJsonDocument(a).toJson().constData(), stdout);
    return a["ok"].toBool() ? 0 : 1;
}
