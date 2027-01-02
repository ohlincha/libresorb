#pragma once
// Reads the reports of the TriStar 3000's own software ("Full Report Set") saved as Excel files: the old .XLS (Excel 2,
// BIFF2: one stream of records, no container) and the same sheet as .xlsx. The isotherm, the sample and the conditions
// become a Sample; the results the report states are kept beside ours in Sample::stated.
// The reports stand side by side on one sheet, separated by columns of "|": docs in protocols/tristar-3000.md.
// The software leaves the headings of the isotherm table empty: the columns have a fixed order, which is checked with the
// numbers (P / (P/P0) must be the saturation pressure), and the units are those of the other tables of the same file.
// English reports in cm³/g STP and mmHg or kPa; anything else is refused.
#include "core/fileread.h"
#include "core/sample.h"

namespace sorb {
namespace tristarreport {

bool isExcel(const QByteArray& start);   // from the first bytes, whatever the file is called
bool read(const QString& path, Sample* sample, QString* error);
bool parse(const QByteArray& data, Sample* sample, QString* error);   // the file name is not set

}  // namespace tristarreport

// Any file with an isotherm: .SMP, an Excel report, LibreSorb's .json, an AIF (aif.h), or text with P/P0, quantity[, a|d]; by content.
// A file without measured points is an error that says what was expected.
bool readIsotherm(const QString& path, Sample* sample, QString* error);
// The same, with the answers to what a text or AIF file leaves open (fileread.h); q: what it left open, and what was taken.
// Text and AIF files come back as imported samples (status Imported, source the file name).
bool readIsotherm(const QString& path, Sample* sample, QString* error, const ReadChoices& choices, OpenQuestion* q);
// The instrument's own files, .SMP or an Excel report (needPoints false: also a sample file not measured yet)
bool readInstrumentFile(const QString& path, Sample* sample, QString* error, bool needPoints = true);

}  // namespace sorb
