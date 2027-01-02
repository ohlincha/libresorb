#include "gui/mainwindow.h"
#include "core/clinumber.h"
#include "qtcompat.h"

#include "core/compare.h"
#include "core/material.h"
#include "core/session.h"
#include "core/smp.h"
#include "core/tristarreport.h"
#include "core/simulator.h"
#include "core/usage.h"
#include "core/users.h"
#include "core/portfinder.h"
#include "gui/adminwindow.h"
#include "gui/remote.h"
#include "gui/loginpage.h"
#include "gui/methoddialog.h"
#include "gui/plot.h"
#include "gui/theme.h"
#include "gui/widgets.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QProgressDialog>
#include <QDirIterator>
#include <QDockWidget>
#include <QFile>
#include <QFontMetrics>
#include <QTextBrowser>
#include <QTime>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPdfWriter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QGridLayout>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpressionValidator>
#include <QScopedValueRollback>
#include "instrumentmenu.h"
#include <QSerialPortInfo>
#include <QSet>
#include <QSettings>
#include <QResizeEvent>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <cmath>

using namespace sorb;


static QComboBox* materialCombo() {
    auto* c = new ElideCombo;
    for (const sorb::MaterialKind& m : sorb::materials()) c->addItem(m.title, m.id);
    c->view()->setMinimumWidth(200);
    c->setToolTip("Optional. Proposes a degas and an analysis method, chooses the NLDFT kernel, and adds what matters "
                  "for the material to the assessment.");
    return c;
}

static void setMaterial(QComboBox* c, const QString& id) { c->setCurrentIndex(std::max(0, c->findData(id))); }


namespace {

// gas formulas with subscripts, for display only (stored names keep plain digits)
static QString chem(QString t) {
    static const QRegularExpression f(QStringLiteral("\\b(N|CO|O|H|Ar|Kr)2\\b"));
    t.replace(f, QStringLiteral("\\1₂"));
    return t;
}
// "14:05", with the date when it is not today
QString clockText(const QDateTime& t) {
    return t.toString(t.date() == QDate::currentDate() ? "HH:mm" : "d MMM HH:mm");
}
// The status in words that say of what (the file keeps statusText)
QString statusLabel(Status st, bool analysed) {
    if (st == Status::New) return "Not degassed yet";
    if (st == Status::Complete) return "Analysed";
    if (st == Status::Stopped) return analysed ? "Analysis stopped" : "Degas stopped";
    return statusText(st);
}
QString massBasis(const Sample& s) { return std::isnan(s.massDegassed) ? QStringLiteral("before degas") : QStringLiteral("degassed"); }
QLabel* label(const QString& t, const char* role = nullptr) {
    auto* l = new QLabel(t);
    if (role) l->setProperty("role", role);
    return l;
}
QLabel* sectionLabel(const QString& t) { return label(t.toUpper(), "section"); }
void repolish(QWidget* w) {
    w->style()->unpolish(w);
    w->style()->polish(w);
}
// A card's title, shortened to the room its badge leaves; the whole name in the tooltip
void setTitle(QLabel* l, const QLabel* badge, const QString& text) {
    const int room = l->parentWidget()->width() - badge->sizeHint().width() - 34;
    l->setText(l->fontMetrics().elidedText(text, Qt::ElideRight, std::max(60, room)));
    l->setToolTip(l->text() == text ? QString() : text);
}
void setBadge(QLabel* l, const QString& text, const char* kind) {
    l->setText(text);
    if (l->property("badge").toString() != kind) {
        l->setProperty("badge", kind);
        repolish(l);
    }
}
QString minutesText(double m) {
    if (!std::isfinite(m) || m < 0) return {};
    const int t = int(std::round(m));
    return t >= 60 ? QStringLiteral("%1 h %2 min").arg(t / 60).arg(t % 60) : QStringLiteral("%1 min").arg(t);
}
// A mass in grams: a plain field (a spin box with "not entered" refused typed digits). Comma or point.
QLineEdit* massEdit() {
    auto* e = new QLineEdit;
    e->setPlaceholderText("not weighed");
    e->setValidator(new QRegularExpressionValidator(QRegularExpression(R"(\d{0,3}([.,]\d{0,5})?)"), e));
    QObject::connect(e, &QLineEdit::textEdited, e, [e](QString t) {
        if (!t.contains(',')) return;
        const int c = e->cursorPosition();
        e->setText(t.replace(',', '.'));
        e->setCursorPosition(c);
    });
    return e;
}
double massValue(const QLineEdit* e) {
    bool ok = false;
    const double v = e->text().toDouble(&ok);
    return ok && v > 0 ? v : NAN;
}
void setMass(QLineEdit* e, double v) {
    // 4 decimals, or 5 when the stored mass has them (the field takes 5), so reading it back changes nothing
    const int d = std::abs(v * 1e4 - std::round(v * 1e4)) > 1e-6 ? 5 : 4;
    e->setText(std::isfinite(v) && v > 0 ? QString::number(v, 'f', d) : QString());
}
QWidget* formRow(const QString& name, QWidget* w) {
    auto* r = new QWidget;
    auto* h = new QHBoxLayout(r);
    h->setContentsMargins(0, 0, 0, 0);
    auto* l = label(name, "muted");
    l->setFixedWidth(118);
    l->setWordWrap(true);
    h->addWidget(l);
    h->addWidget(w, 1);
    return r;
}
QString num(double v, int dec) { return std::isfinite(v) ? QString::number(v, 'f', dec) : QStringLiteral("–"); }
// the Results tabs
enum ResTab { TabIsotherm, TabBet, TabLangmuir, TabTplot, TabAlphaS, TabBjh, TabDubinin, TabMp, TabNldft, TabFRatio, TabHeat, TabLog, TabCount };
}  // namespace

// ---------------------------------------------------------------- construction

MainWindow::MainWindow(const QString& settingsFile, const QString& dataRoot, QWidget* parent) : QMainWindow(parent) {
    m_settings = settingsFile.isEmpty() ? new QSettings(this) : new QSettings(settingsFile, QSettings::IniFormat, this);
    QString root = dataRoot;
    if (root.isEmpty())
        root = m_settings->value("data/root", QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath("LibreSorb")).toString();
    m_session = new Session(root, this);
    m_recorder = new UsageRecorder(m_session, this);
    setWindowTitle("LibreSorb");
    setWindowIcon(QIcon(":/icon.png"));
    buildMenus();

    auto* central = new QWidget;
    central->setObjectName("root");
    auto* v = new QVBoxLayout(central);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(buildHeader());
    m_stack = new QStackedWidget;
    m_login = new LoginPage;
    connect(m_login, &LoginPage::signIn, this, &MainWindow::onSignIn);
    m_stack->addWidget(m_login);
    m_views = new QStackedWidget;
    m_views->addWidget(buildDegas());
    m_views->addWidget(buildAnalysis());
    m_views->addWidget(buildResults());
    m_stack->addWidget(m_views);
    v->addWidget(m_stack, 1);
    // what LibreSorb is doing, in words (as LibreUVVis and LibreRaman); the bytes are in the traffic log
    m_activity = new QPlainTextEdit;
    m_activity->setObjectName("activity");
    m_activity->setReadOnly(true);
    m_activity->setMaximumBlockCount(500);
    m_activity->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);   // the newest three lines; all of it in the log file
    m_activity->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    {   // three lines at the bar's own font (set here, not in the stylesheet, so the height can follow it)
        QFont f = m_activity->font();
        f.setPixelSize(12);
        m_activity->setFont(f);
        m_activity->setFixedHeight(3 * QFontMetrics(f).lineSpacing() + 14);
    }
    m_activity->setToolTip("Current activity of LibreSorb and the instruments");
    v->addWidget(m_activity);
    connect(m_stack, &QStackedWidget::currentChanged, this, [this](int i) { m_activity->setVisible(i == 1); });
    setCentralWidget(central);
    m_status1 = new QLabel;
    m_status2 = new QLabel;
    m_status3 = new QLabel;
    statusBar()->addWidget(m_status1);
    statusBar()->addWidget(m_status2);
    statusBar()->addPermanentWidget(m_status3);

    connect(m_session, &Session::sampleChanged, this, [this](const QString& id) {
        if (m_res.id == id && m_stack->currentIndex() == 1 && m_views->currentIndex() == 2) refreshResult();
    });
    connect(m_session, &Session::instrumentsChanged, this, [this] {
        m_ready.clear();   // loaded ports belong to the connection they were loaded on
        refresh();
        // both device pages and the sample in Results as they are now (also the pages not shown: the remote state
        // reads them), so that nothing of the instruments left stays on show or is saved again
        if (m_views->currentIndex() != 0) refreshDegas();
        if (m_views->currentIndex() != 1) refreshAnalysis();
        Sample fresh;
        if (!m_res.id.isEmpty() && m_session->findSample(m_res.id, &fresh)) {
            fresh.report = m_res.report;
            m_res = fresh;
        }
    });
    connect(m_session, &Session::message, this, [this](const QString& t, bool err) {
        statusBar()->showMessage(t, err ? 15000 : 6000);
        activity(t, err);   // also kept in the bar (the same line from the event is shown once)
    });
    connect(m_session, &Session::event, this, &MainWindow::onEvent);
    connect(m_session, &Session::step, this, [this](int port, const QString& t) {
        activity(QStringLiteral("Port %1: %2").arg(port).arg(t));
    });
    connect(m_session, &Session::traffic, this, [this](const QString& device, const QString& dir, const QByteArray& b) {
        if (!m_logDock->isVisible()) return;
        const QByteArray h = b.left(256).toHex();   // spaced by hand: toHex(char) needs Qt 5.9 (the XP build has 5.6)
        QString hex;
        hex.reserve(h.size() * 3 / 2);
        for (int i = 0; i < h.size(); i += 2) hex += (i ? QStringLiteral(" ") : QString()) + QString::fromLatin1(h.mid(i, 2));
        if (b.size() > 256) hex += QStringLiteral(" … (%1 bytes)").arg(b.size());
        const QString arrow = dir == "out" ? QStringLiteral("→") : dir == "in" ? QStringLiteral("←") : QStringLiteral("not sent:");
        m_logPending << (QStringLiteral("%1  %2 %3 %4").arg(QTime::currentTime().toString("HH:mm:ss.zzz"),
                                                                  device == "tristar" ? QStringLiteral("TriStar  ") : QStringLiteral("SmartPrep"),
                                                                  arrow, hex));
    });
    auto* logFlush = new QTimer(this);   // the traffic log in batches: a busy link sends many small reads
    connect(logFlush, &QTimer::timeout, this, [this] {
        if (m_logPending.isEmpty()) return;
        m_log->appendPlainText(m_logPending.join('\n'));
        m_logPending.clear();
    });
    logFlush->start(250);
    m_timer = new QTimer(this);
    m_timer->setInterval(500);
    connect(m_timer, &QTimer::timeout, this, [this] {
        refresh();
        checkIdle();
    });
    m_timer->start();
    qApp->installEventFilter(this);
    m_lastInput = QDateTime::currentMSecsSinceEpoch();

    const bool signIn = m_settings->value("users/sign_in", true).toBool();
    m_login->reload(m_session->dataRoot(), "TriStar 3000 and SmartPrep");
    m_stack->setCurrentIndex(signIn ? 0 : 1);
    m_activity->setVisible(m_stack->currentIndex() == 1);
    m_signedIn = !signIn;
    m_remote = new Remote(this);
    showView(0);
    resize(1229, 660);
    refresh();
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
    m_recorder->signOut("program closed");
    m_session->disconnect(this);   // the session marks running samples as stopped as it closes
    delete m_session;
    m_session = nullptr;
}

QVariant MainWindow::setting(const QString& key, const QVariant& def) const { return m_settings->value(key, def); }

void MainWindow::setTheme(const QString& name, bool save) {
    Theme::apply(qApp, name);
    if (save) m_settings->setValue("gui/theme", name);
    update();
}

void MainWindow::buildMenus() {
    QMenu* file = menuBar()->addMenu("&File");
    file->addAction("Open sample files (.SMP, .XLS, .xlsx, .json, CSV, text, AIF)…", this, &MainWindow::importSmp);
    file->addAction("Import a folder of sample files…", this, &MainWindow::importSmpFolder);
    file->addAction("Load example samples", this, &MainWindow::loadExamples);
    file->addAction("Export results (CSV)…", this, &MainWindow::exportCsv);
    file->addAction("Export report (PDF)…", this, &MainWindow::exportPdf);
    file->addSeparator();
    file->addAction("Open data folder", this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_session->dataRoot() + "/" + m_session->userSlug()));
    });
    file->addSeparator();
    file->addAction("Sign out", this, [this] { signOut("signed out"); });
    file->addAction("Quit", this, &QWidget::close, QKeySequence::Quit);
    QMenu* sample = menuBar()->addMenu("&Sample");
    sample->addAction("Degas a new sample", this, [this] {
        showView(0);
        for (int i = 0; i < kStations; ++i)
            if (m_session->degasser() && !m_session->degasser()->state().stations[i].busy()) return selectStation(i);
    });
    sample->addAction("Analyse a sample", this, [this] { showView(1); });
    sample->addAction("Results", this, [this] { showView(2); });
    QMenu* inst = menuBar()->addMenu("&Instrument");
    inst->addAction("Calibration file…", this, &MainWindow::chooseCalibration);
    QMenu* speed = inst->addMenu("Simulator speed");
    for (int s : {1, 10, 60, 600}) {
        QAction* a = speed->addAction(QStringLiteral("%1×").arg(s));
        connect(a, &QAction::triggered, this, [this, s] {
            m_session->setSimSpeed(s);
            m_settings->setValue("sim/speed", s);
        });
    }
    // a free degas station: gas flow and a held temperature (the station selected on the Degas page)
    m_logDock = new QDockWidget("Traffic log: every byte both ways", this);
    m_logDock->setObjectName("log");
    m_log = new QPlainTextEdit;
    m_log->setObjectName("trafficLog");
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(5000);
    m_log->setMinimumHeight(140);
    m_log->setPlaceholderText("The bytes to and from the instruments appear here (the simulator sends none).");
    m_logDock->setWidget(m_log);
    {   // own title bar: a plain, visible Hide
        auto* bar = new QFrame;
        bar->setObjectName("logTitle");
        auto* bl = new QHBoxLayout(bar);
        bl->setContentsMargins(10, 4, 6, 4);
        bl->addWidget(label("Traffic log: every byte both ways (logs/traffic/ keeps the commands, the answers and each change)", "muted"), 1);
        auto* close = new QPushButton("Hide  ✕");
        close->setProperty("ghost", true);
        close->setToolTip("Hide the traffic log");
        connect(close, &QPushButton::clicked, m_logDock, &QDockWidget::hide);
        bl->addWidget(close);
        m_logDock->setTitleBarWidget(bar);
    }
    addDockWidget(Qt::BottomDockWidgetArea, m_logDock);
    m_logDock->setVisible(m_settings->value("gui/traffic_log", false).toBool());
    QAction* tl = m_logDock->toggleViewAction();   // checkable: ticked while shown
    tl->setText("Traffic log");
    connect(m_logDock, &QDockWidget::visibilityChanged, this, [this](bool) {
        if (!isVisible()) return;   // the window closing hides docks too
        m_settings->setValue("gui/traffic_log", !m_logDock->isHidden());
    });
    inst->addAction(tl);
    QMenu* station = inst->addMenu("Degas station");
    m_stationMenu = station;
    // while a sample file is shown, these first bring the stations back (the selected one acted on is in view)
    QAction* gasOn = station->addAction("Gas flow on", this, [this] { if (!leaveView()) stationGas(true); });
    QAction* gasOff = station->addAction("Gas flow off", this, [this] { if (!leaveView()) stationGas(false); });
    connect(station, &QMenu::aboutToShow, this, [this, gasOn, gasOff] {   // with a sample on it: the button in its panel
        const int page = m_degasPage->currentIndex();
        for (QAction* a : {gasOn, gasOff}) a->setEnabled(page != 1 && page != 2);
    });
    station->addAction("Heat to…", this, [this] {
        if (leaveView()) return;
        Degasser* d = m_session->degasser();
        if (!d || !m_signedIn) return;
        bool ok = false;
        const int t = QInputDialog::getInt(this, "Degas station", QStringLiteral("Station %1: hold at (°C)").arg(m_station + 1), 100, 20, 400, 5, &ok);
        QString e;
        if (ok && !d->setTemperature(m_station + 1, t, &e)) QMessageBox::warning(this, "Degas station", e);
    });
    station->addAction("Heater off", this, [this] {
        if (leaveView()) return;
        QString e;
        if (!m_signedIn) return;
        if (Degasser* d = m_session->degasser(); d && !d->setTemperature(m_station + 1, 20, &e)) QMessageBox::warning(this, "Degas station", e);
    });
    QMenu* methods = menuBar()->addMenu("&Methods");
    methods->addAction("Analysis method of the selected port…", this, &MainWindow::openMethodEditor);
    methods->addAction("Open my methods folder", this, [this] {
        QDir().mkpath(m_session->methodsDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_session->methodsDir()));
    });
    QMenu* settings = menuBar()->addMenu("&Settings");
    QMenu* look = settings->addMenu("&Appearance");
    auto* looks = new QActionGroup(look);
    const QString cur = m_settings->value("gui/theme", "dark").toString();
    const std::pair<const char*, const char*> items[] = {{"light", "&Light"}, {"dark", "&Dark"}, {"system", "Follow the &desktop"}};
    for (const auto& it : items) {
        const QString n = it.first;
        QAction* a = look->addAction(it.second, this, [this, n] { setTheme(n, true); });
        a->setCheckable(true);
        a->setChecked(n == cur);
        looks->addAction(a);
    }
    QMenu* help = menuBar()->addMenu("&Help");
    help->addAction("Instructions", this, [this] { showHelp("instructions", "Using LibreSorb"); })
        ->setShortcut(QKeySequence::HelpContents);
    help->addAction("Methods and references", this, [this] { showHelp("methods", "Methods and references"); });
    help->addSeparator();
    help->addAction("Report a problem…", this, &MainWindow::reportProblem);
    help->addAction("About LibreSorb", this, &MainWindow::about);
}

QWidget* MainWindow::buildHeader() {
    auto* h = new QFrame;
    h->setObjectName("header");
    h->setFixedHeight(56);
    auto* l = new QHBoxLayout(h);
    l->setContentsMargins(14, 0, 14, 0);
    l->setSpacing(8);
    l->addWidget(new LogoMark);
    l->addWidget(label("LibreSorb", "brand"));
    // the instrument menu: the TriStar and SmartPrep, or the simulator (only by hand: never kept for the next start)
    m_instrument = new InstrumentMenu({{"instruments", QStringLiteral("TriStar 3000 + SmartPrep")}, {"simulator", QStringLiteral("Simulator")}});
    m_instrument->chosen = [this](const QString& to, const QString&) { return setSimulator(to == "simulator"); };
    l->addWidget(m_instrument);
    m_link = label({}, "muted");   // "Connected to", then the instruments; "Not connected"
    m_link->setObjectName("link");
    l->addWidget(m_link);
    m_connect = new QPushButton("Find instrument");
    m_connect->setObjectName("connectBtn");
    m_connect->setCursor(Qt::PointingHandCursor);
    connect(m_connect, &QPushButton::clicked, this, [this] {
        instrumentAnswers() ? disconnectAsked() : connectAsked();
    });
    l->addWidget(m_connect);
    auto pill = [&](const QString& name, Dot** dot, QLabel** state) {   // the state only
        auto* p = new QFrame;
        p->setObjectName("pill");
        p->setFixedHeight(38);
        auto* pl = new QHBoxLayout(p);
        pl->setContentsMargins(14, 0, 14, 0);
        pl->setSpacing(8);
        *dot = new Dot;
        pl->addWidget(*dot);
        auto* n = new QLabel(name);
        n->setObjectName("pillName");
        pl->addWidget(n);
        *state = new QLabel;
        (*state)->setObjectName("pillModel");
        (*state)->setMaximumWidth(190);
        pl->addWidget(*state);
        l->addWidget(p);
    };
    pill("TriStar 3000", &m_tsDot, &m_tsState);
    pill("SmartPrep", &m_spDot, &m_spState);
    m_sim = new QLabel("SIMULATOR");
    m_sim->setObjectName("simBanner");
    m_sim->setToolTip("Simulated degas stations and analysis ports");
    l->addWidget(m_sim);
    l->addStretch(1);
    m_userChip = new QPushButton;
    m_userChip->setObjectName("userChip");
    m_userChip->setIcon(personIcon(Theme::current().muted));
    m_userChip->setCursor(Qt::PointingHandCursor);
    connect(m_userChip, &QPushButton::clicked, this, [this] {
        QMenu m(this);
        m.addAction("Sign out", this, [this] { signOut("signed out"); });
        m.addAction("Report a problem…", this, &MainWindow::reportProblem);
        if (m_session->isAdmin()) m.addAction("Administration…", this, [this] { openAdmin(0); });
        m.exec(m_userChip->mapToGlobal(QPoint(0, m_userChip->height() + 4)));
    });
    l->addWidget(m_userChip);
    auto* seg = new QFrame;
    seg->setObjectName("segment");
    auto* sl = new QHBoxLayout(seg);
    sl->setContentsMargins(4, 4, 4, 4);
    sl->setSpacing(2);
    m_viewGroup = new QButtonGroup(this);
    int i = 0;
    for (const char* t : {"Degas", "Analysis", "Results"}) {
        auto* b = new QPushButton(t);
        b->setProperty("seg", true);
        b->setCheckable(true);
        b->setMinimumWidth(72);
        b->setCursor(Qt::PointingHandCursor);
        m_viewGroup->addButton(b, i++);
        sl->addWidget(b);
    }
    connect(m_viewGroup, LS_ID_CLICKED, this, &MainWindow::showView);
    l->addWidget(seg);
    return h;
}

static QFrame* sidePanel(const char* side, int width) {
    auto* f = new QFrame;
    f->setObjectName("sidePanel");
    f->setProperty("side", side);
    f->setMinimumWidth(width - 40);
    f->setProperty("startWidth", width);
    return f;
}

// The three columns of a view in a splitter: the side panels can be dragged wider; the widths are remembered
QSplitter* MainWindow::splitter(const QString& key) {
    auto* sp = new QSplitter(Qt::Horizontal);
    sp->setObjectName(key);
    sp->setChildrenCollapsible(false);
    sp->setHandleWidth(5);
    connect(sp, &QSplitter::splitterMoved, this, [this, sp] { m_settings->setValue("gui/split/" + sp->objectName(), sp->saveState()); });
    return sp;
}

void MainWindow::restoreSplit(QSplitter* sp) {
    sp->setStretchFactor(0, 0);
    sp->setStretchFactor(1, 1);
    sp->setStretchFactor(2, 0);
    if (!sp->restoreState(m_settings->value("gui/split/" + sp->objectName()).toByteArray()))
        sp->setSizes({sp->widget(0)->property("startWidth").toInt(), 1000, sp->widget(2)->property("startWidth").toInt()});
}

static ClickFrame* unitCard(QLabel** title, QLabel** badge, QLabel** text, QProgressBar** prog) {
    auto* c = new ClickFrame;
    c->setObjectName("unitCard");
    c->setCursor(Qt::PointingHandCursor);
    auto* v = new QVBoxLayout(c);
    v->setContentsMargins(12, 8, 12, 8);
    v->setSpacing(3);
    auto* h = new QHBoxLayout;
    *title = new QLabel;
    (*title)->setObjectName("unitTitle");
    *badge = new QLabel;
    (*badge)->setObjectName("badge");
    h->addWidget(*title, 1);
    h->addWidget(*badge);
    v->addLayout(h);
    *text = label({}, "muted");
    v->addWidget(*text);
    *prog = new QProgressBar;
    (*prog)->setRange(0, 1000);
    (*prog)->setTextVisible(false);
    (*prog)->setFixedHeight(5);
    v->addWidget(*prog);
    return c;
}

QWidget* MainWindow::buildDegas() {
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    // stations
    auto* sp = splitter("degas");
    h->addWidget(sp);
    auto* left = sidePanel("left", 270);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(12, 12, 12, 12);
    lv->setSpacing(7);
    lv->addWidget(sectionLabel("Degas stations"));
    for (int i = 0; i < kStations; ++i) {
        m_stCard[i] = unitCard(&m_stTitle[i], &m_stBadge[i], &m_stText[i], &m_stProg[i]);
        connect(m_stCard[i], &ClickFrame::clicked, this, [this, i] { selectStation(i); });
        lv->addWidget(m_stCard[i]);
    }
    lv->addStretch();
    sp->addWidget(left);
    // centre: temperature against time
    auto* centre = new QWidget;
    auto* cv = new QVBoxLayout(centre);
    cv->setContentsMargins(14, 12, 14, 12);
    auto* card = new QFrame;
    card->setProperty("card", true);
    auto* kv = new QVBoxLayout(card);
    kv->setContentsMargins(14, 10, 14, 10);
    auto* th = new QHBoxLayout;
    m_degasTitle = label({}, "title");
    m_degasNow = label({}, "mono");
    th->addWidget(m_degasTitle, 1);
    th->addWidget(m_degasNow);
    kv->addLayout(th);
    m_degasPlot = new XYPlot;
    m_degasPlot->setLabels("Time since the start of the degas (min)", "Temperature (°C)");
    m_degasPlot->setPlaceholder("1  Name the sample and enter its mass (g)\n2  Choose a degas method, or edit its stages\n3  Start degas\n\nWhen it is degassed, analyse it on a free port under Analysis.");
    kv->addWidget(m_degasPlot, 1);
    cv->addWidget(card);
    sp->addWidget(centre);
    // right: the station's sample and method
    auto* right = sidePanel("right", 330);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(14, 12, 14, 12);
    m_degasPage = new QStackedWidget;
    rv->addWidget(m_degasPage);
    // page 0: a free station
    auto* free = new QWidget;
    auto* fv = new QVBoxLayout(free);
    fv->setContentsMargins(0, 0, 0, 0);
    fv->setSpacing(6);
    fv->addWidget(sectionLabel("Sample"));
    m_dgSample = new ElideCombo;
    m_dgSample->setToolTip("A sample entered before; None for a new sample.");
    m_dgEarlier = formRow("Earlier sample", m_dgSample);
    fv->addWidget(m_dgEarlier);
    m_dgName = new QLineEdit;
    m_dgName->setPlaceholderText("Sample name");
    fv->addWidget(m_dgName);
    {   // run controls under the sample name
        auto* row = new QHBoxLayout;
        auto* startDg = new QPushButton("Start degas");
        m_dgStart = startDg;
        startDg->setObjectName("measure");
        connect(startDg, &QPushButton::clicked, this, &MainWindow::startDegas);
        row->addWidget(startDg, 2);
        auto* clr = new QPushButton("Clear");
        clr->setToolTip("Clear all entries");
        connect(clr, &QPushButton::clicked, this, [this] {
            m_dgSample->setCurrentIndex(0);
            emit m_dgSample->activated(0);
            m_dgName->clear();
            m_dgMass->clear();
            setMaterial(m_dgMaterial, {});
        });
        row->addWidget(clr, 1);
        fv->addLayout(row);
    }
    m_dgMaterial = materialCombo();
    fv->addWidget(formRow("Material", m_dgMaterial));
    m_dgMass = massEdit();
    m_dgMass->setToolTip("Sample mass before degas. You can enter the degassed mass after degas.");
    fv->addWidget(formRow("Mass before degas (g)", m_dgMass));
    fv->addSpacing(4);
    fv->addWidget(sectionLabel("Degas method"));
    m_dgMethod = new ElideCombo;
    fv->addWidget(m_dgMethod);
    m_dgStages = new QTableWidget(0, 3);
    m_dgStages->setHorizontalHeaderLabels({"Hold at (°C)", "Ramp (°C/min)", "Hold (min)"});
    m_dgStages->horizontalHeaderItem(0)->setToolTip("Hold temperature of the stage, °C");
    m_dgStages->horizontalHeaderItem(1)->setToolTip("Heating rate to the hold temperature, °C/min");
    m_dgStages->horizontalHeaderItem(2)->setToolTip("Time held at the temperature, min");
    m_dgStages->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_dgStages->horizontalHeader()->setMinimumSectionSize(40);
    m_dgStages->verticalHeader()->hide();
    m_dgStages->verticalHeader()->setDefaultSectionSize(26);
    m_dgStages->setFixedHeight(5 * 26 + 30);
    m_dgStages->setToolTip("Up to five stages. "
                           "Cooling follows the last stage.");
    fv->addWidget(m_dgStages);
    auto* sb = new QHBoxLayout;
    auto* add = new QPushButton("+ Stage");
    auto* rem = new QPushButton("− Stage");
    auto* save = new QPushButton("Save method…");
    for (QPushButton* b : {add, rem, save}) {
        b->setProperty("chip", true);
        b->setProperty("small", true);
        sb->addWidget(b);
    }
    fv->addLayout(sb);
    connect(add, &QPushButton::clicked, this, [this] {
        if (m_dgStages->rowCount() >= 5) return;
        const int r = m_dgStages->rowCount();
        m_dgStages->insertRow(r);
        for (int c = 0; c < 3; ++c) m_dgStages->setItem(r, c, new QTableWidgetItem(QStringList{"150", "10", "60"}[c]));
    });
    connect(rem, &QPushButton::clicked, this, [this] {
        if (m_dgStages->rowCount() > 1) m_dgStages->removeRow(m_dgStages->rowCount() - 1);
    });
    connect(save, &QPushButton::clicked, this, [this] {
        DegasMethod m;
        m.stages.clear();
        if (!stagesRead(&m.stages)) return;   // before the name is asked: a stage that is not a number is never saved as 0
        bool ok = false;
        const QString name = QInputDialog::getText(this, "Save degas method", "Name", QLineEdit::Normal, m_dgMethod->currentText(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        m.name = name;
        QString e;
        if (!saveJson(m_session->methodsDir() + "/degas/" + methodFileName(name), m.toJson(), &e)) QMessageBox::warning(this, "Degas method", e);
        loadDegasMethods();
        m_dgMethod->setCurrentText(name);
    });
    connect(m_dgMethod, LS_INT_SIGNAL(QComboBox, activated), this, [this](int i) {
        const DegasMethod m = DegasMethod::fromJson(m_dgMethod->itemData(i).toJsonObject());
        m_dgStages->setRowCount(0);
        for (const DegasStage& s : m.stages) {
            const int r = m_dgStages->rowCount();
            m_dgStages->insertRow(r);
            m_dgStages->setItem(r, 0, new QTableWidgetItem(QString::number(s.temp)));
            m_dgStages->setItem(r, 1, new QTableWidgetItem(QString::number(s.rate)));
            m_dgStages->setItem(r, 2, new QTableWidgetItem(QString::number(s.soak)));
        }
    });
    connect(m_dgSample, LS_INT_SIGNAL(QComboBox, activated), this, [this](int) {
        const QString id = m_dgSample->currentData().toString();
        Sample s;
        if (!id.isEmpty() && m_session->findSample(id, &s)) {
            m_dgName->setText(s.name);
            setMass(m_dgMass, s.massBefore);
            setMaterial(m_dgMaterial, s.material);
        } else {
            m_dgName->clear();
            m_dgMass->clear();
            setMaterial(m_dgMaterial, {});
        }
    });
    connect(m_dgMaterial, LS_INT_SIGNAL(QComboBox, activated), this, [this](int) {
        // the material's usual degas, if the lab has it as a method
        const int i = m_dgMethod->findText(material(m_dgMaterial->currentData().toString()).degasMethod);
        if (i < 0 || material(m_dgMaterial->currentData().toString()).degasMethod.isEmpty()) return;
        m_dgMethod->setCurrentIndex(i);
        emit m_dgMethod->activated(i);
        statusBar()->showMessage("Degas method proposed for the material: " + m_dgMethod->itemText(i), 6000);
    });
    m_dgPlanned = new QComboBox;
    m_dgPlanned->addItems({"Any free port", "Port 1", "Port 2", "Port 3"});
    m_dgPlanned->setToolTip("Optional: analysis port planned for the sample");
    fv->addWidget(formRow("Then analyse on", m_dgPlanned));
    fv->addStretch();
    m_degasPage->addWidget(free);
    // page 1: running
    auto* run = new QWidget;
    auto* runv = new QVBoxLayout(run);
    runv->setContentsMargins(0, 0, 0, 0);
    runv->setSpacing(8);
    runv->addWidget(sectionLabel("Sample"));
    m_dgRunSample = label({}, "title");
    m_dgRunSample->setWordWrap(true);
    runv->addWidget(m_dgRunSample);
    auto* dgRunRow = new QHBoxLayout;
    runv->addLayout(dgRunRow);
    m_dgRunLeft = new QLabel;
    m_dgRunLeft->setObjectName("remaining");
    m_dgRunLeft->setToolTip("Time left until the station has cooled down and the sample is ready");
    runv->addWidget(m_dgRunLeft);
    m_dgRunInfo = label({}, "info");
    m_dgRunInfo->setWordWrap(true);
    runv->addWidget(m_dgRunInfo);
    runv->addStretch();
    auto* skip = new QPushButton("Skip stage");
    skip->setToolTip("End this degas stage now and go to the next");
    connect(skip, &QPushButton::clicked, this, [this] {
        QString e;
        if (!m_session->skipDegas(m_station + 1, &e)) statusBar()->showMessage(e, 6000);
    });
    dgRunRow->addWidget(skip);
    auto* stop = new QPushButton("Stop");
    stop->setObjectName("stop");
    connect(stop, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, "Stop degas", QStringLiteral("Stop degassing on station %1? The heater switches off.").arg(m_station + 1)) != QMessageBox::Yes)
            return;
        QString e;
        if (!m_session->stopDegas(m_station + 1, &e)) QMessageBox::warning(this, "Stop", e);
    });
    dgRunRow->addWidget(stop);
    m_degasPage->addWidget(run);
    // the gas line, in the same place while heating and after it
    auto gasRow = [this](int k) {
        auto* w = new QWidget;
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        m_dgGas[k] = new QLabel;
        m_dgGasSet[k] = new QPushButton;
        m_dgGas[k]->setObjectName("gasLine");
        m_dgGasSet[k]->setObjectName("gasButton");
        connect(m_dgGasSet[k], &QPushButton::clicked, this, [this] {
            if (Degasser* d = m_session->degasser()) stationGas(!d->state().stations[m_station].gas);
        });
        h->addWidget(m_dgGas[k], 1);
        h->addWidget(m_dgGasSet[k]);
        return w;
    };
    runv->insertWidget(3, gasRow(0));
    // page 2: the heating has ended (cooling, degassed, stopped)
    auto* done = new QWidget;
    auto* dv = new QVBoxLayout(done);
    dv->setContentsMargins(0, 0, 0, 0);
    dv->setSpacing(8);
    dv->addWidget(sectionLabel("Sample"));
    m_dgDoneSample = label({}, "title");
    m_dgDoneSample->setWordWrap(true);
    dv->addWidget(m_dgDoneSample);
    auto* dgDoneRow = new QHBoxLayout;
    dv->addLayout(dgDoneRow);
    dv->addWidget(gasRow(1));
    m_dgDoneLeft = new QLabel;
    m_dgDoneLeft->setObjectName("remaining");
    m_dgDoneLeft->setToolTip("Time left until the station can take the next degas");
    dv->addWidget(m_dgDoneLeft);
    m_dgDoneInfo = label({}, "info");
    m_dgDoneInfo->setWordWrap(true);
    dv->addWidget(m_dgDoneInfo);
    m_dgDoneMass = massEdit();
    m_dgDoneMass->setToolTip("Optional. Replaces the mass before degas in all results per g.");
    dv->addWidget(formRow("Degassed mass (g)", m_dgDoneMass));
    {
        auto* hint = label("Backfill, take the tube off and weigh it on a balance; the instruments do not weigh.", "muted");
        hint->setWordWrap(true);
        dv->addWidget(hint);
    }
    auto* saveMass = new QPushButton("Save mass");
    connect(saveMass, &QPushButton::clicked, this, [this] {
        Sample s;
        if (!m_session->findSample(m_session->sampleOnStation(m_station + 1), &s)) return;
        s.massDegassed = massValue(m_dgDoneMass);
        QString e;
        if (!m_session->saveSample(s, &e)) QMessageBox::warning(this, "Sample", e);
        else statusBar()->showMessage("Degassed mass saved", 4000);
    });
    dv->addWidget(saveMass);
    dv->addStretch();
    auto* toAn = new QPushButton("Analyse this sample");
    toAn->setObjectName("measure");
    connect(toAn, &QPushButton::clicked, this, [this] {
        const QString id = m_session->sampleOnStation(m_station + 1);
        QString e;
        m_session->clearStation(m_station + 1, &e);
        Sample s;
        int port = 0;
        if (m_session->findSample(id, &s) && s.plannedPort) port = s.plannedPort - 1;
        else if (m_session->analyser())
            for (int i = 0; i < kPorts; ++i)
                if (!m_session->analyser()->state().ports[i].busy()) {
                    port = i;
                    break;
                }
        showView(1);
        selectPort(port);
        const int k = m_anSample->findData(id);
        if (k >= 0) {
            m_anSample->setCurrentIndex(k);
            emit m_anSample->activated(k);
        }
    });
    dgDoneRow->addWidget(toAn, 2);
    auto* clear = new QPushButton("Clear");
    m_dgDoneClear = clear;
    clear->setObjectName("clearStation");
    connect(clear, &QPushButton::clicked, this, [this] {
        QString e;
        if (!m_session->clearStation(m_station + 1, &e)) QMessageBox::warning(this, "Station", e);
        m_degasFormKey.clear();
    });
    dgDoneRow->addWidget(clear, 1);
    m_degasPage->addWidget(done);
    {   // page 3: a finished or imported sample, shown as it was degassed (read only)
        auto* vw = new QWidget;
        auto* vv = new QVBoxLayout(vw);
        vv->setContentsMargins(0, 0, 0, 0);
        vv->setSpacing(8);
        vv->addWidget(sectionLabel("Sample"));
        m_dgViewSample = label({}, "title");
        m_dgViewSample->setWordWrap(true);
        vv->addWidget(m_dgViewSample);
        auto* dgViewRow = new QHBoxLayout;
        vv->addLayout(dgViewRow);
        m_dgViewInfo = label({}, "info");
        m_dgViewInfo->setWordWrap(true);
        m_dgViewInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
        vv->addWidget(m_dgViewInfo);
        vv->addStretch();
        auto* res = new QPushButton("Show results");
        connect(res, &QPushButton::clicked, this, [this] {
            const QString id = m_view;
            m_search->clear();
            showView(2);
            selectResult(id);
        });
        dgViewRow->addWidget(res, 2);
        auto* close = new QPushButton("Clear");
        close->setToolTip("Back to the station. The sample stays in Results.");
        connect(close, &QPushButton::clicked, this, [this] { selectStation(m_station); });
        dgViewRow->addWidget(close, 1);
        m_degasPage->addWidget(vw);
    }
    sp->addWidget(right);
    restoreSplit(sp);
    return w;
}

QWidget* MainWindow::buildAnalysis() {
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    auto* sp = splitter("analysis");
    h->addWidget(sp);
    auto* left = sidePanel("left", 270);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(12, 12, 12, 12);
    lv->setSpacing(8);
    lv->addWidget(sectionLabel("Analysis ports"));
    for (int i = 0; i < kPorts; ++i) {
        m_ptCard[i] = unitCard(&m_ptTitle[i], &m_ptBadge[i], &m_ptText[i], &m_ptProg[i]);
        m_ptText[i]->setWordWrap(true);
        connect(m_ptCard[i], &ClickFrame::clicked, this, [this, i] { selectPort(i); });
        lv->addWidget(m_ptCard[i]);
    }
    lv->addSpacing(6);
    lv->addWidget(sectionLabel("Dewar and P₀"));
    m_dewar = label({}, "muted");
    m_dewar->setWordWrap(true);
    lv->addWidget(m_dewar);
    lv->addSpacing(6);
    lv->addWidget(sectionLabel("Instrument"));
    m_manifold = label({}, "mono");
    m_manifold->setWordWrap(true);
    lv->addWidget(m_manifold);
    lv->addStretch();
    sp->addWidget(left);
    auto* centre = new QWidget;
    auto* cv = new QVBoxLayout(centre);
    cv->setContentsMargins(14, 12, 14, 12);
    cv->setSpacing(10);
    auto* card = new QFrame;
    card->setProperty("card", true);
    auto* kv = new QVBoxLayout(card);
    kv->setContentsMargins(14, 10, 14, 10);
    auto* th = new QHBoxLayout;
    m_isoTitle = label({}, "title");
    m_isoNow = label({}, "mono");
    th->addWidget(m_isoTitle, 1);
    th->addWidget(m_isoNow);
    kv->addLayout(th);
    m_isoPlot = new XYPlot;
    m_isoPlot->setLabels("Relative pressure P/P₀", "Quantity adsorbed (cm³ STP per g sample)");
    m_isoPlot->setXLimits(0, 1);
    m_isoPlot->setPlaceholder("1  Choose the degassed sample (or New sample if it was degassed elsewhere)\n2  Check its mass (g) and the analysis method\n3  Fill the Dewar and Start analysis\n\nThe isotherm appears here point by point; the results are under Results.");
    kv->addWidget(m_isoPlot, 1);
    cv->addWidget(card, 1);
    m_steps = new QListWidget;
    m_steps->setObjectName("stepList");
    m_steps->setFixedHeight(118);
    m_steps->setFocusPolicy(Qt::NoFocus);
    m_steps->setSelectionMode(QAbstractItemView::NoSelection);
    m_steps->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);   // follows the newest line
    m_steps->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_steps->setTextElideMode(Qt::ElideRight);
    cv->addWidget(m_steps);
    sp->addWidget(centre);
    // right: the port's sample and method
    auto* right = sidePanel("right", 330);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(14, 12, 14, 12);
    m_anPage = new QStackedWidget;
    rv->addWidget(m_anPage);
    auto* free = new QWidget;
    auto* fv = new QVBoxLayout(free);
    fv->setContentsMargins(0, 0, 0, 0);
    fv->setSpacing(6);
    fv->addWidget(sectionLabel("Sample"));
    m_anSample = new ElideCombo;
    m_anSample->setToolTip("Sample degassed elsewhere: choose New sample.");
    fv->addWidget(m_anSample);
    m_anName = new QLineEdit;
    m_anName->setPlaceholderText("Sample name");
    fv->addWidget(m_anName);
    {   // run controls under the sample name
        auto* row = new QHBoxLayout;
        m_anStart = new QPushButton("Start analysis");
        m_anStart->setObjectName("measure");
        connect(m_anStart, &QPushButton::clicked, this, &MainWindow::startAnalysis);
        row->addWidget(m_anStart, 2);
        auto* clr = new QPushButton("Clear");
        clr->setToolTip("Clear all entries");
        connect(clr, &QPushButton::clicked, this, [this] {
            // a new, empty sample (also unloads one loaded on this port for a joint start)
            if (m_ready.remove(m_port + 1)) refresh();
            const int k = m_anSample->findData(QStringLiteral("new"));
            if (k >= 0) {
                m_anSample->setCurrentIndex(k);
                emit m_anSample->activated(k);
            }
            m_anName->clear();
            m_anMassBefore->clear();
            m_anMassBefore->setReadOnly(false);
            m_anMassBefore->setEnabled(true);
            m_anMassAfter->clear();
            setMaterial(m_anMaterial, {});
        });
        row->addWidget(clr, 1);
        fv->addLayout(row);
    }
    m_anMaterial = materialCombo();
    fv->addWidget(formRow("Material", m_anMaterial));
    m_anMassBefore = massEdit();
    m_anMassBefore->setToolTip("Sample mass (g), weighed before degas.");
    fv->addWidget(formRow("Mass before degas (g)", m_anMassBefore));
    m_anMassAfter = massEdit();
    m_anMassAfter->setToolTip("Optional. Weighed after degas; replaces the mass before degas in all results per g.");
    fv->addWidget(formRow("Degassed mass (g)", m_anMassAfter));
    m_anDegas = label({}, "muted");
    m_anDegas->setWordWrap(true);
    fv->addWidget(formRow("Degas", m_anDegas));
    fv->addSpacing(4);
    fv->addWidget(sectionLabel("Analysis method"));
    m_anMethod = new ElideCombo;
    m_anMethod->setToolTip("Analysis method of this sample. Change it with All method settings…");
    fv->addWidget(m_anMethod);
    m_anGas = label({}, "muted");
    m_anFs = label({}, "muted");
    m_anP0 = label({}, "muted");
    m_anPoints = label({}, "muted");
    fv->addWidget(formRow("Adsorptive", m_anGas));
    fv->addWidget(formRow("Free space", m_anFs));
    m_anLeak = label({}, "muted");
    fv->addWidget(formRow("P₀", m_anP0));
    fv->addWidget(formRow("Leak test", m_anLeak));
    fv->addWidget(formRow("Points", m_anPoints));
    auto* all = new QPushButton("All method settings…");
    connect(all, &QPushButton::clicked, this, &MainWindow::openMethodEditor);
    fv->addWidget(all);
    fv->addStretch();
    m_anPage->addWidget(free);
    connect(m_anSample, LS_INT_SIGNAL(QComboBox, activated), this, [this](int) {
        // the form shows the chosen sample, or an empty one for a new sample
        Sample s;
        const bool found = m_session->findSample(m_anSample->currentData().toString(), &s);
        m_anName->setVisible(!found);
        m_anName->clear();
        setMaterial(m_anMaterial, found ? s.material : QString());
        setMass(m_anMassBefore, found ? s.massBefore : NAN);
        setMass(m_anMassAfter, found ? s.massDegassed : NAN);
        // degassed here with its mass known: only the degassed mass is asked (12-21, user feedback); the mass before
        // degas stays in view, read-only
        const bool degassedHere = found && s.status == Status::Degassed && std::isfinite(s.massBefore) && s.massBefore > 0;
        m_anMassBefore->setReadOnly(degassedHere);
        m_anMassBefore->setEnabled(!degassedHere);
        m_anMassBefore->setToolTip(degassedHere ? QStringLiteral("Weighed before degas (entered at the degas).")
                                                : QStringLiteral("Sample mass (g), weighed before degas."));
        m_anDegas->setText(found && s.degasEnd.isValid() ? s.degas.summary() + QStringLiteral(" · station %1").arg(s.station)
                                                         : QStringLiteral("not degassed here"));
        m_anEdited = found ? s.method : AnalysisMethod::fullIsotherm();
        m_anHaveEdited = true;
        showAnalysisMethod();
        refreshAnalysisForm();
        (degassedHere ? static_cast<QWidget*>(m_anMassAfter) : found ? static_cast<QWidget*>(m_anMassBefore) : m_anName)->setFocus();
    });
    connect(m_anMaterial, LS_INT_SIGNAL(QComboBox, activated), this, [this](int) {
        // the analysis method that suits the material, from the standard ones
        const QString want = material(m_anMaterial->currentData().toString()).analysisMethod;
        for (const AnalysisMethod& m : AnalysisMethod::standards())
            if (!want.isEmpty() && m.name == want) {
                m_anEdited = m;
                m_anHaveEdited = true;
                showAnalysisMethod();
                refreshAnalysisForm();
                statusBar()->showMessage("Analysis method proposed for the material: " + m.name, 6000);
            }
    });
    connect(m_anMethod, LS_INT_SIGNAL(QComboBox, activated), this, [this](int i) {
        const QJsonObject o = m_anMethod->itemData(i).toJsonObject();
        if (!o.isEmpty()) {   // the empty entry is the edited method itself
            m_anEdited = AnalysisMethod::fromJson(o);
            m_anHaveEdited = true;
            showAnalysisMethod();
        }
        refreshAnalysisForm();
    });
    auto* run = new QWidget;
    auto* runv = new QVBoxLayout(run);
    runv->setContentsMargins(0, 0, 0, 0);
    runv->setSpacing(8);
    runv->addWidget(sectionLabel("Sample"));
    m_anRunSample = label({}, "title");
    m_anRunSample->setWordWrap(true);
    runv->addWidget(m_anRunSample);
    auto* runButtons = new QGridLayout;   // two rows: the four do not fit side by side at 1229 px
    runButtons->setSpacing(6);
    runv->addLayout(runButtons);
    m_anRunInfo = label({}, "info");
    m_anRunInfo->setWordWrap(true);
    runv->addWidget(m_anRunInfo);
    runv->addSpacing(6);
    m_anStepHead = label({}, "info");
    m_anStepHead->setWordWrap(true);
    runv->addWidget(m_anStepHead);
    m_anStepList = new QListWidget;
    m_anStepList->setObjectName("stepList");
    m_anStepList->setFocusPolicy(Qt::NoFocus);
    m_anStepList->setSelectionMode(QAbstractItemView::NoSelection);
    m_anStepList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);   // follows the current step
    m_anStepList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_anStepList->setToolTip("The steps of this analysis: ✓ done, ▶ now, then the next ones.");
    runv->addWidget(m_anStepList, 1);
    m_anSkip = new QPushButton("Skip wait");
    m_anSkip->setToolTip("End the current wait now. A point may not be at equilibrium.");
    connect(m_anSkip, &QPushButton::clicked, this, [this] {
        QString e;
        if (!m_session->skipAnalysis(m_port + 1, &e)) statusBar()->showMessage(e, 6000);
    });
    runButtons->addWidget(m_anSkip, 0, 0);
    m_anPause = new QPushButton("Pause");
    m_anPause->setToolTip("Hold the analysis at this step");
    connect(m_anPause, &QPushButton::clicked, this, [this] {
        QString e;
        const bool paused = m_session->analyser() && m_session->analyser()->state().ports[m_port].paused;
        if (!(paused ? m_session->resumeAnalysis(m_port + 1, &e) : m_session->pauseAnalysis(m_port + 1, &e))) statusBar()->showMessage(e, 6000);
        refresh();
    });
    runButtons->addWidget(m_anPause, 0, 1);
    m_anFinish = new QPushButton("Finish now");
    m_anFinish->setToolTip("End the isotherm now, lower the dewar, warm the sample. Measured points are kept.");
    connect(m_anFinish, &QPushButton::clicked, this, [this] {
        QString e;
        if (!m_session->finishAnalysis(m_port + 1, &e)) statusBar()->showMessage(e, 6000);
        refresh();
    });
    runButtons->addWidget(m_anFinish, 1, 0);
    auto* stop = new QPushButton("Stop");
    stop->setObjectName("stop");
    stop->setToolTip("Stop the analysis now. Measured points are kept.");
    connect(stop, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, "Stop analysis", 
                                  (m_anWhose->isVisible() ? QStringLiteral("This may be somebody else's analysis. ") : QString()) +
                                      QStringLiteral("Stop the analysis on port %1? The points measured so far are kept.").arg(m_port + 1)) != QMessageBox::Yes)
            return;
        QString e;
        if (!m_session->stopAnalysis(m_port + 1, &e)) QMessageBox::warning(this, "Stop", e);
    });
    runButtons->addWidget(stop, 1, 1);
    m_anWhose = new QPushButton("Whose points?");   // only for a run taken up again that may be somebody else's
    m_anWhose->setObjectName("whosePoints");
    m_anWhose->hide();
    connect(m_anWhose, &QPushButton::clicked, this, [this] {
        const int port = m_port + 1;
        const auto doubt = [this, port] { return m_session->analyser() ? m_session->analyser()->state().ports[port - 1] : PortState(); };
        const PortState before = doubt();
        const QString asked = before.uncertain;
        QStringList names;
        for (int k : m_session->inDoubtWith(port)) names << m_session->analyser()->state().ports[k - 1].sampleName;
        if (names.isEmpty()) return;
        const QString which = names.join(" and ");
        QMessageBox q(QMessageBox::Question, "Whose points?",
                      asked + QStringLiteral(".\n\nAre the points from %1?\n\nYes: they are kept, and the TriStar is freed at the end.\n"
                                              "No: they go into a sample of their own under Results, and stay in the TriStar for the "
                                              "program that started the analysis.").arg(which), QMessageBox::NoButton, this);
        q.setTextFormat(Qt::PlainText);
        auto* own = q.addButton("Yes", QMessageBox::YesRole);
        auto* other = q.addButton("No", QMessageBox::NoRole);
        q.setDefaultButton(q.addButton(QMessageBox::Cancel));
        q.exec();
        if (q.clickedButton() != own && q.clickedButton() != other) return;
        QString e;
        const PortState after = doubt();
        if (after.uncertain.isEmpty() || after.sampleId != before.sampleId || std::abs(after.uncertainStart - before.uncertainStart) > 60000) e = "The TriStar's analysis has changed meanwhile; nothing was done.";   // the answer was about another
        if (!e.isEmpty() || !m_session->confirmRun(port, q.clickedButton() == own, &e)) QMessageBox::warning(this, "Whose points?", e);
        refresh();
    });
    runButtons->addWidget(m_anWhose, 2, 0, 1, 2);
    m_anPage->addWidget(run);
    auto* done = new QWidget;
    auto* dv = new QVBoxLayout(done);
    dv->setContentsMargins(0, 0, 0, 0);
    dv->setSpacing(8);
    dv->addWidget(sectionLabel("Last sample on this port"));
    m_anDoneSample = label({}, "title");
    m_anDoneSample->setWordWrap(true);
    dv->addWidget(m_anDoneSample);
    auto* anDoneRow = new QHBoxLayout;
    dv->addLayout(anDoneRow);
    m_anDoneInfo = label({}, "info");
    m_anDoneInfo->setWordWrap(true);
    dv->addWidget(m_anDoneInfo);
    dv->addStretch();
    auto* show = new QPushButton("Show results");
    show->setObjectName("measure");
    connect(show, &QPushButton::clicked, this, [this] {
        const QString id = m_session->sampleOnPort(m_port + 1);
        showView(2);
        selectResult(id);
    });
    anDoneRow->addWidget(show, 2);
    auto* next = new QPushButton("Clear");
    next->setToolTip("Free the port. The sample stays in Results.");
    connect(next, &QPushButton::clicked, this, [this] {
        QString e;
        if (!m_session->clearPort(m_port + 1, &e)) {
            QMessageBox::warning(this, "Port", e);
            return;
        }
        m_anFormKey.clear();
        refresh();
    });
    anDoneRow->addWidget(next, 1);
    m_anPage->addWidget(done);
    {   // page 3: a finished or imported sample, shown as it was analysed (read only)
        auto* vw = new QWidget;
        auto* vv = new QVBoxLayout(vw);
        vv->setContentsMargins(0, 0, 0, 0);
        vv->setSpacing(8);
        vv->addWidget(sectionLabel("Sample"));
        m_anViewSample = label({}, "title");
        m_anViewSample->setWordWrap(true);
        vv->addWidget(m_anViewSample);
        auto* anViewRow = new QHBoxLayout;
        vv->addLayout(anViewRow);
        m_anViewInfo = label({}, "info");
        m_anViewInfo->setWordWrap(true);
        m_anViewInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
        vv->addWidget(m_anViewInfo);
        vv->addStretch();
        auto* sheet = new QPushButton("All method settings…");
        sheet->setToolTip("The analysis method this sample was measured with; it can be saved to your methods.");
        connect(sheet, &QPushButton::clicked, this, [this] {
            MethodDialog d(m_viewSample.method, m_session->methodsDir() + "/analysis", QString(), this, true);
            d.exec();
            QSignalBlocker b(m_anMethod);
            loadAnalysisMethods();   // a method saved from the sheet is listed now
        });
        vv->addWidget(sheet);
        auto* res = new QPushButton("Show results");
        res->setObjectName("measure");
        connect(res, &QPushButton::clicked, this, [this] {
            const QString id = m_view;
            m_search->clear();
            showView(2);
            selectResult(id);
        });
        anViewRow->addWidget(res, 2);
        auto* close = new QPushButton("Clear");
        close->setToolTip("Back to the port. The sample stays in Results.");
        connect(close, &QPushButton::clicked, this, [this] { selectPort(m_port); });
        anViewRow->addWidget(close, 1);
        m_anPage->addWidget(vw);
    }
    sp->addWidget(right);
    restoreSplit(sp);
    return w;
}

QWidget* MainWindow::buildResults() {
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    auto* sp = splitter("results");
    h->addWidget(sp);
    auto* left = sidePanel("left", 270);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(12, 12, 12, 12);
    lv->setSpacing(8);
    m_search = new QLineEdit;
    m_search->setPlaceholderText("Search samples");
    m_search->addAction(searchIcon(Theme::current().muted), QLineEdit::LeadingPosition);
    connect(m_search, &QLineEdit::textChanged, this, &MainWindow::refreshResultsList);
    lv->addWidget(m_search);
    m_everyone = new QCheckBox("Everyone's samples");
    connect(m_everyone, &QCheckBox::toggled, this, &MainWindow::refreshResultsList);
    lv->addWidget(m_everyone);
    m_results = new QListWidget;
    m_results->setObjectName("resultList");
    m_results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_results->setTextElideMode(Qt::ElideRight);
    m_results->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_results->setToolTip("Ctrl-click to compare up to 8 samples");
    connect(m_results, &QListWidget::itemSelectionChanged, this, [this] {
        QStringList ids;
        for (int i = 0; i < m_results->count() && ids.size() < 8; ++i)
            if (m_results->item(i)->isSelected()) ids << m_results->item(i)->data(Qt::UserRole).toString();
        const bool changed = (ids.size() >= 2 ? ids : QStringList()) != m_compare;
        m_compare = ids.size() >= 2 ? ids : QStringList();
        if (changed && !m_res.id.isEmpty()) refreshResult();
    });
    connect(m_results, &QListWidget::currentRowChanged, this, [this](int) {
        if (auto* it = m_results->currentItem()) selectResult(it->data(Qt::UserRole).toString());
    });
    lv->addWidget(m_results, 1);
    auto* imp = new QPushButton("Open sample files…");
    imp->setToolTip("TriStar 3000 sample files (.SMP) or reports (.XLS, .xlsx), or LibreSorb sample files (.json), shown in Degas and Analysis as they were treated.");
    connect(imp, &QPushButton::clicked, this, &MainWindow::importSmp);
    lv->addWidget(imp);
    sp->addWidget(left);
    auto* centre = new QWidget;
    auto* cv = new QVBoxLayout(centre);
    cv->setContentsMargins(14, 12, 14, 12);
    auto* card = new QFrame;
    card->setProperty("card", true);
    auto* kv = new QVBoxLayout(card);
    kv->setContentsMargins(14, 10, 14, 10);
    auto* top = new QHBoxLayout;
    auto* seg = new QFrame;
    seg->setObjectName("segment");
    auto* sl = new QHBoxLayout(seg);
    sl->setContentsMargins(4, 4, 4, 4);
    sl->setSpacing(2);
    m_resTabs = new QButtonGroup(this);
    int i = 0;
    for (const char* t : {"Isotherm", "BET", "Langmuir", "t-plot", "αs", "BJH", "Dubinin", "MP", "NLDFT", "f-ratio", "Heat", "Log"}) {
        auto* b = new QPushButton(t);
        b->setProperty("seg", true);
        b->setProperty("compact", true);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        m_resTabs->addButton(b, i++);
        sl->addWidget(b);
    }
    m_resTabs->button(TabBet)->setChecked(true);
    connect(m_resTabs, LS_ID_CLICKED, this, [this](int) { refreshResult(); });
    top->addWidget(seg);
    top->addStretch();
    kv->addLayout(top);
    m_resFit = label({}, "mono");
    m_resFit->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);   // never widens the window
    m_resFit->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    kv->addWidget(m_resFit);
    m_resStack = new QStackedWidget;
    m_resPlot = new XYPlot;
    m_resPlot->setPlaceholder("Choose a sample on the left.");
    connect(m_resPlot, &XYPlot::pointClicked, this, [this](int series, int index) {
        if (m_resTabs->checkedId() != TabIsotherm || m_res.id.isEmpty()) return;
        // series 0 is adsorption; 1 desorption, or adsorption again when there is no desorption branch
        if (m_isoPointIdx[0].isEmpty() && m_isoPointIdx[1].isEmpty()) return;
        const QVector<int>& map = m_isoPointIdx[m_isoPointIdx[1].isEmpty() ? 0 : std::clamp(series, 0, 1)];
        if (index < 0 || index >= map.size()) return;
        const int i = map[index];
        QVector<int>& ex = m_res.report.excluded;
        const Point& q = m_res.points[i];
        const bool out = !ex.contains(i);
        if (out) ex << i;
        else ex.removeAll(i);
        std::sort(ex.begin(), ex.end());
        m_res.note(QStringLiteral("Point %1 (%2, P/P₀ %3) %4").arg(i + 1).arg(q.desorption ? "desorption" : "adsorption")
                       .arg(q.x, 0, 'f', 4).arg(out ? "excluded from the calculations" : "included again"));
        saveReportSettings();
    });
    connect(m_resPlot, &XYPlot::rangeEdited, this, [this](double lo, double hi) {
        const int tab = m_resTabs->checkedId();
        m_resLoading = true;
        if (tab == TabBet || tab == TabLangmuir) {
            m_betLo->setValue(lo);
            m_betHi->setValue(hi);
        } else if (tab == TabTplot) {
            m_tLo->setValue(lo);
            m_tHi->setValue(hi);
        } else if (tab == TabAlphaS) {
            m_asLo->setValue(lo);
            m_asHi->setValue(hi);
        }
        m_resLoading = false;
        saveReportSettings();
    });
    m_resStack->addWidget(m_resPlot);
    m_resLog = new QPlainTextEdit;
    m_resLog->setReadOnly(true);
    m_resLog->setObjectName("trafficLog");
    m_resStack->addWidget(m_resLog);
    kv->addWidget(m_resStack, 1);
    cv->addWidget(card);
    sp->addWidget(centre);
    auto* right = sidePanel("right", 380);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(14, 12, 14, 12);
    rv->setSpacing(6);
    m_resHead = label({}, "title");
    m_resHead->setWordWrap(true);
    rv->addWidget(m_resHead);
    m_resTable = new QTableWidget(0, 2);
    m_resTable->horizontalHeader()->hide();
    m_resTable->verticalHeader()->hide();
    m_resTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_resTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_resTable->verticalHeader()->setDefaultSectionSize(22);
    m_resTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_resTable->setFocusPolicy(Qt::NoFocus);
    m_resTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_resTable->setStyleSheet("QTableWidget { font-size: 13px; }");
    rv->addWidget(m_resTable, 1);
    m_resAdvice = new QLabel;
    m_resAdvice->setObjectName("advice");
    m_resAdvice->setWordWrap(true);
    m_resAdvice->hide();
    m_resAdvice->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_resAdvice->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::MinimumExpanding);   // all of it, never cut off
    m_resAdvice->installEventFilter(this);   // its width changes (window or splitter): fit its height again
    rv->addWidget(m_resAdvice);
    rv->addWidget(m_resSetTitle = sectionLabel("Settings"));
    // one page of settings per tab: only the plot shown
    m_resSettings = new QStackedWidget;
    m_resSettings->installEventFilter(this);   // its width changes: fit the page shown again (wrapped text)
    QVBoxLayout* pv = nullptr;
    auto page = [&] {
        auto* w = new QWidget;
        pv = new QVBoxLayout(w);
        pv->setContentsMargins(0, 0, 0, 0);
        pv->setSpacing(6);
        m_resSettings->addWidget(w);
    };
    auto spin = [&](QDoubleSpinBox** sp, double lo, double hi, int dec) {
        *sp = new QDoubleSpinBox;
        (*sp)->setRange(lo, hi);
        (*sp)->setDecimals(dec);
        (*sp)->setButtonSymbols(QAbstractSpinBox::NoButtons);
        (*sp)->setKeyboardTracking(false);
        connect(*sp, LS_DOUBLE_SIGNAL(QDoubleSpinBox, valueChanged), this, &MainWindow::saveReportSettings);
        return *sp;
    };
    auto range = [&](const QString& name, QDoubleSpinBox** a, QDoubleSpinBox** b, double lo, double hi, int dec) {
        auto* row = new QWidget;
        auto* rh = new QHBoxLayout(row);
        rh->setContentsMargins(0, 0, 0, 0);
        auto* l = label(name, "muted");
        l->setFixedWidth(118);
        rh->addWidget(l);
        rh->addWidget(spin(a, lo, hi, dec), 1);
        rh->addWidget(label("to", "muted"));
        rh->addWidget(spin(b, lo, hi, dec), 1);
        pv->addWidget(row);
    };
    auto curves = [&](QComboBox** c) {
        *c = new QComboBox;
        (*c)->addItem("Harkins–Jura", "harkins-jura");
        (*c)->addItem("Halsey", "halsey");
        (*c)->addItem("Carbon black STSA", "stsa");
        (*c)->addItem("Broekhoff–de Boer", "broekhoff-de-boer");
        connect(*c, LS_INT_SIGNAL(QComboBox, activated), this, &MainWindow::saveReportSettings);
        return *c;
    };
    auto end = [&] { pv->addStretch(1); };
    page();   // isotherm
    pv->addWidget(formRow("Total pore volume at P/P₀", spin(&m_tpvAt, 0.5, 0.999, 3)));
    end();
    page();   // BET
    range("BET P/P₀", &m_betLo, &m_betHi, 0.001, 0.999, 3);
    m_isoRange = new QPushButton("Use ISO 9277 range");
    m_isoRange->setToolTip("Longest BET range up to P/P₀ 0.35 that meets the ISO 9277 criteria, r² ≥ 0.995");
    connect(m_isoRange, &QPushButton::clicked, this, [this] {
        const calc::BetCheck& b = m_report.betCheck;
        if (b.best < 0) return;
        const calc::BetRange& g = b.valid[b.best];
        m_resLoading = true;
        m_betLo->setValue(std::floor(g.lo * 1000.0) / 1000.0);
        m_betHi->setValue(std::ceil(g.hi * 1000.0) / 1000.0);
        m_resLoading = false;
        saveReportSettings();
    });
    pv->addWidget(m_isoRange);
    end();
    page();   // Langmuir
    pv->addWidget(label("The BET points (P/P₀ range on the BET tab).", "muted"));
    end();
    page();   // t-plot
    pv->addWidget(formRow("Thickness curve", curves(&m_tCurve)));
    range("Thickness (Å)", &m_tLo, &m_tHi, 0.5, 50, 2);
    end();
    page();   // alpha-s
    pv->addWidget(formRow("Reference curve", curves(&m_asCurve)));
    range("αs", &m_asLo, &m_asHi, 0.0, 5.0, 2);
    end();
    page();   // BJH
    m_bjhBranch = new QComboBox;
    m_bjhBranch->addItem("Desorption", "desorption");
    m_bjhBranch->addItem("Adsorption", "adsorption");
    connect(m_bjhBranch, LS_INT_SIGNAL(QComboBox, activated), this, &MainWindow::saveReportSettings);
    pv->addWidget(formRow("Branch", m_bjhBranch));
    m_bjhModel = new QComboBox;
    m_bjhModel->addItem("BJH, Halsey", "halsey");
    m_bjhModel->addItem("BJH, Harkins–Jura", "harkins-jura");
    m_bjhModel->addItem("KJS (silica)", "kjs");
    m_bjhModel->setToolTip("KJS (Kruk, Jaroniec, Sayari 1997): Kelvin radius + t + 0.3 nm with the KJS thickness curve; "
                           "silicas, adsorption branch, pores of about 2–6.5 nm");
    connect(m_bjhModel, LS_INT_SIGNAL(QComboBox, activated), this, &MainWindow::saveReportSettings);
    pv->addWidget(formRow("Model", m_bjhModel));
    range("Diameter (nm)", &m_bjhLo, &m_bjhHi, 0.5, 1000, 1);
    end();
    page();   // Dubinin
    m_dubKind = new QComboBox;
    m_dubKind->addItem("Radushkevich", "radushkevich");
    m_dubKind->addItem("Astakhov", "astakhov");
    connect(m_dubKind, LS_INT_SIGNAL(QComboBox, activated), this, &MainWindow::saveReportSettings);
    pv->addWidget(formRow("Equation", m_dubKind));
    range("P/P₀", &m_dubLo, &m_dubHi, 0.0, 0.999, 3);
    {
        auto* row = new QWidget;
        auto* rh = new QHBoxLayout(row);
        rh->setContentsMargins(0, 0, 0, 0);
        auto* l = label("Exponent", "muted");
        l->setFixedWidth(118);
        rh->addWidget(l);
        m_daOpt = new QCheckBox("Optimise");
        m_daOpt->setToolTip("The exponent (1 to 6) with the smallest standard error of the intercept");
        connect(m_daOpt, &QCheckBox::toggled, this, &MainWindow::saveReportSettings);
        rh->addWidget(m_daOpt);
        rh->addWidget(spin(&m_daExp, 0.5, 6, 4), 1);
        pv->addWidget(row);
    }
    pv->addWidget(formRow("Affinity β", spin(&m_dubBeta, 0.01, 2, 3)));
    end();
    page();   // MP
    pv->addWidget(formRow("Thickness curve", curves(&m_mpCurve)));
    pv->addWidget(formRow("Points up to P/P₀", spin(&m_mpHi, 0.05, 0.95, 2)));
    end();
    page();   // NLDFT
    m_resMaterial = materialCombo();
    connect(m_resMaterial, LS_INT_SIGNAL(QComboBox, activated), this, &MainWindow::saveReportSettings);
    pv->addWidget(formRow("Material", m_resMaterial));
    m_nldftKernel = new ElideCombo;
    m_nldftKernel->addItem("Automatic (from the isotherm)", "auto");
    for (const QString& id : nldft::kernelIds()) m_nldftKernel->addItem(nldft::kernelTitle(id), id);
    m_nldftKernel->setToolTip("N₂ at 77 K. Equilibrium kernels go with the desorption branch (or with isotherms "
                              "without hysteresis); adsorption-branch kernels with the adsorption branch.");
    connect(m_nldftKernel, LS_INT_SIGNAL(QComboBox, activated), this, &MainWindow::saveReportSettings);
    pv->addWidget(formRow("Kernel", m_nldftKernel));
    m_nldftBranch = new QComboBox;
    m_nldftBranch->addItem("Adsorption", "adsorption");
    m_nldftBranch->addItem("Desorption", "desorption");
    connect(m_nldftBranch, LS_INT_SIGNAL(QComboBox, activated), this, &MainWindow::saveReportSettings);
    pv->addWidget(formRow("Branch", m_nldftBranch));
    end();
    page();   // f-ratio
    m_fRef = new ElideCombo;
    m_fRef->setToolTip("Choose a non-porous sample of the same material.");
    connect(m_fRef, LS_INT_SIGNAL(QComboBox, activated), this, &MainWindow::saveReportSettings);
    pv->addWidget(formRow("Reference", m_fRef));
    end();
    page();   // heat of adsorption
    end();
    page();   // log
    end();
    rv->addWidget(m_resSettings);
    auto* ex = new QHBoxLayout;
    auto* csv = new QPushButton("Export CSV");
    auto* pdf = new QPushButton("Export PDF");
    connect(csv, &QPushButton::clicked, this, &MainWindow::exportCsv);
    connect(pdf, &QPushButton::clicked, this, &MainWindow::exportPdf);
    ex->addWidget(csv);
    ex->addWidget(pdf);
    rv->addLayout(ex);
    sp->addWidget(right);
    restoreSplit(sp);
    return w;
}

// ---------------------------------------------------------------- view switching

// the assessment wraps: its height follows the text at the panel's width (a splitter gives a label no height for width)
// the settings page shown sets the stack's height, at the stack's width (its wrapped text on as many lines as needed)
void MainWindow::fitResSettings() {
    QWidget* w = m_resSettings->currentWidget();
    if (!w) return;
    const int width = m_resSettings->width();
    const int h = w->hasHeightForWidth() && width > 50 ? w->heightForWidth(width) : w->sizeHint().height();
    m_resSettings->setMaximumHeight(std::max(h, w->minimumSizeHint().height()));
}

void MainWindow::fitAdvice() {
    QTimer::singleShot(0, this, [this] {
        if (!m_resAdvice->isVisible() || m_resAdvice->width() < 50) return;
        m_resAdvice->setMinimumHeight(m_resAdvice->heightForWidth(m_resAdvice->width()));
    });
}

void MainWindow::showView(int i) {
    m_views->setCurrentIndex(i);
    if (auto* b = m_viewGroup->button(i)) b->setChecked(true);
    if (i == 2) refreshResultsList();
    m_degasFormKey.clear();
    m_anFormKey.clear();
    refresh();
}

void MainWindow::setView(const QString& id) {
    m_viewSample = Sample();
    m_view = !id.isEmpty() && m_session->findSample(id, &m_viewSample) ? id : QString();
    m_degasFormKey.clear();
    m_anFormKey.clear();
}

bool MainWindow::leaveView() {
    if (m_view.isEmpty()) return false;
    setView({});
    refresh();
    return true;
}

void MainWindow::selectStation(int i) {
    if (i < 0 || i >= sorb::kStations) return;
    setView({});   // back to the live stations
    m_station = i;
    m_degasFormKey.clear();
    refresh();
}

void MainWindow::selectPort(int i) {
    if (i < 0 || i >= sorb::kPorts) return;
    setView({});
    m_port = i;
    m_anFormKey.clear();
    refreshAnalysis();
}

// ---------------------------------------------------------------- refresh

void MainWindow::refresh() {
    refreshHeader();
    if (m_stack->currentIndex() != 1) return;
    if (m_views->currentIndex() == 0) refreshDegas();
    else if (m_views->currentIndex() == 1) refreshAnalysis();
}

void MainWindow::refreshHeader() {
    const Theme& th = Theme::current();
    Analyser* a = m_session->analyser();
    Degasser* d = m_session->degasser();
    if (a) {
        const AnalyserState s = a->state();
        int busy = 0;
        for (const PortState& p : s.ports) busy += p.busy();
        m_tsDot->setColor(!s.connected ? QColor("#d9534f") : busy ? th.accent : th.green);
        m_tsState->setText(!s.connected ? (s.note.isEmpty() ? QStringLiteral("no answer") : s.note)
                           : busy ? QStringLiteral("analysis on %1 of 3 ports").arg(busy)
                           : a->canControl() ? QStringLiteral("no analysis in progress") : s.note);
    } else {
        m_tsDot->setColor(th.faint);
        m_tsState->setText("not connected");
    }
    if (d) {
        const DegasserState s = d->state();
        int heat = 0, cool = 0;
        for (const StationState& st : s.stations) {
            heat += st.heating();
            cool += st.phase == StationPhase::Cool;
        }
        m_spDot->setColor(!s.connected ? QColor("#d9534f") : heat || cool ? th.accent : th.green);
        m_spState->setText(!s.connected ? (s.note.isEmpty() ? QStringLiteral("no answer") : s.note)
                           : heat ? QStringLiteral("%1 of 6 stations heating").arg(heat)
                           : cool ? QStringLiteral("%1 of 6 stations cooling").arg(cool)
                           : d->canControl() ? QStringLiteral("no degas in progress") : s.note);
    } else {
        m_spDot->setColor(th.faint);
        m_spState->setText("not connected");
    }
    for (QLabel* l : {m_tsState, m_spState}) {
        const QString full = l->text();
        l->setToolTip(full);
        l->setText(l->fontMetrics().elidedText(full, Qt::ElideRight, 190));
    }
    const bool practice = m_session->simulated();
    const bool answers = instrumentAnswers();
    m_link->setText(answers ? "Connected to" : "Not connected.");
    m_link->setToolTip(m_portAnswers.isEmpty() ? QString() : "Serial ports asked:\n" + m_portAnswers.join('\n'));
    m_link->setVisible(!practice);
    if (!m_choosing) m_instrument->select(practice ? "simulator" : "instruments", false);   // (not while its question is open)
    m_instrument->setEnabled(m_signedIn);
    m_connect->setVisible(!practice);
    m_connect->setText(answers ? "Disconnect" : "Find instrument");
    m_connect->setToolTip(answers ? QString() : "Asks every serial port for a TriStar 3000 and a SmartPrep");
    if (m_connect->property("connected").toBool() != answers) {
        m_connect->setProperty("connected", answers);
        m_connect->style()->unpolish(m_connect);
        m_connect->style()->polish(m_connect);
    }
    m_connect->setEnabled(m_signedIn);   // (not on the sign-in page)
    m_tsDot->parentWidget()->setVisible(a);
    m_spDot->parentWidget()->setVisible(d);
    m_sim->setVisible(m_session->simulated());
    m_userChip->setVisible(m_signedIn && !m_session->userName().isEmpty());
    m_userChip->setText(m_session->isAdmin() ? QStringLiteral("Admin") : m_session->userName());
    for (QAbstractButton* b : m_viewGroup->buttons()) b->setEnabled(m_stack->currentIndex() == 1);
    if (m_stationMenu) m_stationMenu->setEnabled(m_signedIn);
    const StationState here = d ? d->state().stations[m_station] : StationState();
    m_dgStart->setEnabled(d && !here.busy());
    m_dgStart->setToolTip(here.busy() ? QStringLiteral("Station %1 is still cooling").arg(m_station + 1)
                          : d ? QString() : QStringLiteral("SmartPrep not connected. Press Find instrument."));
    if (a) {
        const AnalyserState s = a->state();
        m_status1->setText(QStringLiteral("TriStar manifold: pressure %1 mmHg, temperature %2 °C").arg(num(s.manifold, 2), num(s.temperature, 1)));
    } else {
        m_status1->clear();
    }
    m_status2->setText(m_session->simulated() ? QStringLiteral("Simulator, time runs %1× as fast").arg(m_session->simSpeed()) : QString(m_connectError).replace(QChar('\n'), " · "));
    m_status3->setText("Data folder: " + QDir::toNativeSeparators(m_session->dataRoot()));
}

void MainWindow::refreshDegas() {
    Degasser* d = m_session->degasser();
    const DegasserState st = d ? d->state() : DegasserState();
    for (int i = 0; i < kStations; ++i) {
        const StationState& s = st.stations[i];
        const bool showSample = !s.sampleName.isEmpty() && s.phase != StationPhase::Free;
        switch (s.phase) {
        case StationPhase::Free: setBadge(m_stBadge[i], "Free", ""); break;
        case StationPhase::Ramp: setBadge(m_stBadge[i], s.stages > 1 ? QStringLiteral("Heating, stage %1 of %2").arg(s.stage).arg(s.stages) : QStringLiteral("Heating"), "now"); break;
        case StationPhase::Soak: setBadge(m_stBadge[i], QStringLiteral("Holding, stage %1 of %2").arg(s.stage).arg(s.stages), "now"); break;
        case StationPhase::Cool:
            if (s.ended == StationPhase::Stopped) setBadge(m_stBadge[i], "Degas stopped", "stop");
            else setBadge(m_stBadge[i], "Cooling", "now");
            break;
        case StationPhase::Done: setBadge(m_stBadge[i], "Degassed", "ok"); break;
        case StationPhase::Stopped: setBadge(m_stBadge[i], "Degas stopped", "stop"); break;
        }
        setTitle(m_stTitle[i], m_stBadge[i], showSample ? QStringLiteral("%1 · %2").arg(i + 1).arg(s.sampleName) : QString::number(i + 1));
        QString text = std::isfinite(s.temp) ? QStringLiteral("%1 °C").arg(s.temp, 0, 'f', 0) : QString();
        if (s.phase == StationPhase::Ramp) text += QStringLiteral(" → %1 °C").arg(s.setpoint, 0, 'f', 0), text.replace(" °C → ", " → ");
        if (s.busy() && std::isfinite(s.minutesLeft)) text += ", ready in " + minutesText(s.minutesLeft);
        if (s.phase == StationPhase::Done) text += " · ready for analysis";
        if (s.gas && !s.heating()) text += " · gas on";
        m_stText[i]->setText(text);
        const bool prog = s.busy() && s.minutesTotal > 0 && std::isfinite(s.minutesLeft);
        m_stProg[i]->setVisible(prog);
        if (prog) m_stProg[i]->setValue(int(1000 * std::clamp(1 - s.minutesLeft / s.minutesTotal, 0.0, 1.0)));
        const bool sel = m_view.isEmpty() && i == m_station;   // none while a sample file is shown
        if (m_stCard[i]->property("selected").toBool() != sel) {
            m_stCard[i]->setProperty("selected", sel);
            repolish(m_stCard[i]);
        }
    }
    const StationState& s = st.stations[m_station];
    // the plot: planned and measured temperature
    Sample smp;
    const bool viewing = !m_view.isEmpty();
    if (viewing) smp = m_viewSample;
    const QString id = viewing ? m_view : m_session->sampleOnStation(m_station + 1);
    const bool have = viewing || (!id.isEmpty() && s.phase != StationPhase::Free && m_session->findSample(id, &smp));
    const QDateTime when = smp.degasStart.isValid() ? smp.degasStart : smp.end.isValid() ? smp.end : smp.created;
    m_degasTitle->setText(viewing ? QStringLiteral("%1 · %2").arg(smp.name, when.toString("d MMM yyyy"))
                          : have  ? QStringLiteral("Station %1 · %2").arg(m_station + 1).arg(smp.name)
                                  : QStringLiteral("Station %1").arg(m_station + 1));
    if (viewing) m_degasNow->clear();
    else m_degasNow->setText(std::isfinite(s.temp) ? QStringLiteral("station now %1 °C%2").arg(s.temp, 0, 'f', 1).arg(s.busy() ? QStringLiteral(" · set to %1 °C").arg(s.setpoint, 0, 'f', 0) + (std::isfinite(s.minutesLeft) ? " · sample ready in " + minutesText(s.minutesLeft) : QString()) : QString()) : QString());
    QVector<XYPlot::Series> series;
    if (have) {
        const Theme& th = Theme::current();
        XYPlot::Series planned;
        planned.color = th.muted;
        planned.dashed = true;
        planned.markers = false;
        planned.label = "planned";
        double t = 0, temp = smp.degasTrace.isEmpty() ? 25 : smp.degasTrace.first().y();
        planned.pts << QPointF(0, temp);
        for (const DegasStage& g : smp.degas.stages) {
            t += std::abs(g.temp - temp) / std::max(0.1, g.rate);
            planned.pts << QPointF(t, g.temp);
            t += g.soak;
            planned.pts << QPointF(t, g.temp);
            temp = g.temp;
        }
        for (int k = 1; k <= 12 && temp > kStationFreeTemp; ++k) {   // the cooling, evenly spaced in temperature
            const double at = temp + (kStationFreeTemp - temp) * k / 12;
            planned.pts << QPointF(t + stationCoolingMinutes(temp) - stationCoolingMinutes(at), at);
        }
        XYPlot::Series measured;
        measured.color = th.accent;
        measured.markers = false;
        measured.label = "measured";
        measured.pts = smp.degasTrace;
        if (!smp.degas.stages.isEmpty()) series << planned;
        if (!measured.pts.isEmpty() || !viewing) series << measured;
    }
    m_degasPlot->setSeries(series);
    // the right panel
    const int page = viewing ? 3 : s.heating() ? 1 : s.phase != StationPhase::Free && have ? 2 : 0;   // (cooling after Clear: the form)
    const QString key = QStringLiteral("%1-%2-%3").arg(m_station).arg(page).arg(id);
    if (key != m_degasFormKey) {
        m_degasFormKey = key;
        m_degasPage->setCurrentIndex(page);
        refreshDegasForm();
    }
    if (page == 1 || page == 2) {
        const int k = page - 1;
        const bool can = d && d->canControl() && st.connected && !s.heating();
        m_dgGas[k]->setText(s.gas ? "Gas on" : "Gas off");
        m_dgGasSet[k]->setText(s.gas ? "Turn gas off" : "Turn gas on");
        m_dgGasSet[k]->setEnabled(can);
        m_dgGasSet[k]->setToolTip(s.heating() ? QStringLiteral("The degas sets the gas while it heats") : QString());
    }
    if (page == 1 && !have) {   // a degas of other software
        m_dgRunSample->setText(QStringLiteral("Station %1").arg(m_station + 1));
        m_dgRunLeft->clear();
        m_dgRunInfo->setText("Not started by LibreSorb");
    }
    if (page == 2) {
        const bool cooling = s.phase == StationPhase::Cool;
        const bool ok = smp.status != Status::New && s.ended != StationPhase::Stopped;
        const QString skipped = smp.degasSkipped ? QStringLiteral(" (a stage was skipped)") : QString();
        const QString times = QStringLiteral("%1 to %2").arg(clockText(smp.degasStart), clockText(smp.degasEnd));
        QString info = smp.degas.summary() + "\n";
        if (cooling) info += (ok ? QStringLiteral("Heating finished. Station cooling, now %1 °C") : QStringLiteral("Degas stopped. Station still hot, now %1 °C")).arg(s.temp, 0, 'f', 0) +
                             "\nHeated " + times + skipped;
        else info += (ok ? QStringLiteral("Degassed ") : QStringLiteral("Degas stopped: ")) + times + skipped;
        m_dgDoneInfo->setText(info);
        m_dgDoneLeft->setVisible(cooling && std::isfinite(s.minutesLeft));
        m_dgDoneLeft->setText("Station free in\n" + minutesText(s.minutesLeft) +
                              (m_session->simulated() ? QString()
                                                      : "\nat " + clockText(QDateTime::currentDateTime().addSecs(qint64(s.minutesLeft * 60)))));
        m_dgDoneClear->setEnabled(!s.gas);
        m_dgDoneClear->setToolTip(s.gas ? QStringLiteral("Turn the gas off first.")
                                  : cooling ? QStringLiteral("Takes the sample off; the station can heat again when it has cooled. The sample stays in Results.")
                                            : QStringLiteral("Frees the station for the next sample; the sample stays in Results."));
    }
    if (page == 1 && have) {
        QString info = smp.degas.summary();
        if (s.phase == StationPhase::Soak) info += QStringLiteral("\nStage %1 of %2: held at %3 °C for another %4").arg(s.stage).arg(s.stages).arg(s.setpoint, 0, 'f', 0).arg(minutesText(s.soakLeft));
        else if (s.phase == StationPhase::Ramp) info += QStringLiteral("\nStage %1 of %2: heating to %3 °C").arg(s.stage).arg(s.stages).arg(s.setpoint, 0, 'f', 0);
        info += QStringLiteral("\nDegas started %1").arg(clockText(smp.degasStart));
        if (smp.plannedPort) info += QStringLiteral("\nThen analyse on port %1").arg(smp.plannedPort);
        if (std::isfinite(smp.massBefore)) info += QStringLiteral("\nMass before degas %1 g").arg(smp.massBefore, 0, 'f', 4);
        m_dgRunSample->setText(smp.name + "  " + smp.id);
        m_dgRunLeft->setText(std::isfinite(s.minutesLeft)
                                 ? "Sample ready in\n" + minutesText(s.minutesLeft) +
                                       (m_session->simulated() ? QString()
                                                               : "\nat " + clockText(QDateTime::currentDateTime().addSecs(qint64(s.minutesLeft * 60))))
                                 : QString());
        m_dgRunInfo->setText(info);
    }
}

void MainWindow::refreshDegasForm() {
    const int page = m_degasPage->currentIndex();
    Sample smp;
    if (page == 3) {
        smp = m_viewSample;
        QStringList info;
        for (int k = 0; k < smp.degas.stages.size(); ++k) {
            const DegasStage& g = smp.degas.stages[k];
            info << QStringLiteral("Stage %1: to %2 °C at %3 °C/min, hold %4 min").arg(k + 1).arg(g.temp, 0, 'f', 0).arg(g.rate, 0, 'f', 0).arg(g.soak, 0, 'f', 0);
        }
        if (smp.degas.stages.isEmpty()) info << "No degas programme recorded";
        if (smp.degasStart.isValid())
            info << QStringLiteral("Heated from %1 to %2").arg(smp.degasStart.toString("d MMM yyyy HH:mm"),
                                                         smp.degasEnd.isValid() ? smp.degasEnd.toString("d MMM HH:mm") + QStringLiteral(", then cooled")
                                                                                : QStringLiteral("(end not recorded)"))
                 + (smp.degasSkipped ? QStringLiteral(" (a stage was skipped)") : QString());
        else info << "Degas time not recorded";
        if (std::isfinite(smp.massBefore)) info << QStringLiteral("Mass before degas %1 g").arg(smp.massBefore, 0, 'f', 4);
        if (std::isfinite(smp.massDegassed)) info << QStringLiteral("Degassed mass %1 g").arg(smp.massDegassed, 0, 'f', 4);
        if (!smp.source.isEmpty()) info << "From " + smp.source;
        m_dgViewSample->setText(smp.name + "  " + smp.id);
        m_dgViewInfo->setText((smp.degas.stages.isEmpty() ? QString() : smp.degas.name + "\n") + info.join("\n"));
        return;
    }
    const QString id = m_session->sampleOnStation(m_station + 1);
    m_session->findSample(id, &smp);
    if (page == 0) {
        // a sample entered before (not yet degassed, or to degas again) can be picked; else the form is a new sample
        m_dgSample->clear();
        m_dgSample->addItem("None: a new sample", QString());
        for (const Sample& s : m_session->samples())
            if (s.status == Status::New || s.status == Status::Degassed)
                m_dgSample->addItem(QStringLiteral("%1 · %2").arg(s.name, s.id), s.id);
        m_dgSample->setVisible(m_dgSample->count() > 1);
        m_dgEarlier->setVisible(m_dgSample->count() > 1);
        m_dgName->clear();
        m_dgMass->clear();
        loadDegasMethods();
        if (m_dgMethod->count()) emit m_dgMethod->activated(0);
        m_dgPlanned->setCurrentIndex(0);
        m_degasPlot->setPlaceholder("1  Name the sample and enter its mass (g)\n2  Choose a degas method, or edit its stages\n3  Start degas\n\nWhen it is degassed, analyse it on a free port under Analysis.");
    } else if (page == 2) {
        m_dgDoneSample->setText(smp.name + "  " + smp.id);
        setMass(m_dgDoneMass, smp.massDegassed);
    }
}

void MainWindow::loadDegasMethods() {
    m_dgMethod->clear();
    for (const DegasMethod& m : DegasMethod::standards()) m_dgMethod->addItem(m.name, m.toJson());
    for (const auto& n : listDegasMethods(m_session->dataRoot(), m_session->userSlug()))
        m_dgMethod->addItem(n.m.name + (n.lab ? QStringLiteral(" (lab)") : QString()), n.m.toJson());
    // the user's last degas method first
    const QVector<Sample> mine = m_session->samples();
    for (const Sample& s : mine)
        if (s.degasStart.isValid()) {
            m_dgMethod->insertItem(0, "Last used: " + s.degas.summary(), s.degas.toJson());
            break;
        }
    m_dgMethod->setCurrentIndex(0);
}

void MainWindow::refreshAnalysis() {
    Analyser* a = m_session->analyser();
    const AnalyserState st = a ? a->state() : AnalyserState();
    for (int i = 0; i < kPorts; ++i) {
        const PortState& p = st.ports[i];
        const bool show = !p.sampleName.isEmpty() && p.phase != Phase::Idle;
        if (!p.uncertain.isEmpty()) setBadge(m_ptBadge[i], "Whose points?", "stop");
        else if (p.phase == Phase::Adsorption || p.phase == Phase::Desorption)
            setBadge(m_ptBadge[i], QStringLiteral("Point %1 of %2").arg(p.point).arg(p.total), "now");
        else if (p.busy()) setBadge(m_ptBadge[i], phaseText(p.phase), "now");
        else if (m_ready.contains(i + 1)) setBadge(m_ptBadge[i], "Sample loaded", "now");
        else if (p.phase == Phase::Done) setBadge(m_ptBadge[i], "Analysed", "ok");
        else if (p.phase == Phase::Stopped) setBadge(m_ptBadge[i], "Analysis stopped", "stop");
        else if (p.elsewhere) setBadge(m_ptBadge[i], "Other program", "now");
        else setBadge(m_ptBadge[i], "Free", "");
        const QString onPort = m_ready.contains(i + 1) && !p.busy() ? m_ready[i + 1].name : show ? p.sampleName : QString();
        setTitle(m_ptTitle[i], m_ptBadge[i], onPort.isEmpty() ? QString::number(i + 1) : QStringLiteral("%1 · %2").arg(i + 1).arg(onPort));
        QString text = m_ready.contains(i + 1) && !p.busy() ? QStringLiteral("Starts with the other loaded ports") : p.busy() ? p.step : p.phase == Phase::Idle ? (p.step.isEmpty() ? QStringLiteral("Choose a degassed sample") : p.step) : QString();
        if (p.busy() && std::isfinite(p.minutesLeft)) text += " · analysis ends in " + minutesText(p.minutesLeft);
        if (!p.busy() && std::isfinite(p.pressure) && !a->canControl()) text += QStringLiteral(" Pressure %1 mmHg").arg(p.pressure, 0, 'f', 2);
        m_ptText[i]->setText(text);
        m_ptProg[i]->setVisible(p.busy());
        if (p.total > 0) m_ptProg[i]->setValue(int(1000.0 * std::max(0, p.point - 1) / p.total));
        const bool sel = m_view.isEmpty() && i == m_port;
        if (m_ptCard[i]->property("selected").toBool() != sel) {
            m_ptCard[i]->setProperty("selected", sel);
            repolish(m_ptCard[i]);
        }
    }
    if (a) {
        m_dewar->setText(QStringLiteral("Dewar %1%2\nSaturation pressure P₀ %3 mmHg")
                             .arg(st.dewarUp ? "raised" : "lowered")
                             .arg(std::isfinite(st.dewarLevel) ? QStringLiteral(", N₂(l) %1 %").arg(st.dewarLevel * 100, 0, 'f', 0) : QString())
                             .arg(num(st.p0, 1)));
        m_manifold->setText(QStringLiteral("Manifold pressure %1 mmHg\nManifold temperature %2 °C\nPort 1 pressure %3 mmHg\nPort 2 pressure %4 mmHg\nPort 3 pressure %5 mmHg")
                                .arg(num(st.manifold, 2), num(st.temperature, 1), num(st.ports[0].pressure, 2),
                                     num(st.ports[1].pressure, 2), num(st.ports[2].pressure, 2)));
    } else {
        m_dewar->setText("TriStar not connected");
        m_manifold->clear();
    }
    // centre: the port's isotherm
    const PortState& p = st.ports[m_port];
    Sample smp;
    const bool viewing = !m_view.isEmpty();
    if (viewing) smp = m_viewSample;
    const QString id = viewing ? m_view : m_session->sampleOnPort(m_port + 1);
    const bool have = viewing || (!id.isEmpty() && p.phase != Phase::Idle && m_session->findSample(id, &smp));
    m_isoTitle->setText(viewing ? QStringLiteral("%1 · %2").arg(smp.name, (smp.end.isValid() ? smp.end : smp.created).toString("d MMM yyyy"))
                        : have  ? QStringLiteral("Port %1 · %2").arg(m_port + 1).arg(smp.name)
                                : QStringLiteral("Port %1").arg(m_port + 1));
    QVector<XYPlot::Series> series;
    if (have) {
        const Theme& th = Theme::current();
        XYPlot::Series ads, des;
        ads.color = th.accent;
        ads.label = "adsorption";
        des.color = th.blue;
        des.label = "desorption";
        for (const Point& q : smp.points) (q.desorption ? des : ads).pts << QPointF(q.x, q.n);
        series << ads;
        if (!des.pts.isEmpty()) series << des;
        if (!smp.points.isEmpty()) {
            const Point& l = smp.points.last();
            m_isoNow->setText(QStringLiteral("last point: P/P₀ %1, adsorbed %2 cm³ STP per g").arg(l.x, 0, 'f', 4).arg(l.n, 0, 'f', 3));
        } else {
            m_isoNow->setText(p.busy() && !viewing ? p.step : QString());
        }
        m_steps->clear();
        const int from = std::max(0, int(smp.log.size()) - 5);
        for (int i = from; i < smp.log.size(); ++i)
            m_steps->addItem(smp.log[i].t.toString("HH:mm") + "   " + smp.log[i].text);
        if (p.busy() && !viewing) m_steps->addItem("now     " + p.step);
        m_steps->scrollToBottom();
    } else {
        m_isoNow->clear();
        m_steps->clear();
    }
    m_isoPlot->setSeries(series);
    const int page = viewing ? 3 : p.busy() ? 1 : (p.phase == Phase::Done || p.phase == Phase::Stopped) && have ? 2 : 0;
    const QString key = m_anFormKey == "free-forced" && !p.busy() && !viewing ? m_anFormKey : QStringLiteral("%1-%2-%3").arg(m_port).arg(page).arg(id);
    if (key != m_anFormKey) {
        m_anFormKey = key;
        m_anPage->setCurrentIndex(page);
        if (page == 0) {   // fill the sample list: degassed samples first
            m_anSample->clear();
            QVector<Sample> all = m_session->samples();
            for (int pass = 0; pass < 2; ++pass)
                for (const Sample& s : all) {
                    const bool degassed = s.status == Status::Degassed;
                    const bool candidate = degassed || s.status == Status::New || s.status == Status::Stopped;
                    if (!candidate || degassed != (pass == 0)) continue;
                    bool loaded = false;   // on another port already, waiting to start
                    for (auto it = m_ready.begin(); it != m_ready.end(); ++it) loaded |= it.key() != m_port + 1 && it.value().id == s.id;
                    if (loaded) continue;
                    m_anSample->addItem(QStringLiteral("%1 · %2").arg(s.name, degassed ? QStringLiteral("degassed") : statusLabel(s.status, s.start.isValid()).toLower()), s.id);
                }
            m_anSample->addItem("New sample (degassed elsewhere)", QStringLiteral("new"));
            loadAnalysisMethods();
            emit m_anSample->activated(0);
        } else if (page == 3) {
            const AnalysisMethod& m = smp.method;
            QStringList info;
            info << m.name << QStringLiteral("%1 at %2 K").arg(m.gas.formula).arg(m.gas.bathK, 0, 'f', 1);
            info << (m.freeSpace == "measured" ? QStringLiteral("Free space measured (helium)")
                     : m.freeSpace == "calculated" ? QStringLiteral("Free space calculated")
                                                   : QStringLiteral("Free space entered"));
            if (std::isfinite(smp.warmFs) && std::isfinite(smp.coldFs))
                info << "  " + freeSpaceLine(QString::number(smp.warmFs, 'f', 4), QString::number(smp.coldFs, 'f', 4),
                                             m.freeSpace == "measured", m.gas.bathK);
            info << (m.p0Mode == "intervals" ? QStringLiteral("P₀ measured every %1 min").arg(m.p0IntervalMin)
                                             : QStringLiteral("P₀ entered %1 mmHg").arg(m.p0, 0, 'f', 2));
            info << QStringLiteral("Equilibration interval %1 s").arg(m.equilS) << m.pointsSummary();
            if (std::isfinite(smp.mass())) info << QStringLiteral("Mass %1 g (%2)").arg(smp.mass(), 0, 'f', 4).arg(massBasis(smp));
            info << QStringLiteral("%1, %2 points").arg(statusLabel(smp.status, smp.start.isValid())).arg(smp.points.size());
            if (smp.start.isValid())
                info << QStringLiteral("Analysed from %1 to %2").arg(smp.start.toString("d MMM yyyy HH:mm"),
                                                              smp.end.isValid() ? smp.end.toString("d MMM HH:mm") : QStringLiteral("(end not recorded)"));
            if (!smp.instrument.isEmpty()) info << smp.instrument;
            m_anViewSample->setText(smp.name + "  " + smp.id);
            m_anViewInfo->setText(info.join("\n"));
        } else if (page == 2) {
            m_anDoneSample->setText(smp.name + "  " + smp.id);
            const Report r = computeReport(smp);
            m_anDoneInfo->setText(QStringLiteral("%1, %2 points measured\n%3 to %4%5")
                                      .arg(statusLabel(smp.status, smp.start.isValid()))
                                      .arg(smp.points.size())
                                      .arg(smp.start.toString("d MMM HH:mm"), smp.end.toString("d MMM HH:mm"))
                                      .arg(r.bet.valid ? QStringLiteral("\nBET surface area %1 m²/g").arg(r.bet.area, 0, 'f', 2) : r.betFault().isEmpty() ? QString() : "\nBET surface area: " + r.betFault()));
        }
    }
    if (page == 1 && have) {
        m_anRunSample->setText(smp.name + "  " + smp.id);
        m_anRunInfo->setText(QStringLiteral("%1\nMass %2 g (%6) · %3\nAnalysis started %4, ends in about %5")
                                 .arg(smp.method.name)
                                 .arg(smp.mass(), 0, 'f', 4)
                                 .arg(smp.method.pointsSummary(), clockText(smp.start), minutesText(p.minutesLeft), massBasis(smp)));
        if (!p.uncertain.isEmpty())
            m_anRunInfo->setText(p.uncertain + ". Choose Whose points?; the TriStar keeps them until then.");
        m_anWhose->setVisible(!p.uncertain.isEmpty());
        // "Step 34 of 91: settling at P/P₀ 0.20 · 35 s", "Step 1 of 91: evacuating · 2 min 40 s left"
        auto secs = [](double v) {
            const int t = int(std::round(v));
            return t < 60 ? QStringLiteral("%1 s").arg(t) : QStringLiteral("%1 min %2 s").arg(t / 60).arg(t % 60, 2, 10, QChar('0'));
        };
        QString head = p.stepIndex >= 0 && !p.steps.isEmpty() ? QStringLiteral("Step %1 of %2: ").arg(p.stepIndex + 1).arg(p.steps.size()) : QString();
        head += p.step;
        if (std::isfinite(p.waitLeft)) head += " · step ends in " + secs(p.waitLeft);
        else if (std::isfinite(p.settling)) head += " · settling for " + secs(p.settling);
        if (p.paused) head += " · analysis paused";
        m_anStepHead->setText(head);
        if (m_anStepList->count() != p.steps.size()) {
            m_anStepList->clear();
            for (const QString& n : p.steps) m_anStepList->addItem(n);
        }
        for (int i = 0; i < m_anStepList->count(); ++i) {
            QListWidgetItem* it = m_anStepList->item(i);
            const QString mark = i < p.stepIndex ? QStringLiteral("✓  ") : i == p.stepIndex ? QStringLiteral("▶  ") : QStringLiteral("    ");
            it->setText(mark + p.steps[i]);
            QFont f = it->font();
            f.setBold(i == p.stepIndex);
            it->setFont(f);
            it->setForeground(i < p.stepIndex ? qtcompat::placeholderColor(palette()) : palette().color(QPalette::Text));
        }
        if (p.stepIndex >= 0 && p.stepIndex < m_anStepList->count() && m_anRunKey != smp.id + QString::number(p.stepIndex)) {
            m_anRunKey = smp.id + QString::number(p.stepIndex);
            m_anStepList->scrollToItem(m_anStepList->item(std::max(0, p.stepIndex - 2)), QAbstractItemView::PositionAtTop);
        }
        m_anSkip->setEnabled(p.canSkip && !p.paused);
        m_anFinish->setEnabled(p.canFinish);
        m_anPause->setText(p.paused ? "Resume" : "Pause");
    }
    if (page == 0 && !viewing) m_anStart->setEnabled(a && a->canControl() && m_anSample->count() > 0);
    m_anStart->setToolTip(!a ? QStringLiteral("Choose the instruments or the simulator at the top left")
                          : !a->canControl() ? QStringLiteral("The instrument is connected for monitoring only.") : QString());
}

void MainWindow::loadAnalysisMethods() {
    m_anMethod->clear();
    for (const AnalysisMethod& m : AnalysisMethod::standards()) m_anMethod->addItem(chem(m.name), m.toJson());
    for (const auto& n : listAnalysisMethods(m_session->dataRoot(), m_session->userSlug()))
        m_anMethod->addItem(chem(n.m.name) + (n.lab ? QStringLiteral(" (lab)") : QString()), n.m.toJson());
}

// The list shows each method once; a method changed in All method settings (or the sample's own, if it matches
// none) is added at the top as "… (edited)".
void MainWindow::showAnalysisMethod() {
    QSignalBlocker b(m_anMethod);
    if (m_anMethod->count() && m_anMethod->itemData(0).toJsonObject().isEmpty()) m_anMethod->removeItem(0);
    const AnalysisMethod m = m_anHaveEdited ? m_anEdited : AnalysisMethod::fullIsotherm();
    const QJsonObject want = m.toJson();
    for (int i = 0; i < m_anMethod->count(); ++i)
        if (m_anMethod->itemData(i).toJsonObject() == want) return m_anMethod->setCurrentIndex(i);
    m_anMethod->insertItem(0, chem(m.name) + " (edited)", QJsonObject());
    m_anMethod->setCurrentIndex(0);
}

void MainWindow::refreshAnalysisForm() {
    const AnalysisMethod m = m_anHaveEdited ? m_anEdited : AnalysisMethod::fullIsotherm();
    m_anGas->setText(QStringLiteral("%1 at %2 K").arg(chem(m.gas.formula)).arg(m.gas.bathK, 0, 'f', 1));
    m_anFs->setText(m.freeSpace == "measured"     ? QStringLiteral("Measured (helium)")
                    : m.freeSpace == "calculated" ? QStringLiteral("Calculated: not available, edit the method")
                                                  : QStringLiteral("Entered: %1 cm³ STP at room temperature, %2 cm³ STP %3").arg(m.warmFs).arg(m.coldFs).arg(bathPlace(m.gas.bathK)));
    m_anP0->setText(m.p0Mode == "intervals" ? QStringLiteral("Measured every %1 min").arg(m.p0IntervalMin) : QStringLiteral("Entered %1 mmHg").arg(m.p0));
    m_anPoints->setText(m.pointsSummary());
    m_anPoints->setWordWrap(true);
    m_anLeak->setText(m.leakTest ? QStringLiteral("%1 s").arg(m.leakTestS) : QStringLiteral("off"));
}

void MainWindow::openMethodEditor() {
    if (m_views->currentIndex() != 1) showView(1);   // showView refills the form: only when coming from elsewhere
    AnalysisMethod m = m_anHaveEdited ? m_anEdited : AnalysisMethod::fullIsotherm();
    MethodDialog d(m, m_session->methodsDir() + "/analysis", m_session->isAdmin() ? m_session->labMethodsDir() + "/analysis" : QString(), this);
    if (d.exec() != QDialog::Accepted) return;
    m_anEdited = d.method();
    m_anHaveEdited = true;
    {
        QSignalBlocker b(m_anMethod);
        loadAnalysisMethods();   // a method saved in the dialog is listed now
    }
    showAnalysisMethod();
    refreshAnalysisForm();
}

// ---------------------------------------------------------------- results

void MainWindow::refreshResultsList() {
    {   // the f-ratio references: every measured sample
        QSignalBlocker fb(m_fRef);
        m_fRef->clear();
        m_fRef->addItem("None", QString());
        for (const Sample& s : m_session->samples(true))
            if (s.hasData()) m_fRef->addItem(QStringLiteral("%1 · %2").arg(s.name, s.id), s.id);
        m_fRef->setCurrentIndex(std::max(0, m_fRef->findData(m_res.report.fRatioRef)));
    }
    const QString keep = m_res.id;
    const QString q = m_search->text().trimmed();
    QSignalBlocker b(m_results);
    m_results->clear();
    for (const Sample& s : m_session->samples(m_everyone->isChecked())) {
        if (!s.hasData()) continue;
        if (!q.isEmpty() && !s.name.contains(q, Qt::CaseInsensitive) && !s.id.contains(q) && !s.source.contains(q, Qt::CaseInsensitive) &&
            !s.owner.contains(q, Qt::CaseInsensitive) &&
            !(!s.material.isEmpty() && material(s.material).title.contains(q, Qt::CaseInsensitive)))
            continue;
        const QString when = (s.end.isValid() ? QString() : s.start.isValid() ? QStringLiteral("since ") : QStringLiteral("· entered ")) +
                             (s.end.isValid() ? s.end : s.start.isValid() ? s.start : s.created).toString("d MMM yyyy");
        auto* it = new QListWidgetItem(QStringLiteral("%1\n%2 %3%4")
                                           .arg(s.name, statusLabel(s.status, s.start.isValid()) + (s.uncertain.isEmpty() ? QString() : QStringLiteral(", points uncertain")), when,
                                                m_everyone->isChecked() ? " · " + s.owner : QString()),
                                       m_results);
        it->setData(Qt::UserRole, s.id);
        if (s.id == keep) m_results->setCurrentItem(it);
    }
    b.unblock();
    if (!m_results->currentItem() && m_results->count()) {
        m_results->setCurrentRow(0);
        selectResult(m_results->item(0)->data(Qt::UserRole).toString());
    } else if (!m_results->count()) {
        m_res = Sample();
        refreshResult();
    }
}

void MainWindow::selectResult(const QString& id, int tab) {
    Sample s;
    if (!m_session->findSample(id, &s)) return;
    m_res = s;
    if (QAbstractButton* b = tab >= 0 ? m_resTabs->button(tab) : nullptr) b->setChecked(true);
    for (int i = 0; i < m_results->count(); ++i)
        if (m_results->item(i)->data(Qt::UserRole).toString() == id && m_results->currentRow() != i) {
            QSignalBlocker b(m_results);
            m_results->setCurrentRow(i);
        }
    m_resLoading = true;
    m_betLo->setValue(s.report.betLo);
    m_betHi->setValue(s.report.betHi);
    m_tCurve->setCurrentIndex(std::max(0, m_tCurve->findData(s.report.tCurve)));
    m_tLo->setValue(s.report.tMin);
    m_tHi->setValue(s.report.tMax);
    m_bjhBranch->setCurrentIndex(std::max(0, m_bjhBranch->findData(s.report.bjhBranch)));
    m_bjhModel->setCurrentIndex(std::max(0, m_bjhModel->findData(s.report.bjhCurve)));
    m_bjhLo->setValue(s.report.bjhMinNm);
    m_bjhHi->setValue(s.report.bjhMaxNm);
    m_tpvAt->setValue(s.report.tpvAt);
    m_asCurve->setCurrentIndex(std::max(0, m_asCurve->findData(s.report.asCurve)));
    m_asLo->setValue(s.report.asLo);
    m_asHi->setValue(s.report.asHi);
    m_dubKind->setCurrentIndex(std::max(0, m_dubKind->findData(s.report.dubKind)));
    m_dubLo->setValue(s.report.dubLo);
    m_dubHi->setValue(s.report.dubHi);
    m_daOpt->setChecked(s.report.daOptimise);
    m_daExp->setValue(s.report.daExponent);
    m_dubBeta->setValue(s.report.dubBeta);
    m_mpCurve->setCurrentIndex(std::max(0, m_mpCurve->findData(s.report.mpCurve)));
    m_mpHi->setValue(s.report.mpHi);
    m_nldftKernel->setCurrentIndex(std::max(0, m_nldftKernel->findData(s.report.nldftKernel)));
    m_nldftBranch->setCurrentIndex(std::max(0, m_nldftBranch->findData(s.report.nldftBranch)));
    setMaterial(m_resMaterial, s.material);
    m_fRef->setCurrentIndex(std::max(0, m_fRef->findData(s.report.fRatioRef)));
    m_resLoading = false;
    refreshResult();
}

void MainWindow::saveReportSettings() {
    if (m_resLoading || m_res.id.isEmpty()) return;
    ReportSettings& r = m_res.report;
    r.betLo = std::min(m_betLo->value(), m_betHi->value());
    r.betHi = std::max(m_betLo->value(), m_betHi->value());
    r.tCurve = m_tCurve->currentData().toString();
    r.tMin = std::min(m_tLo->value(), m_tHi->value());
    r.tMax = std::max(m_tLo->value(), m_tHi->value());
    r.bjhBranch = m_bjhBranch->currentData().toString();
    r.bjhCurve = m_bjhModel->currentData().toString();
    r.bjhMinNm = std::min(m_bjhLo->value(), m_bjhHi->value());
    r.bjhMaxNm = std::max(m_bjhLo->value(), m_bjhHi->value());
    r.tpvAt = m_tpvAt->value();
    r.asCurve = m_asCurve->currentData().toString();
    r.asLo = std::min(m_asLo->value(), m_asHi->value());
    r.asHi = std::max(m_asLo->value(), m_asHi->value());
    r.dubKind = m_dubKind->currentData().toString();
    r.dubLo = std::min(m_dubLo->value(), m_dubHi->value());
    r.dubHi = std::max(m_dubLo->value(), m_dubHi->value());
    r.daOptimise = m_daOpt->isChecked();
    r.daExponent = m_daExp->value();
    r.dubBeta = m_dubBeta->value();
    r.mpCurve = m_mpCurve->currentData().toString();
    r.mpHi = m_mpHi->value();
    r.nldftKernel = m_nldftKernel->currentData().toString();
    r.nldftBranch = m_nldftBranch->currentData().toString();
    r.fRatioRef = m_fRef->currentData().toString();
    m_res.material = m_resMaterial->currentData().toString();
    QString e;
    Sample s = m_res;   // the report settings on the sample as saved now (its run may have ended meanwhile)
    if (Sample fresh; m_session->findSample(m_res.id, &fresh)) {
        fresh.report = m_res.report;
        fresh.material = m_res.material;
        s = fresh;
    }
    if (!m_session->saveSample(s, &e)) statusBar()->showMessage(e, 8000);
    refreshResult();
}

// the numbers for the right panel: the current tab's method first (Dubinin, MP, alpha-s), then the summary;
// all: every method (the PDF report)
// what the isotherm's type says about the tab's method; methods not suited to it are dimmed in the tab bar
void MainWindow::updateAdvice(int tab) {
    static const char* names[] = {"Isotherm", "BET", "Langmuir", "t-plot", "αs", "BJH", "Dubinin", "MP", "NLDFT", "f-ratio", "Heat", "Log"};
    const Report& r = m_report;
    const calc::Classification& k = r.iupac;
    for (int i = 0; i < TabCount; ++i) {
        QAbstractButton* b = m_resTabs->button(i);
        const bool no = k.notSuited.contains(names[i]);
        b->setProperty("advised", no ? "no" : "");
        b->setToolTip(no ? QStringLiteral("Not suited to this isotherm (%1)").arg(k.summary()) : QString());
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
    QString text, level = "ok";
    const QString name = tab >= 0 && tab < TabCount ? names[tab] : "";
    m_resTable->setVisible(tab != TabIsotherm || r.assessment.isEmpty());
    if (auto* l = qobject_cast<QBoxLayout*>(m_resAdvice->parentWidget()->layout()))   // the space the table leaves
        l->setStretchFactor(m_resAdvice, m_resTable->isHidden() ? 1 : 0);
    m_resAdvice->setTextFormat(tab == TabIsotherm ? Qt::RichText : Qt::PlainText);
    if (tab == TabIsotherm) {
        for (const Report::Advice& a : r.assessment)
            text += QStringLiteral("<p style='margin:0 0 6px 0'>%1&nbsp;&nbsp;%2</p>")
                        .arg(a.warn ? "→" : "•", a.text.toHtmlEscaped());
        if (!text.isEmpty()) text = "<p style='margin:0 0 6px 0'><b>Assessment</b></p>" + text;
    } else if (!r.onlyN2.isEmpty() && (tab == TabTplot || tab == TabAlphaS || tab == TabMp || tab == TabBjh || tab == TabNldft)) {
        text = r.onlyN2;
        level = "no";
    } else if (k.notSuited.contains(name)) {
        text = QStringLiteral("Not suited to this isotherm (%1). See the assessment on the Isotherm tab.").arg(k.summary());
        level = "no";
    } else if (tab == TabBet && r.bet.ok) {
        const calc::BetCheck& b = r.betCheck;
        if (b.current.ok()) {
            text = "ISO 9277 consistency criteria met.";
        } else {
            QStringList why;
            if (!b.current.c1) why << "C is not positive";
            if (!b.current.c2) why << QStringLiteral("N(1 − P/P₀) rises only up to P/P₀ %1").arg(b.riseEndX, 0, 'f', 3);
            if (!b.current.c3) why << "the monolayer point lies outside the range";
            if (!b.current.c4) why << "the monolayer pressures from C and from the isotherm differ by more than 20 %";
            text = "ISO 9277 criteria not met: " + why.join("; ") + ".";
            if (b.best >= 0) {
                const calc::BetRange& g = b.valid[b.best];
                text += QStringLiteral(" Use P/P₀ %1–%2, %3 m²/g.").arg(g.lo, 0, 'f', 3).arg(g.hi, 0, 'f', 3).arg(g.area, 0, 'f', 2);
            }
            level = "warn";
        }
    } else if (tab == TabBjh && r.closure.forced && m_res.report.bjhBranch != "adsorption") {
        text = QStringLiteral("The loop closes abruptly at P/P₀ %1, the cavitation limit: the desorption peak near 4 nm is "
                              "not a pore size. Use the adsorption branch.").arg(r.closure.closeX, 0, 'f', 2);
        level = "warn";
    } else if (tab == TabNldft) {
        const QString kernel = nldftKernelFor(m_res, r);
        const bool des = m_res.report.nldftBranch == "desorption", adsKernel = kernel.endsWith("-ads");
        const bool loop = !r.iupac.hysteresis.isEmpty() && r.iupac.hysteresis != "none";
        if (des && r.closure.forced) {
            text = QStringLiteral("The loop closes at the cavitation limit (P/P₀ %1): the desorption branch gives no pore size "
                                  "there. Use the adsorption branch with an adsorption-branch kernel.").arg(r.closure.closeX, 0, 'f', 2);
            level = "warn";
        } else if (des && adsKernel) {
            text = "The desorption branch goes with an equilibrium kernel.";
            level = "warn";
        } else if (!des && !adsKernel && loop) {
            text = "With a hysteresis loop, the adsorption branch goes with an adsorption-branch kernel; the equilibrium "
                   "kernel goes with the desorption branch.";
            level = "warn";
        } else {
            text = "Kernels for smooth, homogeneous walls (N2, 77 K): layering steps can give artefacts near 1 nm. "
                   "Smoothing chosen by generalised cross-validation.";
            if (m_res.report.nldftKernel == "auto")
                text = QStringLiteral("Kernel chosen from the isotherm (%1): %2. Choose another if the material differs. ")
                           .arg(r.iupac.type.isEmpty() ? QStringLiteral("type not known yet") : r.iupac.summary(), nldft::kernelTitle(kernel)) + text;
        }
    } else if (tab == TabFRatio) {
        text = "Above 1 at low P/P₀: micropores. Rise at higher P/P₀: mesopores. Constant: no pores.";
    } else if (tab == TabHeat) {
        text = "Clausius–Clapeyron equation at constant quantity adsorbed. One sample, one gas, e.g. CO₂ at 273 K and 298 K.";
    } else if (tab == TabBjh && m_res.report.bjhCurve == "kjs") {
        const bool des = m_res.report.bjhBranch != "adsorption";
        text = QStringLiteral("KJS is calibrated on the adsorption branch of MCM-41 silicas for pores of about 2–6.5 nm%1.")
                   .arg(des ? "; use it on the adsorption branch" : "");
        level = des ? "warn" : "ok";
    }
    m_isoRange->setEnabled(r.betCheck.best >= 0);
    m_resAdvice->setText(text);
    m_resAdvice->setProperty("level", level);
    fitAdvice();
    m_resAdvice->style()->unpolish(m_resAdvice);
    m_resAdvice->style()->polish(m_resAdvice);
    m_resAdvice->setVisible(!text.isEmpty());
    if (auto* box = qobject_cast<QBoxLayout*>(m_resAdvice->parentWidget()->layout()))
        box->setStretchFactor(m_resAdvice, m_resTable->isVisible() ? 0 : 1);   // the assessment takes the table's place
    m_resAdvice->setToolTip(k.notes.join("\n"));
}

QVector<QPair<QString, QString>> MainWindow::resultRows(int tab, bool all) const {
    QVector<QPair<QString, QString>> out;
    const Report& r = m_report;
    auto row = [&](const QString& k, const QString& v) { out << qMakePair(k, v); };
    auto unit = [](double v, int dec, const QString& u) { return std::isfinite(v) ? QStringLiteral("%1 %2").arg(v, 0, 'f', dec).arg(u) : QStringLiteral("–"); };
    auto dubinin = [&](const calc::Dubinin& d, const QString& name) {
        if (!d.ok) return row(name, "fewer than 2 points");
        row(name + " micropore volume", std::isfinite(d.volumeErr) ? QStringLiteral("%1 ± %2 cm³/g").arg(d.volume, 0, 'f', 4).arg(d.volumeErr, 0, 'f', 4)
                                                                  : unit(d.volume, 4, "cm³/g (2 points: no error estimate)"));
        row(name + " equivalent surface area", unit(d.area, 2, "m²/g"));
        row(name + " characteristic energy", unit(d.energy, 3, "kJ/mol"));
        row(name + " micropore capacity", unit(d.capacity, 2, "cm³/g STP"));
        if (d.astakhov) {
            row(name + QStringLiteral(" exponent%1").arg(d.optimised ? " (optimised)" : ""), QString::number(d.exponent, 'f', 4));
            row(name + " mean pore width (Medek)", unit(d.meanWidthNm, 3, "nm"));
            row(name + " modal pore width (Medek)", unit(d.modeWidthNm, 3, "nm"));
            row(name + " largest dV/dW", unit(d.maxDvdD, 4, "cm³/g·nm"));
        }
        row(name + " fit", QStringLiteral("%1 points, r = %2").arg(d.fit.n).arg(std::abs(d.fit.r), 0, 'f', 5));
    };
    auto mp = [&] {
        if (!r.onlyN2.isEmpty()) return row("MP method", "only for N₂ at 77 K");
        if (!r.mp.ok) return row("MP method", "fewer than 2 points");
        row("MP micropore volume", unit(r.mp.cumVolume, 4, "cm³/g"));
        row("MP micropore area", unit(r.mp.cumArea, 2, "m²/g"));
        row("MP external area", unit(r.mp.rows.last().remaining, 2, "m²/g"));
    };
    auto alpha = [&] {
        if (!r.onlyN2.isEmpty()) return row("αs", "only for N₂ at 77 K");
        if (!r.alphaS.ok) return row("αs", "fewer than 2 points");
        row("αs external area", unit(r.alphaS.externalArea, 2, "m²/g"));
        row("αs micropore volume", unit(r.alphaS.microporeVolume, 5, "cm³/g"));
    };
    const bool astakhov = m_res.report.dubKind == "astakhov";
    auto iso9277 = [&] {
        const calc::BetCheck& b = r.betCheck;
        if (r.bet.ok) row("ISO 9277 criteria", b.current.ok() ? QStringLiteral("met") : "not met (" + b.current.failed() + ")");
        if (b.best >= 0) {
            const calc::BetRange& g = b.valid[b.best];
            row("ISO 9277 range, P/P₀", QStringLiteral("%1 to %2").arg(g.lo, 0, 'f', 3).arg(g.hi, 0, 'f', 3));
            row("ISO 9277 BET area", unit(g.area, 2, "m²/g"));
        } else {
            row("ISO 9277 range", "none found");
        }
    };
    if ((tab == TabIsotherm || all) && !r.iupac.type.isEmpty()) row("Isotherm type (IUPAC)", r.iupac.summary().remove("Type "));
    if (tab == TabBet && !all) iso9277();
    if (tab == TabDubinin) dubinin(astakhov ? r.da : r.dr, astakhov ? "DA" : "DR");
    if (tab == TabMp) mp();
    if (tab == TabAlphaS) alpha();
    if (tab == TabNldft) {
        const nldft::Result& n = const_cast<MainWindow*>(this)->nldftResult();
        if (!n.ok) {
            row("NLDFT", n.error.isEmpty() ? QStringLiteral("–") : n.error);
        } else {
            row("NLDFT pore volume", unit(n.volume, 4, "cm³/g"));
            row("NLDFT volume, pores < 2 nm", unit(n.microVolume, 4, "cm³/g"));
            row("NLDFT volume, pores 2–50 nm", unit(n.mesoVolume, 4, "cm³/g"));
            row("NLDFT pore wall area", unit(n.area, 1, "m²/g"));
            row("NLDFT modal pore width", unit(n.modeNm, 2, "nm"));
        }
    }
    if (!r.bet.ok && !r.betFault().isEmpty()) row("BET surface area", r.betFault());
    if (r.bet.ok) {
        const bool err = r.bet.valid && std::isfinite(r.bet.areaErr);
        row("BET surface area", err ? QStringLiteral("%1 ± %2 m²/g").arg(r.bet.area, 0, 'f', 2).arg(r.bet.areaErr, 0, 'f', 2)
                                    : unit(r.bet.area, 2, "m²/g") + (r.bet.valid ? QString() : ", " + r.betFault()));
        row("± means", err ? "standard error" : r.bet.valid ? "2 points: no error estimate" : "–");
        row("BET range, P/P₀", QStringLiteral("%1 to %2").arg(m_res.report.betLo, 0, 'f', 3).arg(m_res.report.betHi, 0, 'f', 3));
        row("BET points", QString::number(r.bet.fit.n));
        row("BET C", num(r.bet.c, 1));
    }
    if (r.single.ok) row(QStringLiteral("Single-point BET, P/P₀ %1").arg(r.single.x, 0, 'f', 2), unit(r.single.area, 2, "m²/g"));
    if (r.langmuir.ok) row("Langmuir surface area", unit(r.langmuir.area, 2, "m²/g"));
    if (r.tplot.ok) {
        row("t-plot external area", unit(r.tplot.externalArea, 2, "m²/g"));
        row("t-plot micropore area", unit(r.tplot.microporeArea, 2, "m²/g"));
        row("t-plot micropore volume", unit(r.tplot.microporeVolume, 5, "cm³/g"));
    }
    if (r.tpv.ok) row(QStringLiteral("Total pore volume, P/P₀ %1").arg(r.tpv.x, 0, 'f', 3), unit(r.tpv.volume, 4, "cm³/g"));
    if (std::isfinite(r.avgPoreWidthNm)) row("Average pore width 4V/A (total V, BET A)", unit(r.avgPoreWidthNm, 2, "nm"));
    const QString br = ", " + m_res.report.bjhBranch;
    if (!r.onlyN2.isEmpty()) row("t-plot, BJH", "only for N₂ at 77 K");
    if (r.bjh.ok || r.bjhCorrected.ok) {   // as the TriStar · corrected (the last step's film from the thickness curve)
        const bool t = r.bjh.ok, c = r.bjhCorrected.ok;
        auto both = [&](double a, double b, int dec, const char* u) {
            QStringList v;
            if (t) v << unit(a, dec, u);
            if (c) v << unit(b, dec, u);
            return v.join(QStringLiteral(" · "));
        };
        row("BJH" + br, t && c ? QStringLiteral("as the TriStar · corrected") : t ? QStringLiteral("as the TriStar") : QStringLiteral("corrected"));
        row("BJH pore volume", both(r.bjh.cumVolume, r.bjhCorrected.cumVolume, 4, "cm³/g"));
        row("BJH pore area", both(r.bjh.cumArea, r.bjhCorrected.cumArea, 2, "m²/g"));
        row("BJH mean diameter 4V/A", both(r.bjh.avgDiameter / 10, r.bjhCorrected.avgDiameter / 10, 2, "nm"));
        if (!bjhSmallPores(m_res, r.bjh).isEmpty() || !bjhSmallPores(m_res, r.bjhCorrected).isEmpty())
            row("BJH sizes below 10 nm", "≈20–30 % too small");   // (IUPAC 2015; Help)
    }
    if (std::isfinite(r.betAreaIsoKr)) row("BET area, Kr 0.202 nm² (ISO 9277)", unit(r.betAreaIsoKr, 2, "m²/g"));
    if (all) {
        iso9277();
        alpha();
        dubinin(r.dr, "DR");
        dubinin(r.da, "DA");
        mp();
    }
    row("Adsorption points", QString::number(r.adsX.size()));
    row("Desorption points", QString::number(r.desX.size()));
    if (!m_res.report.excluded.isEmpty()) row("Points left out", QString::number(m_res.report.excluded.size()));
    return out;
}

const nldft::Result& MainWindow::nldftResult() { return nldftFor(m_res, m_report); }

const nldft::Result& MainWindow::nldftFor(const Sample& s, const Report& r) {
    const Point last = s.points.isEmpty() ? Point() : s.points.last();
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6").arg(s.id, nldftKernelFor(s, r), s.report.nldftBranch)
                            .arg(s.points.size()).arg(last.n, 0, 'g', 12).arg(s.mass(), 0, 'g', 12);
    auto it = m_nldftCache.find(key);
    if (it == m_nldftCache.end()) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        it = m_nldftCache.insert(key, computeNldft(s, r));
        QApplication::restoreOverrideCursor();
    }
    return it.value();
}

QVector<Sample> MainWindow::compareSamples() const {
    QVector<Sample> out;
    for (const QString& id : m_compare) {
        Sample s;
        if (id == m_res.id) out << m_res;   // with the settings being edited
        else if (m_session->findSample(id, &s) && s.hasData()) out << s;
    }
    return out;
}

bool MainWindow::loadRef() {
    const QString id = m_res.report.fRatioRef;
    if (id.isEmpty()) return false;
    if (m_ref.id != id && !m_session->findSample(id, &m_ref)) return false;
    return m_ref.hasData();
}

// several samples on one plot (up to 8, as in the vendor software), and one line each in the table
void MainWindow::drawCompare(int tab) {
    const Theme& th = Theme::current();
    const QVector<Sample> list = compareSamples();
    QVector<XYPlot::Series> ser;
    QVector<QPair<QString, QString>> rows;
    const bool ref = loadRef();
    const Report refRep = ref ? computeReport(m_ref) : Report();
    // the heat of adsorption: all selected isotherms together
    if (tab == TabHeat) {
        QVector<double> temps;
        QVector<QVector<double>> p, n;
        QStringList gases;
        for (const Sample& s : list) {
            const Report r = computeReport(s);
            temps << s.method.gas.bathK;
            p << r.adsP;
            n << r.adsN;
            if (!gases.contains(s.method.gas.formula)) gases << s.method.gas.formula;
            rows << qMakePair(s.name, QStringLiteral("%1 at %2 K").arg(s.method.gas.formula).arg(s.method.gas.bathK, 0, 'f', 2));
        }
        const calc::IsostericHeat h = calc::isostericHeat(temps, p, n);
        XYPlot::Series a;
        a.color = th.accent;
        a.label = "isosteric heat of adsorption";
        for (int i = 0; i < h.n.size(); ++i) a.pts << QPointF(h.n[i], h.q[i]);
        m_resPlot->setYFromZero(true);
        m_resPlot->setLabels("Quantity adsorbed (cm³ STP per g sample)", "Isosteric heat of adsorption (kJ/mol)");
        QString err = h.error;
        if (gases.size() > 1) err = "Different gases (" + gases.join(", ") + "). Select isotherms of one gas.";
        m_resPlot->setPlaceholder(err.isEmpty() ? QStringLiteral("No result.") : err);
        m_resPlot->setSeries(h.ok && gases.size() == 1 ? QVector<XYPlot::Series>{a} : QVector<XYPlot::Series>{});
        if (h.ok && gases.size() == 1) {
            double lo = INFINITY, hi = -INFINITY, sum = 0;
            for (double q : h.q) lo = std::min(lo, q), hi = std::max(hi, q), sum += q;
            rows.prepend(qMakePair(QStringLiteral("Isosteric heat, lowest to highest"), QStringLiteral("%1 to %2 kJ/mol").arg(lo, 0, 'f', 1).arg(hi, 0, 'f', 1)));
            rows.prepend(qMakePair(QStringLiteral("Isosteric heat, mean"), QStringLiteral("%1 kJ/mol").arg(sum / h.q.size(), 0, 'f', 1)));
            m_resFit->setText(QStringLiteral("Clausius–Clapeyron: %1 isotherms, %2 quantities adsorbed").arg(list.size()).arg(h.n.size()));
        }
    } else {
        for (int k = 0; k < list.size(); ++k) {
            const Sample& s = list[k];
            const Report r = s.id == m_res.id ? m_report : computeReport(s);
            XYPlot::Series a, d;
            a.color = d.color = th.series(k);
            a.label = s.name.size() > 28 ? s.name.left(27) + "…" : s.name;
            d.dashed = true;
            QString value;
            auto unit = [](double v, int dec, const QString& u) { return std::isfinite(v) ? QStringLiteral("%1 %2").arg(v, 0, 'f', dec).arg(u) : QStringLiteral("–"); };
            switch (tab) {
            case TabIsotherm:
                for (int i = 0; i < r.adsX.size(); ++i) a.pts << QPointF(r.adsX[i], r.adsN[i]);
                for (int i = 0; i < r.desX.size(); ++i) d.pts << QPointF(r.desX[i], r.desN[i]);
                value = r.bet.valid ? unit(r.bet.area, 1, "m²/g") : QStringLiteral("–");
                break;
            case TabTplot:
                a.line = false;
                for (int i = 0; i < r.adsX.size() && i < r.tplot.t.size(); ++i)
                    if (std::isfinite(r.tplot.t[i]) && r.adsX[i] <= 0.9) a.pts << QPointF(r.tplot.t[i], r.adsN[i]);
                value = r.tplot.ok ? unit(r.tplot.microporeVolume, 4, "cm³/g") : QStringLiteral("–");
                break;
            case TabAlphaS:
                a.line = false;
                for (int i = 0; i < r.adsX.size() && i < r.alphaS.alpha.size(); ++i)
                    if (std::isfinite(r.alphaS.alpha[i]) && r.adsX[i] <= 0.9) a.pts << QPointF(r.alphaS.alpha[i], r.adsN[i]);
                value = r.alphaS.ok ? unit(r.alphaS.microporeVolume, 4, "cm³/g") : QStringLiteral("–");
                break;
            case TabBjh:   // as the TriStar solid, corrected dashed
                for (const calc::BjhRow& b : r.bjh.rows) a.pts << QPointF(b.dAvg / 10, b.dVdlogD);
                for (const calc::BjhRow& b : r.bjhCorrected.rows) d.pts << QPointF(b.dAvg / 10, b.dVdlogD);
                for (XYPlot::Series* x : {&a, &d}) std::sort(x->pts.begin(), x->pts.end(), [](const QPointF& p, const QPointF& q) { return p.x() < q.x(); });
                value = (r.bjh.ok ? unit(r.bjh.cumVolume, 4, "cm³/g") : QStringLiteral("–")) + QStringLiteral(" · ") +
                        (r.bjhCorrected.ok ? unit(r.bjhCorrected.cumVolume, 4, "cm³/g") : QStringLiteral("–"));
                break;
            case TabNldft: {
                const nldft::Result& n = nldftFor(s, r);
                a.markers = false;
                for (int j = 0; j < n.w.size(); ++j) a.pts << QPointF(n.w[j], n.f[j]);
                value = n.ok ? unit(n.volume, 4, "cm³/g") + " · " + unit(n.modeNm, 2, "nm") : QStringLiteral("–");
                break;
            }
            case TabFRatio: {
                if (!ref) break;
                const calc::FRatio f = calc::fRatio(r.adsX, r.adsN, refRep.adsX, refRep.adsN);
                for (int i = 0; i < f.x.size(); ++i) a.pts << QPointF(f.x[i], f.ratio[i]);
                const double at = calc::interp(f.x, f.ratio, 0.1);
                value = std::isfinite(at) ? QStringLiteral("%1 at 0.1").arg(at, 0, 'f', 2) : QStringLiteral("–");
                break;
            }
            default:
                break;
            }
            if (!a.pts.isEmpty()) ser << a;
            if (!d.pts.isEmpty()) ser << d;
            rows << qMakePair(s.name, value);
        }
        m_resPlot->clearFitLine();
        m_resPlot->clearBand();
        m_resPlot->setNote({});
        m_resPlot->setSeries(ser);
        static const QHash<int, QString> what{{TabIsotherm, "BET area"}, {TabTplot, "t-plot micropore volume"},
                                              {TabAlphaS, "αs micropore volume"}, {TabBjh, "BJH pore volume, as the TriStar (solid) · corrected (dashed)"},
                                              {TabNldft, "NLDFT pore volume, modal pore width"}, {TabFRatio, "f-ratio at P/P₀ 0.1"}};
        m_resFit->setText(QStringLiteral("%1 samples · %2").arg(list.size()).arg(what.value(tab)));
    }
    m_resHead->setText(QStringLiteral("Comparing %1 samples").arg(list.size()));
    m_resTable->setRowCount(0);
    m_resTable->show();
    for (const auto& kv : rows) {
        const int i = m_resTable->rowCount();
        m_resTable->insertRow(i);
        m_resTable->setItem(i, 0, new QTableWidgetItem(kv.first));
        auto* it = new QTableWidgetItem(kv.second);
        it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_resTable->setItem(i, 1, it);
    }
}

void MainWindow::refreshResult() {
    Sample fresh;
    if (!m_res.id.isEmpty() && m_session->findSample(m_res.id, &fresh)) {
        fresh.report = m_res.report;
        m_res = fresh;
    }
    const Theme& th = Theme::current();
    const int tab = m_resTabs->checkedId();
    m_resStack->setCurrentIndex(tab == TabLog ? 1 : 0);
    m_resSettings->setCurrentIndex(tab);
    m_resSetTitle->setVisible(tab != TabHeat && tab != TabLog);   // nothing to set
    // only the page shown takes room (a stack is as tall as its tallest page): the assessment gets the rest
    fitResSettings();
    for (int i = 0; i < m_resSettings->count(); ++i)   // the stack as tall as the page shown, not the tallest
        m_resSettings->widget(i)->setSizePolicy(QSizePolicy::Preferred, i == tab ? QSizePolicy::Maximum : QSizePolicy::Ignored);
    m_resSettings->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    m_resSettings->updateGeometry();
    m_resPlot->clear();
    m_isoPointIdx[0].clear();   // a click maps to points only once this sample's isotherm is drawn
    m_isoPointIdx[1].clear();
    m_resPlot->clearXLimits();
    m_resPlot->setLogX(false);
    m_resPlot->setYFromZero(true);
    m_resFit->clear();
    m_resTable->setRowCount(0);
    m_resAdvice->hide();
    m_resTable->show();
    if (m_res.id.isEmpty()) {
        m_resHead->setText("No sample");
        m_resPlot->setPlaceholder(m_results->count() ? "Choose a sample on the left." : "No measured samples yet. Finished analyses and imported files appear here.\n\nTo look around first: File ▸ Load example samples.");
        return;
    }
    m_report = computeReport(m_res);
    const Report& r = m_report;
    m_resHead->setText(QStringLiteral("%1 · %2 g %3%4").arg(m_res.name, num(m_res.mass(), 4), massBasis(m_res),
                                                         m_res.material.isEmpty() ? QString() : " · " + material(m_res.material).title.section(',', 0, 0)) + (m_res.uncertain.isEmpty() ? QString() : QStringLiteral(" · points uncertain")) +
                       (m_res.status == Status::Imported ? " · imported from " + m_res.source : QString()));
    for (const auto& kv : resultRows(tab, false)) {
        const int i = m_resTable->rowCount();
        m_resTable->insertRow(i);
        m_resTable->setItem(i, 0, new QTableWidgetItem(kv.first));
        auto* it = new QTableWidgetItem(kv.second);
        it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if (i == 0) it->setForeground(th.accentHover);
        m_resTable->setItem(i, 1, it);
    }
    updateAdvice(tab);
    m_daExp->setEnabled(!m_daOpt->isChecked());
    m_daOpt->setEnabled(m_dubKind->currentData() == "astakhov");
    if (m_dubKind->currentData() != "astakhov") m_daExp->setEnabled(false);
    // the plot
    XYPlot::Series a, d;
    a.color = th.accent;
    d.color = th.blue;
    switch (tab) {
    case TabIsotherm: {
        a.label = "adsorption";
        d.label = "desorption";
        // every measured point; the excluded ones hollow and faint (click one to exclude or include it)
        m_isoPointIdx[0].clear();
        m_isoPointIdx[1].clear();
        for (int i = 0; i < m_res.points.size(); ++i) {
            const Point& q = m_res.points[i];
            XYPlot::Series& s = q.desorption ? d : a;
            s.pts << QPointF(q.x, q.n);
            s.faded << m_res.report.isExcluded(i);
            m_isoPointIdx[q.desorption ? 1 : 0] << i;
        }
        if (d.pts.isEmpty()) m_isoPointIdx[1].clear();
        m_resPlot->setNote(m_res.points.isEmpty() ? QString() : QStringLiteral("click a point to leave it out of the calculations"));
        m_resPlot->setXLimits(0, 1);
        m_resPlot->setLabels("Relative pressure P/P₀", "Quantity adsorbed (cm³ STP per g sample)");
        m_resPlot->setSeries(d.pts.isEmpty() ? QVector<XYPlot::Series>{a} : QVector<XYPlot::Series>{a, d});
        break;
    }
    case TabBet:
    case TabLangmuir: {
        // all adsorption points up to 0.5 transformed; the fitted ones bright
        const bool bet = tab == TabBet;
        a.line = false;
        for (int i = 0; i < r.adsX.size(); ++i) {
            if (r.adsX[i] > (bet ? 0.5 : 0.6)) continue;
            if (!(r.adsX[i] > 0 && r.adsN[i] > 0)) continue;   // no transform
            const double xv = bet ? r.adsX[i] : r.adsP[i];
            const double yv = bet ? r.adsX[i] / ((1 - r.adsX[i]) * r.adsN[i]) : r.adsP[i] / r.adsN[i];
            a.pts << QPointF(xv, yv);
            a.faded << !r.betIdx.contains(i);
        }
        m_resPlot->setSeries({a});
        const double p0 = m_res.points.isEmpty() ? 760 : m_res.points.first().p0;
        if (bet) {
            m_resPlot->setLabels("Relative pressure P/P₀", "1/[Q(P₀/P − 1)] (g/cm³ STP)");
            m_resPlot->setBand(m_res.report.betLo, m_res.report.betHi, true);
            if (r.bet.fit.ok) {
                m_resPlot->setFitLine(r.bet.fit.slope, r.bet.fit.intercept, m_res.report.betLo, m_res.report.betHi);
                m_resFit->setText(QStringLiteral("BET fit: P/P₀ %1 to %2, %3 points, correlation r = %4").arg(m_res.report.betLo, 0, 'f', 2).arg(m_res.report.betHi, 0, 'f', 2).arg(r.bet.fit.n).arg(r.bet.fit.r, 0, 'f', 5));
            }
        } else {
            m_resPlot->setLabels("Pressure P (mmHg)", "P/Q (mmHg·g/cm³ STP)");
            m_resPlot->setBand(m_res.report.betLo * p0, m_res.report.betHi * p0, false);
            if (r.langmuir.ok) {
                m_resPlot->setFitLine(r.langmuir.fit.slope, r.langmuir.fit.intercept, m_res.report.betLo * p0, m_res.report.betHi * p0);
                m_resFit->setText(QStringLiteral("Langmuir fit: same points as the BET fit, correlation r = %1").arg(r.langmuir.fit.r, 0, 'f', 5));
            }
        }
        m_resPlot->setNote(bet ? QStringLiteral("drag the edges to change the range") : QString());
        break;
    }
    case TabTplot: {
        a.line = false;
        for (int i = 0; i < r.adsX.size() && i < r.tplot.t.size(); ++i) {
            if (!std::isfinite(r.tplot.t[i]) || r.adsX[i] > 0.9) continue;
            a.pts << QPointF(r.tplot.t[i], r.adsN[i]);
            a.faded << !r.tplot.used.contains(i);
        }
        m_resPlot->setLabels("Thickness t (Å)", "Quantity adsorbed (cm³ STP per g sample)");
        m_resPlot->setSeries({a});
        m_resPlot->setBand(m_res.report.tMin, m_res.report.tMax, true);
        if (r.tplot.ok) {
            m_resPlot->setFitLine(r.tplot.fit.slope, r.tplot.fit.intercept, 0, m_res.report.tMax * 1.3);
            m_resFit->setText(QStringLiteral("Fit: thickness curve %1, %2 points, correlation r = %3").arg(m_tCurve->currentText()).arg(r.tplot.fit.n).arg(r.tplot.fit.r, 0, 'f', 5));
        }
        m_resPlot->setNote("drag the edges to change the range");
        break;
    }
    case TabAlphaS: {
        a.line = false;
        for (int i = 0; i < r.adsX.size() && i < r.alphaS.alpha.size(); ++i) {
            if (!std::isfinite(r.alphaS.alpha[i]) || r.adsX[i] > 0.9) continue;
            a.pts << QPointF(r.alphaS.alpha[i], r.adsN[i]);
            a.faded << !r.alphaS.used.contains(i);
        }
        m_resPlot->setLabels("αs = t / t(0.4)", "Quantity adsorbed (cm³ STP per g sample)");
        m_resPlot->setSeries({a});
        m_resPlot->setBand(m_res.report.asLo, m_res.report.asHi, true);
        if (r.alphaS.ok) {
            m_resPlot->setFitLine(r.alphaS.fit.slope, r.alphaS.fit.intercept, 0, m_res.report.asHi * 1.3);
            m_resFit->setText(QStringLiteral("Fit: reference %1, %2 points, correlation r = %3").arg(m_asCurve->currentText()).arg(r.alphaS.fit.n).arg(r.alphaS.fit.r, 0, 'f', 5));
        }
        m_resPlot->setNote("drag the edges to change the range");
        break;
    }
    case TabDubinin: {
        const calc::Dubinin& dd = m_res.report.dubKind == "astakhov" ? r.da : r.dr;
        // the adsorption points below P/P0 0.5 on the same axes; the fitted ones bright
        a.line = false;
        for (int i = 0; i < r.adsX.size(); ++i) {
            if (r.adsX[i] <= 0 || r.adsX[i] > 0.5 || r.adsN[i] <= 0) continue;
            a.pts << QPointF(std::pow(std::log10(1 / r.adsX[i]), dd.exponent), std::log10(r.adsN[i]));
            a.faded << !r.dubIdx.contains(i);
        }
        m_resPlot->setYFromZero(false);
        m_resPlot->setLabels(dd.exponent == 2 ? QStringLiteral("log²(P₀/P)") : QStringLiteral("log(P₀/P)^%1").arg(dd.exponent, 0, 'f', 3),
                             "log Q (cm³/g STP)");
        m_resPlot->setPlaceholder("No Dubinin result: at least two adsorption points in the P/P₀ range are needed.");
        m_resPlot->setSeries({a});
        if (dd.ok && !dd.lp.isEmpty()) {
            const auto [lo, hi] = std::minmax_element(dd.lp.begin(), dd.lp.end());
            m_resPlot->setFitLine(dd.fit.slope, dd.fit.intercept, std::min(0.0, *lo), *hi);
            m_resFit->setText(QStringLiteral("%1 fit: %2 points, correlation r = %3").arg(m_dubKind->currentText()).arg(dd.fit.n).arg(std::abs(dd.fit.r), 0, 'f', 5));
        }
        break;
    }
    case TabMp: {
        a.label = "dV/dR";
        for (const calc::MpRow& m : r.mp.rows) a.pts << QPointF(m.radius, 1000.0 * m.dVdR);
        m_resPlot->setLabels("Hydraulic radius of the pores (Å)", "dV/dR (mm³/g·Å)");
        m_resPlot->setPlaceholder("No MP result: at least two adsorption points are needed.");
        m_resPlot->setSeries({a});
        if (r.mp.ok) m_resFit->setText(QStringLiteral("Thickness curve %1, %2 steps of 0.2 Å").arg(m_mpCurve->currentText()).arg(r.mp.rows.size()));
        break;
    }
    case TabBjh: {
        a.label = "as the TriStar";
        d.label = "corrected";
        d.dashed = true;
        for (const calc::BjhRow& b : r.bjh.rows) a.pts << QPointF(b.dAvg / 10, b.dVdlogD);
        for (const calc::BjhRow& b : r.bjhCorrected.rows) d.pts << QPointF(b.dAvg / 10, b.dVdlogD);
        for (XYPlot::Series* x : {&a, &d}) std::sort(x->pts.begin(), x->pts.end(), [](const QPointF& p, const QPointF& q) { return p.x() < q.x(); });
        m_resPlot->setLogX(true);
        m_resPlot->setLabels("Pore diameter (nm)", "dV/dlog(D) (cm³/g)");
        m_resPlot->setPlaceholder("No BJH result: the branch needs at least three points with condensation.");
        m_resPlot->setSeries({a, d});
        if (r.bjh.ok || r.bjhCorrected.ok)
            m_resFit->setText(QStringLiteral("BJH from %1, %2 diameter intervals").arg(m_bjhBranch->currentText().toLower()).arg((r.bjh.ok ? r.bjh : r.bjhCorrected).rows.size()));
        break;
    }
    case TabNldft: {
        const nldft::Result& n = nldftResult();
        a.label = "dV/dlog(w)";
        for (int j = 0; j < n.w.size(); ++j) a.pts << QPointF(n.w[j], n.f[j]);
        a.markers = false;
        m_resPlot->setLogX(true);
        m_resPlot->setLabels(n.kernel.startsWith("silica") ? "Pore diameter (nm)" : "Pore width (nm)", "dV/dlog(w) (cm³/g)");
        m_resPlot->setPlaceholder(n.error.isEmpty() ? QStringLiteral("No NLDFT result.") : n.error);
        m_resPlot->setSeries(n.ok ? QVector<XYPlot::Series>{a} : QVector<XYPlot::Series>{});
        if (n.ok)
            m_resFit->setText(QStringLiteral("%1: %2 points, smoothing λ = %3, rms deviation %4 cm³ STP/g")
                                  .arg(m_nldftBranch->currentText())
                                  .arg(n.points).arg(n.lambda, 0, 'g', 2).arg(n.residual / std::sqrt(std::max(1, n.points)), 0, 'g', 2));
        break;
    }
    case TabFRatio: {
        m_resPlot->setLabels("Relative pressure P/P₀", "f-ratio: adsorbed by the sample / adsorbed by the reference");
        if (!loadRef()) {
            m_resPlot->setPlaceholder("Choose a non-porous reference sample at the right.");
            break;
        }
        const Report rr = computeReport(m_ref);
        const calc::FRatio f = calc::fRatio(r.adsX, r.adsN, rr.adsX, rr.adsN);
        a.label = "f-ratio";
        for (int i = 0; i < f.x.size(); ++i) a.pts << QPointF(f.x[i], f.ratio[i]);
        m_resPlot->setXLimits(0, 1);
        m_resPlot->setLabels("Relative pressure P/P₀", "f-ratio: adsorbed by the sample / adsorbed by the reference");
        m_resPlot->setPlaceholder("No common P/P₀ range with the reference. Choose another reference.");
        m_resPlot->setSeries(f.ok ? QVector<XYPlot::Series>{a} : QVector<XYPlot::Series>{});
        if (f.ok) m_resFit->setText(QStringLiteral("Reference %1, %2 points").arg(m_ref.name).arg(f.x.size()));
        break;
    }
    case TabHeat:
        m_resPlot->setLabels("Quantity adsorbed (cm³ STP per g sample)", "Isosteric heat of adsorption (kJ/mol)");
        m_resPlot->setPlaceholder("Ctrl-click the isotherms of one sample at two or more temperatures in the list.");
        break;
    case TabLog: {
        QStringList lines;
        lines << QStringLiteral("Sample %1 (%2), %3").arg(m_res.name, m_res.id, m_res.owner);
        if (!m_res.source.isEmpty()) lines << "Imported from " + m_res.source;
        if (!m_res.comment.isEmpty()) lines << m_res.comment;
        auto when = [](const QDateTime& a, const QDateTime& b) {
            if (!a.isValid()) return QString();
            if (!b.isValid()) return QStringLiteral(", started %1").arg(a.toString("yyyy-MM-dd HH:mm"));
            return QStringLiteral(", from %1 to %2").arg(a.toString("yyyy-MM-dd HH:mm"), b.toString("yyyy-MM-dd HH:mm"));
        };
        lines << "Degas: " + (m_res.degas.stages.isEmpty() ? m_res.degas.name.toLower() : m_res.degas.summary()) +
                     (m_res.station ? QStringLiteral(", station %1").arg(m_res.station) : QString()) + when(m_res.degasStart, m_res.degasEnd)
              << "Analysis: " + m_res.method.name + ", " + m_res.method.pointsSummary() +
                     (m_res.port ? QStringLiteral(", port %1").arg(m_res.port) : QString()) + when(m_res.start, m_res.end);
        if (std::isfinite(m_res.warmFs))
            lines << freeSpaceLine(QString::number(m_res.warmFs, 'f', 4), QString::number(m_res.coldFs, 'f', 4),
                                   m_res.method.freeSpace == "measured", m_res.method.gas.bathK);
        for (const QPointF& q : m_res.p0Readings) lines << QStringLiteral("P₀ %1 mmHg, %2 after the start").arg(q.y(), 0, 'f', 3).arg(minutesText(q.x()));
        lines << "";
        for (const LogEntry& e : m_res.log) lines << e.t.toString("yyyy-MM-dd HH:mm:ss") + "  " + e.text;
        m_resLog->setPlainText(lines.join("\n"));
        break;
    }
    }
    if (m_compare.size() >= 2) {
        if (QList<int>{TabIsotherm, TabTplot, TabAlphaS, TabBjh, TabNldft, TabFRatio, TabHeat}.contains(tab)) {
            m_resAdvice->hide();
            drawCompare(tab);
        } else if (tab != TabLog) {
            m_resPlot->setNote("compared samples not shown on this tab");
        }
    }
}

// ---------------------------------------------------------------- actions

// The stages in the table, numbers read as on the command line ("2,5" is 2.5); false (and said) when one is not a number.
bool MainWindow::stagesRead(QVector<DegasStage>* out) {
    const QString why = stagesProblem(out);
    if (why.isEmpty()) return true;
    QMessageBox::warning(this, "Degas", why);
    return false;
}

// The stages as on the command line: a decimal comma is read, "2,500" refused as ambiguous (as --stages and "degas stages").
QString MainWindow::stagesProblem(QVector<DegasStage>* out) const {
    for (int r = 0; r < m_dgStages->rowCount(); ++r) {
        double v[3] = {0, 0, 0};
        for (int c = 0; c < 3; ++c) {
            bool ambiguous = false;
            const QTableWidgetItem* it = m_dgStages->item(r, c);
            if (it && clinum::parseNumber(it->text(), &v[c], &ambiguous)) continue;
            if (ambiguous) return clinum::unreadable(QStringLiteral("Stage %1").arg(r + 1), it->text());
            return QStringLiteral("Stage %1: enter numbers.").arg(r + 1);
        }
        *out << DegasStage{v[0], v[1], v[2]};
    }
    return QString();
}

void MainWindow::startDegas() {
    Sample s;
    const QString id = m_dgSample->currentData().toString();
    if (id.isEmpty() || !m_session->findSample(id, &s)) s = m_session->newSample(m_dgName->text());
    s.name = m_dgName->text().trimmed();
    s.material = m_dgMaterial->currentData().toString();
    s.massBefore = massValue(m_dgMass);
    const DegasMethod chosen = DegasMethod::fromJson(m_dgMethod->currentData().toJsonObject());
    s.degas.stages.clear();
    if (!stagesRead(&s.degas.stages)) return;
    s.degas.name = sameMethod(QJsonObject{{"stages", s.degas.toJson()["stages"]}}, QJsonObject{{"stages", chosen.toJson()["stages"]}})
                       ? chosen.name
                       : s.degas.summary();
    s.plannedPort = m_dgPlanned->currentIndex();
    // stages are usually in rising temperature: a fall often means rows entered in the wrong order
    for (int i = 1; i < s.degas.stages.size(); ++i)
        if (s.degas.stages[i].temp < s.degas.stages[i - 1].temp) {
            if (QMessageBox::question(this, "Degas",
                                      QStringLiteral("Stage %1 is cooler than stage %2 (%3 °C after %4 °C). The stages run from the top row "
                                                     "down: is this the order you want?")
                                          .arg(i + 1).arg(i).arg(s.degas.stages[i].temp).arg(s.degas.stages[i - 1].temp)) != QMessageBox::Yes)
                return;
            break;
        }
    if (s.name.isEmpty()) {
        QMessageBox::warning(this, "Degas", "Give the sample a name.");
        m_dgName->setFocus();
        return;
    }
    QString e;
    if (!m_session->startDegas(s, m_station + 1, &e)) {
        QMessageBox::warning(this, "Degas", e);
        return;
    }
    keepUsedMethod("degas", s.degas.name, s.degas.toJson());
    m_degasFormKey.clear();
    refresh();
}

void MainWindow::stationGas(bool open) {
    if (!m_signedIn) return;   // not from the sign-in page
    QString e;
    if (Degasser* d = m_session->degasser(); d && !d->setGas(m_station + 1, open, &e)) statusBar()->showMessage(e, 6000);
}

void MainWindow::startAnalysis() {
    Sample s;
    const QString id = m_anSample->currentData().toString();
    if (id == "new" || id.isEmpty()) {
        const QString name = m_anName->text().trimmed();
        if (name.isEmpty()) {
            QMessageBox::warning(this, "Analysis", "Give the sample a name.");
            m_anName->setFocus();
            return;
        }
        s = m_session->newSample(name);
    } else if (!m_session->findSample(id, &s)) {
        return;
    } else if (s.status != Status::Degassed &&
               QMessageBox::question(this, "Analysis", s.name + " has not been degassed. Start anyway?") != QMessageBox::Yes) {
        return;
    }
    if (!m_anMassBefore->isEnabled() && std::isfinite(s.massBefore) && s.massBefore > 0) {
        // locked: the mass entered at the degas, unrounded
    } else {
        s.massBefore = massValue(m_anMassBefore);
    }
    s.massDegassed = massValue(m_anMassAfter);
    if (!m_anMassAfter->text().trimmed().isEmpty() && !std::isfinite(s.massDegassed)) {
        QMessageBox::warning(this, "Analysis", "Enter the degassed mass in grams (e.g. 0.1500), or leave it empty.");
        m_anMassAfter->setFocus();
        return;
    }
    s.material = m_anMaterial->currentData().toString();
    if (!(s.mass() > 0)) {
        QMessageBox::warning(this, "Analysis", "Enter the sample mass in grams (e.g. 0.1500).");
        m_anMassBefore->setFocus();
        return;
    }
    if (m_anHaveEdited) s.method = m_anEdited;
    QString e;
    Analyser* a = m_session->analyser();
    bool running = false;
    if (a)
        for (const PortState& p : a->state().ports) running |= p.busy();
    // an analyser that starts all its ports at once (no port can join a run): the other ports are loaded first
    if (a && a->startsTogether() && !running) {
        if (!m_session->checkAnalysis(s, &e)) {
            QMessageBox::warning(this, "Analysis", e);
            return;
        }
        m_ready[m_port + 1] = s;
        int free = 0;
        for (int i = 0; i < kPorts; ++i) free += !m_ready.contains(i + 1);
        QStringList names;
        for (int p : m_ready.keys()) names << QString::number(p);
        const QString which = (m_ready.size() == 1 ? "port " : "ports ") + names.join(m_ready.size() == 2 ? " and " : ", ");
        {   // always asked, also with every port loaded: Cancel unloads this port
            QMessageBox q(QMessageBox::Question, "Analysis",
                          free ? "All ports start together, and no port can be added once the analysis runs. Load another "
                                 "port first, or start now?"
                               : "All ports start together. Start now?", QMessageBox::NoButton, this);
            auto* go = q.addButton("Start " + which, QMessageBox::AcceptRole);
            QAbstractButton* more = free ? q.addButton("Load another port", QMessageBox::ActionRole) : nullptr;
            q.addButton(QMessageBox::Cancel);
            q.exec();
            if (more && q.clickedButton() == more) {
                for (int i = 0; i < kPorts; ++i)
                    if (!m_ready.contains(i + 1)) {
                        selectPort(i);
                        break;
                    }
                m_anFormKey.clear();
                refresh();
                return;
            }
            if (q.clickedButton() != go) {
                m_ready.remove(m_port + 1);
                refresh();
                return;
            }
        }
        QVector<QPair<Sample*, int>> runs;
        QVector<Sample> keep;
        keep.reserve(m_ready.size());
        for (auto it = m_ready.begin(); it != m_ready.end(); ++it) keep << it.value();
        int k = 0;
        for (auto it = m_ready.begin(); it != m_ready.end(); ++it) runs << qMakePair(&keep[k++], it.key());
        if (!m_session->startAnalyses(runs, &e)) {
            m_ready.remove(m_port + 1);   // unloaded, to be corrected and loaded again; the other ports stay loaded
            QMessageBox::warning(this, "Analysis", e);
            refresh();
            return;
        }
        for (const Sample& r : keep) keepUsedMethod("analysis", r.method.name, r.method.toJson());
        m_ready.clear();
        m_anFormKey.clear();
        refresh();
        return;
    }
    if (!m_session->startAnalysis(s, m_port + 1, &e)) {
        QMessageBox::warning(this, "Analysis", e);
        return;
    }
    keepUsedMethod("analysis", s.method.name, s.method.toJson());
    m_anFormKey.clear();
    refresh();
}

void MainWindow::importSmp() {
    const QStringList files = QFileDialog::getOpenFileNames(this, "Open sample files", m_settings->value("import/dir").toString(),
                                                            "Sample files (*.smp *.SMP *.xls *.XLS *.xlsx *.XLSX *.json *.JSON *.csv *.CSV *.txt *.TXT *.tsv *.TSV *.aif *.AIF);;"
                                                            "TriStar sample files (*.smp *.SMP);;TriStar reports, Excel (*.xls *.XLS *.xlsx *.XLSX);;LibreSorb sample files (*.json *.JSON);;"
                                                            "Isotherms, text or CSV (*.csv *.CSV *.txt *.TXT *.tsv *.TSV);;AIF (*.aif *.AIF);;All files (*)");
    if (files.isEmpty()) return;
    m_settings->setValue("import/dir", QFileInfo(files.first()).absolutePath());
    importFiles(files, true);   // as if run here: its methods join the user's (not for a whole archive)
}

void MainWindow::importSmpFolder() {
    const QString dir = QFileDialog::getExistingDirectory(this, "Import a folder of sample files", m_settings->value("import/dir").toString());
    if (!dir.isEmpty()) importFolder(dir);
}

void MainWindow::importFolder(const QString& dir) {
    m_settings->setValue("import/dir", dir);
    QStringList files;
    QDirIterator it(dir, {"*.smp", "*.SMP", "*.Smp"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) files << it.next();
    files.sort();
    if (files.isEmpty()) {
        QMessageBox::information(this, "Import", "No sample files (.SMP) in " + QDir::toNativeSeparators(dir) + ".");
        return;
    }
    importFiles(files);
}

int MainWindow::askChoice(const QString& title, const QString& question, const QStringList& options, int preselected) {
    if (m_ask) return m_ask(title, question, options, preselected);
    QDialog d(this);
    d.setWindowTitle(title);
    auto* lay = new QVBoxLayout(&d);
    auto* text = new QLabel(question);
    text->setWordWrap(true);
    lay->addWidget(text);
    auto* group = new QButtonGroup(&d);
    for (int i = 0; i < options.size(); ++i) {
        auto* r = new QRadioButton(options[i]);
        group->addButton(r, i);
        lay->addWidget(r);
        r->setChecked(i == preselected);
    }
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    box->addButton("Open", QDialogButtonBox::AcceptRole);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    lay->addWidget(box);
    return d.exec() == QDialog::Accepted ? group->checkedId() : -1;
}

// imports the files; one already among the user's samples (same file name, name and data) is skipped. Text and AIF files
// that leave the unit of the quantity adsorbed (or what the first column is) open: one question for all of them (ask), or
// the choices as given, else as the file reads, with a note (returned).
QStringList MainWindow::importFiles(const QStringList& files, bool keepMethods, ReadChoices choices, bool ask) {
    QStringList taken;
    {   // what the text and AIF files leave open
        QVector<OpenQuestion> qs;
        for (const QString& f : files) {
            if (!isImportedKind(fileKind(f))) continue;
            Sample probe;
            OpenQuestion q;
            QString e;
            if (readIsotherm(f, &probe, &e, choices, &q)) qs << q;
        }
        const OpenQuestion m = mergeQuestions(qs);
        if (ask && m.amount && choices.amount == AmountUnit::Unset) {
            const QVector<AmountUnit> units = amountChoices(m.massOffered);
            QStringList names;
            for (AmountUnit u : units) names << amountUnitName(u);
            const int k = askChoice("Unit of the quantity adsorbed", questionText(m, false), names, std::max(0, int(units.indexOf(m.likelyAmount))));
            if (k < 0) return {};
            choices.amount = units[k];
        }
        if (ask && m.pressure && choices.pressure == PressureKind::Unset) {
            const QVector<PressureKind> kinds = pressureChoices();
            QStringList names;
            for (PressureKind p : kinds) names << pressureKindName(p);
            const int k = askChoice("First column", questionText(m, true), names, std::max(0, int(kinds.indexOf(m.likelyPressure))));
            if (k < 0) return {};
            choices.pressure = kinds[k];
        }
    }
    // opened before: the same file name, sample name and every point (openedKey); a changed file opens as a new sample, said
    auto key = [](const Sample& s) { return openedKey(s); };
    QHash<QString, QString> have;   // key -> id
    QSet<QString> names;            // file and sample names opened before
    for (const Sample& s : m_session->samples(false)) have.insert(key(s), s.id), names.insert(openedNameKey(s));
    auto changed = [&](const Sample& s) { return names.contains(openedNameKey(s)); };   // said only once it is opened
    auto sayChanged = [&](bool was, const QString& f) {
        if (was) taken << QFileInfo(f).fileName() + ": changed since it was opened before; opened as a new sample (the earlier one is kept).";
    };
    QStringList bad;
    QString last;
    int ok = 0, same = 0, i = 0;
    QProgressDialog progress("Importing sample files…", "Stop", 0, files.size(), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(800);
    for (const QString& f : files) {
        progress.setValue(i++);
        if (progress.wasCanceled()) break;
        Sample probe;
        QString e;
        if (f.endsWith(".json", Qt::CaseInsensitive)) {   // a LibreSorb sample
            if (!Sample::load(f, &probe, &e)) {
                bad << QFileInfo(f).fileName() + ": " + e;
                continue;
            }
            const QString root = QDir(m_session->dataRoot()).canonicalPath() + "/";
            if (QFileInfo(f).canonicalFilePath().startsWith(root)) {   // already in the data folder: shown as it is
                last = probe.id;
                continue;
            }
            if (probe.source.isEmpty()) probe.source = QFileInfo(f).fileName();
            if (have.contains(key(probe))) {   // opened (copied in) before
                ++same;
                last = have.value(key(probe));
                continue;
            }
            const bool wasChanged = changed(probe);
            if (m_session->copyInSample(&probe, QFileInfo(f).fileName(), &e)) {
                sayChanged(wasChanged, f);
                ++ok;
                last = probe.id;
                have.insert(key(probe), probe.id), names.insert(openedNameKey(probe));
                if (keepMethods && probe.status == Status::Complete) {
                    if (!probe.degas.stages.isEmpty()) keepUsedMethod("degas", probe.degas.name, probe.degas.toJson());
                    keepUsedMethod("analysis", probe.method.name, probe.method.toJson());
                }
            } else {
                bad << QFileInfo(f).fileName() + ": " + e;
            }
            continue;
        }
        const bool text = isImportedKind(fileKind(f));
        if (!(text ? readIsotherm(f, &probe, &e, choices, nullptr) : readInstrumentFile(f, &probe, &e))) {
            bad << e;   // begins with the file name
            continue;
        }
        if (have.contains(key(probe))) {
            ++same;
            last = have.value(key(probe));   // opened again: shown as before
            continue;
        }
        const bool wasChanged = changed(probe);
        Sample s;
        OpenQuestion q;
        if (m_session->importSmp(f, &s, &e, choices, &q)) {
            sayChanged(wasChanged, f);
            names.insert(openedNameKey(s));
            for (const QString& t : q.taken) taken << QFileInfo(f).fileName() + ": " + t;
            ++ok;
            last = s.id;
            if (keepMethods && s.stated.isEmpty() && s.status == Status::Complete) {
                if (!s.degas.stages.isEmpty()) keepUsedMethod("degas", s.degas.name, s.degas.toJson());
                keepUsedMethod("analysis", s.method.name, s.method.toJson());
            }
            have.insert(key(s), s.id);
        } else {
            bad << QFileInfo(f).fileName() + ": " + e;
        }
    }
    progress.setValue(files.size());
    if (keepMethods && !last.isEmpty()) setView(last);   // Degas and Analysis show the opened file as if treated here
    showView(2);
    refreshResultsList();
    if (!last.isEmpty()) selectResult(last);
    statusBar()->showMessage(QStringLiteral("%1 file%2 imported%3").arg(ok).arg(ok == 1 ? "" : "s")
                                 .arg(same ? QStringLiteral(", %1 already imported").arg(same) : QString()), 8000);
    if (!bad.isEmpty() && ask)
        QMessageBox::warning(this, "Import", QStringLiteral("%1 not imported:\n").arg(bad.size()) + bad.mid(0, 20).join("\n") +
                                                 (bad.size() > 20 ? "\n…" : ""));
    for (const QString& b : bad) taken << "not opened: " + b;
    return taken;
}

void MainWindow::keepUsedMethod(const QString& kind, const QString& name, const QJsonObject& m) {
    // a method used for the first time goes into the user's methods folder, so their list grows from use;
    // one with the same settings as a standard, lab or own method is not saved again
    QVector<QJsonObject> known;
    if (kind == "degas") {
        for (const DegasMethod& d : DegasMethod::standards()) known << d.toJson();
        for (const auto& n : listDegasMethods(m_session->dataRoot(), m_session->userSlug())) known << n.m.toJson();
    } else {
        for (const AnalysisMethod& a : AnalysisMethod::standards()) known << a.toJson();
        for (const auto& n : listAnalysisMethods(m_session->dataRoot(), m_session->userSlug())) known << n.m.toJson();
    }
    for (const QJsonObject& k : known)
        if (sameMethod(k, m)) return;
    const QString dir = m_session->methodsDir() + "/" + kind + "/";
    QString base = name.trimmed().isEmpty() ? QStringLiteral("Method") : name.trimmed(), n = base;
    for (int i = 2; QFile::exists(dir + methodFileName(n)); ++i) n = QStringLiteral("%1 (%2)").arg(base).arg(i);
    QJsonObject o = m;
    o["name"] = n;
    QString e;
    if (saveJson(dir + methodFileName(n), o, &e)) statusBar()->showMessage(QStringLiteral("Method saved to your methods: %1").arg(n), 6000);
}

void MainWindow::loadExamples() {
    // synthetic isotherms, one per IUPAC type and a low-area fibre, copied into the user's samples once
    QSet<QString> have;
    for (const Sample& s : m_session->samples())
        if (s.source == "example") have << s.name;
    const QDir dir(":/examples");
    int n = 0;
    QString first;
    for (const QString& f : dir.entryList({"*.json"}, QDir::Files, QDir::Name)) {
        QString e;
        Sample s = Sample::fromJson(readJson(dir.filePath(f), &e));
        if (s.points.isEmpty() || have.contains(s.name)) continue;
        s.id.clear();
        s.path.clear();
        s.owner = m_session->userName().isEmpty() ? QStringLiteral("Guest") : m_session->userName();
        s.ownerSlug = m_session->userSlug();
        s.created = QDateTime::currentDateTime();
        s.note("Example sample loaded: synthetic data, not a measurement");
        if (m_session->saveSample(s, &e) && first.isEmpty()) first = s.id;
        n += e.isEmpty();
    }
    showView(2);
    refreshResultsList();
    if (!first.isEmpty()) selectResult(first);
    statusBar()->showMessage(n ? QStringLiteral("%1 example samples added to your samples").arg(n)
                               : QStringLiteral("The example samples are already in your samples"), 6000);
}

void MainWindow::exportCsv() {
    if (m_res.id.isEmpty()) return showView(2);
    const QString path = QFileDialog::getSaveFileName(this, "Export results", m_session->dataRoot() + "/" + m_session->userSlug() + "/" + m_res.name + ".csv", "CSV (*.csv)");
    if (!path.isEmpty()) exportCsvTo(path);
}

void MainWindow::exportCsvTo(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(reportCsv(m_res, computeReport(m_res))) < 0)
        QMessageBox::warning(this, "Export", "Can't write " + path);
}

void MainWindow::exportPdf() {
    if (m_res.id.isEmpty()) return showView(2);
    const QString path = QFileDialog::getSaveFileName(this, "Export report", m_session->dataRoot() + "/" + m_session->userSlug() + "/" + m_res.name + ".pdf", "PDF (*.pdf)");
    if (!path.isEmpty()) exportPdfTo(path);
}

void MainWindow::exportPdfTo(const QString& path) {
    QPdfWriter pdf(path);
    writePdf(pdf);
}

QByteArray MainWindow::pdfReport() {   // the same report, in memory (written to its file by --remote)
    QByteArray data;
    QBuffer buffer(&data);
    if (!buffer.open(QIODevice::WriteOnly)) return {};
    {
        QPdfWriter pdf(&buffer);
        writePdf(pdf);
    }
    return data;
}

void MainWindow::writePdf(QPdfWriter& pdf) {
    pdf.setPageSize(QPageSize(QPageSize::A4));
    pdf.setResolution(150);
    pdf.setTitle(m_res.name);
    pdf.setCreator("LibreSorb");
    QPainter p(&pdf);
    const int w = pdf.width();
    QFont f = Theme::ui(30, QFont::DemiBold);
    p.setFont(f);
    int y = 40;
    p.drawText(0, y, m_res.name);
    y += 40;
    p.setFont(Theme::ui(18));
    QStringList head{QStringLiteral("Sample %1%2 · mass %3 g (%4)").arg(m_res.id, m_res.owner.isEmpty() ? QString() : " · user " + m_res.owner, num(m_res.mass(), 4), massBasis(m_res)),
                           "Degas: " + (m_res.degas.stages.isEmpty() ? m_res.degas.name.toLower() : m_res.degas.summary()),
                           "Analysis: " + m_res.method.name + " · " + m_res.method.gas.formula + " at " + QString::number(m_res.method.gas.bathK) + " K · " +
                               (m_res.start.isValid() ? "started " + m_res.start.toString("yyyy-MM-dd HH:mm") : QString()) +
                               (m_res.instrument.isEmpty() ? QString() : " · " + m_res.instrument)};
    if (m_res.status == Status::Imported) head.prepend("Imported from " + m_res.source);
    for (const QString& l : head) {
        p.drawText(0, y, l);
        y += 30;
    }
    y += 10;
    if (!m_report.assessment.isEmpty()) {
        p.setFont(Theme::ui(20, QFont::DemiBold));
        p.drawText(0, y, "Assessment");
        y += 12;
        p.setFont(Theme::ui(17));
        for (const Report::Advice& a : m_report.assessment) {
            const QString t = (a.warn ? QStringLiteral("→  ") : QStringLiteral("•  ")) + a.text;
            const QRect br = p.boundingRect(QRect(20, y, w - 40, 2000), Qt::TextWordWrap, t);
            if (y + br.height() > pdf.height() - 60) {
                pdf.newPage();
                y = 40;
            }
            p.drawText(QRect(20, y, w - 40, br.height()), Qt::TextWordWrap, t);
            y += br.height() + 8;
        }
        p.setFont(Theme::ui(15));
        p.drawText(0, y + 18, "•  finding    →  finding with an instruction");
        y += 54;
        p.setFont(Theme::ui(18));
    }
    for (const auto& kv : resultRows(-1, true)) {
        if (y > pdf.height() - 60) {
            pdf.newPage();
            y = 40;
        }
        p.drawText(0, y, kv.first);
        p.drawText(QRect(0, y - 24, w / 2 + 300, 30), Qt::AlignRight, kv.second);
        y += 28;
    }
    y += 20;
    const int keep = m_resTabs->checkedId();
    const Theme shown = Theme::current();
    Theme::use(Theme::light());   // on paper: light plots, without the hints for the mouse
    for (int tab : {TabIsotherm, TabBet, TabBjh}) {
        m_resTabs->button(tab)->setChecked(true);
        refreshResult();
        m_resPlot->setNote(QString());
        const QPixmap pm = m_resPlot->grab();
        const int h = pm.height() * w / std::max(1, pm.width());
        if (y + h > pdf.height()) {
            pdf.newPage();
            y = 20;
        }
        p.drawPixmap(QRect(0, y, w, h), pm);
        y += h + 20;
    }
    Theme::use(shown);
    m_resTabs->button(keep)->setChecked(true);
    refreshResult();
    p.setFont(Theme::ui(14));
    p.drawText(0, pdf.height() - 10, "LibreSorb " LIBRESORB_VERSION " · C. André Ohlin, Umeå University");
}

void MainWindow::reportProblem() {
    bool ok = false;
    const QString t = QInputDialog::getMultiLineText(this, "Report a problem", "What went wrong? The note goes in the usage log for the administrator.", {}, &ok);
    if (ok && !t.trimmed().isEmpty()) m_recorder->problem(t);
}

void MainWindow::about() {
    QMessageBox::about(this, "About LibreSorb",
                       QStringLiteral("<h3>LibreSorb %1</h3><p>Gas sorption: degas on the SmartPrep, isotherms on the TriStar 3000, "
                                      "BET, Langmuir, t-plot, αs, total pore volume, BJH, KJS, Dubinin–Radushkevich, Dubinin–Astakhov and MP; "
                                      "an assessment of each isotherm (IUPAC type, ISO 9277 BET criteria) with advice.</p>"
                                      "<p>C. André Ohlin, Umeå University</p>"
                                      "<p>Tested with: the built-in simulator. Not yet tested on the instruments; connected to "
                                      "the instruments it only reads their state.</p>"
                                      "<p>MIT licence. Fonts: Inter, JetBrains Mono (SIL Open Font License).</p>")
                           .arg(LIBRESORB_VERSION));
}

// Help ▸ Instructions and Help ▸ Methods and references: pages from the resources, links open in the browser.
void MainWindow::showHelp(const QString& page, const QString& title) {
    if (QDialog* open = m_help.value(page)) {   // one window per page: raised, not opened again
        open->show();
        open->raise();
        open->activateWindow();
        return;
    }
    QFile f(QStringLiteral(":/help/%1.html").arg(page));
    if (!f.open(QIODevice::ReadOnly)) return;
    auto* d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName("help-" + page);
    d->setWindowTitle(title);
    m_help[page] = d;
    auto* l = new QVBoxLayout(d);
    auto* b = new QTextBrowser;
    b->setOpenExternalLinks(true);
    b->setHtml(QString::fromUtf8(f.readAll()));
    l->addWidget(b, 1);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(bb, &QDialogButtonBox::rejected, d, &QDialog::reject);
    l->addWidget(bb);
    d->resize(760, std::min(780, int(height() * 0.95)));
    d->show();
}

void MainWindow::activity(const QString& text, bool error) {
    if (text.isEmpty() || text == m_activity->property("last").toString()) return;   // a repeated line once only
    m_activity->setProperty("last", text);
    m_activity->appendPlainText(QTime::currentTime().toString("HH:mm:ss") + (error ? "  ⚠ " : "  ") + text);
}

// The session's events, in words for the bottom bar
void MainWindow::onEvent(const QJsonObject& e) {
    const QString k = e["kind"].toString();
    const QString sample = e["sample"].toString();
    if (k == "message") activity(e["text"].toString(), e["error"].toBool());
    else if (k == "connect") activity("Connecting: " + e["text"].toString());
    else if (k == "degas_start") activity(QStringLiteral("Degas started on station %1: %2 (%3)").arg(e["station"].toInt()).arg(sample, e["method"].toString()));
    else if (k == "degas_end") activity(QStringLiteral("%1: %2, station %3").arg(e["text"].toString(), sample).arg(e["station"].toInt()));
    else if (k == "degas_cooled") activity(QStringLiteral("Degassed: %1, station %2").arg(sample).arg(e["station"].toInt()));
    else if (k == "analysis_start") activity(QStringLiteral("Analysis started on port %1: %2 (%3)").arg(e["port"].toInt()).arg(sample, e["method"].toString()));
    else if (k == "analysis_end") activity(QStringLiteral("Analysis %1 on port %2: %3, %4 points").arg(e["result"].toString() == "complete" ? "finished" : "stopped").arg(e["port"].toInt()).arg(sample).arg(e["points"].toInt()));
    else if (k == "import") activity("Imported " + sample);
    else if (e.contains("text")) activity(e["text"].toString());
}

// ---------------------------------------------------------------- users

void MainWindow::clearForNextUser() {
    m_ready.clear();   // the next user does not start this user's loaded samples
    setView({});       // nothing opened before the sign-in is shown to this user
    m_activity->clear();   // nor reads this user's activity and traffic
    m_activity->setProperty("last", QString());
    m_log->clear();
    m_logPending.clear();
    m_anHaveEdited = false;
    m_res = Sample();
    m_degasFormKey.clear();
    m_anFormKey.clear();
}

void MainWindow::onSignIn(const User& u, bool admin) {
    const bool resumed = !m_resumeSlug.isEmpty() && m_resumeSlug == (admin ? QStringLiteral("admin") : u.slug);
    if (!resumed) clearForNextUser();
    m_resumeSlug.clear();
    m_session->setUser(u.name, u.slug, admin);
    QString e;
    if (!m_recorder->signIn(u.name, u.slug, u.group, admin, &e)) {   // not modal: remote control goes on
        auto* box = new QMessageBox(QMessageBox::Warning, "Usage log", e, QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setWindowModality(Qt::NonModal);
        box->show();
        statusBar()->showMessage(e, 15000);
    }
    else if (resumed) statusBar()->showMessage("Signed in again: everything is as you left it.", 8000);
    m_signedIn = true;
    m_stack->setCurrentIndex(1);
    m_lastInput = QDateTime::currentMSecsSinceEpoch();
    if (resumed) refresh();   // the forms as they were (showView would start them again)
    else showView(m_views->currentIndex());
}

void MainWindow::signOut(const QString& how) {
    if (!m_settings->value("users/sign_in", true).toBool()) return;
    // After an automatic sign-out the same user signing in again finds everything as they left it; anyone else
    // starts clean (clearForNextUser at their sign-in).
    m_resumeSlug = how == "auto sign-out" ? (m_session->isAdmin() ? QStringLiteral("admin") : m_session->userSlug()) : QString();
    m_recorder->signOut(how);
    m_session->clearUser();
    m_signedIn = false;
    if (m_resumeSlug.isEmpty()) clearForNextUser();
    m_login->reload(m_session->dataRoot(), "TriStar 3000 and SmartPrep");
    m_stack->setCurrentIndex(0);
    refreshHeader();
}

void MainWindow::signInBySlug(const QString& slug) {
    if (slug == "admin") return onSignIn(User{"Admin", {}, "admin", false, {}, {}}, true);
    UserStore s(m_session->dataRoot());
    s.load();
    if (const User* u = s.find(slug)) onSignIn(*u, false);
}

void MainWindow::checkIdle() {
    if (!m_signedIn || !m_settings->value("users/sign_in", true).toBool()) return;
    const int s = qEnvironmentVariableIsSet("LIBRESORB_AUTO_SIGNOUT_S") ? qEnvironmentVariableIntValue("LIBRESORB_AUTO_SIGNOUT_S")
                                                                        : m_settings->value("users/auto_signout_min", 15).toInt() * 60;
    if (s > 0 && QDateTime::currentMSecsSinceEpoch() - m_lastInput > qint64(s) * 1000 && !QApplication::activeModalWidget())
        signOut("auto sign-out");
}

bool MainWindow::eventFilter(QObject* o, QEvent* e) {
    if ((o == m_resAdvice || o == m_resSettings) && e->type() == QEvent::Resize &&
        static_cast<QResizeEvent*>(e)->size().width() != static_cast<QResizeEvent*>(e)->oldSize().width())
        o == m_resAdvice ? fitAdvice() : fitResSettings();
    if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::KeyPress || e->type() == QEvent::Wheel) {
        m_lastInput = QDateTime::currentMSecsSinceEpoch();
        m_recorder->activity();
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::openAdmin(int tab) {
    if (!m_session->isAdmin()) {
        QMessageBox::information(this, "Administration", "Sign in as the administrator (Admin… on the sign-in page).");
        return;
    }
    AdminWindow w(m_session, m_settings, this);
    w.showTab(tab);
    w.exec();
    if (w.controlChanged()) {   // control first: with control off nothing is written, the calibration included
        m_session->setControl(m_settings->value("instruments/control", true).toBool());
    }
    refresh();
}

void MainWindow::closeEvent(QCloseEvent* e) {
    const bool wasClosing = m_closing;   // (a second close while the question is open)
    m_closing = true;   // however it closes (title bar, File > Quit, remote quit); taken back when the close is refused
    const int runs = runsInProgress();
    // the data are saved after every point; the question is only whether the runs may go on without LibreSorb
    const QString text = m_session->simulated()
                             ? QStringLiteral("Simulated degas and analysis runs in progress: %1. Quit? They end now; the points measured stay saved.").arg(runs)
                             : QStringLiteral("Degas and analysis runs in progress: %1. They continue on the instruments; LibreSorb fetches the "
                                              "points measured meanwhile when it is started again. Quit?").arg(runs);
    if (runs && !m_quitAnyway && !qEnvironmentVariableIsSet("LIBRESORB_SHOT") && QMessageBox::question(this, "Quit", text) != QMessageBox::Yes) {
        m_closing = wasClosing;
        e->ignore();
        return;
    }
    m_recorder->signOut("program closed");
    m_session->disconnectInstruments();
    e->accept();
}

// ---------------------------------------------------------------- connection and demo

// The port an instrument answered on last time, if it is still on this computer with the same adapter behind it.
QString MainWindow::portUsedLast(const char* key) const {
    const QString p = m_settings->value(key).toString();
    if (p.isEmpty() || !(serialPorts().contains(p) || (QFileInfo(p).isAbsolute() && QFileInfo::exists(p)))) return {};
    const QString id = m_settings->value(QString(key) + "_adapter").toString();
    return id.isEmpty() || id == portIdentity(p) ? p : QString();
}

// At the start: only the ports used last are asked, with status queries. Any other port may have another device on it:
// nothing is sent there before "Find instrument" is pressed.
void MainWindow::lookForInstruments() {
    if (m_session->analyser() || m_session->degasser()) return;
    const QString a = portUsedLast("instruments/tristar"), d = portUsedLast("instruments/smartprep");
    if (!a.isEmpty() || !d.isEmpty()) openInstruments(a, d);
}

// Runs were left on the instruments when LibreSorb closed: it connects by itself, on the ports used last (no search), so
// that no point is missed.
void MainWindow::takeUpRuns() {
    const QString a = portUsedLast("instruments/tristar"), d = portUsedLast("instruments/smartprep");
    if (!m_session->runsToTakeUp(!a.isEmpty(), !d.isEmpty())) return;
    openInstruments(a, d);
}

// Find instrument: asks the serial ports one after the other. Nothing found: the ports used last go on being tried.
void MainWindow::connectInstruments() {
    statusBar()->showMessage("Asking the serial ports for a TriStar 3000 and a SmartPrep…");
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const FoundPorts f = findInstrumentPorts();
    QApplication::restoreOverrideCursor();
    statusBar()->clearMessage();
    m_portAnswers = f.answers;
    QString a = f.tristar, d = f.smartprep;
    const auto keep = [this](const char* key, const QString& p) {
        m_settings->setValue(key, p);
        m_settings->setValue(QString(key) + "_adapter", portIdentity(p));
    };
    if (!a.isEmpty()) keep("instruments/tristar", a);
    if (!d.isEmpty()) keep("instruments/smartprep", d);
    const bool found = !a.isEmpty() || !d.isEmpty();
    if (a.isEmpty() && portUsedLast("instruments/tristar") != d) a = portUsedLast("instruments/tristar");
    if (d.isEmpty() && portUsedLast("instruments/smartprep") != a) d = portUsedLast("instruments/smartprep");
    if (!a.isEmpty() || !d.isEmpty()) openInstruments(a, d);
    if (!found) m_connectError = f.answers.isEmpty() ? QStringLiteral("No serial port on this computer. Plug in the USB-RS232 adapter.")
                                                     : QStringLiteral("No instrument found. Check power and cable.");
    refresh();
}

void MainWindow::openInstruments(const QString& a, const QString& d) {
    m_session->setControl(m_settings->value("instruments/control", true).toBool());
    QString cal = m_settings->value("instruments/calibration").toString();
    if (cal.isEmpty() || !QFileInfo::exists(cal)) {
        cal = findCalibrationFile(m_session->dataRoot());
        if (!cal.isEmpty()) m_settings->setValue("instruments/calibration", cal);
    }
    QString e, ce, ie;
    if (!cal.isEmpty() && !m_session->setCalibrationFile(cal, &ce)) e = "Calibration: " + ce;
    if (!m_session->connectInstruments(a, d, &ie) && ie.isEmpty()) ie = QStringLiteral("Not connected.");
    if (!ie.isEmpty()) e = e.isEmpty() ? ie : e + "\n" + ie;
    m_connectError = e;   // shown in the status bar; a dialog only when asked from the menu
    refresh();
}

// Runs that switching or quitting ends here: analyses (also one started by other software, followed here) and degas
// programmes, also one started but not heating yet.
int MainWindow::runsInProgress() const {
    int n = 0;
    if (m_session->analyser())
        for (const PortState& p : m_session->analyser()->state().ports) n += p.busy() || p.elsewhere;
    if (m_session->degasser())
        for (const StationState& st : m_session->degasser()->state().stations) n += st.heating() || st.pending;
    return n;
}

bool MainWindow::confirmEndRuns(const QString& what) {
    const int n = runsInProgress();
    if (!n) return true;
    const QString text = m_session->simulated()
        ? QStringLiteral("Simulated degas and analysis runs in progress: %1. %2? They end now; the points measured stay saved.").arg(n).arg(what)
        : QStringLiteral("Degas and analysis runs in progress: %1. %2? They continue on the instruments; LibreSorb fetches the points measured "
                         "meanwhile when it connects again.").arg(n).arg(what);
    return QMessageBox::question(this, what, text) == QMessageBox::Yes;
}

// The instrument menu: Simulator, or back to the TriStar and SmartPrep (Find instrument connects). Runs take hours, so it
// asks first when some are in progress; false: not changed.
bool MainWindow::setSimulator(bool on) {
    const QScopedValueRollback<bool> choosing(m_choosing, true);
    bool done = on == m_session->simulated();
    if (!done) {
        m_instrument->select(on ? "instruments" : "simulator", false);   // the menu shows what is in use until the answer
        if (confirmEndRuns(on ? QStringLiteral("Change to the simulator") : QStringLiteral("Leave the simulator"))) {
            m_session->disconnectInstruments();
            m_connectError.clear();
            if (on) connectSimulator();
            done = true;
            m_instrument->select(on ? "simulator" : "instruments", false);
        }
    }
    m_choosing = false;
    refresh();
    return done;
}

void MainWindow::connectAsked() {
    if (!confirmEndRuns("Find instrument")) return;
    m_session->disconnectInstruments();   // frees the ports for the search
    connectInstruments();
    if (m_connectError.isEmpty()) return;
    QMessageBox::warning(this, "Find instrument", m_connectError + (m_portAnswers.isEmpty() ? QString() : "\n\n" + m_portAnswers.join('\n')));
}

void MainWindow::disconnectAsked() {
    if (!confirmEndRuns("Disconnect")) return;
    m_session->disconnectInstruments();
    m_connectError.clear();
    refresh();
}

// An instrument has answered (an open port alone is not a connection)
bool MainWindow::instrumentAnswers() const {
    return (m_session->analyser() && m_session->analyser()->state().connected) || (m_session->degasser() && m_session->degasser()->state().connected);
}

void MainWindow::chooseCalibration() {
    const QString f = QFileDialog::getOpenFileName(this, "TriStar calibration file", m_settings->value("instruments/calibration").toString(),
                                                   "Calibration files (*.cal *.CAL *.dat);;All files (*)");
    if (!f.isEmpty()) useCalibration(f);
}

void MainWindow::useCalibration(const QString& f) {
    QString e;
    if (!m_session->setCalibrationFile(f, &e)) {
        QMessageBox::warning(this, "Calibration file", e);
        return;
    }
    m_settings->setValue("instruments/calibration", f);
    refresh();
}

void MainWindow::connectSimulator() {
    m_session->setSimSpeed(m_settings->value("sim/speed", 60).toDouble());
    QString e;
    m_session->connectInstruments("sim", "sim", &e);
    refresh();
}

void MainWindow::startDemo() {
    // a demo user with samples: two degassing, one degassed, one analysing on port 1, finished ones in Results
    UserStore users(m_session->dataRoot());
    users.load();
    User demo;
    if (const User* u = users.findByName("Demo user")) demo = *u;
    else users.add("Demo user", "Demo group", &demo, nullptr);
    connectSimulator();
    Session* s = m_session;
    s->setUser(demo.name, demo.slug, false);
    if (s->samples().isEmpty()) {
        auto finished = [&](const QString& name, double mass, int daysAgo) {
            Sample x = s->newSample(name);
            x.massBefore = mass;
            x.method = AnalysisMethod::fullIsotherm();
            const Material m = Material::fromName(name);
            QRandomGenerator rng(quint32(qHash(name)));
            double t = 26;
            for (const TablePoint& tp : x.method.table) {
                Point p;
                p.p0 = 757.2;
                p.x = tp.x * (1 + (rng.generateDouble() - 0.5) * 0.006);
                p.p = p.x * p.p0;
                p.n = m.adsorbed(p.x, tp.desorption) * (1 + (rng.generateDouble() - 0.5) * 0.002);
                p.desorption = tp.desorption;
                p.t = t += 4 + 5 * tp.x;
                x.points << p;
            }
            x.status = Status::Complete;
            x.degas.stages = {{120, 10, 120}};
            x.station = 3;
            x.port = 2;
            x.degasStart = QDateTime::currentDateTime().addDays(-daysAgo).addSecs(-6 * 3600);
            x.degasEnd = x.degasStart.addSecs(3 * 3600);
            x.start = x.degasEnd.addSecs(1800);
            x.end = x.start.addSecs(int(t * 60));
            x.warmFs = 7.68;
            x.coldFs = 23.71;
            x.p0Readings << QPointF(26, 757.2);
            x.instrument = "simulator";
            x.note("Degas: " + x.degas.summary(), x.degasStart);
            x.note("Analysis complete", x.end);
            s->saveSample(x);
        };
        finished("SBA-15", 0.0412, 10);   // a reference material: IUPAC Type IVa with an H1 loop
        finished("reference 1", 0.2104, 9);
        finished("silica 5", 0.1388, 6);
        finished("titania 1", 0.1210, 1);
        auto* sa = qobject_cast<SimAnalyser*>(s->analyser());
        auto* sd = qobject_cast<SimDegasser*>(s->degasser());
        Sample h = s->newSample("SBA-15 batch 2");   // running: its capillary step and loop come next
        h.massBefore = 0.1531;
        h.massDegassed = 0.1503;
        h.method = AnalysisMethod::fullIsotherm();
        h.degas.stages = {{120, 10, 120}};
        h.station = 3;
        h.status = Status::Degassed;
        h.degasStart = QDateTime::currentDateTime().addSecs(-5 * 3600);
        h.degasEnd = h.degasStart.addSecs(3 * 3600);
        QString e;
        if (s->startAnalysis(h, 1, &e) && sa)
            for (int i = 0; i < 4000 && !m_demoFromStart && sa->state().ports[0].point < 15; ++i) sa->advance(30);   // below the step
        Sample a = s->newSample("silica 1");
        a.massBefore = 0.1187;
        a.degas.stages = {{120, 10, 120}};
        if (s->startDegas(a, 1, &e) && sd) sd->advance(50 * 60);
        Sample b = s->newSample("silica 4");
        b.massBefore = 0.1342;
        b.degas.stages = {{120, 10, 120}};
        b.plannedPort = 2;
        if (s->startDegas(b, 2, &e) && sd) sd->advance(4 * 60);
        Sample c = s->newSample("carbon 1");
        c.massBefore = 0.1460;
        c.degas.stages = {{90, 5, 60}, {150, 5, 240}};
        s->saveSample(c);
    }
    s->clearUser();
    m_login->reload(m_session->dataRoot(), "TriStar 3000 and SmartPrep");
    refresh();
}


void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    if (m_resAdvice) fitAdvice();
}
