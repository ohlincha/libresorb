#pragma once
// Differences between Qt 6 (Windows, macOS, Linux builds) and Qt 5.6 (the Windows XP build): the few places
// where the code needs a name or call that exists in only one of them.
#include <QDateTime>
#include <QString>
#ifdef QT_GUI_LIB
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPalette>
#endif
#include <QtGlobal>

// signals that are overloaded in Qt 5 (int / QString): pick the int one; also valid in Qt 6
#define LS_INT_SIGNAL(Class, name) static_cast<void (Class::*)(int)>(&Class::name)
#define LS_DOUBLE_SIGNAL(Class, name) static_cast<void (Class::*)(double)>(&Class::name)

#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
#define LS_ID_CLICKED &QButtonGroup::idClicked
#else
#define LS_ID_CLICKED static_cast<void (QButtonGroup::*)(int)>(&QButtonGroup::buttonClicked)
#endif

#if QT_VERSION >= QT_VERSION_CHECK(5, 8, 0)
#define LS_SERIAL_ERROR &QSerialPort::errorOccurred
#else
#define LS_SERIAL_ERROR static_cast<void (QSerialPort::*)(QSerialPort::SerialPortError)>(&QSerialPort::error)
#endif

namespace qtcompat {

#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
inline constexpr Qt::SplitBehaviorFlags SkipEmpty = Qt::SkipEmptyParts;
#else
inline constexpr QString::SplitBehavior SkipEmpty = QString::SkipEmptyParts;
#endif

#ifdef QT_GUI_LIB
inline QPointF mousePos(const QMouseEvent* e) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return e->position();
#else
    return e->localPos();
#endif
}

inline int textWidth(const QFontMetrics& fm, const QString& s) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return fm.horizontalAdvance(s);
#else
    return fm.width(s);
#endif
}

inline qreal textWidth(const QFontMetricsF& fm, const QString& s) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return fm.horizontalAdvance(s);
#else
    return fm.width(s);
#endif
}

// the colour of placeholder text (QPalette::PlaceholderText since Qt 5.12)
inline QColor placeholderColor(const QPalette& p) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
    return p.color(QPalette::PlaceholderText);
#else
    QColor c = p.color(QPalette::Text);
    c.setAlpha(128);
    return c;
#endif
}
#endif  // QT_GUI_LIB

inline qint64 secsSinceEpoch(const QDateTime& d) { return d.toMSecsSinceEpoch() / 1000; }
inline QDateTime fromSecsSinceEpoch(qint64 s) { return QDateTime::fromMSecsSinceEpoch(s * 1000); }
inline qint64 currentSecsSinceEpoch() { return QDateTime::currentMSecsSinceEpoch() / 1000; }

}  // namespace qtcompat

// A monotonic, precise end in time (QDeadlineTimer with Qt::PreciseTimer; Qt 5.6 has none: the same on a QElapsedTimer)
#if QT_VERSION >= QT_VERSION_CHECK(5, 8, 0)
#include <QDeadlineTimer>
namespace qtcompat {
using Deadline = QDeadlineTimer;
inline Deadline deadline(qint64 ms) { return QDeadlineTimer(ms, Qt::PreciseTimer); }
inline qint64 nowNSecs() { return QDeadlineTimer::current(Qt::PreciseTimer).deadlineNSecs(); }
}  // namespace qtcompat
#else
#include <QElapsedTimer>
namespace qtcompat {
inline qint64 nowNSecs() {
    static const QElapsedTimer clock = [] { QElapsedTimer t; t.start(); return t; }();
    return clock.nsecsElapsed();
}
class Deadline {
public:
    Deadline() = default;
    explicit Deadline(qint64 ms) : m_end(nowNSecs() + ms * 1000000) {}
    qint64 deadlineNSecs() const { return m_end; }
    bool hasExpired() const { return nowNSecs() >= m_end; }
    qint64 remainingTime() const { const qint64 r = m_end - nowNSecs(); return r > 0 ? (r + 999999) / 1000000 : 0; }
private:
    qint64 m_end = 0;
};
inline Deadline deadline(qint64 ms) { return Deadline(ms); }
}  // namespace qtcompat
#endif

#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
#include <QRandomGenerator>
#else
// Qt 5.6: the part of QRandomGenerator the code uses. Seeded: Mersenne Twister. system(): the operating
// system's cryptographic generator (RtlGenRandom on Windows, /dev/urandom elsewhere).
#include <random>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <cstdio>
#include <cstdlib>
#endif
class QRandomGenerator {
public:
    explicit QRandomGenerator(quint32 seed = 1) : m_mt(seed) {}
    quint32 generate() { return m_system ? systemWord() : quint32(m_mt()); }
    double generateDouble() { return double(generate() >> 5) / double(1u << 27); }  // [0, 1)
    quint32 bounded(quint32 high) { return quint32((quint64(generate()) * high) >> 32); }  // as Qt: 32-bit multiply
    int bounded(int high) { return int(bounded(quint32(high))); }
    double bounded(double high) { return generateDouble() * high; }
    static QRandomGenerator* system() {
        static QRandomGenerator g(0, true);
        return &g;
    }
    static QRandomGenerator* global() { return system(); }

private:
    QRandomGenerator(quint32 seed, bool system) : m_mt(seed), m_system(system) {}
    static quint32 systemWord() {
        quint32 w = 0;
#ifdef Q_OS_WIN
        typedef BOOLEAN(WINAPI * GenRandom)(PVOID, ULONG);
        static HMODULE adv = LoadLibraryA("advapi32.dll");
        static GenRandom gen = adv ? GenRandom(GetProcAddress(adv, "SystemFunction036")) : nullptr;
        if (gen && gen(&w, sizeof w)) return w;
        // no secure source: stop rather than hand out predictable salts
        FatalAppExitA(0, "No system random number generator.");
#else
        if (FILE* f = std::fopen("/dev/urandom", "rb")) {
            const size_t n = std::fread(&w, sizeof w, 1, f);
            std::fclose(f);
            if (n == 1) return w;
        }
        std::abort();  // no secure source: stop rather than hand out predictable salts
#endif
        return w;
    }
    std::mt19937 m_mt;
    bool m_system = false;
};
#endif
