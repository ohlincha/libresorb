#include "gui/methoddialog.h"
#include "qtcompat.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace sorb;

namespace {
QDoubleSpinBox* dspin(double lo, double hi, int dec, const QString& suffix) {
    auto* s = new QDoubleSpinBox;
    s->setRange(lo, hi);
    s->setDecimals(dec);
    s->setSuffix(suffix.isEmpty() ? QString() : " " + suffix);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setMinimumWidth(84);
    s->setMaximumWidth(112);
    return s;
}
QSpinBox* ispin(int lo, int hi, const QString& suffix) {
    auto* s = new QSpinBox;
    s->setRange(lo, hi);
    s->setSuffix(" " + suffix);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setMinimumWidth(84);
    s->setMaximumWidth(112);
    return s;
}
QLabel* section(const QString& t) {
    auto* l = new QLabel(t);
    l->setProperty("role", "section");
    return l;
}
QWidget* column(const QVector<QPair<QString, QFormLayout*>>& groups) {
    auto* w = new QFrame;
    w->setProperty("card", true);
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(6);
    for (const auto& g : groups) {
        v->addWidget(section(g.first.toUpper()));
        g.second->setHorizontalSpacing(10);
        g.second->setVerticalSpacing(5);
        g.second->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        v->addLayout(g.second);
        v->addSpacing(8);
    }
    v->addStretch();
    return w;
}
struct Gas { const char* name; const char* formula; double csa, nonid, density, bathK, factor; };
const Gas kGases[] = {{"Nitrogen", "N2", 0.162, 6.2e-5, 0.0015468, 77.3, 9.53},
                      {"Argon", "Ar", 0.142, 6.0e-5, 0.0012780, 87.3, 8.14},
                      {"Krypton", "Kr", 0.210, 0.0, 0.0015, 77.3, 0.0},
                      {"Carbon dioxide", "CO2", 0.170, 0.0, 0.0018, 273.15, 0.0}};
}  // namespace

MethodDialog::MethodDialog(const AnalysisMethod& m, const QString& userDir, const QString& labDir, QWidget* parent, bool viewOnly)
    : QDialog(parent), m_userDir(userDir), m_labDir(labDir), m_base(m) {
    setWindowTitle("Analysis method");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 14, 16, 14);
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel("Name"));
    m_name = new QLineEdit;
    m_name->setProperty("field", QStringLiteral("name"));
    top->addWidget(m_name, 1);
    v->addLayout(top);

    // evacuation, free space
    auto* ev = new QFormLayout;
    ev->addRow("Rate", m_rate = dspin(0.1, 50, 1, "mmHg/s"));
    ev->addRow("Unrestricted from", m_unres = dspin(0.1, 760, 1, "mmHg"));
    ev->addRow("Time", m_evacH = dspin(0, 100, 2, "h"));
    ev->addRow("", m_fast = new QCheckBox("Fast evacuation"));
    auto* leakRow = new QHBoxLayout;
    leakRow->addWidget(m_leak = new QCheckBox("Leak test"));
    leakRow->addWidget(m_leakS = ispin(10, 3600, "s"));
    ev->addRow(leakRow);
    auto* fs = new QFormLayout;
    m_fsMode = new QComboBox;
    m_fsMode->addItem("Measured, He", "measured");
    m_fsMode->setToolTip("Measured with helium before the analysis, or entered");
    m_fsMode->addItem("Entered", "entered");
    m_fsMode->addItem("Calculated (from the sample density)", "calculated");
    fs->addRow("Free space", m_fsMode);
    fs->addRow("Free space/dead space at room temperature", m_warm = dspin(0, 200, 4, "cm³ STP"));
    m_warm->setToolTip("Gas needed to fill the empty room in the tube around the sample. The TriStar calls this warm free space.");
    fs->addRow(m_coldLabel = new QLabel, m_cold = dspin(0, 400, 4, "cm³ STP"));
    for (auto* b : {m_warm, m_cold}) b->setMinimumWidth(142), b->setMaximumWidth(142);   // the unit is longer than elsewhere
    m_cold->setToolTip("Gas needed to fill the empty room in the tube around the sample. The TriStar calls this cold free space.");
    fs->addRow("Evacuate after", m_fsEvacH = dspin(0, 100, 2, "h"));
    fs->addRow("", m_lowerDewar = new QCheckBox("Lower the dewar"));
    auto* outRow = new QHBoxLayout;
    outRow->addWidget(m_outgas = new QCheckBox("Outgas test"));
    outRow->addWidget(m_outgasS = ispin(10, 3600, "s"));
    fs->addRow(outRow);

    // P0, equilibration, dosing
    auto* p0 = new QFormLayout;
    m_p0Mode = new QComboBox;
    m_p0Mode->addItem("Measured", "intervals");
    m_p0Mode->setToolTip("Measured at the interval below, or entered");
    m_p0Mode->addItem("Entered", "entered");
    p0->addRow("P₀", m_p0Mode);
    p0->addRow("Interval", m_p0Interval = ispin(1, 10000, "min"));
    p0->addRow("Entered P₀", m_p0 = dspin(1, 2000, 2, "mmHg"));
    auto* eq = new QFormLayout;
    eq->addRow("Interval", m_equil = ispin(1, 600, "s"));
    eq->addRow("Min. delay ≥ 0.995", m_minDelay = ispin(0, 36000, "s"));
    auto* dz = new QFormLayout;
    dz->addRow("Tolerance, absolute", m_tolAbs = dspin(0, 100, 3, "mmHg"));
    dz->addRow("Tolerance, relative", m_tolRel = dspin(0, 100, 1, "%"));
    auto* fd = new QHBoxLayout;
    fd->addWidget(m_useFirst = new QCheckBox("First dose"));
    fd->addWidget(m_firstDose = dspin(0, 1000, 3, "cm³/g"));
    dz->addRow(fd);
    auto* mi = new QHBoxLayout;
    mi->addWidget(m_useMax = new QCheckBox("Max. increment"));
    mi->addWidget(m_maxIncr = dspin(0, 10000, 2, "cm³/g"));
    dz->addRow(mi);

    // adsorptive
    auto* ad = new QFormLayout;
    m_gas = new QComboBox;
    for (const Gas& g : kGases) m_gas->addItem(QStringLiteral("%1 (%2)").arg(g.name, g.formula));
    ad->addRow("Gas", m_gas);
    ad->addRow("Cross-section", m_csa = dspin(0.01, 2, 4, "nm²"));
    ad->addRow("Non-ideality (/mmHg)", m_nonid = dspin(0, 1, 8, ""));
    ad->addRow("Density conversion", m_density = dspin(0.0001, 1, 7, ""));
    ad->addRow("Bath temperature", m_bath = dspin(1, 400, 3, "K"));
    auto coldLabel = [this] { m_coldLabel->setText("Free space/dead space " + bathPlace(m_bath->value())); };
    connect(m_bath, LS_DOUBLE_SIGNAL(QDoubleSpinBox, valueChanged), this, coldLabel);
    coldLabel();
    connect(m_gas, LS_INT_SIGNAL(QComboBox, activated), this, [this](int i) {
        const Gas& g = kGases[i];
        m_csa->setValue(g.csa);
        m_nonid->setValue(g.nonid);
        m_density->setValue(g.density);
        m_bath->setValue(g.bathK);
    });

    // pressure table
    auto* tw = new QFrame;
    tw->setProperty("card", true);
    auto* tv = new QVBoxLayout(tw);
    tv->setContentsMargins(10, 10, 10, 10);
    tv->addWidget(section("PRESSURE POINTS"));
    auto* tb = new QHBoxLayout;
    auto* addSa = new QPushButton("+ Surface area");
    auto* addPs = new QPushButton("+ Pore size");
    auto* addPt = new QPushButton("+ Point");
    auto* del = new QPushButton("Delete");
    auto* clr = new QPushButton("Clear");
    for (QPushButton* b : {addSa, addPs, addPt, del, clr}) {
        b->setProperty("chip", true);
        b->setProperty("small", true);
    }
    for (QPushButton* b : {addSa, addPs, addPt}) tb->addWidget(b);
    tb->addStretch();
    tv->addLayout(tb);
    m_table = new QTableWidget(0, 6);
    m_table->setHorizontalHeaderLabels({"P/P₀", "Branch", "BET", "t", "BJH", "TPV"});
    m_table->verticalHeader()->setDefaultSectionSize(28);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    for (int c = 0; c < 6; ++c) m_table->setColumnWidth(c, c == 0 ? 72 : c == 1 ? 54 : 36);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_table->setMinimumWidth(300);
    tv->addWidget(m_table, 1);
    m_check = new QLabel;
    m_check->setProperty("role", "warn");
    m_check->setWordWrap(true);
    auto* below = new QHBoxLayout;
    below->addWidget(m_check, 1);
    below->addWidget(del);
    below->addWidget(clr);
    tv->addLayout(below);
    connect(addSa, &QPushButton::clicked, this, [this] {
        QVector<TablePoint> t = table();
        AnalysisMethod::addSurfaceAreaPoints(&t);
        std::stable_sort(t.begin(), t.end(), [](const TablePoint& a, const TablePoint& b) {
            if (a.desorption != b.desorption) return !a.desorption;
            return a.desorption ? a.x > b.x : a.x < b.x;
        });
        QVector<TablePoint> u;   // drop repeated pressures
        for (const TablePoint& p : t)
            if (u.isEmpty() || std::abs(u.last().x - p.x) > 1e-9 || u.last().desorption != p.desorption) u << p;
        fillTable(u);
    });
    connect(addPs, &QPushButton::clicked, this, [this] {
        QVector<TablePoint> t;
        for (const TablePoint& p : table())
            if (!p.desorption && p.x <= 0.30 + 1e-9) t << p;
        AnalysisMethod::addPoreSizePoints(&t);
        fillTable(t);
    });
    connect(addPt, &QPushButton::clicked, this, [this] {
        QVector<TablePoint> t = table();
        t.append({t.isEmpty() ? 0.1 : std::min(0.995, t.last().x + 0.05), !t.isEmpty() && t.last().desorption, {}});
        fillTable(t);
        m_table->setCurrentCell(m_table->rowCount() - 1, 0);
    });
    connect(del, &QPushButton::clicked, this, [this] {
        const int r = m_table->currentRow();
        if (r >= 0) m_table->removeRow(r);
        check();
    });
    connect(clr, &QPushButton::clicked, this, [this] { fillTable({}); });
    connect(m_table, &QTableWidget::itemChanged, this, &MethodDialog::check);

    for (QComboBox* c : {m_fsMode, m_p0Mode, m_gas}) {   // the lists never widen the sheet
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        c->setMinimumContentsLength(10);
        c->setMaximumWidth(140);
    }
    auto* cols = new QHBoxLayout;
    cols->setSpacing(8);
    cols->addWidget(column({{"Evacuation", ev}, {"Free space", fs}}));
    cols->addWidget(column({{"P₀ and bath", p0}, {"Equilibration", eq}}));
    cols->addWidget(column({{"Dosing", dz}, {"Adsorptive", ad}}));
    cols->addWidget(tw, 1);
    v->addLayout(cols, 1);

    auto* bb = new QDialogButtonBox;
    auto* mine = bb->addButton("Save to my methods…", QDialogButtonBox::ActionRole);
    connect(mine, &QPushButton::clicked, this, [this] { saveTo(m_userDir); });
    if (!m_labDir.isEmpty()) {
        auto* lab = bb->addButton("Save as lab method…", QDialogButtonBox::ActionRole);
        connect(lab, &QPushButton::clicked, this, [this] { saveTo(m_labDir); });
    }
    if (viewOnly) {
        bb->addButton(QDialogButtonBox::Close);
    } else {
        auto* ok = bb->addButton("Use this method", QDialogButtonBox::AcceptRole);
        ok->setProperty("primary", true);
        bb->addButton(QDialogButtonBox::Cancel);
    }
    connect(bb, &QDialogButtonBox::accepted, this, [this] {
        check();
        if (method().check().isEmpty()) accept();
    });
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(bb);
    load(m);
    setObjectName("methodSheet");
    resize(1180, 620);
}

void MethodDialog::load(const AnalysisMethod& m) {
    m_name->setText(m.name);
    m_rate->setValue(m.evacRate);
    m_unres->setValue(m.unrestrictedFrom);
    m_evacH->setValue(m.evacTimeH);
    m_fast->setChecked(m.fastEvac);
    m_leak->setChecked(m.leakTest);
    m_leakS->setValue(m.leakTestS);
    m_fsMode->setCurrentIndex(std::max(0, m_fsMode->findData(m.freeSpace)));
    m_warm->setValue(m.warmFs);
    m_cold->setValue(m.coldFs);
    m_fsEvacH->setValue(m.fsEvacTimeH);
    m_lowerDewar->setChecked(m.lowerDewar);
    m_outgas->setChecked(m.outgasTest);
    m_outgasS->setValue(m.outgasTestS);
    m_p0Mode->setCurrentIndex(m.p0Mode == "entered" ? 1 : 0);
    m_p0Interval->setValue(m.p0IntervalMin);
    m_p0->setValue(m.p0);
    m_equil->setValue(m.equilS);
    m_minDelay->setValue(m.minDelayS);
    m_tolAbs->setValue(m.tolAbs);
    m_tolRel->setValue(m.tolRel);
    m_useFirst->setChecked(m.firstDose);
    m_firstDose->setValue(m.firstDoseAmount);
    m_useMax->setChecked(m.maxIncrement);
    m_maxIncr->setValue(m.maxIncrementAmount);
    int gi = 0;
    for (int i = 0; i < int(std::size(kGases)); ++i)
        if (m.gas.formula == kGases[i].formula) gi = i;
    m_gas->setCurrentIndex(gi);
    m_csa->setValue(m.gas.csa);
    m_nonid->setValue(m.gas.nonideality);
    m_density->setValue(m.gas.density);
    m_bath->setValue(m.gas.bathK);
    fillTable(m.table);
}

void MethodDialog::fillTable(const QVector<TablePoint>& t) {
    QSignalBlocker b(m_table);
    m_table->setRowCount(0);
    for (const TablePoint& p : t) {
        const int r = m_table->rowCount();
        m_table->insertRow(r);
        auto* xi = new QTableWidgetItem(QString::number(p.x, 'g', 6));   // all digits (0.0032, 0.9852)
        xi->setData(Qt::UserRole, int(p.calcMask));                     // kept while the roles are unchanged
        xi->setData(Qt::UserRole + 1, p.roles);
        m_table->setItem(r, 0, xi);
        auto* br = new QComboBox;
        br->setObjectName("cellCombo");
        br->addItems({"Ads.", "Des."});
        br->setToolTip("Adsorption or desorption");
        br->setCurrentIndex(p.desorption ? 1 : 0);
        connect(br, LS_INT_SIGNAL(QComboBox, currentIndexChanged), this, &MethodDialog::check);
        m_table->setCellWidget(r, 1, br);
        const QStringList roles{"BET", "t", "BJH", "TPV"};
        for (int k = 0; k < 4; ++k) {
            auto* it = new QTableWidgetItem;
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
            it->setCheckState(p.roles.contains(roles[k]) ? Qt::Checked : Qt::Unchecked);
            m_table->setItem(r, 2 + k, it);
        }
    }
    b.unblock();
    check();
}

QVector<TablePoint> MethodDialog::table() const {
    QVector<TablePoint> t;
    const QStringList roles{"BET", "t", "BJH", "TPV"};
    for (int r = 0; r < m_table->rowCount(); ++r) {
        TablePoint p;
        p.x = m_table->item(r, 0) ? m_table->item(r, 0)->text().toDouble() : 0;
        if (auto* c = qobject_cast<QComboBox*>(m_table->cellWidget(r, 1))) p.desorption = c->currentIndex() == 1;
        for (int k = 0; k < 4; ++k)
            if (m_table->item(r, 2 + k) && m_table->item(r, 2 + k)->checkState() == Qt::Checked) p.roles << roles[k];
        if (QTableWidgetItem* xi = m_table->item(r, 0)) {
            QStringList was = xi->data(Qt::UserRole + 1).toStringList(), now = p.roles;
            was.sort();
            now.sort();
            if (was == now) p.calcMask = quint16(xi->data(Qt::UserRole).toInt());
        }
        t << p;
    }
    return t;
}

AnalysisMethod MethodDialog::method() const {
    AnalysisMethod m = m_base;
    m.name = m_name->text().trimmed().isEmpty() ? QStringLiteral("Analysis method") : m_name->text().trimmed();
    m.evacRate = m_rate->value();
    m.unrestrictedFrom = m_unres->value();
    m.evacTimeH = m_evacH->value();
    m.fastEvac = m_fast->isChecked();
    m.leakTest = m_leak->isChecked();
    m.leakTestS = m_leakS->value();
    m.freeSpace = m_fsMode->currentData().toString();
    m.warmFs = m_warm->value();
    m.coldFs = m_cold->value();
    m.fsEvacTimeH = m_fsEvacH->value();
    m.lowerDewar = m_lowerDewar->isChecked();
    m.outgasTest = m_outgas->isChecked();
    m.outgasTestS = m_outgasS->value();
    m.p0Mode = m_p0Mode->currentData().toString();
    m.p0IntervalMin = m_p0Interval->value();
    m.p0 = m_p0->value();
    m.equilS = m_equil->value();
    m.minDelayS = m_minDelay->value();
    m.tolAbs = m_tolAbs->value();
    m.tolRel = m_tolRel->value();
    m.firstDose = m_useFirst->isChecked();
    m.firstDoseAmount = m_firstDose->value();
    m.maxIncrement = m_useMax->isChecked();
    m.maxIncrementAmount = m_maxIncr->value();
    const Gas& g = kGases[std::max(0, m_gas->currentIndex())];
    m.gas.name = g.name;
    m.gas.formula = g.formula;
    if (g.factor > 0) m.gas.adsorbateFactor = g.factor;
    m.gas.csa = m_csa->value();
    m.gas.nonideality = m_nonid->value();
    m.gas.density = m_density->value();
    m.gas.bathK = m_bath->value();
    m.table = table();
    return m;
}

void MethodDialog::check() {
    const AnalysisMethod m = method();
    const QString e = m.check();
    m_check->setText(e.isEmpty() ? QStringLiteral("%1 points: %2 adsorption, %3 desorption")
                                       .arg(m.table.size())
                                       .arg(m.adsorptionPoints())
                                       .arg(m.desorptionPoints())
                                 : e);
    m_check->setProperty("role", e.isEmpty() ? "muted" : "warn");
    m_check->style()->unpolish(m_check);
    m_check->style()->polish(m_check);
}

bool MethodDialog::saveTo(const QString& dir) {
    AnalysisMethod m = method();
    if (!m.check().isEmpty()) {
        QMessageBox::warning(this, "Method", m.check());
        return false;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(this, "Save method", "Name", QLineEdit::Normal, m.name, &ok).trimmed();
    if (!ok || name.isEmpty()) return false;
    m.name = name;
    m_name->setText(name);
    const QString path = dir + "/" + methodFileName(name);
    if (QFile::exists(path) &&
        QMessageBox::question(this, "Save method", "A method called " + name + " exists. Replace it?") != QMessageBox::Yes)
        return false;
    QString e;
    if (!saveJson(path, m.toJson(), &e)) {
        QMessageBox::warning(this, "Method", e);
        return false;
    }
    return true;
}
