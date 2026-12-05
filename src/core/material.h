#pragma once
// The kind of material a sample is. Optional: it proposes a degas and an analysis method for a new sample, steers the
// automatic NLDFT kernel, and adds what matters for the material to the assessment. The list follows what the lab
// measures (a survey of 6167 archived analyses, 2026-12): resins and polymers, carbons, oxides and silicas, clays,
// iron oxides and other minerals, cellulose and lignin, zeolites, MOFs.
#include <QString>
#include <QVector>

namespace sorb {

struct Sample;
struct Report;

struct MaterialKind {
    QString id;            // "" = not specified
    QString title;         // as in the menus
    QString degasMethod;   // name of a standard degas method to propose, or empty
    QString analysisMethod;   // name of a standard analysis method to propose, or empty
    QString kernelFamily;  // "carbon", "silica" or empty (the isotherm decides)
    double maxDegasC = 0;  // above this the material may change (0: no limit known)
    double minDegasC = 0;  // below this the surface is usually not clean (0: no minimum)
};

const QVector<MaterialKind>& materials();
const MaterialKind& material(const QString& id);   // the "not specified" entry for an unknown id

}  // namespace sorb
