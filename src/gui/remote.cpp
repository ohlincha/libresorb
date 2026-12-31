#include "gui/remote.h"

#include "core/session.h"
#include "core/users.h"
#include "gui/loginpage.h"
#include "gui/mainwindow.h"
#include "gui/instrumentmenu.h"
#include "gui/plot.h"
#include "gui/remoteclient.h"
#include "gui/theme.h"

#include <QRegularExpression>
#include <QJsonParseError>
#include <QLocalServer>
#include <QLockFile>
#include <QtWidgets>
#include <cmath>

namespace {
constexpr qint64 kLongest = 1 << 20;   // bytes of one command
QString u(const char* t) { return QString::fromUtf8(t); }
QJsonObject ok(QJsonObject o = {}) { o["ok"] = true; return o; }
QJsonObject no(const QString& why, const QStringList& choices = {}) {
    QJsonObject o{{"ok", false}, {"error", why}};
    if (!choices.isEmpty()) o["choices"] = QJsonArray::fromStringList(choices);
    return o;
}
QString plain(const QString& t) { return (Qt::mightBeRichText(t) ? QTextDocumentFragment::fromHtml(t).toPlainText() : t).trimmed(); }
QString slug(const QString& t) {   // "All method settings…" -> all-method-settings
    QString o, x = plain(t);
    x.replace("+", "add ").replace(u("−"), "remove ");
    for (const QChar c : x) {
        if (c.isLetterOrNumber()) o += c.toLower();
        else if (c != '&' && !o.isEmpty() && !o.endsWith('-')) o += '-';
    }
    while (o.endsWith('-')) o.chop(1);
    return o;
}
int find(const QStringList& n, const QString& what) {   // the whole name first, then the only one that begins so
    int hit = -1;
    for (int i = 0; i < n.size(); ++i) if (!n[i].compare(what, Qt::CaseInsensitive)) return i;
    for (int i = 0; i < n.size(); ++i)
        if (!what.isEmpty() && n[i].startsWith(what, Qt::CaseInsensitive)) { if (hit >= 0) return -1; hit = i; }
    return hit;
}
QStringList texts(const QWidget* w) {   // the lines of a list
    QStringList n;
    if (auto* b = qobject_cast<const QComboBox*>(w)) for (int i = 0; i < b->count(); ++i) n << b->itemText(i);
    if (auto* l = qobject_cast<const QListWidget*>(w)) for (int i = 0; i < l->count(); ++i) n << l->item(i)->text().replace('\n', u(" · "));
    return n;
}
QJsonObject table(const QTableWidget* t) {   // as shown: the units are in the columns' names
    QStringList head;
    QJsonArray rows;
    for (int c = 0; c < t->columnCount(); ++c) head << (t->horizontalHeaderItem(c) ? t->horizontalHeaderItem(c)->text() : QString());
    for (int r = 0; r < t->rowCount(); ++r) {
        QJsonArray row;
        for (int c = 0; c < t->columnCount(); ++c) {
            auto* b = qobject_cast<QComboBox*>(t->cellWidget(r, c));
            row << (b ? b->currentText() : t->item(r, c) ? t->item(r, c)->text() : QString());
        }
        rows << row;
    }
    return {{"columns", QJsonArray::fromStringList(head)}, {"rows", rows}};
}
QJsonValue value(const QWidget* w) {   // spin boxes as shown, with the unit
    if (auto* s = qobject_cast<const QAbstractSpinBox*>(w)) return s->text();
    if (auto* c = qobject_cast<const QCheckBox*>(w)) return c->isChecked() ? "on" : "off";
    if (auto* b = qobject_cast<const QComboBox*>(w)) return b->currentText();
    if (auto* e = qobject_cast<const QLineEdit*>(w)) return e->echoMode() == QLineEdit::Normal ? e->text() : e->text().isEmpty() ? QString() : u("(hidden)");
    if (auto* t = qobject_cast<const QTableWidget*>(w)) return table(t);
    if (auto* l = qobject_cast<const QListWidget*>(w)) {
        QJsonArray chosen;
        for (const auto* i : l->selectedItems()) chosen << i->text().replace('\n', u(" · "));
        return QJsonObject{{"lines", QJsonArray::fromStringList(texts(w))}, {"selected", chosen}};
    }
    if (auto* p = qobject_cast<const QPlainTextEdit*>(w)) return p->toPlainText().right(20000);
    return {};
}
bool control(const QWidget* x) {   // something a user can use, not a part Qt makes itself
    if (!qobject_cast<const QAbstractButton*>(x) && !qobject_cast<const QComboBox*>(x) && !qobject_cast<const QLineEdit*>(x) && !qobject_cast<const QAbstractSpinBox*>(x)
        && !qobject_cast<const QAbstractItemView*>(x) && !qobject_cast<const QPlainTextEdit*>(x) && !qobject_cast<const XYPlot*>(x)) return false;
    if (x->objectName().startsWith("qt_") || qobject_cast<const QHeaderView*>(x)) return false;
    for (const QObject* p = x->parent(); p; p = p->parent())
        if (qobject_cast<const QComboBox*>(p) || qobject_cast<const QAbstractSpinBox*>(p) || qobject_cast<const QAbstractItemView*>(p) || qobject_cast<const QLineEdit*>(p) || qobject_cast<const QMenuBar*>(p)) return false;
    return true;
}
QString nameOf(QWidget* x) {   // its own, a button's text, the label of its form line, its placeholder. Empty: none
    const QString own = x->property("field").toString();
    if (!own.isEmpty()) return own;
    if (auto* b = qobject_cast<QAbstractButton*>(x)) return slug(b->text());
    for (const QWidget* p = x->parentWidget(); p; p = p->parentWidget())
        for (auto* f : p->findChildren<QFormLayout*>())
            if (auto* l = qobject_cast<QLabel*>(f->labelForField(x))) return slug(l->text());
    if (auto* e = qobject_cast<QLineEdit*>(x); e && !e->placeholderText().isEmpty()) return slug(e->placeholderText());
    return slug(x->objectName());
}
}  // namespace

void Remote::add(const char* n, const char* args, const char* help, const char* example, Run run) { m_commands << Command{u(n), u(args), u(help), u(example), std::move(run)}; }
QString Remote::path(const QString& p) const { return p.isEmpty() ? p : QDir::cleanPath(QDir(m_cwd.isEmpty() ? QDir::currentPath() : m_cwd).absoluteFilePath(p)); }

QVector<Remote::Named> Remote::controls(QWidget* scope, bool all) const {
    QVector<Named> out;
    QStringList names;
    for (QWidget* x : scope->findChildren<QWidget*>()) {
        if (!control(x) || (!all && !x->isVisibleTo(scope))) continue;
        QString n = nameOf(x);
        if (n.isEmpty() && !all)   // in a dialog: a table, or the value beside the tick box before it ("leak-test-value")
            n = qobject_cast<QAbstractItemView*>(x) ? u("table") : names.isEmpty() ? u("value") : names.last() + "-value";
        const QString first = n;
        if (!all) for (int k = 2; names.contains(n); ++k) if (const QString m = QStringLiteral("%1-%2").arg(first).arg(k); !names.contains(m)) n = m;
        names << n;
        out << Named{n, x};
    }
    return out;
}

QJsonObject Remote::put(const QString& what, QWidget* w, const QString& t) const {   // as if typed. Empty: done
    if (!w->isEnabled()) return no(what + ": not possible now");
    double v = 0;
    bool good = false;
    v = QString(t).replace(',', '.').toDouble(&good);
    good = good && std::isfinite(v);
    if (auto* d = qobject_cast<QDoubleSpinBox*>(w)) {
        if (!good || v < d->minimum() || v > d->maximum()) return no(u("%1: a number from %2 to %3%4").arg(what).arg(d->minimum()).arg(d->maximum()).arg(d->suffix()));
        d->setValue(v), emit d->editingFinished();
    } else if (auto* s = qobject_cast<QSpinBox*>(w)) {
        if (!good || v != std::floor(v) || v < s->minimum() || v > s->maximum()) return no(u("%1: a whole number from %2 to %3%4").arg(what).arg(s->minimum()).arg(s->maximum()).arg(s->suffix()));
        s->setValue(int(v)), emit s->editingFinished();
    } else if (auto* c = qobject_cast<QCheckBox*>(w)) {
        if (t != "on" && t != "off") return no(what + ": on or off", {"on", "off"});
        if (c->isChecked() != (t == "on")) c->click();
    } else if (auto* b = qobject_cast<QComboBox*>(w)) {
        const int k = find(texts(b), t);
        if (k < 0 && !b->isEditable()) return no(what + ": one of the choices", texts(b));
        if (k < 0) { b->setEditText(t); if (b->lineEdit()) emit b->lineEdit()->editingFinished(); }
        else b->setCurrentIndex(k), emit b->activated(k);
    } else if (auto* e = qobject_cast<QLineEdit*>(w)) {
        if (e->isReadOnly()) return no(what + ": read only");
        e->setText(t), emit e->textEdited(t), emit e->editingFinished();
    } else if (auto* l = qobject_cast<QListWidget*>(w)) {
        const int k = find(texts(l), t);
        if (k < 0) return no(what + ": one line of the list (its beginning, if only one begins so)", texts(l));
        l->setCurrentRow(k, QItemSelectionModel::ClearAndSelect);
        emit l->itemClicked(l->item(k));
    } else return no(what + ": shown only, not set");
    return {};
}

QJsonObject Remote::list(QWidget* scope) const {
    QJsonObject set;
    QJsonArray buttons;
    for (const Named& x : controls(scope)) {
        if (auto* b = qobject_cast<QAbstractButton*>(x.w); b && !qobject_cast<QCheckBox*>(b)) {
            if (b->isEnabled()) buttons << x.name;
        } else if (!qobject_cast<XYPlot*>(x.w)) set[x.name] = value(x.w);
    }
    return {{"settings", set}, {"buttons", buttons}};
}

// COMMAND: all settings and buttons of a page or dialog. COMMAND NAME VALUE: sets. COMMAND BUTTON: presses it.
// COMMAND TABLE ROW COLUMN VALUE: a cell (counted from 1)
QJsonObject Remote::use(const QString& command, QWidget* scope, QStringList a) {
    if (a.isEmpty()) return ok(list(scope));
    const QString n = a.takeFirst();
    QStringList names;
    const auto all = controls(scope);
    for (const Named& x : all) names << x.name;
    const int k = find(names, n);
    if (k < 0) return no(command + ": no setting or button " + n, names);
    QWidget* w = all[k].w;
    if (auto* b = qobject_cast<QAbstractButton*>(w); b && !qobject_cast<QCheckBox*>(b)) {
        if (!a.isEmpty()) return no(names[k] + ": a button takes no value");
        if (!b->isEnabled()) return no(names[k] + ": not possible now" + (b->toolTip().isEmpty() ? QString() : ". " + plain(b->toolTip())));
        const QString file = b->property("file").toString();
        if (!file.isEmpty()) return no(names[k] + ": needs a file name", {file});
        later(300, [this] { return ok(state()); });
        QTimer::singleShot(0, b, [b] { b->click(); });
        return {};
    }
    if (a.isEmpty()) return ok({{names[k], value(w)}, {"choices", QJsonArray::fromStringList(texts(w))}});
    if (auto* t = qobject_cast<QTableWidget*>(w)) {
        const int r = a.value(0).toInt() - 1, c = a.value(1).toInt() - 1;
        if (a.size() < 3 || r < 0 || c < 0 || r >= t->rowCount() || c >= t->columnCount())
            return no(u("%1 ROW COLUMN VALUE: row 1 to %2, column 1 to %3").arg(names[k]).arg(t->rowCount()).arg(t->columnCount()));
        t->setCurrentCell(r, c);
        const QString v = QStringList(a.mid(2)).join(' ');
        if (QWidget* in = t->cellWidget(r, c)) { if (const auto e = put(names[k], in, v); !e.isEmpty()) return e; }
        else if (v == "select") emit t->cellClicked(r, c);
        else if (!t->item(r, c) || !(t->item(r, c)->flags() & Qt::ItemIsEditable) || t->editTriggers() == QAbstractItemView::NoEditTriggers) return no(names[k] + ": this cell is shown only; \"select\" selects its row", {"select"});
        else t->item(r, c)->setText(v);
    } else if (const auto e = put(names[k], w, a.join(' ')); !e.isEmpty()) return e;
    return ok(list(scope));
}

QVector<QPair<QString, QAction*>> Remote::entries() const {
    QVector<QPair<QString, QAction*>> out;
    const std::function<void(const QList<QAction*>&, const QString&)> walk = [&](const QList<QAction*>& l, const QString& at) {
        for (QAction* a : l) {
            if (a->isSeparator()) continue;
            if (a->menu()) walk(a->menu()->actions(), at + slug(a->text()) + '/');
            else out << qMakePair(at + slug(a->text()), a);
        }
    };
    walk(m_w->menuBar()->actions(), QString());
    return out;
}

QJsonObject Remote::question(QWidget* d) const {
    QJsonObject o = list(d);
    o["dialog"] = d->windowTitle();
    o["ok"] = true;
    if (auto* b = qobject_cast<QMessageBox*>(d)) {
        QStringList c;
        for (auto* x : b->buttons()) c << "dialog " + slug(x->text());
        const bool asks = b->icon() != QMessageBox::Information && b->icon() != QMessageBox::NoIcon;
        const QString t = plain(b->text()) + (b->informativeText().isEmpty() ? QString() : " " + plain(b->informativeText()));
        o = QJsonObject{{"ok", !asks}, {asks ? "error" : "text", t}, {"dialog", d->windowTitle()}, {"choices", QJsonArray::fromStringList(c)}};
    } else if (qobject_cast<QFileDialog*>(d)) {
        o = no("Which file or folder?", {"dialog PATH", "dialog close"});
        o["dialog"] = d->windowTitle();
    }
    return o;
}

QJsonObject Remote::state() const {
    MainWindow& w = *m_w;
    if (QWidget* d = QApplication::activeModalWidget()) return question(d);
    const bool in = w.m_stack->currentIndex() == 1;
    QJsonObject o{{"signed_in", in}, {"user", w.m_session->userName()}, {"connection", w.m_session->simulated() ? u("Simulator") : w.m_link->text()}, {"tristar", w.m_session->analyser() ? w.m_tsState->toolTip() : u("not connected")}, {"smartprep", w.m_session->degasser() ? w.m_spState->toolTip() : u("not connected")}, {"simulator", w.m_session->simulated()},
                  {"connection_error", w.m_connectError}, {"data_folder", w.m_session->dataRoot()}, {"runs_in_progress", w.runsInProgress()}};
    if (!in) return o;
    const int v = w.m_views->currentIndex();
    o["page"] = u(v == 0 ? "degas" : v == 1 ? "analysis" : "results");
    o["sample_in_results"] = w.m_res.name;
    o["result_tab"] = w.m_resTabs->checkedButton() ? slug(w.m_resTabs->checkedButton()->text()) : QString();
    QJsonArray st, pt;
    for (int i = 0; i < 6; ++i) st << QStringList{w.m_stTitle[i]->text(), w.m_stBadge[i]->text(), plain(w.m_stText[i]->text())}.join(" · ");
    for (int i = 0; i < 3; ++i) pt << QStringList{w.m_ptTitle[i]->text(), w.m_ptBadge[i]->text(), plain(w.m_ptText[i]->text())}.join(" · ");
    o["degas_stations"] = st, o["degas_station_selected"] = w.m_station + 1;
    o["analysis_ports"] = pt, o["analysis_port_selected"] = w.m_port + 1;
    return o;
}

QJsonObject Remote::target(QStringList a, const QString& cmd, const QString& end, QString* file) const {
    const bool replace = a.removeAll("--replace");
    const QString f = path(a.join(' '));
    if (QFileInfo(f).suffix().toLower() != end) return no("A file name that ends in ." + end, {cmd + " FILE." + end});
    if (QFileInfo(f).isDir()) return no("This is a folder: " + f);
    if (!replace && QFileInfo::exists(f)) return no(f + " exists. Replace it?", {cmd + ' ' + f + " --replace"});
    *file = f;
    return {};
}

Remote::~Remote() = default;
Remote::Remote(MainWindow* w) : QObject(w), m_w(w), m_watch(new QTimer(this)) {
    m_watch->setInterval(50);
    connect(m_watch, &QTimer::timeout, this, [this] {   // a dialog opened by the command that runs now: it is the answer
        if (m_pending.isEmpty()) return m_watch->stop();
        const auto p = m_pending.last();
        QWidget* d = QApplication::activeModalWidget();
        if (p->sent || !d || d == p->before) return;
        p->sent = true;
        if (p->to) p->to->write(QJsonDocument(question(d)).toJson(QJsonDocument::Compact) + '\n'), p->to->flush();
    });
    add("help", "[COMMAND]", "All commands", "help results", [this](const QStringList& a) {
        QJsonArray all;
        for (const Command& c : m_commands)
            if (a.isEmpty() || c.name == a[0]) all << QJsonObject{{"command", c.name}, {"arguments", c.args}, {"help", c.help}, {"example", "LibreSorbCLI --remote " + c.example}};
        return all.isEmpty() ? no("No command " + a[0], {"help"}) : ok({{"commands", all}});
    });
    add("state", "", "Page, user, connection, stations, ports, sample shown; an open dialog with its choices", "state", [this](const QStringList&) { return ok(state()); });
    add("dialog", "[NAME VALUE | BUTTON | PATH | TABLE ROW COLUMN VALUE | close]", "The open dialog or question: its settings and buttons; sets one; answers it", "dialog yes", [this](const QStringList& a) {
        QWidget* d = QApplication::activeModalWidget();
        if (!d) return no("No dialog is open.", {"state"});
        if (a.isEmpty()) return question(d);
        auto* f = qobject_cast<QFileDialog*>(d);
        if (a[0] == "close" || f) {
            later(300, [this] { return ok(state()); });
            const QString p = path(a.join(' '));
            QTimer::singleShot(0, d, [d, f, a, p] {
                if (a[0] == "close") return void(d->close());
                f->selectFile(p);
                QMetaObject::invokeMethod(f, "accept");
            });
            return QJsonObject();
        }
        return use("dialog", d, a);
    });
    add("login", "[NAME VALUE | BUTTON]", "The sign-in page: userlist NAME, then start; new-user; admin", "login userlist \"Guest\"", [this](const QStringList& a) {
        return m_w->m_stack->currentIndex() == 1 ? no("Signed in: " + m_w->m_session->userName(), {"signout"}) : use("login", m_w->m_login, a);
    });
    add("signout", "", "Signs out; runs go on", "signout", [this](const QStringList&) { m_w->signOut("signed out"); return ok(state()); });
    static const char* const pageHelp[] = {"The Degas page: its settings and buttons; sets one; presses a button; station 1 to 6",
                                           "The Analysis page: its settings and buttons; sets one; presses a button; port 1 to 3",
                                           "The Results page: samples, tabs, fit ranges (bet_from ...), overlays: compare NAME NAME ..."};
    static const char* const names[] = {"degas", "analysis", "results"};
    static const char* const args[] = {"[station N | NAME VALUE | BUTTON | stages ROW COLUMN VALUE]", "[port N | NAME VALUE | BUTTON]", "[NAME VALUE | BUTTON | compare NAME NAME ...]"};
    static const char* const examples[] = {"degas station 2", "analysis port 1", "results bet_from 0.05"};
    for (int i = 0; i < 3; ++i) add(names[i], args[i], pageHelp[i], examples[i], [this, i](const QStringList& a) {
        m_w->showView(i);
        if (i < 2 && a.value(0) == (i ? "port" : "station")) {
            const int n = a.value(1).toInt(), most = i ? 3 : 6;
            if (n < 1 || n > most) return no(u("%1: 1 to %2").arg(a[0]).arg(most));
            i ? m_w->selectPort(n - 1) : m_w->selectStation(n - 1);
            return ok(state());
        }
        if (i == 2 && a.value(0) == "compare") {
            QListWidget* l = m_w->m_results;
            QVector<int> rows;
            for (const QString& s : a.mid(1)) {
                const int k = find(texts(l), s);
                if (k < 0) return no("No sample, or more than one, begins with " + s, texts(l));
                rows << k;
            }
            if (rows.size() < 2 || rows.size() > 8) return no("compare: 2 to 8 samples", texts(l));
            l->setCurrentRow(rows[0], QItemSelectionModel::ClearAndSelect);
            for (int r : rows) l->item(r)->setSelected(true);
            return ok(list(m_w->m_views->widget(2)));
        }
        return use(u(names[i]), m_w->m_views->widget(i), a);
    });
    add("values", "", "The numbers of the result tab shown, the table under it, and the advice", "values", [this](const QStringList&) {
        if (m_w->m_res.id.isEmpty()) return no("No sample is shown.", {"open FILE", "results samples NAME"});
        const int tab = m_w->m_resTabs->checkedId();
        QJsonArray rows;
        for (const auto& r : m_w->resultRows(tab, true)) rows << QJsonObject{{"name", plain(r.first)}, {"value", plain(r.second)}};
        return ok({{"sample", m_w->m_res.name}, {"tab", slug(m_w->m_resTabs->checkedButton()->text())}, {"values", rows}, {"table", table(m_w->m_resTable)},
                   {"fit", plain(m_w->m_resFit->text())}, {"advice", plain(m_w->m_resAdvice->text())}});
    });
    add("open", "FILE", "Opens a sample file (.SMP, .XLS, .xlsx, .json)", "open sample.smp", [this](const QStringList& a) {
        const QString f = path(a.join(' '));
        if (!QFileInfo(f).isFile()) return no(a.isEmpty() ? u("Which file?") : "No such file: " + f, {"open FILE"});
        m_w->openSampleFile(f);
        return ok(state());
    });
    add("folder", "DIR", "Imports all sample files of a folder", "folder samples", [this](const QStringList& a) {
        const QString d = path(a.join(' '));
        if (a.isEmpty() || !QFileInfo(d).isDir()) return no("No such folder: " + d, {"folder DIR"});
        m_w->importFolder(d);
        return ok(state());
    });
    const auto out = [this](const char* n, const char* end, const char* help, void (MainWindow::*write)(const QString&)) {
        add(n, (u("FILE.") + end + " [--replace]").toUtf8().constData(), help, (u(n) + " result." + end).toUtf8().constData(), [this, n, end, write](const QStringList& a) {
            QString f;
            if (m_w->m_res.id.isEmpty()) return no("No sample is shown.", {"open FILE", "results samples NAME"});
            if (const auto e = target(a, n, end, &f); !e.isEmpty()) return e;
            const QDateTime from = QDateTime::currentDateTime().addSecs(-3);
            (m_w->*write)(f);
            return QFileInfo(f).size() > 0 && QFileInfo(f).lastModified() >= from ? ok({{"file", f}}) : no("Not written: " + f);
        });
    };
    out("export", "csv", "The results of the sample shown (CSV)", &MainWindow::exportCsvTo);
    out("report", "pdf", "The report of the sample shown, for printing (PDF)", &MainWindow::exportPdfTo);
    add("picture", "FILE.png [plot] [--replace]", "A picture of the window or the open dialog; plot: only the plot of the page", "picture window.png", [this](QStringList a) {
        QString f;
        const bool plot = a.removeAll("plot");
        if (const auto e = target(a, "picture", "png", &f); !e.isEmpty()) return e;
        QWidget* t = QApplication::activeModalWidget();
        const int v = m_w->m_views->currentIndex();
        if (!t) t = !plot ? static_cast<QWidget*>(m_w) : v == 0 ? m_w->m_degasPlot : v == 1 ? m_w->m_isoPlot : m_w->m_resPlot;
        return t->grab().save(f) ? ok({{"file", f}}) : no("Not saved: " + f);
    });
    add("calibration", "[FILE]", "The analyser's calibration file", "calibration tristar.cal", [this](const QStringList& a) {
        if (a.isEmpty()) return ok({{"calibration_file", m_w->setting("instruments/calibration").toString()}});
        if (!QFileInfo(path(a.join(' '))).isFile()) return no("No such file: " + path(a.join(' ')));
        m_w->useCalibration(path(a.join(' ')));
        return ok(state());
    });
    add("find-instrument", "", "Asks every serial port for a TriStar 3000 and a SmartPrep and connects; lists the ports and what answered", "find-instrument", [this](const QStringList&) {
        if (m_w->m_session->simulated()) return no("The simulator is chosen.", {"simulator off"});
        if (!m_w->instrumentAnswers()) m_w->connectAsked();
        QJsonObject o = state();
        o["serial_ports"] = QJsonArray::fromStringList(m_w->m_portAnswers);
        return ok(o);
    });
    add("disconnect", "", "Ends the connection; runs go on at the instruments", "disconnect", [this](const QStringList&) {
        if (m_w->m_session->simulated()) return no("The simulator is chosen.", {"simulator off"});
        if (!m_w->m_session->analyser() && !m_w->m_session->degasser()) return no("Not connected.", {"find-instrument"});
        m_w->disconnectAsked();
        return ok(state());
    });
    add("simulator", "on|off", "Instrument menu: Simulator (on) or TriStar 3000 + SmartPrep (off)", "simulator on", [this](const QStringList& a) {
        if (a.value(0) != "on" && a.value(0) != "off") return no("on or off?", {"simulator on", "simulator off"});
        if (!m_w->setSimulator(a[0] == "on")) return no("Not changed: the runs go on.", {"simulator " + a[0]});
        return ok(state());
    });
    add("menu", "[ENTRY]", "All menu entries; or carries one out", "menu settings/appearance/dark", [this](const QStringList& a) {
        QStringList n;
        QJsonArray all;
        for (const auto& e : entries()) n << e.first, all << QJsonObject{{"entry", e.first}, {"possible_now", e.second->isEnabled()}, {"ticked", e.second->isChecked()}};
        if (a.isEmpty()) return ok({{"entries", all}});
        const int k = find(n, a.join(' '));
        if (k < 0) return no("Which menu entry?", n);
        QAction* x = entries()[k].second;
        if (!x->isEnabled()) return no(n[k] + ": not possible now");
        const QString file = x->property("file").toString();
        if (!file.isEmpty()) return no(n[k] + ": needs a file name", {file});
        later(300, [this] { return ok(state()); });
        QTimer::singleShot(0, x, [x] { x->trigger(); });
        return QJsonObject();
    });
    add("problem", "[TEXT]", "Reports a problem: a note in the usage log for the administrator", "problem", [this](const QStringList& a) {
        if (!a.isEmpty()) return no("Send problem, then the text.", {"problem", "dialog text TEXT", "dialog ok"});
        m_w->reportProblem();
        return ok(state());
    });
    add("admin", "[TAB]", "The administration window (tab 1 is the first); only for the administrator", "admin 1", [this](const QStringList& a) {
        if (!m_w->m_session->isAdmin()) return no("Sign in as the administrator.", {"signout", "login admin"});
        m_w->openAdmin(std::max(0, a.value(0).toInt() - 1));
        return ok(state());
    });
    add("log", "", "What LibreSorb did, and the last bytes to and from the instruments", "log", [this](const QStringList&) {
        return ok({{"activity", value(m_w->m_activity)}, {"traffic", value(m_w->m_log)}});
    });
    add("wait", "[SECONDS]", "Until no run is in progress, 60 s at most unless given (280 max.)", "wait 120", [this](const QStringList& a) {
        bool good = true;
        const double s = a.isEmpty() ? 60 : a[0].toDouble(&good);
        if (!good || !(s >= 0 && s <= 280)) return no("Seconds: 0 to 280");
        const auto p = m_pending.last();
        p->sent = true;   // answered by the timer
        const QPointer<QLocalSocket> to = p->to;
        auto* t = new QTimer(this);
        const qint64 end = QDateTime::currentMSecsSinceEpoch() + qint64(s * 1000);
        connect(t, &QTimer::timeout, this, [this, t, to, end] {
            const int n = m_w->runsInProgress();
            const bool over = QDateTime::currentMSecsSinceEpoch() >= end;
            if (to && n && !over) return;
            t->deleteLater(), t->stop();
            if (to) to->write(QJsonDocument(n ? no(u("Runs still in progress: %1").arg(n), {"wait"}) : ok(state())).toJson(QJsonDocument::Compact) + '\n'), to->flush();
        });
        t->start(100);
        return QJsonObject();
    });
    add("quit", "", "Closes the program; asks when runs are in progress", "quit", [this](const QStringList&) {
        later(300, [this] { return ok(state()); });
        QTimer::singleShot(400, m_w, [this] { m_w->close(); });   // the answer first
        return QJsonObject();
    });
    bind();
}

void Remote::later(int ms, std::function<QJsonObject()> answer) {
    const auto p = m_pending.last();
    p->sent = true;
    const QPointer<QLocalSocket> to = p->to;
    QTimer::singleShot(ms, this, [to, answer] {
        if (to) to->write(QJsonDocument(answer()).toJson(QJsonDocument::Compact) + '\n'), to->flush();
    });
}

QJsonObject Remote::handle(const QJsonObject& q) {
    const QString n = q["cmd"].toString().toLower();
    QStringList a, names;
    for (const auto& v : q["args"].toArray()) a << v.toVariant().toString();
    const bool always = QStringList{"state", "help", "picture", "dialog", "log"}.contains(n);
    if (QWidget* d = QApplication::activeModalWidget(); d && !always) {
        QJsonObject o = question(d);
        o["ok"] = false, o["error"] = "A dialog is open: " + d->windowTitle() + ". Answer it first.";
        return o;
    }
    if (m_w->m_stack->currentIndex() != 1 && !always && n != "login" && n != "quit") return no("Nobody is signed in.", {"login"});
    m_w->m_lastInput = QDateTime::currentMSecsSinceEpoch();   // as a key or the mouse
    for (const Command& c : m_commands) {
        names << c.name;
        if (c.name != n) continue;
        m_cwd = q["cwd"].toString();
        return c.run(a);
    }
    return no(n.isEmpty() ? u("Which command?") : "No command " + n, names);
}

bool Remote::listen(QString* why) {
    const QString name = sorbSocketName();
    // the first window holds the lock as long as it lives: a busy one is not taken for a crashed one
    m_lock.reset(new QLockFile(QDir::temp().filePath(name + ".lock")));
    m_lock->setStaleLockTime(0);
    if (!m_lock->tryLock(0)) { *why = "Commands (LibreSorbCLI --remote) go to the window opened first"; return false; }
    QLocalServer::removeServer(name);   // left by a program that crashed
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(name)) { *why = "No commands from outside: " + m_server->errorString(); return false; }
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket* s = m_server->nextPendingConnection()) {
            s->setReadBufferSize(kLongest);
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            // queued: Qt sends no second readyRead while the first is handled, and a question keeps the first one waiting
            const QPointer<QLocalSocket> there = s;
            const auto now = [this, there] { if (there) read(there); };
            connect(s, &QLocalSocket::readyRead, this, now, Qt::QueuedConnection);
            QTimer::singleShot(0, this, now);
        }
    });
    return true;
}

void Remote::read(QLocalSocket* s) {
    const QPointer<QLocalSocket> there = s;
    const auto send = [&](const QJsonObject& o) { if (there) s->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'), s->flush(); };
    if (s->property("dropped").toBool()) { s->readAll(); return; }   // too long: said once, the rest is dropped
    if (s->bytesAvailable() >= kLongest && !s->canReadLine()) { s->setProperty("dropped", true), s->readAll(), send(no("The command is too long.")); return; }
    while (there && s->canReadLine()) {
        QJsonParseError e;
        const auto d = QJsonDocument::fromJson(s->readLine(), &e);
        if (!d.isObject()) { send(no("No JSON object: " + e.errorString())); continue; }
        const auto p = std::make_shared<Pending>();
        p->to = s, p->before = QApplication::activeModalWidget();
        m_pending << p;
        m_watch->start();
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)   // a file dialog that can be answered from outside
        const bool native = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
        QTimer::singleShot(400, this, [native] { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native); });
#endif
        const QJsonObject o = handle(d.object());
        m_pending.removeAll(p);
        if (!p->sent) send(o);
    }
}

void Remote::bind() {
    MainWindow& w = *m_w;
    const std::pair<QWidget*, const char*> own[] = {
        {w.m_dgSample, "earlier-sample"}, {w.m_dgPlanned, "planned-analysis"}, {w.m_dgMethod, "method"}, {w.m_dgName, "name"}, {w.m_dgMaterial, "material"}, {w.m_dgMass, "mass_g"},
        {w.m_dgStages, "stages"}, {w.m_dgDoneMass, "degassed_mass_g"}, {w.m_dgGasSet[0], "gas-while-heating"}, {w.m_dgGasSet[1], "gas-when-done"}, {w.m_degasPlot, "plot"},
        {w.m_steps, "steps"}, {w.m_anStepList, "run-steps"}, {w.m_anName, "name"}, {w.m_anSample, "sample"}, {w.m_anMethod, "method"}, {w.m_anMaterial, "material"},
        {w.m_anMassBefore, "mass_g"}, {w.m_anMassAfter, "degassed_mass_g"}, {w.m_isoPlot, "plot"},
        {w.m_search, "search"}, {w.m_everyone, "everyone"}, {w.m_results, "samples"}, {w.m_resMaterial, "material"}, {w.m_resPlot, "plot"}, {w.m_resTable, "table"}, {w.m_resLog, "sample-log"},
        {w.m_betLo, "bet_from"}, {w.m_betHi, "bet_to"}, {w.m_tCurve, "t_curve"}, {w.m_tLo, "t_from_A"}, {w.m_tHi, "t_to_A"}, {w.m_tpvAt, "tpv_at"}, {w.m_bjhBranch, "bjh_branch"},
        {w.m_bjhModel, "bjh_curve"}, {w.m_bjhLo, "bjh_from_nm"}, {w.m_bjhHi, "bjh_to_nm"}, {w.m_asCurve, "alpha_s_curve"}, {w.m_asLo, "alpha_s_from"}, {w.m_asHi, "alpha_s_to"},
        {w.m_dubKind, "dubinin"}, {w.m_dubLo, "dubinin_from"}, {w.m_dubHi, "dubinin_to"}, {w.m_dubBeta, "dubinin_beta"}, {w.m_daOpt, "astakhov_optimise"}, {w.m_daExp, "astakhov_exponent"},
        {w.m_mpCurve, "mp_curve"}, {w.m_mpHi, "mp_to"}, {w.m_nldftKernel, "nldft_kernel"}, {w.m_nldftBranch, "nldft_branch"}, {w.m_fRef, "f_ratio_reference"}};
    for (const auto& x : own) if (x.first) x.first->setProperty("field", u(x.second));
    const auto scope = [this](const QString& c, QWidget* s) { for (const Named& x : controls(s, true)) if (!x.name.isEmpty()) x.w->setProperty("command", c + ' ' + x.name); };
    scope("degas", w.m_views->widget(0)), scope("analysis", w.m_views->widget(1)), scope("results", w.m_views->widget(2)), scope("login", w.m_login);
    const std::pair<QWidget*, const char*> other[] = {{w.m_connect, "find-instrument"}, {w.m_instrument, "simulator"}, {w.m_userChip, "signout"}, {w.m_viewGroup->button(0), "degas"}, {w.m_viewGroup->button(1), "analysis"},
        {w.m_viewGroup->button(2), "results"}, {w.m_activity, "log"}, {w.m_log, "log"}};
    for (const auto& x : other) if (x.first) x.first->setProperty("command", u(x.second));
    for (auto* b : w.m_logDock->titleBarWidget()->findChildren<QPushButton*>()) b->setProperty("command", "menu instrument/traffic-log");
    const std::pair<const char*, const char*> files[] = {{"open-sample-files", "open FILE"}, {"import-a-folder", "folder DIR"}, {"export-csv", "export FILE.csv"}, {"export-results", "export FILE.csv"},
        {"export-pdf", "report FILE.pdf"}, {"export-report", "report FILE.pdf"}, {"calibration-file", "calibration FILE"}};
    for (const auto& f : files) {
        for (const Named& x : controls(w.m_views, true)) if (qobject_cast<QAbstractButton*>(x.w) && x.name.startsWith(u(f.first))) x.w->setProperty("file", u(f.second));
        for (const auto& e : entries()) if (e.first.section('/', -1).startsWith(u(f.first))) e.second->setProperty("file", u(f.second));
    }
    for (const auto& e : entries()) e.second->setProperty("command", "menu " + e.first);
}

QStringList Remote::unnamed(QWidget* d) const {
    static const QRegularExpression numbered(u("^value(-|$)|-value-\\d+$"));
    QStringList out;
    for (const Named& x : controls(d))
        if (x.name.isEmpty() || x.name.contains(numbered)) out << d->windowTitle() + ": " + u(x.w->metaObject()->className()) + ' ' + x.name + ' ' + x.w->toolTip();
    return out;
}

QStringList Remote::uncovered() {
    bind();
    QStringList out, names, seen;
    for (const Command& c : m_commands) names << c.name;
    for (const Named& x : controls(m_w, true))
        if (!names.contains(x.w->property("command").toString().section(' ', 0, 0))) out << u(x.w->metaObject()->className()) + ' ' + x.name + ' ' + x.w->toolTip();
    for (const auto& e : entries()) { if (seen.contains(e.first) || e.first.endsWith('/')) out << "Menu entry " + e.first; seen << e.first; }
    return out;
}
