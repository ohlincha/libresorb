#pragma once
// The sign-in page: "Who is measuring?", the last user, a search box over the user list, Start and New user…,
// and Admin… (the administrator's password). Users need no password.
#include "core/users.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

class LoginPage : public QWidget {
    Q_OBJECT
public:
    explicit LoginPage(QWidget* parent = nullptr);
    void reload(const QString& dataRoot, const QString& instrument);   // the list, the last user and their notes
    bool eventFilter(QObject* o, QEvent* e) override;

    void askNewUser() { newUser(); }
    void askAdministrator() { adminLogin(); }

signals:
    void signIn(const sorb::User& user, bool admin);

private:
    void filter();
    void start();
    void newUser();
    void adminLogin();
    QString m_root;
    sorb::UserStore m_store{QString()};
    QLabel *m_last = nullptr, *m_notes = nullptr;
    QLineEdit* m_search = nullptr;
    QListWidget* m_list = nullptr;
    QPushButton* m_start = nullptr;
};
