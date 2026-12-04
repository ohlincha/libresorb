#pragma once
// The users of a shared instrument: one list in <data>/users.json, one folder per user (<data>/<slug>/), and the
// administrator's password (<data>/admin.json, salted PBKDF2-SHA256). Names are compared without case or accents,
// so one person keeps one folder: an exact duplicate is refused, and names that look alike are offered first
// ("Is this you?").
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace sorb {

struct User {
    QString name, group, slug;   // slug: the folder name, fixed at creation (renaming keeps the folder)
    bool retired = false;        // hidden from the sign-in list; the folder and the log stay
    QString created;             // ISO date
    QStringList aliases;         // names merged into this user
    QJsonObject toJson() const;
    static User fromJson(const QJsonObject& o);
};

// "Björn Lind" -> "bjorn-lind": lower case, accents removed, anything else a dash
QString slugify(const QString& name);
// "C. André Ohlin" -> "c andre ohlin": lower case, accents removed, letters and digits in words
QString nameKey(const QString& name);
// two names that may be the same person: same letters, one inside the other, a shared word of 3+ letters, a shared
// start of 3+ letters ("Andy", "André"), initials ("CA Ohlin", "C. André Ohlin"), or one or two letters apart
bool namesLookAlike(const QString& a, const QString& b);

class UserStore {
public:
    explicit UserStore(const QString& dataRoot);
    QString root() const { return m_root; }
    QString file() const { return m_root + "/users.json"; }
    bool load(QString* error = nullptr);   // a missing file is an empty list with Guest
    bool save(QString* error = nullptr) const;

    const QVector<User>& users() const { return m_users; }
    QVector<User> active() const;          // not retired, by name
    const User* find(const QString& slug) const;
    const User* findByName(const QString& name) const;   // case-insensitive
    QStringList groups() const;

    // names already in the list that look like this one (retired users included)
    QVector<User> similar(const QString& name) const;
    // refused: empty, an existing name (any case) or folder, or a reserved folder name (admin, methods, logs)
    bool add(const QString& name, const QString& group, User* added, QString* error);
    bool rename(const QString& slug, const QString& newName, QString* error);
    bool setGroup(const QString& slug, const QString& group, QString* error);
    bool setRetired(const QString& slug, bool retired, QString* error);
    // from's files move into into's folder (a clashing file gets "_<from>" before its suffix); from leaves the list
    // and its name becomes an alias of into
    bool merge(const QString& fromSlug, const QString& intoSlug, QString* error);

    QString folder(const QString& slug) const { return m_root + "/" + slug; }

private:
    User* findMutable(const QString& slug);
    QString m_root;
    QVector<User> m_users;
};

// The administrator's password: salted, PBKDF2-SHA256 (Qt), in <data>/admin.json.
namespace admin {
bool hasPassword(const QString& dataRoot);
bool setPassword(const QString& dataRoot, const QString& password, QString* error);
bool checkPassword(const QString& dataRoot, const QString& password);
}  // namespace admin

}  // namespace sorb
