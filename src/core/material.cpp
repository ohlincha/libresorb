#include "core/material.h"

namespace sorb {

const QVector<MaterialKind>& materials() {
    static const QVector<MaterialKind> list = {
        {"", "Not specified", {}, {}, {}, 0, 0},
        {"carbon", "Carbon, char", "200 °C, 2 h", "N2 micropores and isotherm (from P/P0 0.003)", "carbon", 0, 0},
        {"silica", "Silica", "200 °C, 2 h", {}, "silica", 0, 0},
        {"oxide", "Oxide, catalyst", "200 °C, 2 h", {}, "silica", 0, 0},
        {"zeolite", "Zeolite", "200 °C, 2 h", "N2 micropores and isotherm (from P/P0 0.003)", "silica", 0, 250},
        {"mof", "MOF", "120 °C, 2 h", "N2 micropores and isotherm (from P/P0 0.003)", {}, 0, 0},
        {"clay", "Clay", "110 °C, 3 h", {}, "silica", 150, 0},
        {"iron-oxide", "Iron/Mn oxide", "30 °C, 24 h (iron oxides)", {}, "silica", 60, 0},
        {"mineral", "Other mineral", "110 °C, 3 h", {}, {}, 0, 0},
        {"cellulose", "Cellulose, wood", "110 °C, 3 h", {}, {}, 120, 0},
        {"polymer", "Polymer, resin", "60 °C, 2.5 h (polymers, resins)", {}, {}, 80, 0},
        {"other", "Other", {}, {}, {}, 0, 0},
    };
    return list;
}

const MaterialKind& material(const QString& id) {
    for (const MaterialKind& m : materials())
        if (m.id == id) return m;
    return materials().first();
}

}  // namespace sorb
