#pragma once
// A sample and its methods. Degas and analysis are kept apart: a sample has a degas record (method, station, times,
// temperature trace) and an analysis (method, port, points, P0 readings, free space, log), each with its own method.
// The analysis method stays editable until the analysis starts. Saved as JSON in <data>/<user>/samples/<id>.json.
#include <QDateTime>
#include <QJsonObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <cmath>

namespace sorb {

struct DegasStage {
    double temp = 120;   // soak temperature, °C
    double rate = 10;    // ramp rate, °C/min
    double soak = 120;   // soak time, min
};

constexpr double kStationFreeTemp = 61;        // °C: the SmartPrep calls a station free (recorded 2026-12-11)
double stationCoolingMinutes(double temp);     // from this temperature until the station is free

struct DegasMethod {
    QString name = "Degas 120 °C";
    QVector<DegasStage> stages{DegasStage{}};
    double totalMinutes(double startTemp = 25) const;
    // 1-5 stages of 20-400 °C, ramp above 0 up to 50 °C/min, soak 0-9999 min (the SmartPrep's range); the
    // drivers refuse anything else before a degas command is formed
    bool check(QString* error = nullptr) const;
    QString summary() const;   // "120 °C, 120 min" or "2 stages: 60 °C 150 min, 120 °C 45 min"
    QJsonObject toJson() const;
    static DegasMethod fromJson(const QJsonObject& o);
    double coolingMinutes() const;   // after the last stage, until the station is free
    // common degas programmes
    static QVector<DegasMethod> standards();
};

struct Adsorptive {
    QString name = "Nitrogen", formula = "N2";
    double csa = 0.162;             // nm²
    double nonideality = 6.2e-5;    // 1/mmHg
    double density = 0.0015468;     // cm³ liquid per cm³ STP
    double bathK = 77.3;            // analysis bath temperature, K
    double adsorbateFactor = 9.53;  // Kelvin equation factor, Å
    QJsonObject toJson() const;
    static Adsorptive fromJson(const QJsonObject& o);
};

struct TablePoint {
    double x = 0.1;
    bool desorption = false;
    QStringList roles;   // "BET", "t", "BJH", "TPV"
    quint16 calcMask = 0;   // the instrument's calculation flags for this point, as in an imported file (0: from roles)
};

struct AnalysisMethod {
    QString name = "N2 BET (6 points)", note;
    Adsorptive gas;
    // evacuation
    double evacRate = 5.0, unrestrictedFrom = 5.0, evacTimeH = 0.1;
    bool fastEvac = false, leakTest = false;
    int leakTestS = 120;
    // free space
    QString freeSpace = "measured";   // measured | entered
    double warmFs = 16.0, coldFs = 45.0, fsEvacTimeH = 0.1;
    bool lowerDewar = false, outgasTest = false;
    int outgasTestS = 180;
    // P0
    QString p0Mode = "intervals";   // intervals | entered
    int p0IntervalMin = 120;
    double p0 = 760.0;
    // equilibration and dosing
    int equilS = 5, minDelayS = 600;
    double tolAbs = 5.0, tolRel = 5.0;
    bool firstDose = false, maxIncrement = false;
    double firstDoseAmount = 0.01, maxIncrementAmount = 25.0;
    QVector<TablePoint> table;

    int adsorptionPoints() const;
    int desorptionPoints() const;
    QString pointsSummary() const;   // "P/P₀ 0.05 → 0.30, 6 points" or "P/P₀ 0.05 → 0.995 (adsorption) → 0.05 (desorption), 77 points"
    QStringList stepNames() const;   // the run in steps: evacuation, leak test, free space, cooling, P₀, each point, finishing
    QString check() const;           // "" when the table is usable, else what is wrong
    QJsonObject toJson() const;
    static AnalysisMethod fromJson(const QJsonObject& o);
    static AnalysisMethod betSixPoint();    // BET only: 11 points 0.05–0.30
    static AnalysisMethod fullIsotherm();   // the lab's standard table: 41 adsorption points 0.05–0.995, 36 desorption
    static AnalysisMethod micropores();     // the standard table with low-pressure points from 0.0032
    static QVector<AnalysisMethod> standards();
    static void addSurfaceAreaPoints(QVector<TablePoint>* t);
    static void addPoreSizePoints(QVector<TablePoint>* t);
};

// Data reduction settings, saved with the sample (the raw data never change)
struct ReportSettings {
    double betLo = 0.05, betHi = 0.30;
    QString tCurve = "harkins-jura";
    double tMin = 3.5, tMax = 5.0;     // Å
    QString bjhBranch = "desorption";
    QString bjhCurve = "halsey";
    double bjhMinNm = 1.7, bjhMaxNm = 300.0;
    double tpvAt = 0.995;
    QString dubKind = "radushkevich";   // or "astakhov"
    double dubLo = 0.0, dubHi = 0.1;    // P/P0 of the adsorption points fitted
    bool daOptimise = true;             // Astakhov exponent optimised, else daExponent
    double daExponent = 2.0, dubBeta = 0.33;
    QString mpCurve = "harkins-jura";
    double mpHi = 0.5;                  // adsorption points up to this P/P0
    QString asCurve = "harkins-jura";   // the alpha-s reference
    double asLo = 0.6, asHi = 1.0;      // alpha-s range fitted
    QString nldftKernel = "auto";            // see nldft::kernelIds(); "auto": from the isotherm (nldftKernelFor)
    QString nldftBranch = "adsorption";       // the isotherm branch inverted
    QString fRatioRef;                  // id of the non-porous reference sample for the f-ratio
    QVector<int> excluded;              // indices into Sample::points left out of every calculation (kept in the data)
    bool isExcluded(int i) const { return excluded.contains(i); }
    QJsonObject toJson() const;
    static ReportSettings fromJson(const QJsonObject& o);
};

struct Point {
    double x = 0;      // P/P0
    double p = 0;      // mmHg
    double p0 = 760;   // mmHg
    double n = 0;      // cm³/g STP
    double t = 0;      // minutes from the start
    bool desorption = false;
    double dosed = NAN; // total gas dosed into the tube, cm³ STP, as the instrument reports it (real runs)
};

struct LogEntry {
    QDateTime t;
    QString text;
};

enum class Status { New, Degassing, Degassed, Analysing, Complete, Stopped, Imported };
QString statusText(Status s);
Status statusFromText(const QString& s);

struct Sample {
    QString id, name, owner, ownerSlug, comment, source;   // source: imported file name
    QString material;         // material().id: "" not specified, "carbon", "silica", ...
    QDateTime created;
    Status status = Status::New;
    double tubeMass = NAN, massBefore = NAN, massDegassed = NAN;   // g
    // degas
    DegasMethod degas;
    int station = 0;          // 1–6, 0 = none
    int plannedPort = 0;      // 1–3, 0 = any
    QDateTime degasStart, degasEnd;
    QVector<QPointF> degasTrace;   // (minutes, °C)
    bool degasSkipped = false;
    QDateTime degasSkipAt;       // the last skip: when, the stage after it (0-based), the temperature then
    int degasSkipTo = 0;
    double degasSkipTemp = NAN;
    bool degasOldFlag = false;   // the SmartPrep showed the flag of an earlier cancel when this degas started
    QString degasInstrument;  // "SmartPrep" or "simulator"
    // analysis
    AnalysisMethod method;
    int port = 0;             // 1–3, 0 = none
    QDateTime start, end;
    QVector<Point> points;
    QVector<QPointF> p0Readings;   // (minutes, mmHg)
    double warmFs = NAN, coldFs = NAN;
    QString uncertain;        // why the points may be another sample's (a run taken up again); empty: they are this one's
    QString instrument;       // "TriStar 3000", "simulator", serial number of the source
    QVector<LogEntry> log;
    ReportSettings report;
    QJsonObject stated;       // the results printed in an imported report (tristarreport.h), kept beside ours
    QString path;             // the file (not saved)

    double mass() const { return std::isnan(massDegassed) ? massBefore : massDegassed; }
    bool hasData() const { return !points.isEmpty(); }
    void note(const QString& text, const QDateTime& t = QDateTime::currentDateTime()) { log.append({t, text}); }
    QJsonObject toJson() const;
    static Sample fromJson(const QJsonObject& o);
    bool save(QString* error = nullptr);   // to path
    static bool load(const QString& path, Sample* s, QString* error = nullptr);
};

// "2612-014": year/month and a running number in the data folder
QString newSampleId(const QString& dataRoot);
QString samplesDir(const QString& dataRoot, const QString& slug);
QVector<Sample> listSamples(const QString& dataRoot, const QString& slug);   // newest first; slug empty: everyone

// Methods: a user's in <data>/<user>/methods/{degas,analysis}/, the lab's in <data>/methods/{degas,analysis}/
template <typename M> struct Named { M m; QString path; bool lab = false; };
QString methodFileName(const QString& name);
bool saveJson(const QString& path, const QJsonObject& o, QString* error);
QJsonObject readJson(const QString& path, QString* error = nullptr);
QVector<Named<DegasMethod>> listDegasMethods(const QString& dataRoot, const QString& slug);
QVector<Named<AnalysisMethod>> listAnalysisMethods(const QString& dataRoot, const QString& slug);
// Same settings, whatever the name
bool sameMethod(const QJsonObject& a, const QJsonObject& b);

// Free space (the TriStar's term; dead space): the gas (cm³ STP) needed to fill the empty room in the tube around the sample.
// Where the cold end is: "in liquid nitrogen", "in liquid argon" or "in the bath", from the bath temperature (K).
QString bathPlace(double bathK);
// "Free space/dead space (helium): 7.68 cm³ STP at room temperature, 22.10 cm³ STP in liquid nitrogen"; "(helium)" only when
// measured. warm and cold are already formatted, with the decimals the caller shows.
QString freeSpaceLine(const QString& warm, const QString& cold, bool helium, double bathK);

}  // namespace sorb
