// The window with the instrument menu: at the start only the ports used last are asked, the others only with
// "Find instrument", the simulator runs an analysis and a run in progress asks before the menu leaves it.
#include "faketristar.h"
#include "virtualcable.h"

#include "core/session.h"
#include "gui/remote.h"
#include "gui/remoteclient.h"
#include <QMenuBar>
#include "gui/loginpage.h"
#include "gui/mainwindow.h"
#include "gui/instrumentmenu.h"
#include <QFileDialog>
#include <QLineEdit>
#include "gui/theme.h"

#include <QAbstractButton>
#include <QDir>
#include <QMessageBox>
#include <QLabel>
#include <QListWidget>
#include <QTableWidget>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QPlainTextEdit>
#include <QtTest>
#include <atomic>
#include <memory>
#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#endif
#ifdef Q_OS_UNIX
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif
#include <QElapsedTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProgressDialog>
#include <QStackedWidget>
#include <QProcess>
#include <vector>

using namespace sorb;

class TestWindow : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    int m_n = 0;
    QString ini() {
        const QString f = m_dir.filePath(QStringLiteral("s%1.ini").arg(++m_n));
        QSettings(f, QSettings::IniFormat).setValue("users/sign_in", false);
        return f;
    }
    MainWindow* window() { return window(ini(), m_dir.filePath("data")); }
    static MainWindow* window(const QString& ini, const QString& data) {
        auto* w = new MainWindow(ini, data);
        w->takeUpRuns();   // as main does
        w->show();
        return w;
    }
    static QPushButton* connectButton(MainWindow& w) { return w.findChild<QPushButton*>("connectBtn"); }
    static InstrumentMenu* instrumentMenu(MainWindow& w) { return dynamic_cast<InstrumentMenu*>(w.findChild<QComboBox*>("instrumentMenu")); }
    static void answerNextQuestion(QMessageBox::StandardButton b, int ms = 200) {
        QTimer::singleShot(ms, qApp, [b] {
            if (auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) q->button(b)->click();
        });
    }

private slots:
    void notConnectedAtTheStart() {
        std::unique_ptr<MainWindow> w(window());
        QCOMPARE(connectButton(*w)->text(), QString("Find instrument"));
        QVERIFY(!w->session()->analyser() && !w->session()->degasser());
        w->showView(1);   // the analysis page's button follows when it is shown
        for (QPushButton* b : w->findChildren<QPushButton*>("measure"))
            if (b->text().startsWith("Start")) QVERIFY2(!b->isEnabled(), qPrintable(b->text()));
    }
    void theSimulatorRuns() {
        std::unique_ptr<MainWindow> w(window());
        InstrumentMenu* menu = instrumentMenu(*w);
        QVERIFY(menu && menu->isEnabled());
        QCOMPARE(menu->currentText(), QString("TriStar 3000 + SmartPrep"));
        menu->choose("simulator");
        QVERIFY(w->session()->simulated());
        QVERIFY(!connectButton(*w)->isVisible());
        QVERIFY(w->findChild<QLabel*>("simBanner")->isVisible());
        Sample s = w->session()->newSample("SBA-15");
        s.massBefore = 0.1;
        QString e;
        QVERIFY2(w->session()->startDegas(s, 1, &e), qPrintable(e));
        QVERIFY(w->session()->degasser()->state().stations[0].busy());
        QString shownWhileAsked, asked;
        QTimer::singleShot(1300, qApp, [&] {   // (the window refreshes twice meanwhile: the menu stays on Simulator)
            shownWhileAsked = menu->currentText();
            if (auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) asked = q->text(), q->button(QMessageBox::No)->click();
        });
        menu->choose("instruments");   // a run in progress: asked, refused
        QCOMPARE(shownWhileAsked, QString("Simulator"));   // never the one asked for before the answer
        QVERIFY2(asked.contains("the points measured stay saved") && !asked.contains("marked as stopped"), qPrintable(asked));
        QVERIFY(w->session()->simulated());
        QCOMPARE(menu->key(), QString("simulator"));
        QCOMPARE(menu->currentText(), QString("Simulator"));
        w->showView(0);   // the station card shows the sample; then another page in front
        w->showView(1);
        answerNextQuestion(QMessageBox::Yes, 1300);
        menu->choose("instruments");
        QVERIFY(!w->session()->simulated());
        for (QLabel* l : w->findChildren<QLabel*>())   // the page not shown no longer shows the simulator's station (remote state)
            QVERIFY2(!l->text().contains(" · SBA-15"), qPrintable(l->objectName() + ": " + l->text()));   // (station titles: "1 · name")
        Sample saved;   // a degas without analysis points: saved as a new sample again (as the question says, nothing else)
        QVERIFY(w->session()->findSample(s.id, &saved));
        QVERIFY(saved.status != Status::Degassing && saved.status != Status::Analysing);
        QCOMPARE(menu->currentText(), QString("TriStar 3000 + SmartPrep"));
        QVERIFY(connectButton(*w)->isVisible());
        QVERIFY(!w->findChild<QLabel*>("simBanner")->isVisible());
        QVERIFY(!w->session()->analyser() && !w->session()->degasser());
    }
    // A station after its heating: gas off, then Clear, without Stop. LIBRESORB_PICTURES=folder keeps pictures
    void aSampleComesOffWhileTheStationCools() {
        Theme::apply(qobject_cast<QApplication*>(QCoreApplication::instance()), "light");
        std::unique_ptr<MainWindow> w(window());
        w->resize(1536, 864);
        w->setSimulator(true);
        Session* s = w->session();
        s->setSimSpeed(0);
        w->showView(0);
        w->selectStation(0);
        auto shown = [&](const char* name) -> QPushButton* {
            for (QPushButton* b : w->findChildren<QPushButton*>(name))
                if (b->isVisible()) return b;
            return nullptr;
        };
        auto picture = [&](const QString& name) {
            QTest::qWait(700);
            const QString dir = qEnvironmentVariable("LIBRESORB_PICTURES");
            if (!dir.isEmpty()) w->grab().save(dir + "/" + name + ".png");
        };
        Sample a = s->newSample("silica gel");
        a.massBefore = 0.1512;
        a.degas.stages = {{150, 20, 30}};
        QString e;
        QVERIFY2(s->startDegas(a, 1, &e), qPrintable(e));
        s->advanceSimulation(20 * 60);
        picture("0-soak");
        QVERIFY(shown("gasButton") && !shown("gasButton")->isEnabled());
        QVERIFY(shown("stop"));
        s->advanceSimulation(35 * 60);
        picture("1-cooling-gas-on");
        QVERIFY(!shown("stop"));
        QVERIFY(shown("gasButton")->isEnabled());
        QVERIFY(!shown("clearStation")->isEnabled());
        shown("gasButton")->click();
        picture("2-cooling-gas-off");
        QVERIFY(shown("clearStation")->isEnabled());
        s->advanceSimulation(60 * 60);
        picture("3-degassed");
        QCOMPARE(s->degasser()->state().stations[0].phase, StationPhase::Done);
        Sample b = s->newSample("alumina");
        b.massBefore = 0.2033;
        b.degas.stages = {{150, 20, 30}};
        QVERIFY2(s->startDegas(b, 2, &e), qPrintable(e));
        w->selectStation(1);
        s->advanceSimulation(20 * 60);
        QVERIFY(s->stopDegas(2, &e));
        picture("4-stopped-hot");
        shown("gasButton")->click();
        QTest::qWait(700);
        shown("clearStation")->click();
        picture("5-cleared-while-cooling");
        QCOMPARE(s->degasser()->state().stations[1].phase, StationPhase::Cool);
        QVERIFY(s->sampleOnStation(2).isEmpty());
        for (QPushButton* m : w->findChildren<QPushButton*>("measure"))
            if (m->isVisible()) QVERIFY(!m->isEnabled());
    }
    void oldSettingsStart() {   // with the former instrument menu's "Files only"
        const QString f = ini();
        QSettings(f, QSettings::IniFormat).setValue("gui/instrument_menu", "files");
        std::unique_ptr<MainWindow> w(window(f, m_dir.filePath("data")));
        QVERIFY(connectButton(*w)->isVisible() && !w->session()->simulated());
    }
    // The simulator is chosen only by hand: never at the start, also when it was used last; the instruments used last are asked
    void theSimulatorIsNotKept() {
        const QString f = ini();
        QSettings(f, QSettings::IniFormat).setValue("gui/instrument_menu", "simulator");   // kept by an older version
        {
            std::unique_ptr<MainWindow> w(window(f, m_dir.filePath("data")));
            QVERIFY(!w->session()->simulated());
            QCOMPARE(instrumentMenu(*w)->key(), QString("instruments"));
            instrumentMenu(*w)->choose("simulator");
            QVERIFY(w->session()->simulated());
        }
        const QString port = m_dir.filePath("port-kept");   // a file, not a serial port: opened, nothing is sent
        QFile file(port);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QSettings(f, QSettings::IniFormat).setValue("instruments/tristar", port);
        std::unique_ptr<MainWindow> w(window(f, m_dir.filePath("data")));
        QVERIFY(!w->session()->simulated());
        QCOMPARE(instrumentMenu(*w)->key(), QString("instruments"));
        QVERIFY(connectButton(*w)->isVisible());
        w->lookForInstruments();   // as main does
        QVERIFY(w->session()->analyser() && !w->session()->simulated());
        QCOMPARE(instrumentMenu(*w)->currentText(), QString("TriStar 3000 + SmartPrep"));
    }
    void theMenuNeverKeepsTheSimulator() {   // the shared control itself, whatever the program does with it
        InstrumentMenu m({{"a", "A"}, {"b", "B"}, {"simulator", "Simulator"}});
        QStringList kept;
        m.remember = [&](const QString& k) { kept << k; };
        m.restore("simulator");
        QCOMPARE(m.key(), QString("a"));
        m.choose("b");
        m.choose("simulator");
        QCOMPARE(m.key(), QString("simulator"));
        QCOMPARE(kept, QStringList{"b"});
        m.select("simulator");
        QCOMPARE(kept, QStringList{"b"});
    }
    void everyControlHasACommand() {
        std::unique_ptr<MainWindow> w(window());
        const QStringList none = w->remote()->uncovered();
        QVERIFY2(none.isEmpty(), qPrintable(none.join("\n")));
    }
#ifdef Q_OS_LINUX
    // Three devices on pseudo-terminals: the SmartPrep's port used last, one never used, one that does not answer.
    // Before "Find instrument" nothing may arrive at a port not used before.
    void noUnknownPortIsAskedAtTheStart_data() {
        QTest::addColumn<bool>("known");
        QTest::newRow("no port known") << false;
        QTest::newRow("one port known") << true;
    }
    void noUnknownPortIsAskedAtTheStart() {
        QFETCH(bool, known);
        struct Pty {
            int fd = -1;
            QString name;
            QByteArray got, reply;
        } p[3];
        for (Pty& x : p) {
            x.fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
            QVERIFY(x.fd >= 0 && !grantpt(x.fd) && !unlockpt(x.fd));
            x.name = QString::fromLocal8Bit(ptsname(x.fd));
        }
        p[2].reply = "0451;";   // a SmartPrep's serial number
        QTimer device;
        QObject::connect(&device, &QTimer::timeout, [&p] {
            for (Pty& x : p) {
                char b[256];
                const ssize_t n = ::read(x.fd, b, sizeof b);
                if (n <= 0) continue;
                x.got += QByteArray(b, int(n));
                if (!x.reply.isEmpty()) QCOMPARE(::write(x.fd, x.reply.constData(), size_t(x.reply.size())), ssize_t(x.reply.size()));
            }
        });
        device.start(20);
        qputenv("LIBRESORB_PORTS", QStringList{p[0].name, p[1].name, p[2].name}.join(';').toLocal8Bit());
        const QString f = ini();
        if (known) QSettings(f, QSettings::IniFormat).setValue("instruments/tristar", p[0].name);
        std::unique_ptr<MainWindow> w(window(f, m_dir.filePath("ports" + QString::number(known))));
        w->lookForInstruments();   // as main does at the start
        QTest::qWait(2500);
        QCOMPARE(!p[0].got.isEmpty(), known);
        QVERIFY2(p[1].got.isEmpty() && p[2].got.isEmpty(), "a port not used before was asked at the start");
        QCOMPARE(w->findChild<QLabel*>("link")->text(), QString("Not connected."));
        QCOMPARE(connectButton(*w)->text(), QString("Find instrument"));
        // the click; the finder blocks, so the devices answer from another thread
        device.stop();
        std::atomic_bool stop{false};
        std::unique_ptr<QThread> t(QThread::create([&p, &stop] {
            while (!stop) {
                for (Pty& x : p) {
                    char b[256];
                    const ssize_t n = ::read(x.fd, b, sizeof b);
                    if (n <= 0) continue;
                    x.got += QByteArray(b, int(n));
                    if (!x.reply.isEmpty() && ::write(x.fd, x.reply.constData(), size_t(x.reply.size())) < 0) return;
                }
                QThread::msleep(10);
            }
        }));
        t->start();
        QTimer closer;   // a warning would block
        QObject::connect(&closer, &QTimer::timeout, [] { if (auto* q = QApplication::activeModalWidget()) q->close(); });
        closer.start(300);
        connectButton(*w)->click();
        stop = true;
        t->wait();
        const QStringList ports = w->findChild<QLabel*>("link")->toolTip().split('\n');
        for (Pty& x : p) {
            QVERIFY(!x.got.isEmpty());
            ::close(x.fd);
        }
        qunsetenv("LIBRESORB_PORTS");
        QCOMPARE(ports.size(), 4);
        QVERIFY2(ports[1].startsWith(p[0].name + ": no answer") && ports[2].startsWith(p[1].name + ": no answer") && ports[3] == p[2].name + ": SmartPrep", qPrintable(ports.join('|')));
        QCOMPARE(QSettings(f, QSettings::IniFormat).value("instruments/smartprep").toString(), p[2].name);
    }
#endif
    // Every dialog, opened as from the window: each control has a name for `dialog NAME`; a password is never in the answer
    void everyDialogControlHasAName() {
        std::unique_ptr<MainWindow> w(window());
        QStringList seen, bad;
        const QString secret = "s3cret-word";
        int opened = 0;   // each time another "Change…" of the administration
        QVector<QPushButton*> change;
        QTimer t;
        const QString shots = qEnvironmentVariable("LIBRESORB_DIALOG_SHOTS");
        connect(&t, &QTimer::timeout, [&] {
            QWidget* d = QApplication::activeModalWidget();
            if (!d) return;
            const auto look = [&](const QString& part) {
                for (auto* e : d->findChildren<QLineEdit*>()) if (e->echoMode() != QLineEdit::Normal) e->setText(secret);
                seen << d->windowTitle();
                if (!shots.isEmpty()) d->grab().save(shots + '/' + d->windowTitle().remove(' ').remove('?') + part + ".png");
                if (!qobject_cast<QFileDialog*>(d)) bad << w->remote()->unnamed(d);
                const QByteArray a = QJsonDocument(w->remote()->shown(d)).toJson();
                if (a.contains(secret.toUtf8())) bad << d->windowTitle() + ": the password is in the answer";
            };
            look(QString::number(seen.size()));
            if (d->windowTitle() == "Administration" && opened < 6 && ++opened % 2) {   // looked at once, a dialog on top, closed
                change.clear();
                for (auto* b : d->findChildren<QPushButton*>())
                    if (b->text().startsWith("Change")) change << b;
                if (opened / 2 < change.size()) {
                    QPushButton* b = change[opened / 2];
                    return QTimer::singleShot(0, b, [b] { b->click(); });   // seen by the next tick
                }
            }
            d->close();
        });
        t.start(150);
        w->session()->setUser("Admin", "guest", true);
        for (int i = 0; i < 5; ++i) w->openAdmin(i);
        w->openMethodEditor();
        w->findChild<LoginPage*>()->askNewUser();
        w->findChild<LoginPage*>()->askAdministrator();
        w->exportPdf();
        w->exportCsv();
        w->chooseCalibration();
        w->reportProblem();
        t.stop();
        qInfo("%s", qPrintable(seen.join(", ")));
        for (const char* n : {"Administration", "Administrator password", "Analysis method", "New user", "Administrator", "TriStar calibration file", "Report a problem"})
            QVERIFY2(seen.contains(n), n);
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join("\n")));
        for (auto* l : w->findChildren<QLabel*>()) QVERIFY(!l->text().contains(secret));
    }
    // Each export opens its dialog and writes the file chosen there
    void exportsWritten() {
        std::unique_ptr<MainWindow> w(window(ini(), m_dir.filePath("export-data")));
        w->openSampleFile(QFileInfo(QDir(QFINDTESTDATA("../resources/examples")).entryInfoList({"*.json"}, QDir::Files).value(0)).filePath());
        w->showView(2);
        QVERIFY(!w->session()->samples().isEmpty());
        w->selectResult(w->session()->samples().first().id, 0);
        QString file;
        QStringList titles;
        QTimer t;
        connect(&t, &QTimer::timeout, [&] {
            auto* d = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!d) return;
            titles << d->windowTitle();
            d->findChild<QLineEdit*>()->setText(file);
            QMetaObject::invokeMethod(d, "accept");
        });
        t.start(100);
        const auto written = [&](const char* name, void (MainWindow::*save)()) {
            file = m_dir.filePath(name);
            (w.get()->*save)();
            QFile f(file);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const QByteArray csv = written("out.csv", &MainWindow::exportCsv), pdf = written("out.pdf", &MainWindow::exportPdf);
        t.stop();
        if (qEnvironmentVariableIsSet("LIBRESORB_DIALOG_SHOTS")) QFile::copy(m_dir.filePath("out.pdf"), qEnvironmentVariable("LIBRESORB_DIALOG_SHOTS") + "/out.pdf");
        QCOMPARE(titles.size(), 2);
        QVERIFY(csv.contains("BET surface area,") && csv.contains("quantity adsorbed (cm3 STP per g sample)"));
        QVERIFY(pdf.startsWith("%PDF") && pdf.size() > 5000);
    }
    // The administrator's password set, typed wrong and typed right: in no log, neither on the screen nor in the data folder
    void passwordInNoLog() {
        const QString data = m_dir.filePath("password-data"), secret = "secret-word-71", wrong = "wrong-word-72";
        std::unique_ptr<MainWindow> w(window(ini(), data));
        auto* page = w->findChild<LoginPage*>();
        page->reload(data, "TriStar 3000 and SmartPrep");
        int asked = 0, ticks = 0;
        QTimer t;
        connect(&t, &QTimer::timeout, [&] {
            auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!d) return;
            if (++ticks > 20) return d->reject();
            ++asked;
            for (auto* e : d->findChildren<QLineEdit*>()) e->setText(asked == 2 ? wrong : secret);
            d->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        t.start(100);
        page->askAdministrator();   // sets it
        page->askAdministrator();   // wrong, then right
        t.stop();
        QCOMPARE(asked, 3);
        QVERIFY(admin::checkPassword(data, secret));
        QVERIFY(w->session()->isAdmin());
        w->session()->problem("a note");
        for (auto* e : w->findChildren<QPlainTextEdit*>()) QVERIFY(!e->toPlainText().contains(secret) && !e->toPlainText().contains(wrong));
        int files = 0;
        QDirIterator it(data, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            QFile f(it.next());
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QByteArray all = f.readAll();
            QVERIFY2(!all.contains(secret.toUtf8()) && !all.contains(wrong.toUtf8()), qPrintable(f.fileName()));
            ++files;
        }
        QVERIFY(files >= 2);   // the password's hash and the usage log
    }
    // a socket helper of the main thread: one command, its answer, the window's loop turning meanwhile
    static QJsonObject ask(QLocalSocket& s, const QByteArray& line, int ms = 8000) {
        s.write(line + '\n'), s.flush();
        QElapsedTimer t;
        t.start();
        while (!s.canReadLine() && t.elapsed() < ms && s.state() == QLocalSocket::ConnectedState) QApplication::processEvents(QEventLoop::AllEvents, 20), s.waitForReadyRead(5);
        return QJsonDocument::fromJson(s.readLine()).object();
    }
    static QByteArray line(const QStringList& a, const QString& cwd) {
        return QJsonDocument(QJsonObject{{"cmd", a[0]}, {"args", QJsonArray::fromStringList(a.mid(1))}, {"cwd", cwd}}).toJson(QJsonDocument::Compact);
    }
    void theSocketIsPrivate() {
#ifdef Q_OS_UNIX
        qunsetenv("LIBRESORB_REMOTE");
        QString e;
        const QString name = sorbSocketName(&e, true);
        const QString dir = QFileInfo(name).absolutePath();
        struct stat st;
        QVERIFY2(dir.endsWith("libresorb-" + QString::number(::getuid())) && ::lstat(QFile::encodeName(dir).constData(), &st) == 0 && S_ISDIR(st.st_mode) &&
                     st.st_uid == ::getuid() && (st.st_mode & 077) == 0, qPrintable(name + e));
        QTemporaryDir tmp;
        QDir(tmp.path()).mkpath("open/sub"), QDir(tmp.path()).mkpath("private");
        QFile::setPermissions(tmp.filePath("open"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther | QFileDevice::ExeOther);
        QFile::setPermissions(tmp.filePath("private"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QVERIFY(QFile::link(tmp.filePath("open/sub"), tmp.filePath("private/link")));
        qputenv("LIBRESORB_REMOTE", QFile::encodeName(tmp.filePath("open/sock")));
        QVERIFY2(Remote::socketName().isEmpty(), "a folder others may read is refused");
        qputenv("LIBRESORB_REMOTE", QFile::encodeName(tmp.filePath("private/link/../sock")));   // checked as private/, it would be open/
        QVERIFY2(Remote::socketName().isEmpty(), qPrintable("a link and .. out of the private folder are refused: " + Remote::socketName()));
        qputenv("LIBRESORB_REMOTE", QFile::encodeName(tmp.filePath("private/sock")));
        QCOMPARE(Remote::socketName(), QFileInfo(tmp.filePath("private")).canonicalFilePath() + "/sock");
        {   // a socket left by a program that crashed is cleaned away; anything else at the name is left, and refused
            const QByteArray at = QFile::encodeName(Remote::socketName());
            const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
            sockaddr_un addr{};
            addr.sun_family = AF_UNIX;
            std::strncpy(addr.sun_path, at.constData(), sizeof addr.sun_path - 1);
            QVERIFY(fd >= 0 && ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0);
            ::close(fd);   // bound, never listening, closed: the file stays, nobody answers
            std::unique_ptr<MainWindow> w(window());
            QString why;
            QVERIFY2(w->remote()->listen(&why), qPrintable("a stale socket is cleaned away: " + why));
        }
        {
            QFile f(tmp.filePath("private/sock"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            std::unique_ptr<MainWindow> w(window());
            QString why;
            QVERIFY2(!w->remote()->listen(&why) && why.contains("in the way"), qPrintable(why));
        }
        qunsetenv("LIBRESORB_REMOTE");
#endif
    }
    void drivenFromOutside() {
        qputenv("LIBRESORB_REMOTE", m_dir.filePath("remote").toLocal8Bit());
        std::unique_ptr<MainWindow> w(window(ini(), m_dir.filePath("remote-data")));
        QString why;
        QVERIFY2(w->remote()->listen(&why), qPrintable(why));
        {   // one window per user listens: a second one is refused and the first keeps the socket
            std::unique_ptr<MainWindow> w2(window());
            QString why2;
            QVERIFY2(!w2->remote()->listen(&why2) && why2.contains("opened first"), qPrintable(why2));
        }
        const QStringList examples = [] { QStringList l; for (const QFileInfo& f : QDir(QFINDTESTDATA("../resources/examples")).entryInfoList({"*.json"}, QDir::Files)) l << f.filePath(); return l; }();
        QStringList bad;   // the client in its own thread, as another program: a question blocks this one
        std::unique_ptr<QThread> client(QThread::create([&] {
#define CHECK(x) if (!(x)) bad << QStringLiteral(#x)
        QLocalSocket s;
        s.connectToServer(sorbSocketName());
        CHECK(s.waitForConnected(3000));
        const auto send = [&](const QStringList& a) {
            s.write(line(a, m_dir.path()) + '\n');
            while (!s.canReadLine() && s.waitForReadyRead(8000)) {}
            return QJsonDocument::fromJson(s.readLine()).object();
        };
        CHECK(send({"help"})["commands"].toArray().size() == w->remote()->commands().size());
        CHECK(!send({"nothing"})["ok"].toBool());
        for (const QString& f : examples) CHECK(send({"open", f})["ok"].toBool());
        const QJsonObject r = send({"results"});
        CHECK(r["ok"].toBool());
        CHECK(!r["settings"].toObject()["samples"].toObject()["lines"].toArray().isEmpty());
        CHECK(send({"results", "samples", r["settings"].toObject()["samples"].toObject()["lines"].toArray()[0].toString()})["ok"].toBool());
        CHECK(send({"results", "bet"})["ok"].toBool());
        CHECK(send({"results", "bet_from", "0.06"})["settings"].toObject()["bet_from"].toString().startsWith("0.06"));
        CHECK(!send({"results", "bet_from", "seven"})["ok"].toBool());
        // numbers as on the command line: a decimal comma; a comma and three digits refused as ambiguous, nothing set
        CHECK(send({"results", "bet_from", "0,07"})["settings"].toObject()["bet_from"].toString().startsWith("0.07"));
        CHECK(send({"results", "bet_from", "1,100"})["error"].toString().contains("\"1,100\" is ambiguous: write 1.1 or 1100"));
        CHECK(send({"results"})["settings"].toObject()["bet_from"].toString().startsWith("0.07"));
        CHECK(send({"results", "bet_from", "0,06"})["settings"].toObject()["bet_from"].toString().startsWith("0.06"));
        CHECK(send({"wait", "1,000"})["error"].toString().startsWith("wait: \"1,000\" is ambiguous: write 1 or 1000"));
        for (const QString x : {"nan", "abc", "-5"}) CHECK(send(QStringList{"wait", x})["error"].toString().startsWith(QString("wait: \"%1\"").arg(x)));
        CHECK(!send({"values"})["values"].toArray().isEmpty());
        CHECK(send({"results", "nldft"})["ok"].toBool());
        CHECK(send({"state"})["result_tab"].toString() == "nldft");
        CHECK(!send({"values"})["values"].toArray().isEmpty());
        CHECK(send({"export", "a.csv"})["ok"].toBool());
        CHECK(!send({"export", "a.csv"})["ok"].toBool());   // exists
        CHECK(send({"export", "a.csv", "--replace"})["ok"].toBool());
        CHECK(send({"report", "a.pdf"})["ok"].toBool());
        CHECK(send({"picture", "a.png"})["ok"].toBool());
        CHECK(!send({"simulator", "maybe"})["ok"].toBool());
        CHECK(send({"simulator", "on"})["simulator"].toBool());
        CHECK(send({"state"})["connection"].toString() == "Simulator");
        // one command at a time: the second of two sent at once is refused while the first is carried out
        s.write(line({"analysis", "port", "2"}, m_dir.path()) + '\n' + line({"degas", "station", "2"}, m_dir.path()) + '\n');
        QList<QJsonObject> two;
        while (two.size() < 2 && (s.canReadLine() || s.waitForReadyRead(8000))) while (s.canReadLine()) two << QJsonDocument::fromJson(s.readLine()).object();
        CHECK(two.size() == 2 && two[0]["error"].toString().contains("Another command") && two[1]["analysis_port_selected"].toInt() == 2);
        // a degas in the simulator, started and stopped as with the window's buttons; the question of Stop answered from outside
        CHECK(send({"degas", "station", "3"})["degas_station_selected"].toInt() == 3);
        { const QJsonObject n = send({"degas", "name", "Alumina"}); if (n["settings"].toObject()["name"].toString() != "Alumina") bad << "name: " + QString::fromUtf8(QJsonDocument(n).toJson(QJsonDocument::Compact)); }
        CHECK(send({"degas", "mass_g", "2,500"})["error"].toString().contains("\"2,500\" is ambiguous"));
        CHECK(send({"degas", "mass_g", "0.1"})["ok"].toBool());
        const QJsonObject started = send({"degas", "start-degas"});
        if (!started["ok"].toBool()) bad << "start-degas: " + QString::fromUtf8(QJsonDocument(started).toJson(QJsonDocument::Compact));
        CHECK(started["runs_in_progress"].toInt() == 1 && started["busy"].toBool());
        const QJsonObject stop = send({"degas", "stop"});
        CHECK(!stop["ok"].toBool() && stop["choices"].toArray().contains("dialog yes"));
        CHECK(send({"dialog", "yes"})["runs_in_progress"].toInt() == 0);
        CHECK(send({"wait", "5"})["ok"].toBool());   // nothing runs: at once
        // the method sheet: every control in it has a name
        CHECK(send({"menu", "methods/analysis-method-of-the-selected-port"})["ok"].toBool());
        const QJsonObject d = send({"dialog"});
        for (const QString& k : d["settings"].toObject().keys()) CHECK(!k.isEmpty() && !k.startsWith('-'));
        CHECK(!send({"signout"})["ok"].toBool());   // a dialog is open
        CHECK(send({"state"})["dialog"].toString() == d["dialog"].toString());   // state comes at any time
        // one command at a time over a dialog, too: of two answers sent at once only the first is taken
        s.write(line({"dialog", "close"}, m_dir.path()) + '\n' + line({"dialog", "close"}, m_dir.path()) + '\n');
        QList<QJsonObject> closes;
        while (closes.size() < 2 && (s.canReadLine() || s.waitForReadyRead(8000))) while (s.canReadLine()) closes << QJsonDocument::fromJson(s.readLine()).object();
        CHECK(closes.size() == 2 && closes[0]["error"].toString().contains("Another command") && closes[1]["ok"].toBool());
        CHECK(!send({"state"}).contains("dialog"));
        // a run, and the program's question answered from outside
        QMetaObject::invokeMethod(w.get(), [&] {
            Sample x = w->session()->newSample("Alumina");
            x.massBefore = 0.1;
            QString e;
            w->session()->startDegas(x, 1, &e);
        }, Qt::BlockingQueuedConnection);
        CHECK(send({"state"})["busy"].toBool());
        QElapsedTimer t;
        t.start();
        const QJsonObject wt = send({"wait", "1"});   // answers after a second: the run goes on
        CHECK(!wt["ok"].toBool() && wt["error"].toString().contains("still in progress") && t.elapsed() >= 900 && t.elapsed() < 4000);
        CHECK(!send({"wait", "soon"})["ok"].toBool());
        const QJsonObject ask = send({"simulator", "off"});
        CHECK(!ask["ok"].toBool() && ask["choices"].toArray().contains("dialog no"));
        CHECK(!send({"results"})["ok"].toBool());   // the question first
        CHECK(send({"dialog", "no"})["simulator"].toBool());
        // files: never through a link; a new file gets the usual mode, a replaced one keeps its own
#ifndef Q_OS_WIN   // (QFile::link makes a shortcut there, not a link)
        {
            QFile a(m_dir.filePath("a.csv"));
            const QByteArray before = a.open(QIODevice::ReadOnly) ? a.readAll() : QByteArray();
            a.close();
            CHECK(!before.isEmpty() && QFile::link(m_dir.filePath("a.csv"), m_dir.filePath("other.csv")) && QFileInfo(m_dir.filePath("other.csv")).isSymLink());
            const QJsonObject l = send({"export", "other.csv", "--replace"});
            CHECK(!l["ok"].toBool() && l["error"].toString().contains("link to another file"));
            CHECK(a.open(QIODevice::ReadOnly) && a.readAll() == before);   // the file it points to as it was
        }
#endif
#ifdef Q_OS_LINUX
        const mode_t mask = ::umask(0);
        ::umask(mask);
        struct stat st;
        CHECK(send({"export", "b.csv"})["ok"].toBool() && ::stat(QFile::encodeName(m_dir.filePath("b.csv")).constData(), &st) == 0 && (st.st_mode & 07777) == (0666 & ~mask));
        QFile::setPermissions(m_dir.filePath("b.csv"), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        CHECK(send({"export", "b.csv", "--replace"})["ok"].toBool() && ::stat(QFile::encodeName(m_dir.filePath("b.csv")).constData(), &st) == 0 && (st.st_mode & 07777) == 0600);
#endif
        s.write(QByteArray((1 << 20) + 10, 'x'));   // too long: said once
        while (!s.canReadLine() && s.waitForReadyRead(8000)) {}
        CHECK(s.readLine().contains("too long"));
#undef CHECK
        }));
        QEventLoop loop;
        connect(client.get(), &QThread::finished, &loop, &QEventLoop::quit);
        client->start();
        loop.exec();
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join("\n")));
        {   // at most 8 connections at once
            std::vector<std::unique_ptr<QLocalSocket>> many;
            for (int i = 0; i < 9; ++i) {
                many.emplace_back(new QLocalSocket);
                many.back()->connectToServer(sorbSocketName());
                QVERIFY(many.back()->waitForConnected(3000));
                for (int k = 0; k < 5; ++k) QApplication::processEvents(QEventLoop::AllEvents, 10);
            }
            QElapsedTimer t;
            t.start();
            while (!many.back()->canReadLine() && t.elapsed() < 3000) QApplication::processEvents(QEventLoop::AllEvents, 20), many.back()->waitForReadyRead(5);
            QVERIFY(many.back()->readLine().contains("Too many connections"));
            QVERIFY(ask(*many[7], line({"state"}, m_dir.path()))["ok"].toBool());
        }
        for (int k = 0; k < 20; ++k) QApplication::processEvents(QEventLoop::AllEvents, 10);   // the 9 gone
        {   // the 10 s for a whole command run on over parts of it: a sender of a byte now and then is dropped all the same
            QLocalSocket slow;
            slow.connectToServer(sorbSocketName());
            QElapsedTimer t;
            t.start();
            bool at9 = false;
            for (qint64 next = 0; slow.state() == QLocalSocket::ConnectedState && t.elapsed() < 15000;) {
                if (t.elapsed() >= next) slow.write(next ? " " : "{\"cmd\":"), slow.flush(), next += 2000;
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                if (t.elapsed() >= 9500 && t.elapsed() < 9900) at9 = at9 || slow.state() == QLocalSocket::ConnectedState;
            }
            QVERIFY2(at9 && slow.state() != QLocalSocket::ConnectedState && t.elapsed() < 12000, qPrintable(QString("dropped after %1 ms").arg(t.elapsed())));
        }
        {   // the command-line program: 0 done, 2 no window
            const auto cli = [&](const QStringList& a, const QByteArray& name) {
                QProcess p;
                QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
                env.insert("LIBRESORB_REMOTE", QString::fromLocal8Bit(name));
                p.setProcessEnvironment(env);
                p.start(CLI_PATH, QStringList{"--remote"} + a);
                QElapsedTimer t;
                t.start();
                while (p.state() != QProcess::NotRunning && t.elapsed() < 15000) QApplication::processEvents(QEventLoop::AllEvents, 20);
                return qMakePair(p.exitCode(), QJsonDocument::fromJson(p.readAllStandardOutput()).object());
            };
            const auto there = cli({"state"}, m_dir.filePath("remote").toLocal8Bit());
            QVERIFY2(there.first == 0 && there.second.contains("signed_in"), qPrintable(QString::number(there.first)));
            QCOMPARE(cli({"state"}, m_dir.filePath("nobody").toLocal8Bit()).first, 2);
        }
        qunsetenv("LIBRESORB_REMOTE");
    }
    // commands given straight to the window's remote (no connection: nobody to answer)
    QJsonObject command(MainWindow& w, const QStringList& a) {
        return w.remote()->handle(QJsonObject{{"cmd", a[0]}, {"args", QJsonArray::fromStringList(a.mid(1))}, {"cwd", m_dir.path()}});
    }
    static void settleDown() { for (int k = 0; k < 10; ++k) QApplication::processEvents(QEventLoop::AllEvents, 10); }
    // a command taken, carried out a moment later: only if the same dialog (or none) is still in front and the window is not closing
    void remoteActsOnlyAsGiven() {
        std::unique_ptr<MainWindow> w(window());
        QDialog a(w.get()), b(w.get());
        a.setWindowTitle("A"), b.setWindowTitle("B");
        a.setModal(true), a.show();
        QCOMPARE(QApplication::activeModalWidget(), static_cast<QWidget*>(&a));
        QVERIFY(command(*w, {"dialog", "close"}).isEmpty());   // promised
        QVERIFY(command(*w, {"dialog", "close"})["error"].toString().contains("Another command"));
        b.setModal(true), b.show();   // another dialog in front before it is carried out
        settleDown();
        QVERIFY2(a.isVisible() && b.isVisible(), "nothing closed: the dialog in front is not the one given");
        b.close(), a.close();
        settleDown();
        QVERIFY(command(*w, {"degas", "station", "3"}).isEmpty());
        settleDown();
        QCOMPARE(command(*w, {"state"})["degas_station_selected"].toInt(), 3);
        QVERIFY(command(*w, {"degas", "station", "2"}).isEmpty());
        const bool quits = qApp->quitOnLastWindowClosed();
        qApp->setQuitOnLastWindowClosed(false);
        QVERIFY(w->close());   // before it is carried out (as by the title bar)
        settleDown();
        qApp->setQuitOnLastWindowClosed(quits);
        const QJsonObject st = command(*w, {"state"});
        QVERIFY(st["closing"].toBool());
        QCOMPARE(st["degas_station_selected"].toInt(), 3);   // not carried out
        QCOMPARE(command(*w, {"degas", "station", "1"})["error"].toString(), QString("closing"));
    }
    // admin TAB: a TAB that is not a whole number is refused (it opened the first tab)
    void remoteAdminTabChecked() {
        std::unique_ptr<MainWindow> w(window());
        w->m_session->setUser("Administrator", "admin", true);
        for (const QString& bad : {"abc", "1,5", "0", ""}) {
            const QJsonObject r = command(*w, {"admin", bad});
            QVERIFY2(r["error"].toString().contains("TAB") && r["error"].toString().contains(bad), qPrintable(bad + ": " + QJsonDocument(r).toJson()));
        }
        w->m_session->clearUser();
    }
    // numbers through the remote: checked before anything is done; a decimal comma in a stage is saved as the number
    void remoteNumbersCheckedFirst() {
        std::unique_ptr<MainWindow> w(window(ini(), m_dir.filePath("numbers-data")));
        w->showView(0);
        settleDown();
        // a mass that is not a number (NaN, inf, a word) is refused; the mass typed before stays
        w->m_dgMass->setText("0.25");
        for (const QString& bad : {"NaN", "inf", "abc", "1234.5"}) {
            const QJsonObject r = command(*w, {"degas", "mass_g", bad});
            QVERIFY2(!r["ok"].toBool() && r["error"].toString().contains(bad), qPrintable(bad + ": " + QJsonDocument(r).toJson()));
            settleDown();
            QCOMPARE(w->m_dgMass->text(), QString("0.25"));
        }
        QVERIFY(command(*w, {"degas", "mass_g", "0,5"}).isEmpty());
        settleDown();
        QCOMPARE(w->m_dgMass->text(), QString("0.5"));
        // a stage with a decimal comma is read as the number (it was saved as 0); one that is not a number is refused
        QVERIFY(command(*w, {"degas", "stages", "1", "3", "2,5"}).isEmpty());
        settleDown();
        QVector<sorb::DegasStage> st;
        QVERIFY(w->stagesRead(&st));
        QCOMPARE(st.value(0).soak, 2.5);
        const QJsonObject nan = command(*w, {"degas", "stages", "1", "3", "nan"});
        QVERIFY2(nan["error"].toString().contains("not a number"), qPrintable(QJsonDocument(nan).toJson()));
        QVERIFY(command(*w, {"degas", "stages", "1", "3", "1,500"})["error"].toString().contains("ambiguous"));
        settleDown();
        QCOMPARE(w->m_dgStages->item(0, 2)->text(), QString("2,5"));
        // an ambiguous row or column is refused as such, the table named
        for (const QStringList& rc : {QStringList{"1,000", "1"}, QStringList{"1", "1,000"}}) {
            const QJsonObject e = command(*w, QStringList{"degas", "stages"} + rc + QStringList{"60"});
            QVERIFY2(e["error"].toString().startsWith("stages: \"1,000\" is ambiguous: write 1 or 1000"), qPrintable(QJsonDocument(e).toJson()));
        }
        settleDown();
        // typed in the window: "2,500" refused as ambiguous (as --stages), not "enter numbers"
        {
            const QString before = w->m_dgStages->item(0, 0)->text();
            w->m_dgStages->item(0, 0)->setText("2,500");
            QVector<sorb::DegasStage> typed;
            QCOMPARE(w->stagesProblem(&typed), QString("Stage 1: \"2,500\" is ambiguous: write 2.5 or 2500"));
            w->m_dgStages->item(0, 0)->setText("abc");
            QCOMPARE(w->stagesProblem(&typed), QString("Stage 1: enter numbers."));
            w->m_dgStages->item(0, 0)->setText(before);
            QVERIFY(w->stagesProblem(&typed).isEmpty());
        }
        // a port refused: the page stays, the entries of the Degas form are kept
        w->m_dgName->setText("Alumina");
        const QJsonObject port = command(*w, {"analysis", "port", "2,500"});
        QVERIFY2(port["error"].toString().contains("port: \"2,500\" is ambiguous"), qPrintable(QJsonDocument(port).toJson()));
        QVERIFY(command(*w, {"analysis", "port", "7"})["error"].toString().contains("port"));
        QVERIFY(!command(*w, {"degas", "station", "abc"})["ok"].toBool());
        settleDown();
        QCOMPARE(w->m_views->currentIndex(), 0);
        QCOMPARE(w->m_dgName->text(), QString("Alumina"));
        QCOMPARE(w->m_dgMass->text(), QString("0.5"));
        QVERIFY(command(*w, {"analysis", "port", "2,0"}).isEmpty());   // a whole number
        settleDown();
        QCOMPARE(w->m_views->currentIndex(), 1);
        QCOMPARE(command(*w, {"state"})["analysis_port_selected"].toInt(), 2);
    }
    // compare NAME NAME: the lines are checked when it is carried out, each of them (the list may have become shorter)
    void remoteCompareAfterTheListShrank() {
        std::unique_ptr<MainWindow> w(window(ini(), m_dir.filePath("compare-data")));
        for (const QFileInfo& f : QDir(QFINDTESTDATA("../resources/examples")).entryInfoList({"*.json"}, QDir::Files)) w->openSampleFile(f.filePath());
        settleDown();
        const QJsonArray lines = command(*w, {"results"})["settings"].toObject()["samples"].toObject()["lines"].toArray();
        QVERIFY(lines.size() >= 3);
        QVERIFY(command(*w, {"results", "compare", lines.last().toString(), lines.first().toString()}).isEmpty());   // the larger index first
        const auto x = w->remote()->m_acts.last();
        delete w->m_results->takeItem(w->m_results->count() - 1);   // before it is carried out
        settleDown();
        QVERIFY(x->done);
        QCOMPARE(x->result["error"].toString(), QString("The list of samples changed."));
    }
    // a button taken is pressed only if it is still shown and possible when the command is carried out
    void remoteButtonChangedMeanwhile() {
        std::unique_ptr<MainWindow> w(window());
        QWidget* page = w->m_views->widget(0);
        w->showView(0);
        QString name;
        QPointer<QAbstractButton> b;
        for (const auto& v : command(*w, {"degas"})["buttons"].toArray()) {   // one that is carried out as an act (not a file name)
            if (!command(*w, {"degas", v.toString()}).isEmpty()) continue;
            name = v.toString();
            for (const auto& c : w->remote()->controls(page)) if (c.name == name) b = qobject_cast<QAbstractButton*>(c.w);
            break;
        }
        QVERIFY(b && !name.isEmpty());
        int pressed = 0;
        connect(b.data(), &QAbstractButton::clicked, this, [&] { ++pressed; });
        auto x = w->remote()->m_acts.last();
        b->hide();
        settleDown();
        QCOMPARE(x->result["error"].toString(), name + ": gone");
        b->show();
        QVERIFY(command(*w, {"degas", name}).isEmpty());
        x = w->remote()->m_acts.last();
        w->showView(1);   // another page
        settleDown();
        QCOMPARE(x->result["error"].toString(), name + ": gone");
        w->showView(0);
        QVERIFY(command(*w, {"degas", name}).isEmpty());
        x = w->remote()->m_acts.last();
        b->setEnabled(false);
        settleDown();
        QVERIFY2(x->result["error"].toString().startsWith(name + ": not possible now"), qPrintable(x->result["error"].toString()));
        b->setEnabled(true);
        QCOMPARE(pressed, 0);
    }
    // a wait that ends while a command of the same connection is still carried out: the connection's clock stays off until
    // that command is answered (else a command longer than 10 s would lose its connection)
    void remoteWaitEndsDuringACommand() {
        qputenv("LIBRESORB_REMOTE", m_dir.filePath("remote-wait").toLocal8Bit());
        std::unique_ptr<MainWindow> w(window(ini(), m_dir.filePath("wait-data")));
        QString why;
        QVERIFY2(w->remote()->listen(&why), qPrintable(why));
        QVERIFY(w->setSimulator(true));
        Sample s = w->session()->newSample("Alumina");
        s.massBefore = 0.1;
        QString e;
        QVERIFY2(w->session()->startDegas(s, 1, &e), qPrintable(e));
        QLocalSocket c;
        c.connectToServer(sorbSocketName());
        QVERIFY(c.waitForConnected(3000));
        QElapsedTimer t;
        t.start();
        QLocalSocket* srv = nullptr;
        while (!srv && t.elapsed() < 3000) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            const auto all = w->remote()->m_server->findChildren<QLocalSocket*>();
            if (!all.isEmpty()) srv = all.first();
        }
        QVERIFY(srv);
        c.write(line({"wait", "0.3"}, m_dir.path()) + '\n'), c.flush();
        t.restart();
        while (!w->remote()->waitsOn(srv) && t.elapsed() < 3000) QApplication::processEvents(QEventLoop::AllEvents, 20);
        QVERIFY(w->remote()->waitsOn(srv));
        QTimer* clock = srv->findChild<QTimer*>(QStringLiteral("wait"));
        QVERIFY(clock && !clock->isActive());
        bool waitAnswered = false, clockRan = true;
        w->remote()->m_from = srv;   // a command of this connection, carried out for a second and a half
        QVERIFY(w->remote()->act([&] {
            QElapsedTimer in;
            in.start();
            while (in.elapsed() < 1500) QApplication::processEvents(QEventLoop::AllEvents, 20), c.waitForReadyRead(5);
            waitAnswered = c.canReadLine();
            clockRan = clock->isActive() || srv->property("deadline").isValid();
            return QJsonObject();
        }).isEmpty());
        t.restart();
        QJsonObject waited, done;
        while (done.isEmpty() && t.elapsed() < 8000) {
            QApplication::processEvents(QEventLoop::AllEvents, 20), c.waitForReadyRead(5);
            while (c.canReadLine()) (waited.isEmpty() ? waited : done) = QJsonDocument::fromJson(c.readLine()).object();
        }
        QVERIFY(waitAnswered);
        QVERIFY(waited["error"].toString().contains("still in progress"));
        QVERIFY2(!clockRan, "the clock ran while a command of the connection was carried out");
        QVERIFY(done["ok"].toBool());
        QVERIFY(clock->isActive());   // answered: the clock again
        qunsetenv("LIBRESORB_REMOTE");
    }
    // while an import shows its progress, the dialog can be looked at and stopped from outside, as with Stop in the window.
    // (a real folder import is over before its progress shows; this act runs as importFiles does, a file at a time)
    void remoteStopsAnImport() {
        std::unique_ptr<MainWindow> w(window());
        Remote* r = w->remote();
        r->m_from = nullptr;
        int reached = 0;
        bool canceled = false;
        QVERIFY(r->act([&] {
            QProgressDialog p("Importing sample files…", "Stop", 0, 400, w.get());
            p.setWindowModality(Qt::WindowModal);
            p.setMinimumDuration(0);
            for (reached = 0; reached < 400; ++reached) {
                p.setValue(reached);
                if (p.wasCanceled()) break;
                QThread::msleep(5);
            }
            canceled = p.wasCanceled();
            return QJsonObject{{"ok", true}, {"files", reached}};
        }).isEmpty());
        const auto x = r->m_acts.last();
        QJsonObject looked, other, stopped;
        QTimer::singleShot(300, qApp, [&] {
            looked = command(*w, {"dialog"});
            other = command(*w, {"dialog", "stop"});   // pressing its button is another command: refused
            stopped = command(*w, {"dialog", "close"});
        });
        QElapsedTimer t;
        t.start();
        while (!x->sent && t.elapsed() < 8000) QApplication::processEvents(QEventLoop::AllEvents, 20);
        QVERIFY(x->sent);
        QVERIFY2(canceled && reached < 400, qPrintable(QString::number(reached)));
        QVERIFY(looked["ok"].toBool() && !looked["dialog"].isUndefined());
        QVERIFY2(other["error"].toString().contains("Another command"), qPrintable(QJsonDocument(other).toJson()));
        QVERIFY2(stopped["ok"].toBool(), qPrintable(QJsonDocument(stopped).toJson()));
        QVERIFY(!QApplication::activeModalWidget());
    }
    // the window's own question on closing (title bar, File > Quit) is answered only at the window
    void remoteWaitsWhileTheWindowAsksAboutClosing() {
        std::unique_ptr<MainWindow> w(window());
        QVERIFY(w->setSimulator(true));
        Sample x = w->session()->newSample("Alumina");
        x.massBefore = 0.1;
        QString e;
        QVERIFY2(w->session()->startDegas(x, 1, &e), qPrintable(e));
        QJsonObject answered, state;
        bool asked = false;
        QTimer::singleShot(300, qApp, [&] {
            auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!q) return;
            asked = true;
            answered = command(*w, {"dialog", "yes"});
            state = command(*w, {"state"});
            q->button(QMessageBox::No)->click();
        });
        QVERIFY(!w->close());
        QVERIFY(asked);
        QCOMPARE(answered["error"].toString(), QString("closing"));
        QVERIFY(state["closing"].toBool());
        QVERIFY(w->isVisible());
        QVERIFY(!command(*w, {"state"}).contains("closing"));   // refused close: commands again
        QVERIFY(command(*w, {"degas", "station", "2"}).isEmpty());
        settleDown();
        QCOMPARE(command(*w, {"state"})["degas_station_selected"].toInt(), 2);
    }
    // signed out: the last user's work (kept after an automatic sign-out) is not shown through the remote
    void remoteSignedOut() {
        const QString f = ini();
        QSettings(f, QSettings::IniFormat).setValue("users/sign_in", true);
        std::unique_ptr<MainWindow> w(window(f, m_dir.filePath("signed-out")));
        QVERIFY(!command(*w, {"state"})["signed_in"].toBool());
        QCOMPARE(command(*w, {"log"})["error"].toString(), QString("Nobody is signed in."));
        QCOMPARE(command(*w, {"picture", "out-plot.png", "plot"})["error"].toString(), QString("Nobody is signed in."));
        QVERIFY(!QFileInfo::exists(m_dir.filePath("out-plot.png")));
        QVERIFY(command(*w, {"picture", "out.png"})["ok"].toBool());   // the sign-in page
        QVERIFY(QFileInfo(m_dir.filePath("out.png")).size() > 0);
    }
    void runsLeftOnTheInstrumentsAreTakenUp_data() {
        QTest::addColumn<QString>("instrument");
        QTest::addColumn<bool>("ports");
        QTest::addColumn<bool>("degas");
        QTest::addColumn<bool>("connects");
        QTest::newRow("a real run") << "TriStar 3000" << true << false << true;
        QTest::newRow("a simulated run") << "simulator" << true << false << false;
        QTest::newRow("the port is not on this computer") << "gone" << true << false << false;
        QTest::newRow("no port known") << "TriStar 3000" << false << false << false;
        QTest::newRow("a degas, the SmartPrep's port not known") << "SmartPrep" << true << true << false;
    }
    void runsLeftOnTheInstrumentsAreTakenUp() {
        QFETCH(QString, instrument);
        QFETCH(bool, ports);
        QFETCH(bool, degas);
        QFETCH(bool, connects);
        const QString f = ini(), data = m_dir.filePath(QStringLiteral("runs%1").arg(m_n));
        // a file, not a serial port: the driver keeps trying to open it, nothing is sent
        const QString port = m_dir.filePath("port");
        QFile file(port);
        QVERIFY(file.open(QIODevice::WriteOnly));
        if (instrument == "gone") QVERIFY(file.remove());
        if (ports) QSettings(f, QSettings::IniFormat).setValue("instruments/tristar", port);
        QString id;
        {
            std::unique_ptr<MainWindow> w(window(f, data));
            QVERIFY(!w->session()->analyser());   // no run left: nothing connects
            Sample s = w->session()->newSample("SBA-15");
            s.status = degas ? Status::Degassing : Status::Analysing;
            (degas ? s.degasInstrument : s.instrument) = instrument;
            (degas ? s.station : s.port) = 2;
            s.id = id = newSampleId(data);
            s.path = samplesDir(data, s.ownerSlug) + "/" + s.id + ".json";
            QDir().mkpath(samplesDir(data, s.ownerSlug));
            QVERIFY(s.save());
        }
        std::unique_ptr<MainWindow> w(window(f, data));
        QCOMPARE(w->session()->analyser() != nullptr, connects);
        if (!connects) return;
        QVERIFY(!w->session()->simulated());
        QCOMPARE(w->session()->sampleOnPort(2), id);
        QCOMPARE(connectButton(*w)->text(), QString("Find instrument"));   // still trying the port, but no answer yet
        QVERIFY(!QSettings(f, QSettings::IniFormat).contains("gui/instrument_menu"));   // the user's choice is as it was
    }

    // Whose points?: a run on the TriStar that was not started when the sample was. The dialog, clicked
    void whosePoints_data() {
        QTest::addColumn<QString>("click");
        QTest::newRow("cancel") << "Cancel";
        QTest::newRow("from it") << "Yes";
        QTest::newRow("not from it") << "No";
        QTest::newRow("the run changed meanwhile") << "changed";
    }
    void whosePoints() {
        QFETCH(QString, click);
        if (!VirtualCable::available()) QSKIP("no pseudo-terminals on this system");
        const QString a = m_dir.filePath("a"), b = m_dir.filePath("b");
        const VirtualCable cable(a, b);
        QVERIFY(cable.ok());
        FakeTriStar tri(b);
        QVERIFY(tri.open());
        tri.run = 4;
        tri.state[0] = 4;
        tri.started = QDateTime::currentDateTime().addSecs(-3600);
        tri.pts[0] << FakeTriStar::Pt{75, 3, 40} << FakeTriStar::Pt{150, 3.5f, 55};
        Theme::apply(qApp, "dark");
        const QString f = ini(), data = m_dir.filePath(QStringLiteral("whose%1").arg(m_n));
        QSettings(f, QSettings::IniFormat).setValue("instruments/tristar", a);
        Sample s;
        s.id = "2612-001", s.name = "alumina 1", s.ownerSlug = "guest", s.massBefore = 0.2;
        s.method = AnalysisMethod::betSixPoint();
        s.method.table = {TablePoint{0.1, false, {}, 0}, TablePoint{0.2, false, {}, 0}};
        s.method.p0Mode = "entered", s.method.freeSpace = "entered";
        s.port = 1, s.status = Status::Analysing, s.instrument = "TriStar 3000", s.start = tri.started.addSecs(-300);
        QDir().mkpath(samplesDir(data, s.ownerSlug));
        s.path = samplesDir(data, s.ownerSlug) + "/" + s.id + ".json";
        QVERIFY(s.save());
        std::unique_ptr<MainWindow> w(window(f, data));
        w->resize(1520, 790);
        w->showView(1);
        auto* whose = w->findChild<QPushButton*>("whosePoints");
        QVERIFY(whose);
        const auto now = [&] {
            Sample x;
            w->session()->findSample(s.id, &x);
            return x;
        };
        QTRY_VERIFY_WITH_TIMEOUT(!w->session()->analyser()->state().ports[0].uncertain.isEmpty() && now().points.size() == 2, 15000);
        if (!whose->isVisible())   // the card of port 1
            for (QLabel* l : w->findChildren<QLabel*>())
                if (l->isVisible() && l->text().startsWith("1 · alumina 1")) QTest::mouseClick(l->parentWidget(), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(whose->isVisible() && whose->isEnabled(), 5000);
        const QString shots = qEnvironmentVariable("LIBRESORB_SHOTS");
        QString asked, warned;
        bool cut = false;   // a button narrower than its text
        QTimer::singleShot(300, qApp, [&] {
            auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!q) return;
            asked = q->text();
            if (!shots.isEmpty() && click == "Cancel") {
                w->grab().save(shots + "/libresorb-whose-window.png");
                q->grab().save(shots + "/libresorb-whose-dialog.png");
            }
            if (click == "changed") {   // the link lost and another run by the time the answer comes
                tri.started = tri.started.addSecs(1200);
                tri.answer = false;
                QTest::qWait(8000);
                tri.answer = true;
                QTRY_VERIFY_WITH_TIMEOUT(w->session()->analyser()->state().connected, 15000);
                QTest::qWait(2000);
                QTimer::singleShot(500, qApp, [&] {
                    if (auto* m = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) warned = m->text(), m->accept();
                });
            }
            for (QAbstractButton* x : q->buttons()) cut = cut || x->width() < x->sizeHint().width() || x->fontMetrics().horizontalAdvance(x->text()) + 30 > x->width();
            for (QAbstractButton* x : q->buttons())
                if (x->text().remove('&') == (click == "changed" ? QString("Yes") : click)) return QTest::mouseClick(x, Qt::LeftButton);
            q->reject();
        });
        QTest::mouseClick(whose, Qt::LeftButton);
        QVERIFY2(asked.contains("alumina 1") && asked.contains("Results"), qPrintable(asked));
        QVERIFY(!cut);
        const auto signedOff = [&] { return tri.received.contains(QByteArray(1, 0x11)); };
        if (click == "Yes") {
            QTRY_VERIFY_WITH_TIMEOUT(signedOff(), 8000);
            QTRY_COMPARE_WITH_TIMEOUT(now().status, Status::Complete, 5000);
            QCOMPARE(now().points.size(), 2);
            QVERIFY(now().uncertain.isEmpty());
        } else {
            QTest::qWait(2500);
            QVERIFY(!signedOff());
            const bool moved = click == "No";
            QCOMPARE(now().points.size(), moved ? 0 : 2);
            QCOMPARE(w->session()->samples(true).size(), moved ? 2 : 1);
            QCOMPARE(whose->isVisible(), !moved);
            if (click == "changed") QVERIFY2(warned.contains("changed"), qPrintable(warned));
            if (moved) {
                w->showView(2);
                bool listed = false;
                for (auto* list : w->findChildren<QListWidget*>())
                    for (int k = 0; k < list->count(); ++k)
                        if (list->item(k)->text().startsWith("Points not from alumina 1, port 1")) listed = true, list->setCurrentRow(k);
                QVERIFY(listed);
                QTest::qWait(300);
                if (!shots.isEmpty()) w->grab().save(shots + "/libresorb-points-not-from.png");
            }
        }
        w.reset();
    }
    // File > Open sample files: a report saved as an Excel file opens; one without an isotherm says what was expected
    void opensExcelReports() {
        QByteArray b("\x09\x00\x04\x00\x00\x00\x10\x00", 8);
        auto le = [&](quint64 v, int n) { for (int i = 0; i < n; ++i) b.append(char(v >> (8 * i))); };
        auto text = [&](int r, int c, const QString& t) {
            const QByteArray l = t.toLatin1();
            le(4, 2), le(8 + l.size(), 2), le(r, 2), le(c, 2), le(0, 3), le(l.size(), 1);
            b += l;
        };
        auto number = [&](int r, int c, double v) {
            quint64 u;
            memcpy(&u, &v, 8);
            le(3, 2), le(15, 2), le(r, 2), le(c, 2), le(0, 3), le(u, 8);
        };
        text(0, 0, "Sample:"), text(0, 1, "Synthetic report");
        const QByteArray noTable = b + QByteArray("\x0a\x00\x00\x00", 4);
        text(2, 0, "Isotherm Tabular Report");
        text(3, 0, "Relative Pressure (P/Po)"), text(3, 1, "Absolute Pressure (mmHg)"), text(3, 2, QStringLiteral("Quantity Adsorbed (cm³/g STP)"));
        for (int i = 0; i < 6; ++i) number(4 + i, 0, 0.05 * (i + 1)), number(4 + i, 1, 37.5 * (i + 1)), number(4 + i, 2, 1 + 0.1 * i);
        b += QByteArray("\x0a\x00\x00\x00", 4);
        auto file = [&](const QString& name, const QByteArray& d) {
            QFile f(m_dir.filePath(name));
            if (f.open(QIODevice::WriteOnly)) f.write(d);
            return f.fileName();
        };
        std::unique_ptr<MainWindow> w(window(ini(), m_dir.filePath("reports")));
        const int before = int(w->session()->samples(false).size());
        w->openSampleFile(file("good.XLS", b));
        const QVector<Sample> after = w->session()->samples(false);
        QCOMPARE(int(after.size()), before + 1);
        QCOMPARE(after[0].name, QString("Synthetic report"));
        QCOMPARE(int(after[0].points.size()), 6);
        QString said;
        QTimer::singleShot(200, qApp, [&said] {
            if (auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                said = q->text();
                q->accept();
            }
        });
        w->openSampleFile(file("other.XLS", noTable));
        QVERIFY2(said.contains("other.XLS: no isotherm found. Expected is"), qPrintable(said));
        QCOMPARE(int(w->session()->samples(false).size()), before + 1);
    }
    // File > Open: text/CSV and AIF open as imported samples; one unit question for all files opened together; --remote asks nothing
    void opensTextAndAif() {
        auto csv = [&](const QString& name, const QString& head, double scale) {
            QString t = head + "\n";
            const double x[] = {0.05, 0.10, 0.20, 0.30, 0.50, 0.70, 0.90};
            for (double v : x) t += QString::number(v, 'f', 2) + "," + QString::number(5 * 80 * v / ((1 - v) * (1 + 79 * v)) / scale, 'f', 6) + "\n";
            QFile f(m_dir.filePath(name));
            if (f.open(QIODevice::WriteOnly)) f.write(t.toUtf8());
            return f.fileName();
        };
        std::unique_ptr<MainWindow> w(window(ini(), m_dir.filePath("text-data")));
        int asked = 0;
        QString question;
        QStringList options;
        int pre = -1, answer = -1;
        w->setAskHook([&](const QString&, const QString& q, const QStringList& o, int p) { ++asked, question = q, options = o, pre = p; return answer; });
        const QStringList two{csv("first.csv", "P/P0,n", 22.414), csv("second.csv", "P/P0,n", 22.414)};
        w->openSampleFiles(two);   // Cancel: nothing opened
        QCOMPARE(asked, 1);
        QCOMPARE(int(w->session()->samples(false).size()), 0);
        answer = 1;
        w->openSampleFiles(two + QStringList{csv("named.csv", "P/P0,Quantity adsorbed (cm3/g STP)", 1)});
        QCOMPARE(asked, 2);   // one question for both files; the one with its unit named is not asked about
        QVERIFY2(question.startsWith("2 files: the quantity adsorbed (\"n\") has no unit"), qPrintable(question));
        QCOMPARE(options, (QStringList{"cm³/g STP", "mmol/g", "mol/kg"}));
        QCOMPARE(pre, 1);   // mmol/g: the name n, values below 60
        const QVector<Sample> all = w->session()->samples(false);
        QCOMPARE(int(all.size()), 3);
        for (const Sample& s : all) {
            QCOMPARE(s.status, Status::Imported);
            QVERIFY2(std::abs(s.points[3].n - 5 * 80 * 0.3 / (0.7 * (1 + 79 * 0.3))) < 1e-3, qPrintable(s.name + " " + QString::number(s.points[3].n)));
        }
        bool listed = false;   // the list says "Imported"
        for (QListWidget* l : w->findChildren<QListWidget*>())
            for (int i = 0; i < l->count(); ++i) listed = listed || (l->item(i)->text().startsWith("first\n") && l->item(i)->text().contains("Imported"));
        QVERIFY(listed);
        // opened again unchanged: the same sample; changed (first value only, count and last value the same): a new sample, said
        const ReadChoices mmol{AmountUnit::MmolPerG, PressureKind::Unset};
        QStringList said = w->openSampleFiles({two[0]}, mmol);
        QCOMPARE(int(w->session()->samples(false).size()), 3);
        {
            QFile f(two[0]);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
            f.close();
            lines[1] = "0.05,0.123456";   // the first point; count and last value unchanged
            const QString t = lines.join('\n');
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(t.toUtf8());
        }
        said = w->openSampleFiles({two[0]}, mmol);
        QCOMPARE(int(w->session()->samples(false).size()), 4);
        QVERIFY2(said.join(" ").contains("first.csv: changed since it was opened before"), qPrintable(said.join(" | ")));
        {   // changed again, and the sample cannot be written: not opened, and not said to be opened as a new sample
            QFile f(two[0]);
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QByteArray kept = f.readAll();
            f.close();
            QByteArray t = kept;
            t.replace("0.05,0.123456", "0.05,0.234567");
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(t);
            f.close();
            const QString dir = samplesDir(w->session()->dataRoot(), w->session()->userSlug());
            const QFileDevice::Permissions perm = QFile::permissions(dir);
            QVERIFY(QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
            // only where a read-only folder really stops writing (not on Windows, not as root)
            QFile probe(QDir(dir).filePath("probe.tmp"));
            const bool blocked = !probe.open(QIODevice::WriteOnly);
            if (!blocked) probe.close(), probe.remove();
            if (blocked) {
                said = w->openSampleFiles({two[0]}, mmol);
                QFile::setPermissions(dir, perm);
                QCOMPARE(int(w->session()->samples(false).size()), 4);
                QVERIFY2(said.join(" ").contains("not opened: first.csv") && !said.join(" ").contains("changed since"), qPrintable(said.join(" | ")));
            } else {
                QFile::setPermissions(dir, perm);
            }
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(kept);
        }
        // --remote: no question; the option, else cm³/g STP, said in notes
        qputenv("LIBRESORB_REMOTE", m_dir.filePath("remote-text").toLocal8Bit());
        QString why;
        QVERIFY2(w->remote()->listen(&why), qPrintable(why));
        QLocalSocket s;
        s.connectToServer(sorbSocketName());
        QVERIFY(s.waitForConnected(3000));
        QJsonObject r = ask(s, line({"open", csv("third.csv", "P/P0,n", 22.414), "--amount-unit", "mmol/g"}, m_dir.path()));
        QVERIFY2(r["ok"].toBool() && r["notes"].toArray().first().toString().contains("read as mmol/g, as chosen"), qPrintable(QJsonDocument(r).toJson()));
        r = ask(s, line({"open", csv("fourth.csv", "P/P0,n", 22.414)}, m_dir.path()));
        QVERIFY2(r["ok"].toBool() && r["notes"].toArray().first().toString().contains("taken as cm³/g STP"), qPrintable(QJsonDocument(r).toJson()));
        QVERIFY(!ask(s, line({"open", two[0], "--amount-unit", "kg"}, m_dir.path()))["ok"].toBool());
        QCOMPARE(asked, 2);
        QCOMPARE(int(w->session()->samples(false).size()), 6);
        s.disconnectFromServer();
        qunsetenv("LIBRESORB_REMOTE");
    }
    // last: quit asks while runs are in progress; --anyway closes; meanwhile only state and help
    void quitFromOutside() {
        qputenv("LIBRESORB_REMOTE", m_dir.filePath("remote-quit").toLocal8Bit());
        auto* w = window(ini(), m_dir.filePath("quit-data"));
        QString why;
        QVERIFY2(w->remote()->listen(&why), qPrintable(why));
        QVERIFY(w->setSimulator(true));
        Sample x = w->session()->newSample("Alumina");
        x.massBefore = 0.1;
        QString e;
        QVERIFY2(w->session()->startDegas(x, 1, &e), qPrintable(e));
        QLocalSocket s;
        s.connectToServer(sorbSocketName());
        QVERIFY(s.waitForConnected(3000));
        const QJsonObject asked = ask(s, line({"quit"}, m_dir.path()));
        QVERIFY2(!asked["ok"].toBool() && asked["choices"].toArray().contains("quit --anyway") && asked["choices"].toArray().contains("wait"), qPrintable(asked["error"].toString()));
        QVERIFY(w->isVisible());
        QVERIFY(ask(s, line({"quit", "--anyway"}, m_dir.path()))["closing"].toBool());
        QCOMPARE(ask(s, line({"results"}, m_dir.path()))["error"].toString(), QString("closing"));
        QVERIFY(ask(s, line({"state"}, m_dir.path()))["closing"].toBool());
        QElapsedTimer t;
        t.start();
        while (w->isVisible() && t.elapsed() < 3000) QApplication::processEvents(QEventLoop::AllEvents, 20);
        QVERIFY2(!w->isVisible(), "quit closes the window without the window's question");
        QVERIFY(ask(s, line({"state"}, m_dir.path()))["closing"].toBool());   // closing stays set while the program ends
        qunsetenv("LIBRESORB_REMOTE");
        // (the window is left to the end of the program, as quit leaves it)
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
