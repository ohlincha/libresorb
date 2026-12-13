#include "gui/adminwindow.h"
#include "qtcompat.h"

#include "core/tristar.h"

#include "core/session.h"
#include "core/users.h"
#include "gui/theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QSerialPortInfo>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QFileInfo>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTimer>
#include <QUrl>
#include <memory>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

using namespace sorb;

namespace {
// the stylesheet's item rule hides an item's own background: paint it first (flagged rows)
class RowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& i) const override {
        const QVariant bg = i.data(Qt::BackgroundRole);
        if (bg.canConvert<QBrush>()) p->fillRect(opt.rect, bg.value<QBrush>());
        QStyledItemDelegate::paint(p, opt, i);
    }
};
}  // namespace

static QTableWidget* table(const QStringList& heads) {
    auto* t = new QTableWidget(0, int(heads.size()));
    t->setItemDelegate(new RowDelegate(t));
    t->setHorizontalHeaderLabels(heads);
    t->verticalHeader()->hide();
    t->verticalHeader()->setDefaultSectionSize(38);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setShowGrid(false);
    t->setFocusPolicy(Qt::NoFocus);
    t->setWordWrap(false);
    t->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    t->horizontalHeader()->setHighlightSections(false);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    return t;
}

static QTableWidgetItem* cell(const QString& text, bool bold = false) {
    auto* it = new QTableWidgetItem(text);
    it->setToolTip(text.size() > 40 ? text : QString());
    if (bold) {
        QFont f = it->font();
        f.setBold(true);
        it->setFont(f);
    }
    return it;
}

// a table cell that sorts by a number (Qt::UserRole + 1) when it has one
class SortItem : public QTableWidgetItem {
public:
    using QTableWidgetItem::QTableWidgetItem;
    bool operator<(const QTableWidgetItem& o) const override {
        const QVariant a = data(Qt::UserRole + 1), b = o.data(Qt::UserRole + 1);
        if (a.isValid() && b.isValid()) return a.toDouble() < b.toDouble();
        return QTableWidgetItem::operator<(o);
    }
};

static QTableWidgetItem* sortCell(const QString& text, double key) {
    auto* it = new SortItem(text);
    it->setData(Qt::UserRole + 1, key);
    return it;
}

// the traffic light: 0 normal (green), 1 warning (orange), 2 error (red)
static QColor levelColour(int level) {
    const Theme& th = Theme::current();
    return level >= 2 ? QColor("#E5484D") : level == 1 ? QColor(th.name == "dark" ? "#F5A524" : "#D97706") : th.green;
}

static QIcon levelDot(int level) {
    QPixmap pm(24, 24);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(levelColour(level));
    p.drawEllipse(QPointF(6, 6), 4.5, 4.5);
    return QIcon(pm);
}

static QString hmm(int minutes) { return QStringLiteral("%1:%2").arg(minutes / 60).arg(minutes % 60, 2, 10, QChar('0')); }

static QPushButton* button(const QString& text) {
    auto* b = new QPushButton(text);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}
AdminWindow::AdminWindow(Session* session, QSettings* settings, QWidget* parent)
    : QDialog(parent), m_session(session), m_settings(settings) {
    setWindowTitle("Administration");
    setObjectName("adminWindow");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 12, 16, 12);
    v->setSpacing(12);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(8);
    m_tabGroup = new QButtonGroup(this);
    const QStringList names = {"Usage log", "Users", "Problems", "Settings"};
    for (int i = 0; i < names.size(); ++i) {
        auto* b = new QPushButton(names[i]);
        b->setProperty("tab", true);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        m_tabGroup->addButton(b, i);
        bar->addWidget(b);
        if (i == 2) m_problemsTab = b;
    }
    bar->addStretch(1);
    auto* exp = button("Export CSV");
    exp->setToolTip("Save the usage log as a CSV file");
    connect(exp, &QPushButton::clicked, this, &AdminWindow::exportCsv);
    bar->addWidget(exp);
    v->addLayout(bar);
    m_stack = new QStackedWidget;
    m_stack->addWidget(buildUsage());
    m_stack->addWidget(buildUsers());
    m_stack->addWidget(buildProblems());
    m_stack->addWidget(buildSettings());
    v->addWidget(m_stack, 1);
    connect(m_tabGroup, LS_ID_CLICKED, this, &AdminWindow::showTab);
    reload();
    showTab(0);
    resize(1180, 640);
}

void AdminWindow::showTab(int i) {
    if (!m_tabGroup->button(i)) i = 0;
    m_tabGroup->button(i)->setChecked(true);
    m_stack->setCurrentIndex(i);
}

// ---------------------------------------------------------------- usage log

QWidget* AdminWindow::buildUsage() {
    m_usage = table({"Start", "End", "Duration", "User", "Group", "Runs", "Ended", "Samples / notes"});
    m_usage->setCursor(Qt::PointingHandCursor);
    m_usage->setToolTip("Click a session to see its log. Green: normal; orange: warnings; red: errors.");
    m_usage->setSortingEnabled(true);
    m_usage->setIconSize(QSize(12, 12));
    connect(m_usage, &QTableWidget::cellClicked, this, [this](int r) {
        const QTableWidgetItem* it = m_usage->item(r, 0);
        const int i = it ? it->data(Qt::UserRole).toInt() : -1;
        if (i >= 0 && i < m_rows.size()) openSession(m_rows[i]);
    });
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    m_usageFilter = new QLineEdit;
    m_usageFilter->setPlaceholderText("Filter by user or group");
    m_usageFilter->setClearButtonEnabled(true);
    m_usageFilter->setMaximumWidth(360);
    connect(m_usageFilter, &QLineEdit::textChanged, this, &AdminWindow::filterUsage);
    v->addWidget(m_usageFilter);
    v->addWidget(m_usage, 1);
    m_usageTotal = new QLabel;
    m_usageTotal->setProperty("role", "muted");
    v->addWidget(m_usageTotal);
    return w;
}

void AdminWindow::reload() {
    m_rows = usage::read(m_session->dataRoot());
    std::reverse(m_rows.begin(), m_rows.end());
    const Theme& th = Theme::current();
    QColor flag("#E5484D");
    flag.setAlphaF(th.name == "dark" ? 0.16 : 0.12);
    QColor warnTint = levelColour(1);
    warnTint.setAlphaF(th.name == "dark" ? 0.14 : 0.12);
    m_usage->setSortingEnabled(false);
    m_usage->setRowCount(0);
    m_problemRows.clear();
    for (int ri = 0; ri < m_rows.size(); ++ri) {
        const UsageRow& r = m_rows[ri];
        const int i = m_usage->rowCount();
        m_usage->insertRow(i);
        QStringList notes;
        for (const QString& p : r.problems) notes << "⚠ “" + p + "”";
        if (r.errors) notes << QStringLiteral("%1 error%2").arg(r.errors).arg(r.errors == 1 ? "" : "s");
        for (const QString& n : r.notes) notes << n;
        const QString ended = !r.ended.isEmpty() ? r.ended : QStringLiteral("signed in or not signed out");
        const int level = r.level();
        auto* start = sortCell(r.start.toString("yyyy-MM-dd HH:mm"), double(qtcompat::secsSinceEpoch(r.start)));
        start->setIcon(levelDot(level));
        start->setData(Qt::UserRole, ri);
        start->setToolTip(level >= 2 ? QStringLiteral("Errors in this session") : level == 1 ? QStringLiteral("Warnings in this session")
                                                                                                : QString());
        const QList<QTableWidgetItem*> items = {
            start,
            sortCell(r.end.date() == r.start.date() ? r.end.toString("HH:mm") : r.end.toString("yyyy-MM-dd HH:mm"),
                     double(qtcompat::secsSinceEpoch(r.end))),
            sortCell(hmm(r.minutes()), r.minutes()),
            cell(r.user), cell(r.group), sortCell(QString::number(r.runs), r.runs), cell(ended), cell(notes.join(" · "))};
        for (int c = 0; c < items.size(); ++c) {
            if (level >= 2 || r.flagged()) items[c]->setBackground(flag);
            else if (level == 1) items[c]->setBackground(warnTint);
            m_usage->setItem(i, c, items[c]);
        }
        if (!r.problems.isEmpty()) m_problemRows << r;
    }
    m_usage->setSortingEnabled(true);
    m_usage->sortItems(0, Qt::DescendingOrder);
    filterUsage();
    m_problems->setRowCount(0);
    QVector<UsageRow> expanded;
    for (const UsageRow& r : m_problemRows)
        for (const QString& p : r.problems) {
            const int i = m_problems->rowCount();
            m_problems->insertRow(i);
            m_problems->setItem(i, 0, cell(r.start.toString("yyyy-MM-dd HH:mm")));
            m_problems->setItem(i, 1, cell(r.user));
            m_problems->setItem(i, 2, cell(p));
            expanded << r;
        }
    m_problemRows = expanded;
    const int n = int(expanded.size());
    m_problemsTab->setText(n ? QStringLiteral("Problems (%1)").arg(n) : QStringLiteral("Problems"));
    reloadUsers();
}

void AdminWindow::filterUsage() {
    const QString f = m_usageFilter ? m_usageFilter->text().trimmed() : QString();
    int n = 0, minutes = 0;
    for (int i = 0; i < m_usage->rowCount(); ++i) {
        const int ri = m_usage->item(i, 0)->data(Qt::UserRole).toInt();
        const UsageRow& r = m_rows[ri];
        const bool show = f.isEmpty() || r.user.contains(f, Qt::CaseInsensitive) || r.group.contains(f, Qt::CaseInsensitive);
        m_usage->setRowHidden(i, !show);
        if (show) ++n, minutes += r.minutes();
    }
    m_usageTotal->setText(QStringLiteral("%1 session%2 · %3 h:mm in total").arg(n).arg(n == 1 ? "" : "s", hmm(minutes)));
}

void AdminWindow::openSession(const UsageRow& r) {
    QDialog d(this);
    d.setWindowTitle("Session log");
    auto* v = new QVBoxLayout(&d);
    auto* title = new QLabel(QStringLiteral("<b>%1</b>%2 · %3–%4 · %5").arg(r.user.toHtmlEscaped(),
                             r.group.isEmpty() ? QString() : " (" + r.group.toHtmlEscaped() + ")",
                             r.start.toString("yyyy-MM-dd HH:mm"), r.end.toString("HH:mm"), r.log.toHtmlEscaped()));
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(title);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(12);
    auto* show = new QComboBox;
    show->addItems({"All", "Warnings and errors", "Errors"});
    show->setToolTip("Which entries are listed");
    bar->addWidget(new QLabel("Show"));
    bar->addWidget(show);
    auto* traffic = new QCheckBox("Instrument traffic");
    traffic->setChecked(false);
    bar->addWidget(traffic);
    auto* firstErr = button("First error");
    firstErr->setToolTip("Go to the first error in this session");
    bar->addWidget(firstErr);
    bar->addStretch(1);
    auto* counts = new QLabel;
    counts->setProperty("role", "muted");
    bar->addWidget(counts);
    v->addLayout(bar);
    auto* text = new QPlainTextEdit;
    text->setObjectName("trafficLog");
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    v->addWidget(text, 1);
    const QVector<QJsonObject> ev = usage::readSession(m_session->dataRoot(), r.log);
    int nWarn = 0, nErr = 0;
    for (const QJsonObject& e : ev) {
        const int l = usage::level(e);
        if (l >= 2) ++nErr;
        else if (l == 1) ++nWarn;
    }
    counts->setText(QStringLiteral("%1 error%2 · %3 warning%4").arg(nErr).arg(nErr == 1 ? "" : "s").arg(nWarn).arg(nWarn == 1 ? "" : "s"));
    firstErr->setEnabled(nErr > 0);
    auto firstErrorLine = std::make_shared<int>(-1);
    auto fill = [=] {
        const int minLevel = show->currentIndex();   // 0 all, 1 warnings and errors, 2 errors
        text->clear();
        *firstErrorLine = -1;
        int line = 0;
        QTextCursor cur(text->document());
        QTextCharFormat plain;
        plain.setForeground(Theme::current().text);
        for (const QJsonObject& e : ev) {
            const bool tr = e["kind"].toString().startsWith("traffic");
            const int level = usage::level(e);
            if ((tr && !traffic->isChecked() && level < 2) || level < minLevel) continue;
            const QString when = QDateTime::fromMSecsSinceEpoch(qint64(e["t"].toDouble() * 1000)).toString("HH:mm:ss");
            if (line) cur.insertBlock();
            QTextCharFormat dot = plain, body = plain;
            dot.setForeground(levelColour(level));
            if (level >= 2) body.setForeground(levelColour(2));
            cur.insertText(QStringLiteral("● "), dot);
            cur.insertText(when + "  " + (tr ? "    " : ""), plain);
            cur.insertText(usage::describe(e), body);
            if (level >= 2 && *firstErrorLine < 0) *firstErrorLine = line;
            ++line;
        }
        if (line == 0) text->setPlainText(ev.isEmpty() ? QStringLiteral("This session's log is not in the logs folder.")
                                                       : QStringLiteral("Nothing to show."));
        text->moveCursor(QTextCursor::Start);
    };
    auto goFirstError = [=] {
        if (*firstErrorLine < 0) return;
        QTextCursor c(text->document()->findBlockByNumber(*firstErrorLine));
        text->setTextCursor(c);
        text->centerCursor();
    };
    fill();
    connect(traffic, &QCheckBox::toggled, &d, [=] { fill(); });
    connect(show, LS_INT_SIGNAL(QComboBox, currentIndexChanged), &d, [=] { fill(); });
    connect(firstErr, &QPushButton::clicked, &d, goFirstError);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(bb);
    d.resize(1080, 620);
    if (nErr) QTimer::singleShot(0, &d, goFirstError);   // opened from a session with errors: at the first one
    d.exec();
}

void AdminWindow::exportCsv() {
    const QString f = QFileDialog::getSaveFileName(this, "Export the usage log", QDir::homePath() + "/usage.csv", "CSV (*.csv)");
    if (f.isEmpty()) return;
    QFile out(f);
    const QByteArray b = usage::toCsv(usage::read(m_session->dataRoot()));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(b) != b.size())
        QMessageBox::warning(this, "Export CSV", "Can't write " + f);
}

// ---------------------------------------------------------------- users

QWidget* AdminWindow::buildUsers() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* add = button("Add…");
    auto* ren = button("Rename…");
    auto* grp = button("Set group…");
    auto* merge = button("Merge into…");
    m_retire = button("Retire");
    auto* open = button("Open folder");
    for (QPushButton* b : {add, ren, grp, merge, m_retire, open}) row->addWidget(b);
    row->addStretch(1);
    m_showRetired = new QCheckBox("Show retired users");
    row->addWidget(m_showRetired);
    v->addLayout(row);
    m_users = table({"Name", "Group", "Folder", "Sessions", "Last used", "Also known as"});
    v->addWidget(m_users, 1);
    auto* note = new QLabel("Renaming keeps the folder. Merging moves the files of the first user into the folder of the "
                            "second. Retired users are hidden from the sign-in list; their files stay.");
    note->setProperty("role", "muted");
    note->setWordWrap(true);
    v->addWidget(note);
    connect(m_showRetired, &QCheckBox::toggled, this, &AdminWindow::reloadUsers);
    connect(m_users, &QTableWidget::itemSelectionChanged, this, [this] {
        UserStore s(m_session->dataRoot());
        s.load();
        const User* u = s.find(selectedUser());
        m_retire->setText(u && u->retired ? QStringLiteral("Restore") : QStringLiteral("Retire"));
    });
    auto store = [this] {
        UserStore s(m_session->dataRoot());
        s.load();
        return s;
    };
    auto fail = [this](const QString& e) { QMessageBox::warning(this, "Users", e); };
    connect(add, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        bool ok = false;
        const QString n = QInputDialog::getText(this, "Add a user", "Name", QLineEdit::Normal, {}, &ok).simplified();
        if (!ok || n.isEmpty()) return;
        QStringList like;
        for (const User& u : s.similar(n)) like << u.name;
        if (!like.isEmpty() &&
            QMessageBox::question(this, "Add a user", "Similar names are in the list: " + like.join(", ") + ".\n\nAdd " + n + " as a new user?") !=
                QMessageBox::Yes)
            return;
        const QString g = QInputDialog::getItem(this, "Add a user", "Group", s.groups(), -1, true, &ok);
        if (!ok) return;
        QString e;
        if (!s.add(n, g, nullptr, &e)) fail(e);
        reloadUsers();
    });
    connect(ren, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        const User* u = s.find(selectedUser());
        if (!u) return;
        bool ok = false;
        const QString n = QInputDialog::getText(this, "Rename", "Name", QLineEdit::Normal, u->name, &ok);
        QString e;
        if (ok && !n.trimmed().isEmpty() && !s.rename(u->slug, n, &e)) fail(e);
        reloadUsers();
    });
    connect(grp, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        const User* u = s.find(selectedUser());
        if (!u) return;
        bool ok = false;
        QStringList groups = s.groups();
        const QString g = QInputDialog::getItem(this, "Set group", u->name, groups, std::max(0, int(groups.indexOf(u->group))), true, &ok);
        QString e;
        if (ok && !s.setGroup(u->slug, g, &e)) fail(e);
        reloadUsers();
    });
    connect(merge, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        const User* u = s.find(selectedUser());
        if (!u) return;
        const User from = *u;
        QStringList others;
        QStringList slugs;
        for (const User& o : s.users())
            if (o.slug != from.slug) others << o.name, slugs << o.slug;
        if (others.isEmpty()) return;
        bool ok = false;
        const QString into = QInputDialog::getItem(this, "Merge", "Merge " + from.name + " into", others, 0, false, &ok);
        if (!ok) return;
        const QString intoSlug = slugs[others.indexOf(into)];
        if (QMessageBox::question(this, "Merge", QStringLiteral("Merge %1 into %2? The files of %1 move to the folder of %2, "
                                                                "and %1 is removed from the list.").arg(from.name, into)) != QMessageBox::Yes)
            return;
        QString e;
        if (!s.merge(from.slug, intoSlug, &e)) fail(e);
        reloadUsers();
    });
    connect(m_retire, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        const User* u = s.find(selectedUser());
        QString e;
        if (u && !s.setRetired(u->slug, !u->retired, &e)) fail(e);
        reloadUsers();
    });
    connect(open, &QPushButton::clicked, this, [=] {
        const QString slug = selectedUser();
        const QString dir = m_session->dataRoot() + (slug.isEmpty() ? QString() : "/" + slug);
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    return w;
}

QString AdminWindow::selectedUser() const {
    const int r = m_users->currentRow();
    return r >= 0 && m_users->item(r, 2) ? m_users->item(r, 2)->text() : QString();
}

void AdminWindow::reloadUsers() {
    UserStore s(m_session->dataRoot());
    s.load();
    QVector<User> list = s.users();
    std::sort(list.begin(), list.end(), [](const User& a, const User& b) { return nameKey(a.name) < nameKey(b.name); });
    const QString keep = selectedUser();
    m_users->setRowCount(0);
    for (const User& u : list) {
        if (u.retired && !m_showRetired->isChecked()) continue;
        int sessions = 0;
        QDateTime last;
        for (const UsageRow& r : m_rows)
            if (r.slug == u.slug) {
                ++sessions;
                if (!last.isValid() || r.start > last) last = r.start;
            }
        const int i = m_users->rowCount();
        m_users->insertRow(i);
        m_users->setItem(i, 0, cell(u.name + (u.retired ? QStringLiteral(" (retired)") : QString())));
        m_users->setItem(i, 1, cell(u.group));
        m_users->setItem(i, 2, cell(u.slug));
        m_users->setItem(i, 3, cell(QString::number(sessions)));
        m_users->setItem(i, 4, cell(last.isValid() ? last.toString("yyyy-MM-dd HH:mm") : QString()));
        m_users->setItem(i, 5, cell(u.aliases.join(", ")));
        if (u.slug == keep) m_users->selectRow(i);
    }
}

// ---------------------------------------------------------------- problems

QWidget* AdminWindow::buildProblems() {
    m_problems = table({"Session", "User", "Note"});
    m_problems->setCursor(Qt::PointingHandCursor);
    m_problems->setToolTip("Click a problem to see the session's log");
    connect(m_problems, &QTableWidget::cellClicked, this, [this](int r) {
        if (r >= 0 && r < m_problemRows.size()) openSession(m_problemRows[r]);
    });
    return m_problems;
}

// ---------------------------------------------------------------- settings

QWidget* AdminWindow::buildSettings() {
    auto* w = new QWidget;
    auto* outer = new QVBoxLayout(w);
    outer->setContentsMargins(0, 8, 0, 0);
    auto* f = new QFormLayout;
    f->setHorizontalSpacing(16);
    f->setVerticalSpacing(12);
    f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    // data folder
    auto* dr = new QHBoxLayout;
    m_dataDir = new QLabel(QDir::toNativeSeparators(m_session->dataRoot()));
    m_dataDir->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* change = button("Change…");
    dr->addWidget(m_dataDir, 1);
    dr->addWidget(change);
    connect(change, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, "Data folder", m_session->dataRoot());
        if (d.isEmpty()) return;
        m_session->setDataRoot(d);
        m_settings->setValue("data/root", d);
        m_dataDir->setText(QDir::toNativeSeparators(m_session->dataRoot()));
        reload();
    });
    f->addRow("Data folder", dr);
    // serial ports: with neither set, the built-in simulator runs
    auto portBox = [this](const QString& key, const QString& tip) {
        auto* c = new QComboBox;
        c->setMinimumWidth(300);
        c->setToolTip(tip);
        c->addItem("None", QString());
        for (const QSerialPortInfo& p : QSerialPortInfo::availablePorts())
            c->addItem(p.description().isEmpty() ? p.portName() : p.portName() + " — " + p.description(), p.portName());
        const QString cur = m_settings->value(key).toString();
        if (!cur.isEmpty() && c->findData(cur) < 0) c->addItem(cur + " (not present)", cur);
        c->setCurrentIndex(std::max(0, c->findData(cur)));
        connect(c, LS_INT_SIGNAL(QComboBox, activated), this, [this, c, key] {
            m_settings->setValue(key, c->currentData().toString());
            m_instrumentsChanged = true;
        });
        return c;
    };
    f->addRow("Analyser serial port", portBox("instruments/tristar", "The TriStar 3000's serial port"));
    f->addRow("Degasser serial port", portBox("instruments/smartprep", "The SmartPrep's serial port"));
    auto* control = new QCheckBox("Start, skip, pause and stop runs");
    control->setChecked(m_settings->value("instruments/control", true).toBool());
    control->setToolTip("Off: LibreSorb only watches the instruments; the commands are written to the traffic log, not sent.");
    connect(control, &QCheckBox::toggled, this, [this](bool on) {
        m_settings->setValue("instruments/control", on);
        m_controlChanged = true;              // applied at once, also during runs; the ports stay open
    });
    f->addRow("Control", control);
    // the TriStar's calibration file, sent after each connect (as the manufacturer's software does)
    auto* calRow = new QHBoxLayout;
    auto* calPath = new QLabel(m_settings->value("instruments/calibration").toString().isEmpty()
                                   ? QStringLiteral("None")
                                   : QFileInfo(m_settings->value("instruments/calibration").toString()).fileName());
    calPath->setToolTip(m_settings->value("instruments/calibration").toString());
    auto* calPick = button("Choose…");
    calPick->setToolTip("The TriStar's current calibration file from the manufacturer's software (hardware folder, "
                        "cal<serial>.dat or <serial>.cal). Needed to start runs.");
    connect(calPick, &QPushButton::clicked, this, [this, calPath] {
        const QString f = QFileDialog::getOpenFileName(this, "TriStar calibration file", m_settings->value("instruments/calibration").toString(),
                                                       "Calibration files (*.cal *.CAL *.dat);;All files (*)");
        if (f.isEmpty()) return;
        QString e;
        if (tristar::calibrationFromFile(f, &e).isEmpty()) {
            QMessageBox::warning(this, "Calibration", e);
            return;
        }
        m_settings->setValue("instruments/calibration", f);
        calPath->setText(QFileInfo(f).fileName());
        calPath->setToolTip(f);
        m_controlChanged = true;
    });
    calRow->addWidget(calPath, 1);
    calRow->addWidget(calPick);
    f->addRow("Calibration", calRow);
    // auto sign-out
    auto* idle = new QComboBox;
    idle->setMaximumWidth(260);
    for (int m : {0, 5, 10, 15, 30, 60}) idle->addItem(m ? QStringLiteral("After %1 min without activity").arg(m) : QStringLiteral("Off"), m);
    idle->setCurrentIndex(std::max(0, idle->findData(m_settings->value("users/auto_signout_min", 15).toInt())));
    idle->setToolTip("Runs on the instruments go on after sign-out");
    idle->setMinimumWidth(300);
    connect(idle, LS_INT_SIGNAL(QComboBox, activated), this, [this, idle] { m_settings->setValue("users/auto_signout_min", idle->currentData().toInt()); });
    f->addRow("Auto sign-out", idle);
    // password
    auto* pw = button("Change…");
    connect(pw, &QPushButton::clicked, this, [this] {
        QDialog d(this);
        d.setWindowTitle("Administrator password");
        auto* dv = new QVBoxLayout(&d);
        auto* df = new QFormLayout;
        auto* cur = new QLineEdit, *n1 = new QLineEdit, *n2 = new QLineEdit;
        for (QLineEdit* e : {cur, n1, n2}) e->setEchoMode(QLineEdit::Password), e->setMinimumWidth(240);
        df->addRow("Current password", cur);
        df->addRow("New password", n1);
        df->addRow("Repeat", n2);
        dv->addLayout(df);
        auto* err = new QLabel;
        err->setProperty("role", "warn");
        err->hide();
        dv->addWidget(err);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        dv->addWidget(bb);
        connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        connect(bb, &QDialogButtonBox::accepted, &d, [&] {
            QString e;
            if (!admin::checkPassword(m_session->dataRoot(), cur->text())) e = "Wrong password.";
            else if (n1->text() != n2->text()) e = "The new passwords differ.";
            else admin::setPassword(m_session->dataRoot(), n1->text(), &e);
            if (!e.isEmpty()) {
                err->setText(e);
                err->show();
                return;
            }
            d.accept();
        });
        d.exec();
    });
    auto* pr = new QHBoxLayout;
    pr->addWidget(pw);
    pr->addStretch(1);
    f->addRow("Administrator password", pr);
    outer->addLayout(f);
    auto* note = new QLabel("Users, samples, methods, the usage log and the password are kept in the data folder. With no serial port set, the built-in simulator runs. A changed serial port is used when this window closes, if no run is going.");
    note->setProperty("role", "muted");
    note->setWordWrap(true);
    outer->addSpacing(10);
    outer->addWidget(note);
    outer->addStretch(1);
    return w;
}
