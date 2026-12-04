#pragma once
// Reads TriStar 3000 sample files (.SMP, the "^vMIC##&&FS" subset format) into a Sample: sample information, the
// degas conditions, the analysis conditions and adsorptive, the measured points (quantity adsorbed computed from the
// dosed quantity and the free space), P0 readings and the sample log. Our own reader: docs/smp-format.md.
#include "core/sample.h"

namespace sorb::smp {

bool read(const QString& path, Sample* sample, QString* error);
bool parse(const QByteArray& data, Sample* sample, QString* error);   // the file name is not set

}  // namespace sorb::smp
