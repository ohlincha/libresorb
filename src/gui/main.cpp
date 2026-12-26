// LibreSorb: the graphical program.
//   LibreSorb [--settings FILE] [--data-root DIR] [--theme dark|light|system] [--demo]
// --demo: the built-in simulator with a demo user's samples degassing, analysing and finished.
// Environment: LIBRESORB_SHOT=file.png[,seconds[,WxH[,MODE]]] saves a picture of the window (at that size) and quits
// (tests, documentation). MODE: degas[:station], analysis[:port], results[:tab[:name]], method (the analysis method
// sheet as file-method.png), help[:instructions|methods] (file-help.png), admin[:tab] (the admin window as file-admin.png; tab 0 also the first session's log,
// file-session.png). LIBRESORB_SHOT_USER=folder|admin signs in first; LIBRESORB_OPEN=FILE.SMP opens a sample file.
#include "core/session.h"
#include "gui/mainwindow.h"
#include "gui/remote.h"
#include <cstdio>
#include "gui/theme.h"

#include <QGuiApplication>
#include <QScreen>
#include <QApplication>
#include <QDialog>
#include <QCommandLineParser>
#include <QDir>
#include <QHelpEvent>
#include <QStyleFactory>
#include <QTableWidget>
#include <QTextDocument>
#include <QTimer>
#include <QToolTip>

// Every tooltip: wrapped to a readable width and shown for 30 s.
class ToolTips : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return false;
        auto* w = qobject_cast<QWidget*>(o);
        if (!w || w->toolTip().isEmpty()) return false;
        QString t = w->toolTip();
        if (!Qt::mightBeRichText(t)) t = t.toHtmlEscaped().replace('\n', "<br>");
        t = "<table width=380><tr><td>" + t + "</td></tr></table>";
        QToolTip::showText(static_cast<QHelpEvent*>(e)->globalPos(), t, w, {}, 30000);
        return true;
    }
};

namespace {
// a view to open on (--show, or the screenshots' MODE): degas[:station], analysis[:port], results[:tab[:name]]
void openView(MainWindow& w, const QString& mode) {
    const QString a1 = mode.section(':', 1, 1), a2 = mode.section(':', 2);
    if (mode.startsWith("degas"))
        QTimer::singleShot(400, &w, [&w, a1] {
            w.showView(0);
            if (!a1.isEmpty()) w.selectStation(a1.toInt());
        });
    if (mode.startsWith("analysis"))
        QTimer::singleShot(400, &w, [&w, a1] {
            w.showView(1);
            if (!a1.isEmpty()) w.selectPort(a1.toInt());
        });
    if (mode.startsWith("results"))
        QTimer::singleShot(400, &w, [&w, a1, a2] {
            w.showView(2);
            for (const sorb::Sample& s : w.session()->samples())
                if ((a2.isEmpty() && !s.points.isEmpty()) || s.name == a2) {
                    w.selectResult(s.id, a1.isEmpty() ? 0 : a1.toInt());
                    break;
                }
        });
}
}  // namespace

int main(int argc, char** argv) {
#ifdef LIBRESORB_XP
    // Windows XP draws fonts without smoothing (ClearType is off there by default): FreeType draws them smooth
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "windows:fontengine=freetype");
#endif
    QApplication app(argc, argv);
    QApplication::setApplicationName("LibreSorb");
    QApplication::setOrganizationName("LibreSorb");
    QApplication::setApplicationVersion(LIBRESORB_VERSION);
    QCommandLineParser cl;
    cl.setApplicationDescription("Gas sorption: surface area and pores. C. André Ohlin, Umeå University");
    cl.addHelpOption();
    cl.addVersionOption();
    QCommandLineOption settings("settings", "Settings file (default: the program's settings).", "file");
    QCommandLineOption dataRoot("data-root", "Where samples are saved (default: the setting, Documents/LibreSorb; with --demo a temporary folder).", "dir");
    QCommandLineOption theme("theme", "dark, light or system (default: as chosen under Help → Appearance).", "name");
    QCommandLineOption demo("demo", "The built-in simulator with a demo user's samples.");
    QCommandLineOption tour("tour", "With --demo: a 20 s tour at high speed (degassing, an isotherm filling, the results).");
    QCommandLineOption show("show", "Open on a view: degas[:station], analysis[:port] or results[:tab[:sample name]].", "view");
    for (const auto& o : {settings, dataRoot, theme, demo, show, tour}) cl.addOption(o);
    cl.process(app);

    QApplication::setStyle(QStyleFactory::create("Fusion"));
    app.installEventFilter(new ToolTips(&app));
    Theme::apply(&app, cl.isSet(theme) ? cl.value(theme) : QStringLiteral("dark"));
    QString root = cl.value(dataRoot);
    if (cl.isSet(demo) && root.isEmpty()) {   // the demo never writes to the real data folder: a fresh one in temp each time
        root = QDir(QDir::tempPath()).filePath("LibreSorb-demo");
        QDir(root).removeRecursively();
    }
    // the demo's settings too (window layout, speed, sign-in) are its own, never the user's
    const QString settingsFile = cl.isSet(demo) && !cl.isSet(settings) ? QDir(root.isEmpty() ? QDir::tempPath() : root).filePath("demo-settings.ini")
                                                                       : cl.value(settings);
    MainWindow w(settingsFile, root);
    w.setTheme(cl.isSet(theme) ? cl.value(theme) : w.setting("gui/theme", "dark").toString(), false);
    if (const QString scr = qEnvironmentVariable("LIBRE_SCREEN"); !scr.isEmpty())   // demonstrations: on this screen
        for (QScreen* sc : QGuiApplication::screens())
            if (sc->name() == scr) w.move(sc->availableGeometry().topLeft() + QPoint(40, 40));
    if (!cl.isSet(demo)) {   // a demo never opens a port
        w.takeUpRuns();
        if (!qEnvironmentVariableIsSet("LIBRESORB_SHOT")) QTimer::singleShot(300, &w, [&w] { w.lookForInstruments(); });
    }
    QString why;   // LibreSorbCLI --remote
    if (!w.remote()->listen(&why)) std::fprintf(stderr, "%s\n", qPrintable(why));
    const bool touring = cl.isSet(demo) && cl.isSet(tour);
    if (touring) {   // signed in and on the analysis before the window first appears (no sign-in page, no Degas view)
        w.setDemoFromStart(true);
        w.startDemo();
        w.signInBySlug(QStringLiteral("demo-user"));
        w.showView(1);
        w.selectPort(0);
    }
    if (qEnvironmentVariableIsSet("LIBRE_MAXIMIZED")) {   // demonstrations: the whole screen
        w.showMaximized();
        // again once mapped: some window managers drop the first request
        QTimer::singleShot(400, &w, [&w] { w.setWindowState(w.windowState() | Qt::WindowMaximized); });
    } else w.show();
    if (cl.isSet(demo) && !touring) w.startDemo();
    if (qEnvironmentVariableIsSet("LIBRESORB_SHOT_USER"))
        QTimer::singleShot(100, &w, [&w] { w.signInBySlug(qEnvironmentVariable("LIBRESORB_SHOT_USER")); });
    else if (cl.isSet(demo) && cl.isSet(show) && !touring)   // a view to show: the demo user is signed in first
        QTimer::singleShot(100, &w, [&w] { w.signInBySlug(QStringLiteral("demo-user")); });
    if (cl.isSet(demo) && cl.isSet(tour)) {   // one sample: its isotherm (adsorption, then desorption), then its results
        w.session()->setSimSpeed(2000);
        auto* poll = new QTimer(&w);
        QObject::connect(poll, &QTimer::timeout, &w, [&w, poll] {
            for (const sorb::Sample& s : w.session()->samples())
                if (s.name == QLatin1String("SBA-15 batch 2") && s.status == sorb::Status::Complete) {
                    poll->stop();
                    QTimer::singleShot(1200, &w, [&w] { openView(w, QStringLiteral("results:0:SBA-15 batch 2")); });
                }
        });
        poll->start(300);
    }

    if (cl.isSet(show)) openView(w, cl.value(show));
    if (!qEnvironmentVariable("LIBRESORB_OPEN").isEmpty())   // a sample file opened at the start (screenshots)
        QTimer::singleShot(250, &w, [&w] { w.openSampleFile(qEnvironmentVariable("LIBRESORB_OPEN")); });
    const QString shot = qEnvironmentVariable("LIBRESORB_SHOT");
    if (!shot.isEmpty()) {
        const QStringList p = shot.split(',');
        const int ms = int((p.size() > 1 ? p[1].toDouble() : 3) * 1000);
        if (p.size() > 2 && p[2].contains('x'))   // logical pixels, e.g. 1229x660 for 1536x864 at 125 %
            w.resize(p[2].section('x', 0, 0).toInt(), p[2].section('x', 1, 1).toInt());
        auto grabTop = [p](const QString& suffix) {
            if (QWidget* d = QApplication::activeModalWidget()) d->grab().save(QString(p[0]).replace(".png", suffix + ".png"));
        };
        const QString mode = p.size() > 3 ? p[3] : QString();
        const QString a1 = mode.section(QLatin1Char(':'), 1, 1);
        openView(w, mode);
        if (mode.startsWith("help")) {   // help:instructions|methods: the help page as file-help.png
            const QString page = a1.isEmpty() ? QStringLiteral("instructions") : a1;
            QTimer::singleShot(400, &w, [&w, page] { w.showHelp(page, QStringLiteral("Help")); });
            QTimer::singleShot(ms - 300, &w, [&w, p, page] {   // before the window's own picture at ms
                if (auto* d = w.findChild<QDialog*>("help-" + page)) d->grab().save(QString(p[0]).replace(".png", "-help.png"));
            });
        }
        if (mode == "method") {
            QTimer::singleShot(ms - 2000, &w, [&w] { w.showView(1); w.openMethodEditor(); });
            QTimer::singleShot(ms - 900, &w, [grabTop] {
                grabTop("-method");
                while (QWidget* d = QApplication::activeModalWidget()) d->close();
            });
        }
        if (mode.startsWith("admin")) {
            const int tab = a1.toInt();
            QTimer::singleShot(ms - 2500, &w, [&w, tab] { w.openAdmin(tab); });
            if (tab == 0)
                QTimer::singleShot(ms - 1800, &w, [grabTop] {
                    grabTop("-admin");
                    for (QTableWidget* t : QApplication::activeModalWidget()->findChildren<QTableWidget*>())
                        if (t->isVisible() && t->rowCount()) return void(emit t->cellClicked(0, 0));
                });
            QTimer::singleShot(ms - 900, &w, [grabTop, tab] {
                grabTop(tab == 0 ? "-session" : "-admin");
                while (QWidget* d = QApplication::activeModalWidget()) d->close();
            });
        }
        QTimer::singleShot(ms, &w, [&w, p] {
            w.grab().save(p[0]);
            QApplication::quit();
        });
    }
    return app.exec();
}
