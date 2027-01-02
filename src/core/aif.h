#pragma once
// AIF, the adsorption information file: a CIF-like STAR file, one data_ block per isotherm, the conditions as
// "_tag value" items, and the points in loop_ tables (_adsorp_pressure, _adsorp_p0, _adsorp_amount; _desorp_… for
// desorption), their units in _units_pressure, _units_sorbed_amount (_units_loading in earlier files), _units_mass and
// _units_temperature. Described in J. D. Evans, V. Bon, I. Senkovska, S. Kaskel, "A Universal Standard Archive File for
// Adsorption Data", Langmuir 37 (2021) 4222-4226, doi:10.1021/acs.langmuir.1c00122, and the dictionary of the AIF
// development team (github.com/AIF-development-team/adsorptioninformationformat, aif_dictionary.yaml).
// The first data block is read; P/P₀ is pressure ÷ _adsorp_p0 (or the pressure itself where _units_pressure is
// "relative"). The sample comes back as an imported sample.
#include "core/fileread.h"
#include "core/sample.h"

namespace sorb {
namespace aif {

bool parse(const QByteArray& data, Sample* s, QString* error, const ReadChoices& choices = {}, OpenQuestion* q = nullptr);

}  // namespace aif

// the text readers' unit helpers (tristarreport.cpp), shared with the AIF reader
namespace textunits {
QString decode(const QByteArray& d);          // UTF-16, UTF-8 or Latin-1
double quantity(const QString& unit);         // cm³/g STP per unit; 0 a mass per mass; NaN not known
double pressure(const QString& unit);         // mmHg per unit; 0 none named; NaN not known
}  // namespace textunits

}  // namespace sorb
