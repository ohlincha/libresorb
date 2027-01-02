#pragma once
// The main window: sign-in page, then three views switched in the top bar. Degas: the six SmartPrep stations, the
// selected station's temperature against time, and the sample and degas method with Start and Stop. Analysis: the
// three TriStar ports, the selected port's isotherm as it is measured, and the sample, mass and analysis method with
// Start, Skip step and Stop. Results: samples, one plot at a time (isotherm, BET, Langmuir, t-plot, BJH) with the fit
// range on it, and the numbers with their settings. The window never needs scrolling at 1536×864 (125 %).
#include "core/report.h"
#include "core/fileread.h"
#include "core/sample.h"

#include <QHash>
#include <QStringList>
#include <QJsonObject>
#include <QMap>
#include <QMainWindow>
#include <QPointer>
#include <QVariant>
#include <functional>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QDialog;
class QDockWidget;
class QPdfWriter;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSettings;
class QSplitter;
class QStackedWidget;
class QTableWidget;
class QTimer;
class ClickFrame;
class QAction;
class Remote;
class Dot;
class LoginPage;
class XYPlot;
class TestWindow;

namespace sorb {
class Session;
class UsageRecorder;
struct User;
}

class QMenu;
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(const QString& settingsFile, const QString& dataRoot, QWidget* parent = nullptr);
    void takeUpRuns();   // at the start, not in a demo: connects when runs were left on the instruments
    void lookForInstruments();   // at the start, not in a demo
    bool setSimulator(bool on);   // the instrument menu: Simulator or the instruments; false: refused at the question about runs
    Remote* remote() const { return m_remote; }
    ~MainWindow() override;
    sorb::Session* session() const { return m_session; }
    QVariant setting(const QString& key, const QVariant& def = QVariant()) const;
    void setTheme(const QString& name, bool save);
    void startDemo();                       // the simulator with samples running (also for screenshots)
    void signInBySlug(const QString& slug); // screenshots
    void showView(int i);
    void fitAdvice();
    void fitResSettings();                   // 0 degas, 1 analysis, 2 results
    void selectStation(int i);
    void selectPort(int i);
    void selectResult(const QString& id, int tab = -1);
    void openAdmin(int tab = 0);
    void openMethodEditor();
    void setDemoFromStart(bool on) { m_demoFromStart = on; }   // the demo analysis from its first step (the tour)
    void openSampleFile(const QString& path) { importFiles({path}, true); }   // as File > Import sample files
    void openSampleFiles(const QStringList& paths) { importFiles(paths, true); }   // the same for several (one question for all)
    // the same without a question (--remote): what a file leaves open is taken from choices, else as the file reads;
    // returns what was taken ("file: … taken as cm³/g STP.")
    QStringList openSampleFiles(const QStringList& paths, const sorb::ReadChoices& choices) { return importFiles(paths, true, choices, false); }
    // the question of File ▸ Open (title, question, choices, preselected): the chosen index, -1 for Cancel (tests replace it)
    using AskHook = std::function<int(const QString&, const QString&, const QStringList&, int)>;
    void setAskHook(AskHook f) { m_ask = std::move(f); }
    void showHelp(const QString& page, const QString& title);   // Help ▸ Instructions, Methods and references

protected:
    void resizeEvent(QResizeEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    friend class ::TestWindow;
    friend class Remote;
    Remote* m_remote = nullptr;   // commands from outside
    // building
    QWidget* buildHeader();
    QWidget* buildDegas();
    QWidget* buildAnalysis();
    QWidget* buildResults();
    void buildMenus();
    QSplitter* splitter(const QString& key);
    void restoreSplit(QSplitter* sp);
    // refresh
    void refresh();
    void refreshHeader();
    void refreshDegas();
    void refreshDegasForm();
    void refreshAnalysis();
    void refreshAnalysisForm();
    void showAnalysisMethod();
    void refreshResultsList();
    void refreshResult();
    // actions
    void onSignIn(const sorb::User& u, bool admin);
    void signOut(const QString& how);
    void openInstruments(const QString& tristar, const QString& smartprep);
    void connectInstruments();
    void useCalibration(const QString& file);
    void chooseCalibration();          // Instrument ▸ Calibration file…
    void connectSimulator();
    void connectAsked();                  // Find instrument: asks the serial ports
    void disconnectAsked();
    bool instrumentAnswers() const;
    QString portUsedLast(const char* key) const;
    int runsInProgress() const;
    bool confirmEndRuns(const QString& what);
    void startDegas();
    bool stagesRead(QVector<sorb::DegasStage>* out);
    QString stagesProblem(QVector<sorb::DegasStage>* out) const;   // empty: all stages read
    void startAnalysis();
    void stationGas(bool open);
    void loadDegasMethods();
    void loadAnalysisMethods();
    void importSmp();
    void importSmpFolder();
    void importFolder(const QString& dir);
    QStringList importFiles(const QStringList& files, bool keepMethods = false, sorb::ReadChoices choices = {}, bool ask = true);
    int askChoice(const QString& title, const QString& question, const QStringList& options, int preselected);
    AskHook m_ask;
    void loadExamples();
    void keepUsedMethod(const QString& kind, const QString& name, const QJsonObject& m);
    void exportCsv();
    void exportCsvTo(const QString& path);
    void exportPdf();
    void exportPdfTo(const QString& path);
    QByteArray pdfReport();
    void writePdf(QPdfWriter& pdf);
    void reportProblem();
    void about();
    void activity(const QString& text, bool error = false);
    void onEvent(const QJsonObject& e);
    void saveReportSettings();
    void updateAdvice(int tab);
    QVector<QPair<QString, QString>> resultRows(int tab, bool all) const;   // the numbers in the right panel
    void checkIdle();

    QSettings* m_settings = nullptr;
    sorb::Session* m_session = nullptr;
    sorb::UsageRecorder* m_recorder = nullptr;
    QStackedWidget *m_stack = nullptr, *m_views = nullptr;
    LoginPage* m_login = nullptr;
    QTimer* m_timer = nullptr;
    qint64 m_lastInput = 0;
    bool m_signedIn = false;
    QString m_resumeSlug;   // signed out automatically: this user finds everything as they left it
    void clearForNextUser();
    QStringList m_portAnswers;   // the last search: each port and what answered
    QString m_connectError;   // the last connection's problem, if any
    QMenu* m_stationMenu = nullptr;    // Instrument ▸ Degas station (an operator signed in)
    QMap<int, sorb::Sample> m_ready;   // ports loaded and waiting to start together (analysers that start all ports at once)

    // header
    QLabel* m_link = nullptr;                 // "Connected to", "Not connected"
    class InstrumentMenu* m_instrument = nullptr;   // the instrument menu: TriStar 3000 + SmartPrep, or Simulator
    bool m_closing = false;                   // closeEvent under way or done (its question open): remote commands refused
    bool m_quitAnyway = false;                // --remote quit --anyway: no question about the runs
    bool m_choosing = false;                  // the instrument menu's question is open
    QPushButton* m_connect = nullptr;
    Dot *m_tsDot = nullptr, *m_spDot = nullptr;
    QLabel *m_tsState = nullptr, *m_spState = nullptr, *m_sim = nullptr;
    QPushButton* m_userChip = nullptr;
    QComboBox* m_bjhModel = nullptr;
    bool m_demoFromStart = false;
    QLabel* m_resAdvice = nullptr;      // what the isotherm says about the method of the tab
    QPushButton* m_isoRange = nullptr;  // BET: the ISO 9277 range
    QButtonGroup* m_viewGroup = nullptr;
    QLabel *m_status1 = nullptr, *m_status2 = nullptr, *m_status3 = nullptr;
    QPlainTextEdit* m_activity = nullptr;   // what LibreSorb is doing, in words (bottom bar)
    QDockWidget* m_logDock = nullptr;       // the traffic log: every byte both ways
    QPlainTextEdit* m_log = nullptr;
    QStringList m_logPending;                 // traffic lines not yet shown
    QHash<QString, QPointer<QDialog>> m_help;   // the open help windows, by page

    // degas
    int m_station = 0;
    ClickFrame* m_stCard[6] = {};
    QLabel *m_stTitle[6] = {}, *m_stBadge[6] = {}, *m_stText[6] = {};
    QProgressBar* m_stProg[6] = {};
    XYPlot* m_degasPlot = nullptr;
    QLabel *m_degasTitle = nullptr, *m_degasNow = nullptr;
    QLabel* m_dgGas[2] = {};            // the gas line while a sample is on the station (heating; after it)
    QPushButton* m_dgGasSet[2] = {};
    QLabel* m_dgDoneLeft = nullptr;     // the time until a cooling station is free
    QPushButton* m_dgDoneClear = nullptr;
    QStackedWidget* m_degasPage = nullptr;
    QComboBox *m_dgSample = nullptr, *m_dgMethod = nullptr, *m_dgPlanned = nullptr;
    QLineEdit* m_dgName = nullptr;
    QComboBox *m_dgMaterial = nullptr, *m_anMaterial = nullptr, *m_resMaterial = nullptr;
    QLineEdit* m_dgMass = nullptr;
    QTableWidget* m_dgStages = nullptr;
    QLabel* m_dgRunLeft = nullptr;   // the remaining time, large
    QLabel *m_dgRunSample = nullptr, *m_dgRunInfo = nullptr, *m_dgDoneSample = nullptr, *m_dgDoneInfo = nullptr;
    QLineEdit* m_dgDoneMass = nullptr;
    QString m_degasFormKey;
    QString m_view;   // a finished or imported sample shown in Degas and Analysis as if just treated here ("": the live instruments)
    sorb::Sample m_viewSample;   // its copy, read once
    QLabel *m_dgViewSample = nullptr, *m_dgViewInfo = nullptr, *m_anViewSample = nullptr, *m_anViewInfo = nullptr;
    void setView(const QString& id);   // Degas and Analysis show this sample ("": the live instruments)
    bool leaveView();                  // true if a sample was shown (now the live instruments again)

    // analysis
    int m_port = 0;
    ClickFrame* m_ptCard[3] = {};
    QLabel *m_ptTitle[3] = {}, *m_ptBadge[3] = {}, *m_ptText[3] = {};
    QProgressBar* m_ptProg[3] = {};
    QLabel *m_dewar = nullptr, *m_manifold = nullptr;
    XYPlot* m_isoPlot = nullptr;
    QLabel *m_isoTitle = nullptr, *m_isoNow = nullptr;
    QListWidget* m_steps = nullptr;
    QStackedWidget* m_anPage = nullptr;
    QComboBox *m_anSample = nullptr, *m_anMethod = nullptr;
    QLineEdit *m_anMassBefore = nullptr, *m_anMassAfter = nullptr, *m_anName = nullptr;
    QLabel *m_anDegas = nullptr, *m_anGas = nullptr, *m_anFs = nullptr, *m_anP0 = nullptr, *m_anPoints = nullptr;
    QLabel *m_anRunSample = nullptr, *m_anRunInfo = nullptr, *m_anDoneSample = nullptr, *m_anDoneInfo = nullptr;
    QPushButton *m_anStart = nullptr, *m_dgStart = nullptr;
    QWidget* m_dgEarlier = nullptr;   // the Earlier sample row (hidden when there is none)
    QLabel *m_anStepHead = nullptr, *m_anLeak = nullptr;   // "Step 34 of 91: …"; the method's leak test
    QListWidget* m_anStepList = nullptr;                   // the run's steps: done, current, next
    QVector<int> m_isoPointIdx[2];   // isotherm plot: series 0 (adsorption) / 1 (desorption) marker → index in m_res.points
    QPushButton *m_anSkip = nullptr, *m_anPause = nullptr, *m_anFinish = nullptr, *m_anWhose = nullptr;
    QString m_anRunKey;   // sample + step the step list was last scrolled to
    sorb::AnalysisMethod m_anEdited;   // the method chosen or edited for the next start
    bool m_anHaveEdited = false;
    QString m_anFormKey;

    // results
    QLineEdit* m_search = nullptr;
    QCheckBox* m_everyone = nullptr;
    QListWidget* m_results = nullptr;
    QButtonGroup* m_resTabs = nullptr;
    QStackedWidget* m_resStack = nullptr;
    XYPlot* m_resPlot = nullptr;
    QPlainTextEdit* m_resLog = nullptr;
    QLabel *m_resTitle = nullptr, *m_resFit = nullptr, *m_resHead = nullptr, *m_resFoot = nullptr;
    QTableWidget* m_resTable = nullptr;
    QDoubleSpinBox *m_betLo = nullptr, *m_betHi = nullptr, *m_tLo = nullptr, *m_tHi = nullptr, *m_bjhLo = nullptr,
                   *m_bjhHi = nullptr;
    QComboBox *m_tCurve = nullptr, *m_bjhBranch = nullptr, *m_asCurve = nullptr, *m_dubKind = nullptr, *m_mpCurve = nullptr;
    QDoubleSpinBox *m_tpvAt = nullptr, *m_asLo = nullptr, *m_asHi = nullptr, *m_dubLo = nullptr, *m_dubHi = nullptr,
                   *m_daExp = nullptr, *m_dubBeta = nullptr, *m_mpHi = nullptr;
    QCheckBox* m_daOpt = nullptr;
    QComboBox *m_nldftKernel = nullptr, *m_nldftBranch = nullptr;
    QHash<QString, sorb::nldft::Result> m_nldftCache;   // per sample, kernel, branch and points
    const sorb::nldft::Result& nldftResult();
    const sorb::nldft::Result& nldftFor(const sorb::Sample& s, const sorb::Report& r);
    QStringList m_compare;                 // the samples selected together (2–8): overlays and the heat of adsorption
    QVector<sorb::Sample> compareSamples() const;
    void drawCompare(int tab);
    QComboBox* m_fRef = nullptr;            // the f-ratio reference
    sorb::Sample m_ref;                     // its data
    bool loadRef();
    QStackedWidget* m_resSettings = nullptr;   // the settings of the plot shown
    QLabel* m_resSetTitle = nullptr;
    sorb::Sample m_res;
    sorb::Report m_report;
    bool m_resLoading = false;
};
