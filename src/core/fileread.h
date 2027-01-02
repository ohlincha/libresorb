#pragma once
// What a text or AIF file can leave open, and the answers to it. The readers decide what is open and which answer is
// likely; the window asks one question for all files opened together, the command line and --remote take an option
// (--amount-unit, --pressure-unit) and say in the result which unit was taken. Never a question without a window.
#include <QString>
#include "core/sample.h"
#include <QStringList>
#include <QVector>

namespace sorb {

// the unit of a quantity adsorbed that the file does not name
enum class AmountUnit { Unset, Cm3Stp, MmolPerG, MolPerKg, MgPerG };
// what the first column is when the file does not say: P/P₀ or a pressure
enum class PressureKind { Unset, Relative, MmHg, KPa, Bar };

struct ReadChoices {
    AmountUnit amount = AmountUnit::Unset;        // Unset: cm³/g STP, as before, with a note
    PressureKind pressure = PressureKind::Unset;  // Unset: P/P₀, as before, with a note
};

// What one file (or several, merged) leaves open
struct OpenQuestion {
    bool amount = false;                         // the quantity adsorbed has no unit
    AmountUnit likelyAmount = AmountUnit::Cm3Stp;
    bool massOffered = false;                    // mg/g can be converted: the file names the gas
    QString amountHeading;                       // the column's name in the file ("" if none)
    bool pressure = false;                       // the first column may be P/P₀ or a pressure
    PressureKind likelyPressure = PressureKind::Relative;
    QStringList files;                           // the files that leave it open (file names)
    QStringList taken;                           // what was taken where the file says nothing ("… taken as cm³/g STP")
    bool any() const { return amount || pressure; }
};

enum class FileKind { Instrument, SampleJson, Text, Aif };
FileKind fileKind(const QString& path);          // by content and name; Text for anything not known otherwise
bool isImportedKind(FileKind k);                 // text and AIF open as imported samples

// one question for several files: the unit most of them suggest is preselected (ties: the first file's)
OpenQuestion mergeQuestions(const QVector<OpenQuestion>& qs);
QString questionText(const OpenQuestion& q, bool pressure);   // the window's question, in a sentence
QVector<AmountUnit> amountChoices(bool massOffered);
QVector<PressureKind> pressureChoices();
QString amountUnitName(AmountUnit u);            // "cm³/g STP", "mmol/g", "mol/kg", "mg/g"
QString pressureKindName(PressureKind p);        // "P/P₀ (relative pressure)", "mmHg", "kPa", "bar"
// the option's value: cm3/g, cm3stp, ccstp, mmol/g, mol/kg, mg/g; p/p0 (relative), mmhg (torr), kpa, bar
bool amountUnitFromText(const QString& t, AmountUnit* u);
bool pressureKindFromText(const QString& t, PressureKind* p);
double amountFactor(AmountUnit u, double molarMass = 0);   // cm³ STP per unit; mg/g needs the gas's molar mass (g/mol)
double pressureFactor(PressureKind p);           // mmHg per unit; 0 for P/P₀

// the likely unit of a quantity adsorbed without one: from the column's name, then from the largest value
AmountUnit likelyAmountUnit(const QString& heading, double largest);

// What identifies a file opened before: its name, the sample's name and every measured point (a hash of them), so that a
// changed file is never taken for the one opened before
QString openedKey(const Sample& s);
// the same without the points: the file and sample names (a changed file has the same name key and another openedKey)
QString openedNameKey(const Sample& s);

}  // namespace sorb
