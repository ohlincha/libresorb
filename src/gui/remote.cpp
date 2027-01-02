#include "gui/remote.h"

#include "core/clinumber.h"
#include "core/report.h"
#include "core/session.h"
#include "core/users.h"
#include "gui/loginpage.h"
#include "gui/mainwindow.h"
#include "gui/instrumentmenu.h"
#include "gui/plot.h"
#include "gui/remoteclient.h"
#include "gui/theme.h"

#include <QBuffer>
#include <QRegularExpression>
#include <QJsonParseError>
#include <QLocalServer>
#include <QLocalSocket>
#include <QThread>
#include <QtWidgets>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifndef Q_OS_WIN
namespace {
// the umask, read once when the program starts (before any thread): changing it later, even for a moment, would affect
// files other threads create meanwhile
const mode_t kUmask = [] { const mode_t m = ::umask(0); ::umask(m); return m; }();
}
#endif

namespace {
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
void send(QLocalSocket* s, const QJsonObject& o) { s->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'), s->flush(); }
}  // namespace

#ifndef Q_OS_WIN
static bool writeAll(int fd, const QByteArray &data) {
    for (qint64 at = 0; at < data.size();) {
        const ssize_t n = ::write(fd, data.constData() + at, size_t(data.size() - at));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        at += n;
    }
    return ::fsync(fd) == 0;
}
#endif

// The data go into a file made new beside f (never through a link: O_EXCL | O_NOFOLLOW), written through the descriptor it
// was made with, and that file is then put at f's name. replace: rename(2), which replaces a link at f, never follows it.
// Else link(2), which fails when the name is taken (also by a link); where there are no hard links (a FAT stick) the data
// are written into f made new (O_EXCL: also refused when a link is there).
// In a folder others may write to, another program could put its own file at the temporary name before it is moved: after
// the move the file at f must be the very file written (same device and inode; on Windows same volume and file index),
// else nothing is removed and the answer says so.
bool Remote::place(const QString &f, bool replace, const QByteArray &data, QString *why) {
    const QFileInfo fi(f);
    const QString stem = fi.absolutePath() + u("/.") + fi.fileName() + QLatin1Char('.');
    const auto exists = [&] { *why = u("%1 exists. Replace it?").arg(f); return false; };
    const auto changed = [&] { *why = u("Not written: the file was changed by another program"); return false; };
#ifdef Q_OS_WIN
    // MoveFileEx puts the file made here at the name; with REPLACE_EXISTING a link there is replaced itself, not its target.
    // The file is made with our own handle (CREATE_NEW: never an existing name) and that handle is closed before the move:
    // Qt's QTemporaryFile keeps its handle open without FILE_SHARE_DELETE, and MoveFileEx then fails
    const std::wstring to = QDir::toNativeSeparators(f).toStdWString();
    std::wstring at;
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 100 && h == INVALID_HANDLE_VALUE; ++i) {
        at = QDir::toNativeSeparators(stem + QString::number((quint64(QRandomGenerator::global()->generate()) << 32 | QRandomGenerator::global()->generate()), 36)).toStdWString();
        h = CreateFileW(at.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS) break;
    }
    if (h == INVALID_HANDLE_VALUE) return *why = u("Not written: ") + f, false;
    bool written = true;
    for (qint64 done = 0; written && done < data.size();) {
        DWORD n = 0;
        const DWORD part = DWORD(std::min<qint64>(data.size() - done, qint64(1) << 24));
        written = WriteFile(h, data.constData() + done, part, &n, nullptr) && n > 0;
        done += n;
    }
    written = written && FlushFileBuffers(h);
    BY_HANDLE_FILE_INFORMATION mine{};   // which file it is: compared with the one at the name after the move
    written = written && GetFileInformationByHandle(h, &mine);
    written = CloseHandle(h) && written;   // closed before the move, also when writing failed
    if (!written) { DeleteFileW(at.c_str()); return *why = u("Not written: ") + f, false; }
    if (MoveFileExW(at.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0))) {
        // the name itself (a link there is not followed), opened for its attributes only: no other program is kept out
        const HANDLE t = CreateFileW(to.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        BY_HANDLE_FILE_INFORMATION now{};
        const bool same = t != INVALID_HANDLE_VALUE && GetFileInformationByHandle(t, &now) && now.dwVolumeSerialNumber == mine.dwVolumeSerialNumber &&
                          now.nFileIndexHigh == mine.nFileIndexHigh && now.nFileIndexLow == mine.nFileIndexLow;
        if (t != INVALID_HANDLE_VALUE) CloseHandle(t);
        return same || changed();
    }
    const DWORD e = GetLastError();
    DeleteFileW(at.c_str());
    if (!replace && (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS)) return exists();
    *why = u("Not written: ") + f;
    return false;
#else
    // is the file at the name p still the one open as s (compared by device and inode; a link at p is not followed)?
    const auto same = [](const QByteArray &p, const struct stat &s) { struct stat now; return ::lstat(p.constData(), &now) == 0 && now.st_dev == s.st_dev && now.st_ino == s.st_ino; };
    QByteArray at;
    int fd = -1;
    for (int i = 0; i < 100 && fd < 0; ++i) {
        at = QFile::encodeName(stem + QString::number((quint64(QRandomGenerator::global()->generate()) << 32 | QRandomGenerator::global()->generate()), 36));
        fd = ::open(at.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);   // nobody else reads it while written
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd < 0) return *why = QString::fromLocal8Bit(std::strerror(errno)), false;
    struct stat mine;   // the file written: kept open until it is known to be at f
    if (::fstat(fd, &mine) != 0) { const int e = errno; ::close(fd), ::unlink(at.constData()); return *why = QString::fromLocal8Bit(std::strerror(e)), false; }
    const QByteArray to = QFile::encodeName(f);
    // the mode it gets: that of the file replaced (a private file stays private), else the usual one (0666 less the umask)
    mode_t mode = 0;
    struct stat old;
    if (replace && ::lstat(to.constData(), &old) == 0 && S_ISREG(old.st_mode)) mode = old.st_mode & 07777;
    else mode = 0666 & ~kUmask;
    // a drive without modes (FAT, exFAT, some network drives) refuses fchmod: the file is written all the same
    const auto modeSet = [&] { return ::fchmod(fd, mode) == 0 || errno == EPERM || errno == EOPNOTSUPP || errno == ENOTSUP || errno == ENOSYS; };
    const bool written = writeAll(fd, data) && modeSet();
    bool done = false;
    int err = 0;
    if (written) {
        done = (replace ? ::rename(at.constData(), to.constData()) : ::link(at.constData(), to.constData())) == 0;
        err = errno;
    }
    if (done) {
        const bool ours = same(to, mine);
        if (!replace && same(at, mine)) ::unlink(at.constData());   // the second name, only while it is still the file written (renamed: gone already)
        ::close(fd);
        return ours || changed();   // another file at f: it is left as it is, and so is the temporary name
    }
    if (same(at, mine)) ::unlink(at.constData());   // only the file written, never one put there by another program
    ::close(fd);
    if (!written) return *why = u("Not written: ") + f, false;
    if (err == EEXIST) return exists();
    if (replace) return *why = QString::fromLocal8Bit(std::strerror(err)), false;
    // only where the drive has no hard links; any other failure of link(2) is said as it is
    if (err != EPERM && err != ENOTSUP && err != EOPNOTSUPP && err != ENOSYS && err != EXDEV && err != EMLINK) return *why = QString::fromLocal8Bit(std::strerror(err)), false;
    const int out = ::open(to.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
    if (out < 0) return errno == EEXIST ? exists() : (*why = QString::fromLocal8Bit(std::strerror(errno)), false);
    struct stat made;
    const bool known = ::fstat(out, &made) == 0;
    done = known && writeAll(out, data);
    // a failed write: f removed only while it is still the file made here (another program may have put its own there)
    if (!done && known && same(to, made)) ::unlink(to.constData());
    const bool ours = done && same(to, made);
    ::close(out);
    if (!done) return *why = u("Not written: ") + f, false;
    return ours || changed();
#endif
}
void Remote::add(const char* n, const char* args, const char* help, const char* example, Run run) { m_commands << Command{u(n), u(args), u(help), u(example), std::move(run)}; }
QString Remote::path(const QString& p) const { return p.isEmpty() ? p : QDir::cleanPath(QDir(m_cwd.isEmpty() ? QDir::currentPath() : m_cwd).absoluteFilePath(p)); }
QString Remote::socketName() { return sorbSocketName(); }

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

// The text a numeric line edit (one with a validator: the masses) takes for t: t itself, or the number written with a point
// when only that passes the validator ("2,5e-1" as 0.25). Empty: nothing in it. *why is set when t is refused.
static QString numericText(const QString& what, const QLineEdit* e, const QString& t, QString* why) {
    if (t.trimmed().isEmpty()) return QString();   // cleared ("not weighed")
    double v = 0;
    if (!clinum::parseNumber(t, &v)) return *why = clinum::unreadable(what, t), QString();
    for (QString x : {t.trimmed(), clinum::exact(v)}) {
        int at = 0;
        if (e->validator()->validate(x, at) == QValidator::Acceptable) return x;
    }
    *why = u("%1: \"%2\" is not possible here").arg(what, t);
    return QString();
}

// Whether t is a value w can take (numbers, on/off), without setting anything: checked before a command does anything.
QJsonObject Remote::check(const QString& what, QWidget* w, const QString& t) const {
    double v = 0;
    bool ambiguous = false;   // numbers as on the command line: "2,5" is 2.5, "2,500" is refused as ambiguous
    const bool good = clinum::parseNumber(t, &v, &ambiguous);
    const bool numeric = qobject_cast<QAbstractSpinBox*>(w) || (qobject_cast<QLineEdit*>(w) && qobject_cast<QLineEdit*>(w)->validator());
    if (ambiguous && numeric) return no(clinum::unreadable(what, t));
    if (auto* d = qobject_cast<QDoubleSpinBox*>(w)) {
        if (!good || v < d->minimum() || v > d->maximum()) return no(u("%1: a number from %2 to %3%4").arg(what).arg(d->minimum()).arg(d->maximum()).arg(d->suffix()));
    } else if (auto* s = qobject_cast<QSpinBox*>(w)) {
        if (!good || v != std::floor(v) || v < s->minimum() || v > s->maximum()) return no(u("%1: a whole number from %2 to %3%4").arg(what).arg(s->minimum()).arg(s->maximum()).arg(s->suffix()));
    } else if (qobject_cast<QCheckBox*>(w)) {
        if (t != "on" && t != "off") return no(what + ": on or off", {"on", "off"});
    } else if (auto* e = qobject_cast<QLineEdit*>(w); e && e->validator() && !e->isReadOnly()) {
        QString why;
        numericText(what, e, t, &why);
        if (!why.isEmpty()) return no(why);
    }
    return {};
}

// A cell of a table: a number in a cell that holds a number (the degas stages) is read as on the command line.
static QJsonObject cellCheck(const QString& what, const QTableWidget* t, int r, int c, const QString& v) {
    double x = 0;
    const QTableWidgetItem* it = t->item(r, c);
    if (v == "select" || !it || !(it->flags() & Qt::ItemIsEditable) || t->editTriggers() == QAbstractItemView::NoEditTriggers) return {};
    if (!clinum::parseNumber(it->text(), &x)) return {};
    QString why;
    return clinum::number(what, v, &x, &why) ? QJsonObject() : no(why);
}

QJsonObject Remote::put(const QString& what, QWidget* w, const QString& t) const {   // as if typed. Empty: done
    if (!w->isEnabled()) return no(what + ": not possible now");
    if (const QJsonObject e = check(what, w, t); !e.isEmpty()) return e;
    double v = 0;
    clinum::parseNumber(t, &v);
    if (auto* d = qobject_cast<QDoubleSpinBox*>(w)) {
        d->setValue(v), emit d->editingFinished();
    } else if (auto* s = qobject_cast<QSpinBox*>(w)) {
        s->setValue(int(v)), emit s->editingFinished();
    } else if (auto* c = qobject_cast<QCheckBox*>(w)) {
        if (c->isChecked() != (t == "on")) c->click();
    } else if (auto* b = qobject_cast<QComboBox*>(w)) {
        const int k = find(texts(b), t);
        if (k < 0 && !b->isEditable()) return no(what + ": one of the choices", texts(b));
        if (k < 0) { b->setEditText(t); if (b->lineEdit()) emit b->lineEdit()->editingFinished(); }
        else b->setCurrentIndex(k), emit b->activated(k);
    } else if (auto* e = qobject_cast<QLineEdit*>(w)) {
        if (e->isReadOnly()) return no(what + ": read only");
        QString why;
        const QString x = e->validator() ? numericText(what, e, t, &why) : t;
        e->setText(x), emit e->textEdited(x), emit e->editingFinished();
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

// ROW COLUMN of a table (counted from 1) as indexes.
QJsonObject Remote::cell(const QString& name, const QTableWidget* t, const QStringList& a, int* r, int* c) const {
    QString why;
    if (a.size() < 3 || !clinum::integer(name, a[0], r, &why, 1, t->rowCount()) || !clinum::integer(name, a[1], c, &why, 1, t->columnCount())) {
        if (why.contains(u("ambiguous"))) return no(why);   // "stages: "1,000" is ambiguous: write 1 or 1000"
        return no(u("%1 ROW COLUMN VALUE: row 1 to %2, column 1 to %3").arg(name).arg(t->rowCount()).arg(t->columnCount()));
    }
    --*r, --*c;
    return {};
}

// NAME VALUE (or TABLE ROW COLUMN VALUE) in scope: the value checked, before anything is done (a page shown, a value set).
// A name not found, or a control that is not set by a number or on/off, is left to use().
QJsonObject Remote::valueCheck(QWidget* scope, const QStringList& a) const {
    if (a.size() < 2) return {};
    QStringList names;
    const auto all = controls(scope);
    for (const Named& x : all) names << x.name;
    const int k = find(names, a[0]);
    if (k < 0) return {};
    QWidget* w = all[k].w;
    if (qobject_cast<QAbstractButton*>(w) && !qobject_cast<QCheckBox*>(w)) return {};
    if (auto* t = qobject_cast<QTableWidget*>(w)) {
        int r = 0, c = 0;
        if (const QJsonObject e = cell(names[k], t, a.mid(1), &r, &c); !e.isEmpty()) return e;
        if (t->cellWidget(r, c)) return check(names[k], t->cellWidget(r, c), QStringList(a.mid(3)).join(' '));
        return cellCheck(names[k], t, r, c, QStringList(a.mid(3)).join(' '));
    }
    return check(names[k], w, QStringList(a.mid(1)).join(' '));
}

// COMMAND: all settings and buttons of a page or dialog. COMMAND NAME VALUE: sets. COMMAND BUTTON: presses it.
// COMMAND TABLE ROW COLUMN VALUE: a cell (counted from 1). What changes anything is carried out as an act: it may ask.
QJsonObject Remote::use(const QString& command, QWidget* scope, QStringList a) {
    if (a.isEmpty()) return ok(list(scope));
    const QString n = a.takeFirst();
    QStringList names;
    const auto all = controls(scope);
    for (const Named& x : all) names << x.name;
    const int k = find(names, n);
    if (k < 0) return no(command + ": no setting or button " + n, names);
    QPointer<QWidget> w = all[k].w;
    const QString name = names[k];
    if (auto* b = qobject_cast<QAbstractButton*>(w.data()); b && !qobject_cast<QCheckBox*>(b)) {
        if (!a.isEmpty()) return no(name + ": a button takes no value");
        if (!b->isEnabled()) return no(name + ": not possible now" + (b->toolTip().isEmpty() ? QString() : ". " + plain(b->toolTip())));
        const QString file = b->property("file").toString();
        if (!file.isEmpty()) return no(name + ": needs a file name", {file});
        return act([w, name] {   // as it is now: hidden meanwhile (another page, signed out) or no longer possible
            auto* x = qobject_cast<QAbstractButton*>(w.data());
            if (!x || !x->isVisibleTo(x->window())) return no(name + ": gone");
            if (!x->isEnabled()) return no(name + ": not possible now" + (x->toolTip().isEmpty() ? QString() : ". " + plain(x->toolTip())));
            x->click();
            return QJsonObject();
        });
    }
    if (a.isEmpty()) return ok({{name, value(w)}, {"choices", QJsonArray::fromStringList(texts(w))}});
    if (const QJsonObject e = valueCheck(scope, QStringList(n) + a); !e.isEmpty()) return e;
    const QPointer<QWidget> where = scope;
    return act([this, w, where, name, a] {
        if (!w || !where) return no(name + ": gone");
        if (auto* t = qobject_cast<QTableWidget*>(w.data())) {
            int r = 0, c = 0;
            if (const QJsonObject e = cell(name, t, a, &r, &c); !e.isEmpty()) return e;
            t->setCurrentCell(r, c);
            const QString v = QStringList(a.mid(2)).join(' ');
            if (QWidget* in = t->cellWidget(r, c)) { if (const auto e = put(name, in, v); !e.isEmpty()) return e; }
            else if (v == "select") emit t->cellClicked(r, c);
            else if (!t->item(r, c) || !(t->item(r, c)->flags() & Qt::ItemIsEditable) || t->editTriggers() == QAbstractItemView::NoEditTriggers) return no(name + ": this cell is shown only; \"select\" selects its row", {"select"});
            else if (const QJsonObject e = cellCheck(name, t, r, c, v); !e.isEmpty()) return e;
            else t->item(r, c)->setText(v);
        } else if (const auto e = put(name, w, a.join(' ')); !e.isEmpty()) return e;
        return where ? ok(list(where)) : ok(state());
    });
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
    if (QWidget* d = QApplication::activeModalWidget()) {
        QJsonObject o = question(d);
        if (closing()) o["closing"] = true;
        return o;
    }
    const bool in = w.m_stack->currentIndex() == 1;
    QJsonObject o{{"signed_in", in}, {"user", w.m_session->userName()}, {"connection", w.m_session->simulated() ? u("Simulator") : w.m_link->text()}, {"tristar", w.m_session->analyser() ? w.m_tsState->toolTip() : u("not connected")}, {"smartprep", w.m_session->degasser() ? w.m_spState->toolTip() : u("not connected")}, {"simulator", w.m_session->simulated()},
                  {"connection_error", w.m_connectError}, {"data_folder", w.m_session->dataRoot()}, {"runs_in_progress", w.runsInProgress()}, {"busy", running()}};
    if (closing()) o["closing"] = true;
    if (!m_quitWhy.isEmpty()) o["quit"] = m_quitWhy;
    if (!in) return o;
    const int v = w.m_views->currentIndex();
    o["page"] = u(v == 0 ? "degas" : v == 1 ? "analysis" : "results");
    o["sample_in_results"] = w.m_res.name;
    o["result_tab"] = w.m_resTabs->checkedButton() ? slug(w.m_resTabs->checkedButton()->text()) : QString();
    QJsonArray st, pt;
    for (int i = 0; i < 6; ++i) st << QStringList{w.m_stTitle[i]->text(), w.m_stBadge[i]->text(), plain(w.m_stText[i]->text())}.join(u(" · "));
    for (int i = 0; i < 3; ++i) pt << QStringList{w.m_ptTitle[i]->text(), w.m_ptBadge[i]->text(), plain(w.m_ptText[i]->text())}.join(u(" · "));
    o["degas_stations"] = st, o["degas_station_selected"] = w.m_station + 1;
    o["analysis_ports"] = pt, o["analysis_port_selected"] = w.m_port + 1;
    return o;
}

QJsonObject Remote::target(QStringList a, const QString& cmd, const QString& end, QString* file, bool* replace_) const {
    const bool replace = a.removeAll("--replace");
    *replace_ = replace;
    const QString f = path(a.join(' '));
    if (f.isEmpty() || QFileInfo(f).suffix().toLower() != end) return no("A file name that ends in ." + end, {cmd + " FILE." + end});
    if (QFileInfo(f).isDir()) return no("This is a folder: " + f);
    if (QFileInfo(f).isSymLink()) return no("This is a link to another file: " + f + ". Give the file itself.");
    if (!replace && QFileInfo::exists(f)) return no(f + " exists. Replace it?", {cmd + ' ' + f + " --replace"});
    *file = f;
    return {};
}

QJsonObject Remote::write(const QString& cmd, const QString& f, bool replace, const QByteArray& data) {
    QString why;
    if (data.isEmpty()) return no("Not saved: " + f);
    if (!place(f, replace, data, &why)) return why.endsWith('?') ? no(why, {cmd + ' ' + f + " --replace"}) : no("Not saved: " + why);
    return ok({{"file", f}});
}

Remote::Remote(MainWindow* w) : QObject(w), m_w(w) {
    m_watch.setInterval(50);
    connect(&m_watch, &QTimer::timeout, this, &Remote::settle);
    m_waitTimer.setSingleShot(true);
    m_waitTimer.setTimerType(Qt::PreciseTimer);   // a coarse timer may fire early (then set again) or up to 5 % late
    connect(&m_waitTimer, &QTimer::timeout, this, &Remote::answerWaiting);
    m_runsTimer.setInterval(250);
    connect(&m_runsTimer, &QTimer::timeout, this, [this] { if (!running()) answerWaiting(); });
    qApp->installEventFilter(this);   // the modal dialogs shown: busy()
    add("help", "[COMMAND]", "All commands", "help results", [this](const QStringList& a) {
        QJsonArray all;
        for (const Command& c : m_commands)
            if (a.isEmpty() || c.name == a[0]) all << QJsonObject{{"command", c.name}, {"arguments", c.args}, {"help", c.help}, {"example", "LibreSorbCLI --remote " + c.example}};
        return all.isEmpty() ? no("No command " + a[0], {"help"}) : ok({{"commands", all}});
    });
    add("state", "", "Page, user, connection, stations, ports, sample shown, runs in progress (busy); an open dialog with its choices", "state", [this](const QStringList&) { return ok(state()); });
    add("dialog", "[NAME VALUE | BUTTON | PATH | TABLE ROW COLUMN VALUE | close]", "The open dialog or question: its settings and buttons; sets one; answers it", "dialog yes", [this](const QStringList& a) {
        QWidget* d = QApplication::activeModalWidget();
        if (!d) return no("No dialog is open.", {"state"});
        if (a.isEmpty()) return question(d);
        // the progress of a folder import: close is its Stop. Not as an act (the import is one under way); it answers itself
        if (auto* pd = qobject_cast<QProgressDialog*>(d); pd && a.size() == 1 && a[0] == "close") {
            QMetaObject::invokeMethod(pd, "cancel", Qt::QueuedConnection);
            return ok(state());
        }
        auto* f = qobject_cast<QFileDialog*>(d);
        if (a[0] == "close" || f) {
            const QString p = path(a.join(' '));
            const QPointer<QWidget> dd = d;
            const bool closing = a[0] == "close";
            return act([dd, closing, p] {
                if (!dd) return QJsonObject();
                if (closing) dd->close();
                else if (auto* fd = qobject_cast<QFileDialog*>(dd.data())) fd->selectFile(p), QMetaObject::invokeMethod(fd, "accept");
                return QJsonObject();
            });
        }
        return use("dialog", d, a);
    });
    add("login", "[NAME VALUE | BUTTON]", "The sign-in page: userlist NAME, then start; new-user; admin", "login userlist \"Guest\"", [this](const QStringList& a) {
        return m_w->m_stack->currentIndex() == 1 ? no("Signed in: " + m_w->m_session->userName(), {"signout"}) : use("login", m_w->m_login, a);
    });
    add("signout", "", "Signs out; runs go on", "signout", [this](const QStringList&) { return act([this] { m_w->signOut("signed out"); return QJsonObject(); }); });
    static const char* const pageHelp[] = {"The Degas page: its settings and buttons; sets one; presses a button; station 1 to 6",
                                           "The Analysis page: its settings and buttons; sets one; presses a button; port 1 to 3",
                                           "The Results page: samples, tabs, fit ranges (bet_from ...), analyses (bet, bjh, nldft ...), overlays: compare NAME NAME ..."};
    static const char* const names[] = {"degas", "analysis", "results"};
    static const char* const args[] = {"[station N | NAME VALUE | BUTTON | stages ROW COLUMN VALUE]", "[port N | NAME VALUE | BUTTON]", "[NAME VALUE | BUTTON | compare NAME NAME ...]"};
    static const char* const examples[] = {"degas station 2", "analysis port 1", "results bet_from 0.05"};
    for (int i = 0; i < 3; ++i) add(names[i], args[i], pageHelp[i], examples[i], [this, i](const QStringList& a) {
        // every value checked before the page is shown (showing another page and coming back fills the form anew: entries lost)
        int n = 0;
        const bool choose = i < 2 && a.value(0) == (i ? "port" : "station");
        if (choose) {
            QString why;
            if (!clinum::integer(a[0], a.value(1), &n, &why, 1, i ? 3 : 6)) return no(why);
        } else if (const QJsonObject e = valueCheck(m_w->m_views->widget(i), a); !e.isEmpty()) return e;
        if (m_w->m_views->currentIndex() != i) m_w->showView(i);   // (showing it again would fill its form anew: entries lost)
        if (choose) {
            return act([this, i, n] { i ? m_w->selectPort(n - 1) : m_w->selectStation(n - 1); return QJsonObject(); });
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
            return act([this, rows] {
                QListWidget* l = m_w->m_results;
                // every line given (in the order given, not sorted): the list may have become shorter meanwhile
                if (std::any_of(rows.begin(), rows.end(), [l](int r) { return r < 0 || r >= l->count(); })) return no("The list of samples changed.", {"results"});
                l->setCurrentRow(rows[0], QItemSelectionModel::ClearAndSelect);
                for (int r : rows) l->item(r)->setSelected(true);
                return ok(list(m_w->m_views->widget(2)));
            });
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
    add("open", "FILE [--amount-unit cm3/g|mmol/g|mol/kg|mg/g] [--pressure-unit p/p0|mmHg|kPa|bar]",
        "Opens a sample file (.SMP, .XLS, .xlsx, .json, CSV or text, AIF). A unit the file does not name: the option, else cm³/g STP and P/P₀ (in notes)",
        "open isotherm.csv --amount-unit mmol/g", [this](const QStringList& a0) {
        QStringList a = a0;
        sorb::ReadChoices c;
        for (const QString opt : {QStringLiteral("--amount-unit"), QStringLiteral("--pressure-unit")}) {
            const int k = int(a.indexOf(opt));
            if (k < 0) continue;
            const QString v = a.value(k + 1);
            const bool amount = opt == QLatin1String("--amount-unit");
            if (amount ? !sorb::amountUnitFromText(v, &c.amount) : !sorb::pressureKindFromText(v, &c.pressure))
                return no(opt + ": " + (v.isEmpty() ? QStringLiteral("the value is missing") : v + QStringLiteral(" is not known")) +
                              (amount ? ". cm3/g, mmol/g, mol/kg or mg/g." : ". p/p0, mmHg, kPa or bar."), {"open FILE " + opt + (amount ? " mmol/g" : " p/p0")});
            for (int n = std::min(2, int(a.size()) - k); n > 0; --n) a.removeAt(k);   // (Qt 5.6 for XP has no remove(i, n))
        }
        const QString f = path(a.join(' '));
        if (!QFileInfo(f).isFile()) return no(a.isEmpty() ? u("Which file?") : "No such file: " + f, {"open FILE"});
        return act([this, f, c] {
            QStringList notes = m_w->openSampleFiles({f}, c);
            for (const QString& n : notes)
                if (n.startsWith(QLatin1String("not opened: "))) return no(n.mid(12), {"open FILE"});
            QJsonObject o = state();
            if (!notes.isEmpty()) o["notes"] = QJsonArray::fromStringList(notes);
            return ok(o);
        });
    });
    add("folder", "DIR", "Imports all sample files of a folder", "folder samples", [this](const QStringList& a) {
        const QString d = path(a.join(' '));
        if (a.isEmpty() || !QFileInfo(d).isDir()) return no("No such folder: " + d, {"folder DIR"});
        return act([this, d] { m_w->importFolder(d); return QJsonObject(); });
    });
    add("export", "FILE.csv [--replace]", "The results of the sample shown (CSV)", "export result.csv", [this](const QStringList& a) {
        QString f;
        bool replace = false;
        if (m_w->m_res.id.isEmpty()) return no("No sample is shown.", {"open FILE", "results samples NAME"});
        if (const auto e = target(a, "export", "csv", &f, &replace); !e.isEmpty()) return e;
        return write("export", f, replace, reportCsv(m_w->m_res, computeReport(m_w->m_res)));
    });
    add("report", "FILE.pdf [--replace]", "The report of the sample shown, for printing (PDF)", "report result.pdf", [this](const QStringList& a) {
        QString f;
        bool replace = false;
        if (m_w->m_res.id.isEmpty()) return no("No sample is shown.", {"open FILE", "results samples NAME"});
        if (const auto e = target(a, "report", "pdf", &f, &replace); !e.isEmpty()) return e;
        return write("report", f, replace, m_w->pdfReport());
    });
    add("picture", "FILE.png [plot] [--replace]", "A picture of the window or the open dialog; plot: only the plot of the page", "picture window.png", [this](QStringList a) {
        QString f;
        bool replace = false;
        const bool plot = a.removeAll("plot");
        if (const auto e = target(a, "picture", "png", &f, &replace); !e.isEmpty()) return e;
        QWidget* t = QApplication::activeModalWidget();
        const int v = m_w->m_views->currentIndex();
        if (!t) t = !plot ? static_cast<QWidget*>(m_w) : v == 0 ? static_cast<QWidget*>(m_w->m_degasPlot) : v == 1 ? static_cast<QWidget*>(m_w->m_isoPlot) : static_cast<QWidget*>(m_w->m_resPlot);
        QByteArray png;
        QBuffer buffer(&png);
        if (!buffer.open(QIODevice::WriteOnly) || !t->grab().save(&buffer, "PNG")) return no("Not saved: " + f);
        return write("picture", f, replace, png);
    });
    add("calibration", "[FILE]", "The analyser's calibration file", "calibration tristar.cal", [this](const QStringList& a) {
        if (a.isEmpty()) return ok({{"calibration_file", m_w->setting("instruments/calibration").toString()}});
        const QString f = path(a.join(' '));
        if (!QFileInfo(f).isFile()) return no("No such file: " + f);
        return act([this, f] { m_w->useCalibration(f); return QJsonObject(); });
    });
    add("find-instrument", "", "Asks every serial port for a TriStar 3000 and a SmartPrep and connects; lists the ports and what answered", "find-instrument", [this](const QStringList&) {
        if (m_w->m_session->simulated()) return no("The simulator is chosen.", {"simulator off"});
        return act([this] {
            if (!m_w->instrumentAnswers()) m_w->connectAsked();
            QJsonObject o = state();
            o["serial_ports"] = QJsonArray::fromStringList(m_w->m_portAnswers);
            return ok(o);
        });
    });
    add("disconnect", "", "Ends the connection; runs go on at the instruments", "disconnect", [this](const QStringList&) {
        if (m_w->m_session->simulated()) return no("The simulator is chosen.", {"simulator off"});
        if (!m_w->m_session->analyser() && !m_w->m_session->degasser()) return no("Not connected.", {"find-instrument"});
        return act([this] { m_w->disconnectAsked(); return QJsonObject(); });
    });
    add("simulator", "on|off", "Instrument menu: Simulator (on) or TriStar 3000 + SmartPrep (off)", "simulator on", [this](const QStringList& a) {
        if (a.value(0) != "on" && a.value(0) != "off") return no("on or off?", {"simulator on", "simulator off"});
        const bool on = a[0] == "on";
        return act([this, on] { return m_w->setSimulator(on) ? ok(state()) : no(u("Not changed: the runs go on."), {u("simulator ") + (on ? "on" : "off")}); });
    });
    add("menu", "[ENTRY]", "All menu entries; or carries one out", "menu settings/appearance/dark", [this](const QStringList& a) {
        QStringList n;
        QJsonArray all;
        for (const auto& e : entries()) n << e.first, all << QJsonObject{{"entry", e.first}, {"possible_now", e.second->isEnabled()}, {"ticked", e.second->isChecked()}};
        if (a.isEmpty()) return ok({{"entries", all}});
        const int k = find(n, a.join(' '));
        if (k < 0) return no("Which menu entry?", n);
        const QPointer<QAction> x = entries()[k].second;
        if (!x->isEnabled()) return no(n[k] + ": not possible now");
        const QString file = x->property("file").toString();
        if (!file.isEmpty()) return no(n[k] + ": needs a file name", {file});
        if (x->property("command").toString() == "quit") return no(n[k] + ": with quit", {"quit"});
        return act([x] { if (x) x->trigger(); return QJsonObject(); });
    });
    add("problem", "[TEXT]", "Reports a problem: a note in the usage log for the administrator", "problem", [this](const QStringList& a) {
        if (!a.isEmpty()) return no("Send problem, then the text.", {"problem", "dialog text TEXT", "dialog ok"});
        return act([this] { m_w->reportProblem(); return QJsonObject(); });
    });
    add("admin", "[TAB]", "The administration window (tab 1 is the first); only for the administrator", "admin 1", [this](const QStringList& a) {
        if (!m_w->m_session->isAdmin()) return no("Sign in as the administrator.", {"signout", "login admin"});
        bool number = true;
        const int given = a.isEmpty() ? 1 : a[0].trimmed().toInt(&number);
        if (!number || given < 1) return no(QStringLiteral("admin: TAB is a whole number, 1 or more, not \"%1\".").arg(a.value(0)), {"admin 1"});
        const int tab = given - 1;
        return act([this, tab] { m_w->openAdmin(tab); return QJsonObject(); });
    });
    add("log", "", "What LibreSorb did, and the last bytes to and from the instruments", "log", [this](const QStringList&) {
        return ok({{"activity", value(m_w->m_activity)}, {"traffic", value(m_w->m_log)}});
    });
    add("wait", "[SECONDS]", "Answers when no degas or analysis run is in progress (at most SECONDS, 600 without)", "wait 3600", [this](const QStringList&) { return ok(state()); });   // while runs: read()
    // the window asks about runs in progress when it closes; here the question is the answer, and --anyway closes all the same
    add("quit", "[--anyway]", "Closes the program. While runs are in progress it asks first: --anyway closes all the same", "quit", [this](const QStringList& a) {
        const bool anyway = a.contains("--anyway");
        if (running() && !anyway) {
            const QString text = m_w->m_session->simulated()
                ? u("Simulated degas and analysis runs in progress: %1. They end when the program closes; the points measured stay saved. Quit all the same?").arg(m_w->runsInProgress())
                : u("Degas and analysis runs in progress: %1. They continue on the instruments; LibreSorb fetches the points measured meanwhile when it is started again. Quit all the same?").arg(m_w->runsInProgress());
            return no(text, {"wait", "quit --anyway"});
        }
        m_quitting = true, m_quitWhy.clear();
        QTimer::singleShot(100, this, [this, anyway] {
            // closing stays set while the program ends; only a close that did not happen takes it back
            if (QApplication::activeModalWidget() || busy()) { m_quitting = false, m_quitWhy = u("Not closed: a dialog was open."); return; }
            m_w->m_quitAnyway = anyway;
            const bool closed = m_w->close();
            m_w->m_quitAnyway = false;
            if (!closed) { m_quitting = false, m_quitWhy = u("Not closed."); return; }
            QApplication::quit();
        });
        return ok({{"closing", true}});
    });
    bind();
}

bool Remote::running() const { return m_w->runsInProgress() > 0; }
bool Remote::closing() const { return m_quitting || m_w->m_closing; }

bool Remote::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::Show && o->isWidgetType()) {
        auto* d = static_cast<QWidget*>(o);
        if (d->isWindow() && d->isModal()) m_modal << qMakePair(QPointer<QWidget>(d), QThread::currentThread()->loopLevel());
    }
    return false;
}

bool Remote::busy() {
    // a modal dialog counts while it is shown, and after that while its event loop runs (exec has not returned)
    const int now = QThread::currentThread()->loopLevel();
    m_modal.erase(std::remove_if(m_modal.begin(), m_modal.end(), [now](const QPair<QPointer<QWidget>, int>& m) { return (!m.first || m.first->isHidden()) && now <= m.second; }), m_modal.end());
    return !m_modal.isEmpty();
}

// whether a command may be carried out now (also a wait, which read() keeps open itself); empty: it may
QJsonObject Remote::refused(const QString& n, const QStringList& a) {
    const bool info = n == "state" || n == "help";   // what only informs may come at any time
    if (closing() && !info) return no(u("closing"));
    const bool dialogToo = QStringList{"state", "help", "picture", "dialog", "log", "wait"}.contains(n);
    if (QWidget* d = QApplication::activeModalWidget(); d && !dialogToo) {
        QJsonObject o = question(d);
        o["ok"] = false, o["error"] = "A dialog is open: " + d->windowTitle() + ". Answer it first.";
        if (!o.contains("choices")) o["choices"] = QJsonArray{"dialog", "dialog close"};
        return o;
    }
    if (!QApplication::activeModalWidget() && !info && busy()) return no(u("busy"), {"state"});   // a dialog closed, its window action not yet done
    // an act promised, not yet carried out, or carried out without an answer yet: nothing else changes anything meanwhile,
    // over a dialog too (two answers to one dialog would reach the dialog the first one opens, or the one under it)
    if (!info) settle();   // a question an act opened a moment ago is its answer: sent first
    bool acting = false;
    for (const auto& x : m_acts) acting = acting || !x->sent;
    // one exception: a progress dialog in front (an import under way) may be looked at and stopped, as at the window
    const bool stop = m_depth == 0 && qobject_cast<QProgressDialog*>(QApplication::activeModalWidget()) && n == "dialog" && (a.isEmpty() || a == QStringList{"close"});
    if ((m_depth > 0 || acting) && !info && !stop) return no(u("Another command is carried out. Try again."), {"state"});
    // signed out: only the sign-in page and its dialogs (after an automatic sign-out the last user's work is kept for them)
    const bool out = m_w->m_stack->currentIndex() != 1;
    if (out && (n == "log" || (n == "picture" && a.contains("plot")))) return no("Nobody is signed in.", {"login"});
    if (out && !dialogToo && n != "login" && n != "quit") return no("Nobody is signed in.", {"login"});
    return {};
}

QJsonObject Remote::handle(const QJsonObject& q) {
    const QString n = q["cmd"].toString().toLower();
    QStringList a, names;
    for (const auto& v : q["args"].toArray()) a << v.toVariant().toString();
    if (const QJsonObject e = refused(n, a); !e.isEmpty()) return e;
    for (const Command& c : m_commands) {
        names << c.name;
        if (c.name != n) continue;
        if (n != "state" && n != "help") m_w->m_lastInput = QDateTime::currentMSecsSinceEpoch();   // as a key or the mouse
        const QString before = m_cwd;
        m_cwd = q["cwd"].toString();
        const QPointer<Remote> self(this);
        ++m_depth;
        QJsonObject o = c.run(a);
        if (self) --m_depth, m_cwd = before;
        return o;
    }
    return no(n.isEmpty() ? u("Which command?") : "No command " + n, names);
}

// The command is carried out as soon as the event loop is back (not inside the command, so that a question it opens is
// answered from outside in the window's own loop). Its answer: the question, when it opens one; else what it returns
// ({}: the state), once it has returned and no dialog of its own is still under way.
QJsonObject Remote::act(std::function<QJsonObject()> run) {
    auto x = std::make_shared<Act>();
    x->to = m_from;
    busy();
    for (const auto& m : m_modal) if (m.first && m.first->isVisible()) x->before << m.first;
    if (QWidget* d = QApplication::activeModalWidget()) x->before << d, x->modal = d, x->hadModal = true;
    x->run = std::move(run);
    const QString cwd = m_cwd;
    m_acts << x;
    if (x->to) x->to->setProperty("inCommand", x->to->property("inCommand").toInt() + 1);   // answered later: the clock stays off
    const QPointer<Remote> self(this);
    QTimer::singleShot(0, this, [self, x, cwd] {
        if (!self) return;
        x->started = true;
        // as it was when the command was taken: the window not closing, the same dialog (or none) in front
        QWidget* now = QApplication::activeModalWidget();
        if (self->closing() || now != x->modal.data() || (x->hadModal && !x->modal)) {
            x->result = self->closing() ? no(u("closing")) : now ? no("A dialog is open: " + now->windowTitle() + ". Answer it first.", {"dialog"})
                                                                 : no(u("The dialog was closed meanwhile."), {"state"});
            if (now) x->before << now;   // not its question
            x->done = true;
            self->settle();
            return;
        }
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)   // a file dialog that can be answered from outside
        const bool native = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
#endif
        self->m_cwd = cwd;
        const QJsonObject r = x->run();
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native);
#endif
        if (!self) return;
        x->result = r, x->done = true;
        self->settle();
    });
    m_watch.start();
    return {};
}

void Remote::settle() {
    busy();
    for (const auto& x : m_acts) {
        if (x->sent || !x->started) continue;
        QWidget* d = QApplication::activeModalWidget();
        if (d && d->isVisible() && !qobject_cast<QProgressDialog*>(d) && !x->before.contains(d)) {   // its question
            x->sent = true;
            if (x->to) send(x->to, question(d));
        } else if (x->done) {
            bool quiet = true;   // only the dialogs it was given over are still shown; none of its own under way
            for (const auto& m : m_modal) quiet = quiet && m.first && m.first->isVisible() && x->before.contains(m.first);
            if (!quiet) continue;
            x->sent = true;
            if (x->to) send(x->to, x->result.isEmpty() ? ok(state()) : x->result);
        }
        if (x->sent && x->to) {
            x->to->setProperty("inCommand", x->to->property("inCommand").toInt() - 1);
            answered(x->to);
        }
    }
    m_acts.erase(std::remove_if(m_acts.begin(), m_acts.end(), [](const std::shared_ptr<Act>& x) { return x->sent; }), m_acts.end());
    if (m_acts.isEmpty()) m_watch.stop();
}

static constexpr qint64 kLongest = 1 << 20;   // bytes of one command
static constexpr int kClients = 8;            // connections at once
static constexpr int kWaitMs = 10000;         // for a whole command: else the connection is dropped

// The clock of a connection: its timer drops the connection at the end, and read() checks the same monotonic end before
// it takes a complete command (when the window was held up, a readyRead may be handled before the overdue timer).
static void clockOn(QLocalSocket* s) {
    if (auto* t = s->findChild<QTimer*>(QStringLiteral("wait"))) t->start(kWaitMs);
    s->setProperty("deadline", qtcompat::deadline(kWaitMs).deadlineNSecs());
}
static void clockOff(QLocalSocket* s) {
    if (auto* t = s->findChild<QTimer*>(QStringLiteral("wait"))) t->stop();
    s->setProperty("deadline", QVariant());
}
static bool late(const QLocalSocket* s) {
    const QVariant d = s->property("deadline");
    return d.isValid() && qtcompat::nowNSecs() >= d.toLongLong();
}

// the next command in time: from this connection's own state (a command of another one carried out meanwhile does not matter)
void Remote::answered(QLocalSocket* s) {
    if (s && s->property("inCommand").toInt() == 0 && !waitsOn(s)) clockOn(s);
}

Remote::~Remote() {
    if (m_server) m_server->close();   // the socket goes before the lock is let go
}

bool Remote::listen(QString* why) {
    if (m_server && m_server->isListening()) return true;
    const QString another = u("Commands (LibreSorbCLI --remote) go to the window opened first");
    const auto refuse = [&](const QString& e) {
        *why = e;
        m_lock.reset();
        return false;
    };
    QString err;
    const QString name = sorbSocketName(&err, true);
    if (name.isEmpty()) return refuse(u("No commands from outside: ") + err);
    // one window per user: the lock first, before anything at the socket is touched. It is held as long as the window
    // lives, so a busy window is not taken for a crashed one
    if (!m_lock) {
        std::unique_ptr<QLockFile> lock(new QLockFile(remoteLockPath(name)));
        lock->setStaleLockTime(0);   // stale only when its program is gone
        if (!lock->tryLock(0))
            return refuse(lock->error() == QLockFile::LockFailedError ? another : u("No commands from outside: cannot lock ") + remoteLockPath(name));
        m_lock = std::move(lock);
    }
#ifdef Q_OS_UNIX
    // something at the socket's place while we hold the lock: removed only when it is our own socket and nobody answers
    // (left by a crash); a live one or anything else stays, and we refuse
    {
        const QByteArray at = QFile::encodeName(name);
        struct stat st;
        if (::lstat(at.constData(), &st) == 0) {
            if (!S_ISSOCK(st.st_mode) || st.st_uid != ::getuid()) return refuse(u("No commands from outside: %1 is in the way").arg(name));
            QLocalSocket other;
            other.connectToServer(name);
            if (other.waitForConnected(1000)) return refuse(another);
            if (other.error() != QLocalSocket::ConnectionRefusedError) return refuse(u("No commands from outside: %1: %2").arg(name, other.errorString()));
            QLocalServer::removeServer(name);
        }
    }
#else
    // whoever answers at the name already keeps it: Windows lets a second listener share a pipe name, so this is the check there
    {
        QLocalSocket other;
        other.connectToServer(name);
        if (other.waitForConnected(300)) return refuse(another);
        if (other.error() != QLocalSocket::ServerNotFoundError) return refuse(u("No commands from outside: %1: %2").arg(name, other.errorString()));
    }
#endif
    if (!m_server) {
        m_server = new QLocalServer(this);
        connect(m_server, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket* s = m_server->nextPendingConnection()) {
                connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
                if (m_clients >= kClients) {
                    send(s, no(u("Too many connections at once. Try again.")));
                    s->disconnectFromServer();
                    continue;
                }
                ++m_clients;
                s->setProperty("counted", true);
                const auto gone = [this, s] { if (s->property("counted").toBool()) s->setProperty("counted", false), --m_clients; };
                connect(s, &QLocalSocket::disconnected, this, gone);
                connect(s, &QObject::destroyed, this, [this](QObject* x) { if (x->property("counted").toBool()) --m_clients; });
                connect(s, &QLocalSocket::disconnected, this, [this, s] {   // its open wait goes with it
                    const int n = m_waiting.size();
                    m_waiting.erase(std::remove_if(m_waiting.begin(), m_waiting.end(), [s](const Waiting& x) { return !x.socket || x.socket == s; }), m_waiting.end());
                    if (m_waiting.size() != n) scheduleWait();
                });
                s->setReadBufferSize(kLongest);
                auto* wait = new QTimer(s);   // a command not complete in time: the connection goes
                wait->setObjectName(QStringLiteral("wait"));
                wait->setSingleShot(true);
                wait->setTimerType(Qt::PreciseTimer);   // a coarse timer may fire up to 5 % early: a command in time would be dropped
                connect(wait, &QTimer::timeout, s, [s] { s->abort(); });
                clockOn(s);
                connect(s, &QLocalSocket::readyRead, this, [this, s] { read(s); });
                read(s);
            }
        });
    }
#ifdef Q_OS_WIN
    m_server->setSocketOptions(QLocalServer::UserAccessOption);   // the pipe: this user only
#else
    // the socket's folder is this user's alone (remotename.h); no options: Qt would put a new socket over an old one
    m_server->setSocketOptions(QLocalServer::NoOptions);
#endif
    if (!m_server->listen(name)) return refuse(u("No commands from outside: ") + m_server->errorString());
    return true;
}

void Remote::read(QLocalSocket* s) {
    const QPointer<QLocalSocket> there = s;
    // too long: said once, the rest is read and dropped. Hanging up while the sender still writes loses the answer on macOS
    if (s->property("dropped").toBool()) { s->readAll(); return; }
    if (s->bytesAvailable() >= kLongest && !s->canReadLine()) { s->setProperty("dropped", true), s->readAll(), send(s, no(u("The command is too long."))); return; }
    // the clock of the connection (10 s for a whole command) runs on over parts of a command; it starts again after each
    // command answered, and stops while one is carried out or a wait is open
    bool answeredHere = false;
    while (there && s->canReadLine()) {
        if (late(s)) return s->abort();   // as the timer would have done
        clockOff(s);
        answeredHere = true;
        QJsonParseError e;
        const auto d = QJsonDocument::fromJson(s->readLine(), &e);
        if (!d.isObject()) { send(s, no("No JSON object: " + e.errorString())); continue; }
        const QJsonObject q = d.object();
        const auto a = q["args"].toArray();
        if (q["cmd"].toString().toLower() == "wait" && !closing()) {
            double t = 600;
            bool good = true, ambiguous = false;
            if (!a.isEmpty()) good = clinum::parseNumber(a.at(0).toVariant().toString(), &t, &ambiguous) && t >= 0 && t <= 86400;
            if (ambiguous) { send(s, no(clinum::unreadable(u("wait"), a.at(0).toVariant().toString()) + u(". How many seconds?"), {"wait 600"})); continue; }
            if (!good) { send(s, no(u("wait: \"%1\" is not a number of seconds from 0 to 86400. How many seconds?").arg(a.at(0).toVariant().toString()), {"wait 600"})); continue; }
            if (running()) {
                QStringList args;
                for (const auto& v : a) args << v.toVariant().toString();
                if (const QJsonObject why = refused(u("wait"), args); !why.isEmpty()) { send(s, why); continue; }
                if (waitsOn(s)) { send(s, no(u("A wait of this connection is open already."))); continue; }   // one at a time
                m_waiting << Waiting{s, qtcompat::deadline(qint64(t * 1000))};
                scheduleWait();
                continue;
            }
        }
        s->setProperty("inCommand", s->property("inCommand").toInt() + 1);   // this connection's own command is carried out
        m_from = s;
        const QJsonObject o = handle(q);
        if (!there) return;
        s->setProperty("inCommand", s->property("inCommand").toInt() - 1);
        if (!o.isEmpty()) send(s, o);   // empty: an act answers later
    }
    if (there && answeredHere) answered(s);
}

bool Remote::waitsOn(const QLocalSocket* s) const {
    for (const Waiting& x : m_waiting) if (x.socket == s) return true;
    return false;
}
// the one timer of the open waits: at the soonest end (monotonic, precise); answerWaiting sets it again for the rest. Meanwhile
// the runs are looked at four times a second
void Remote::scheduleWait() {
    qint64 soonest = -1;
    for (const Waiting& x : m_waiting) if (x.socket) { const qint64 r = x.until.remainingTime(); if (soonest < 0 || r < soonest) soonest = r; }
    if (soonest < 0) { m_waitTimer.stop(), m_runsTimer.stop(); return; }
    m_waitTimer.start(int(std::min<qint64>(soonest, (std::numeric_limits<int>::max)())));
    if (!m_runsTimer.isActive()) m_runsTimer.start();
}
void Remote::answerWaiting() {
    const auto all = std::exchange(m_waiting, {});
    const bool runs = running();
    for (const Waiting& x : all) {
        if (!x.socket) continue;
        // answered: the connection's clock again, unless a command of it is still carried out (it starts when that is answered)
        const auto again = [this, &x] { answered(x.socket); };
        if (!runs) send(x.socket, ok(state())), again();
        else if (!x.until.hasExpired()) m_waiting << x;
        else { QJsonObject o = state(); o["ok"] = false, o["error"] = u("Runs are still in progress."), o["choices"] = QJsonArray{"wait"}; send(x.socket, o), again(); }
    }
    scheduleWait();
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
    for (const auto& e : entries()) e.second->setProperty("command", e.first.section('/', -1) == "quit" ? u("quit") : "menu " + e.first);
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
