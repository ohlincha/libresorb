#pragma once
// Reads TriStar 3000 sample files (.SMP, the "^vMIC##&&FS" subset format) into a Sample: sample information, the
// degas conditions, the analysis conditions and adsorptive, the measured points (quantity adsorbed computed from the
// dosed quantity and the free space), P0 readings and the sample log. Our own reader: docs/smp-format.md.
#include "core/sample.h"

namespace sorb {
namespace smp {

bool read(const QString& path, Sample* sample, QString* error);
bool parse(const QByteArray& data, Sample* sample, QString* error);   // the file name is not set
// The quantity adsorbed (cm³/g STP) from the pressure P (mmHg) and the gas dosed into the tube (cm³ STP): the free space
// (warm and cold: the gas that fills the tube at 760 mmHg, cm³ STP) at P with the non-ideality correction, as the manufacturer's reports (checked against them)
double quantityAdsorbed(double p, double dosed, double warm, double cold, double bathK, double nonideality, double mass);

}  // namespace smp
}  // namespace sorb