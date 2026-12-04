// The user list: names that look alike, duplicates, rename, retire, merge (folders move), the admin password.
#include "core/users.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace sorb;

static void touch(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

class TestUsers : public QObject {
    Q_OBJECT
private slots:
    void slugsAndKeys() {
        QCOMPARE(slugify("Björn Lind"), QString("bjorn-lind"));
        QCOMPARE(slugify("C. André Ohlin"), QString("c-andre-ohlin"));
        QCOMPARE(slugify("  Søren  Æbelø "), QString("soren-aebelo"));
        QCOMPARE(nameKey("Chen  Wei"), QString("chen wei"));
    }

    void lookAlike() {
        QVERIFY(namesLookAlike("andy", "Andy"));
        QVERIFY(namesLookAlike("Andy", "C. André Ohlin"));       // a shared start: and-
        QVERIFY(namesLookAlike("CA Ohlin", "C. André Ohlin"));   // the surname
        QVERIFY(namesLookAlike("CAO", "C. André Ohlin"));        // initials
        QVERIFY(namesLookAlike("Bjorn Lind", "Björn Lind"));     // accents
        QVERIFY(namesLookAlike("AnnaBerg", "Anna Berg"));
        QVERIFY(namesLookAlike("Ana Berg", "Anna Berg"));        // a typo
        QVERIFY(!namesLookAlike("Anna Berg", "Chen Wei"));
        QVERIFY(!namesLookAlike("Guest", "Chen Wei"));
        QVERIFY(!namesLookAlike("Li", "Wu"));
    }

    void addAndRefuse() {
        QTemporaryDir dir;
        UserStore s(dir.path());
        QVERIFY(s.load());
        QCOMPARE(s.users().size(), 1);   // Guest
        User u;
        QString e;
        QVERIFY(s.add("C. André Ohlin", "Ohlin group", &u, &e));
        QCOMPARE(u.slug, QString("c-andre-ohlin"));
        QVERIFY(!s.add("c. andré ohlin", "", nullptr, &e));        // exact, any case
        QVERIFY(e.contains("C. André Ohlin"));
        QVERIFY(!s.add("C Andre Ohlin", "", nullptr, &e));         // the same folder
        QVERIFY(!s.add("Admin", "", nullptr, &e));                 // reserved folder names
        QVERIFY(!s.add("methods", "", nullptr, &e));
        QVERIFY(!s.add("  ", "", nullptr, &e));
        QCOMPARE(s.similar("Andy").size(), 1);
        QCOMPARE(s.similar("CA Ohlin").first().name, QString("C. André Ohlin"));
        QVERIFY(s.similar("Chen Wei").isEmpty());
        // saved and read back
        UserStore s2(dir.path());
        QVERIFY(s2.load());
        QCOMPARE(s2.users().size(), 2);
        QCOMPARE(s2.findByName("c. andré ohlin")->group, QString("Ohlin group"));
        QCOMPARE(s2.groups(), QStringList({"Ohlin group", "visitor"}));
    }

    void renameRetire() {
        QTemporaryDir dir;
        UserStore s(dir.path());
        s.load();
        QString e;
        QVERIFY(s.add("Anna Berg", "Ohlin group", nullptr, &e));
        QVERIFY(s.add("Chen Wei", "Ohlin group", nullptr, &e));
        QVERIFY(!s.rename("anna-berg", "chen wei", &e));
        QVERIFY(s.rename("anna-berg", "Anna Berg-Lind", &e));
        QCOMPARE(s.find("anna-berg")->name, QString("Anna Berg-Lind"));   // the folder keeps its name
        QVERIFY(s.find("anna-berg")->aliases.contains("Anna Berg"));
        QCOMPARE(s.similar("Anna Berg").size(), 1);   // the old name is still recognised
        QVERIFY(s.setGroup("chen-wei", "Materials", &e));
        QVERIFY(s.setRetired("chen-wei", true, &e));
        QCOMPARE(s.active().size(), 2);   // Anna and Guest
    }

    void merge() {
        QTemporaryDir dir;
        UserStore s(dir.path());
        s.load();
        QString e;
        QVERIFY(s.add("C. André Ohlin", "Ohlin group", nullptr, &e));
        QVERIFY(s.add("Andy", "", nullptr, &e));
        const QString a = s.folder("andy"), c = s.folder("c-andre-ohlin");
        touch(a + "/2026-12-03/film_001.csv", "andy");
        touch(a + "/2026-12-03/film_002.csv", "andy2");
        touch(a + "/2026-12-03/log.csv", "time,name\nt1,film_001\nt2,film_002\n");
        touch(a + "/methods/kbr.json", "{}");
        touch(c + "/2026-12-03/film_001.csv", "andre");
        touch(c + "/2026-12-03/log.csv", "time,name\nt0,film_001\n");
        QVERIFY2(s.merge("andy", "c-andre-ohlin", &e), qPrintable(e));
        QVERIFY(!QDir(a).exists());
        QVERIFY(QFile::exists(c + "/2026-12-03/film_002.csv"));
        QVERIFY(QFile::exists(c + "/2026-12-03/film_001_andy.csv"));   // the clash kept apart
        QVERIFY(QFile::exists(c + "/methods/kbr.json"));
        QFile f(c + "/2026-12-03/film_001.csv");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("andre"));
        QFile log(c + "/2026-12-03/log.csv");   // day logs joined
        QVERIFY(log.open(QIODevice::ReadOnly));
        QCOMPARE(log.readAll(), QByteArray("time,name\nt0,film_001\nt1,film_001\nt2,film_002\n"));
        QVERIFY(!s.find("andy"));
        QVERIFY(s.find("c-andre-ohlin")->aliases.contains("Andy"));
        UserStore s2(dir.path());
        s2.load();
        QCOMPARE(s2.users().size(), 2);   // Guest and André
        QVERIFY(!s2.merge("guest", "guest", &e));
    }

    void password() {
        QTemporaryDir dir;
        QVERIFY(!admin::hasPassword(dir.path()));
        QVERIFY(!admin::checkPassword(dir.path(), ""));
        QString e;
        QVERIFY(!admin::setPassword(dir.path(), "abc", &e));   // too short
        QVERIFY(admin::setPassword(dir.path(), "secret-1", &e));
        QVERIFY(admin::hasPassword(dir.path()));
        QVERIFY(admin::checkPassword(dir.path(), "secret-1"));
        QVERIFY(!admin::checkPassword(dir.path(), "secret-2"));
        QFile f(dir.path() + "/admin.json");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(!f.readAll().contains("secret"));   // only the salted hash
    }
};

QTEST_MAIN(TestUsers)
#include "test_users.moc"
