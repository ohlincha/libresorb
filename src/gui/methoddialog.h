#pragma once
// The analysis method on one sheet: evacuation and free space | P0, equilibration and dosing | adsorptive | the
// pressure table with each point's roles (BET, t-plot, BJH, total pore volume). Checked as you type.
#include "core/sample.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;

class MethodDialog : public QDialog {
    Q_OBJECT
public:
    // userDir: where "Save to my methods" writes; labDir: the lab's methods (admin only, empty to hide)
    MethodDialog(const sorb::AnalysisMethod& m, const QString& userDir, const QString& labDir, QWidget* parent = nullptr,
                 bool viewOnly = false);   // viewOnly: a sample's method, to read or save (Close instead of Use)
    sorb::AnalysisMethod method() const;

private:
    void load(const sorb::AnalysisMethod& m);
    void fillTable(const QVector<sorb::TablePoint>& t);
    QVector<sorb::TablePoint> table() const;
    void check();
    bool saveTo(const QString& dir);

    QLineEdit *m_name = nullptr;
    QDoubleSpinBox *m_rate, *m_unres, *m_evacH, *m_warm, *m_cold, *m_fsEvacH, *m_p0, *m_bath, *m_tolAbs, *m_tolRel,
        *m_firstDose, *m_maxIncr, *m_csa, *m_nonid, *m_density;
    QSpinBox *m_leakS, *m_outgasS, *m_p0Interval, *m_equil, *m_minDelay;
    QCheckBox *m_fast, *m_leak, *m_lowerDewar, *m_outgas, *m_useFirst, *m_useMax;
    QComboBox *m_fsMode, *m_p0Mode, *m_gas;
    QTableWidget* m_table = nullptr;
    QLabel* m_check = nullptr;
    QLabel* m_coldLabel = nullptr;   // "Free space/dead space in liquid nitrogen" (or the bath it is)
    QString m_userDir, m_labDir;
    sorb::AnalysisMethod m_base;
};
