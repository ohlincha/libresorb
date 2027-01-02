#pragma once
// Numbers typed on the command line. A point or one comma is the decimal sign ("0,05" = 0.05), with an exponent
// after either ("2,5e1" = 25). A comma after one to three digits (not a leading 0) followed by exactly three digits
// and nothing else ("2,500", "-1,000") could be a thousands separator: it is refused as ambiguous ("write 2.5 or 2500"). Anything else ("1,234.5", "1,2,3", "",
// "abc", nan, inf) or a value outside the range is refused with a message that names the option and the value, so
// that a run never goes on with 0 in place of a mistyped number. (Qt 5.6 and Qt 6.)
#include <QJsonValue>
#include <QString>
#include <cmath>
#include <limits>

namespace clinum {

inline bool isDigit(QChar c) { return c >= QLatin1Char('0') && c <= QLatin1Char('9'); }

// The number in text, or false. No range check. *ambiguous (if given) is set when the text was refused only because
// its comma may be a thousands separator ("2,500").
inline bool parseNumber(const QString& text, double* out, bool* ambiguous = nullptr) {
    if (ambiguous) *ambiguous = false;
    QString t = text.trimmed();
    if (t.isEmpty()) return false;
    const int comma = int(t.indexOf(QLatin1Char(',')));
    if (comma >= 0) {
        if (t.indexOf(QLatin1Char(','), comma + 1) >= 0 || t.contains(QLatin1Char('.'))) return false;
        const int n = int(t.size());
        const int start = (t[0] == QLatin1Char('-') || t[0] == QLatin1Char('+')) ? 1 : 0;
        int i = start;
        while (i < comma && isDigit(t[i])) ++i;
        if (i != comma) return false;                  // only digits before the comma
        int j = comma + 1;
        while (j < n && isDigit(t[j])) ++j;
        const int fraction = j - comma - 1;
        if (i == start && fraction == 0) return false;  // a digit on one side at least (",5" and "5," as ".5" and "5.")
        if (j < n) {                                   // then only an exponent: e, a sign, digits
            if (t[j] != QLatin1Char('e') && t[j] != QLatin1Char('E')) return false;
            int k = j + 1;
            if (k < n && (t[k] == QLatin1Char('-') || t[k] == QLatin1Char('+'))) ++k;
            const int digits = k;
            while (k < n && isDigit(t[k])) ++k;
            if (k == digits || k != n) return false;
        } else if (fraction == 3 && i - start >= 1 && i - start <= 3 && t[start] != QLatin1Char('0')) {
            // only "1,000" to "999,999" could be thousands: "0,005", ",500" and "1234,500" cannot
            if (ambiguous) *ambiguous = true;
            return false;
        }
        t[comma] = QLatin1Char('.');
    }
    bool ok = false;
    const double v = t.toDouble(&ok);
    if (!ok || !std::isfinite(v)) return false;
    *out = v;
    return true;
}

// The message for text refused by parseNumber.
inline QString unreadable(const QString& name, const QString& text) {
    bool ambiguous = false;
    double v = 0;
    parseNumber(text, &v, &ambiguous);
    if (ambiguous) {
        QString t = text.trimmed();
        QString dot = t;
        dot.replace(QLatin1Char(','), QLatin1Char('.'));
        while (dot.endsWith(QLatin1Char('0'))) dot.chop(1);
        if (dot.endsWith(QLatin1Char('.'))) dot.chop(1);
        QString whole = t;
        whole.remove(QLatin1Char(','));
        if (whole.startsWith(QLatin1Char('+'))) whole.remove(0, 1);
        if (dot.startsWith(QLatin1Char('+'))) dot.remove(0, 1);
        return QStringLiteral("%1: \"%2\" is ambiguous: write %3 or %4").arg(name, text, dot, whole);
    }
    return QStringLiteral("%1: \"%2\" is not a number (decimal sign: a point, or one comma)").arg(name, text);
}

inline QString shown(double v) { return QString::number(v, 'g', 10); }
// v written so that it reads back as the same double ("8080.0000001", not "8080").
inline QString exact(double v) {
    const QString s = shown(v);
    return s.toDouble() == v ? s : QString::number(v, 'g', 17);
}

// v (written as text) within [lo, hi].
inline bool inRange(const QString& name, const QString& text, double v, double* out, QString* why, double lo, double hi) {
    if (v < lo || v > hi) {
        *why = std::isinf(hi)   ? QStringLiteral("%1: %2 is below %3").arg(name, text, shown(lo))
               : std::isinf(lo) ? QStringLiteral("%1: %2 is above %3").arg(name, text, shown(hi))
                                : QStringLiteral("%1: %2 is outside %3 to %4").arg(name, text, shown(lo), shown(hi));
        return false;
    }
    *out = v;
    return true;
}

// The value of option `name` within [lo, hi]; otherwise false and *why says what is wrong.
inline bool number(const QString& name, const QString& text, double* out, QString* why,
                   double lo = -std::numeric_limits<double>::infinity(), double hi = std::numeric_limits<double>::infinity()) {
    double v = 0;
    if (!parseNumber(text, &v)) {
        *why = unreadable(name, text);
        return false;
    }
    return inRange(name, text, v, out, why, lo, hi);
}

// A number above 0 (a mass, a duration, a rate).
inline bool positive(const QString& name, const QString& text, double* out, QString* why) {
    double v = 0;
    if (!number(name, text, &v, why)) return false;
    if (!(v > 0)) {
        *why = QStringLiteral("%1: %2 must be above 0").arg(name, text);
        return false;
    }
    *out = v;
    return true;
}

// v (written as text) as a whole number within [lo, hi]: no rounding, no overflow.
inline bool wholeInRange(const QString& name, const QString& text, double v, int* out, QString* why, int lo, int hi) {
    if (v != std::floor(v)) {
        *why = QStringLiteral("%1: %2 is not a whole number").arg(name, text);
        return false;
    }
    if (v < lo || v > hi) {
        *why = QStringLiteral("%1: %2 is outside %3 to %4").arg(name, text).arg(lo).arg(hi);
        return false;
    }
    *out = int(v);
    return true;
}

// A whole number within [lo, hi] ("64", "6,4e1"; not "2.5", not "2,500").
inline bool integer(const QString& name, const QString& text, int* out, QString* why, int lo, int hi) {
    double v = 0;
    bool ambiguous = false;
    if (!parseNumber(text, &v, &ambiguous)) {
        *why = ambiguous ? unreadable(name, text) : QStringLiteral("%1: \"%2\" is not a whole number").arg(name, text);
        return false;
    }
    return wholeInRange(name, text, v, out, why, lo, hi);
}

// A value in a request (command line, --remote, a JSON file): a JSON number, or text read by parseNumber.
// Anything else (a word, true, a list, nothing) is false; never 0 or a default in its place.
inline bool jsonNumber(const QJsonValue& v, double* out) {
    if (v.isDouble()) {
        if (!std::isfinite(v.toDouble())) return false;
        *out = v.toDouble();
        return true;
    }
    return v.isString() && parseNumber(v.toString(), out);
}

// How a value is written in a message.
inline QString jsonText(const QJsonValue& v) {
    if (v.isString()) return v.toString();
    if (v.isDouble()) return shown(v.toDouble());
    if (v.isBool()) return v.toBool() ? QStringLiteral("(no value)") : QStringLiteral("false");
    return QStringLiteral("(no value)");
}

// The value of `name` in a request within [lo, hi]; otherwise false and *why names it.
inline bool jsonNumber(const QString& name, const QJsonValue& v, double* out, QString* why,
                       double lo = -std::numeric_limits<double>::infinity(), double hi = std::numeric_limits<double>::infinity()) {
    if (v.isDouble()) {   // the double itself: formatting it to text would round ("8080.0000001")
        const double d = v.toDouble();
        if (!std::isfinite(d)) {
            *why = QStringLiteral("%1: \"%2\" is not a number").arg(name, shown(d));
            return false;
        }
        return inRange(name, exact(d), d, out, why, lo, hi);
    }
    if (v.isString()) return number(name, v.toString(), out, why, lo, hi);
    *why = QStringLiteral("%1: \"%2\" is not a number (decimal sign: a point, or one comma)").arg(name, jsonText(v));
    return false;
}

// A whole number in a request: a JSON number without a fraction, or text read by integer().
inline bool jsonInteger(const QString& name, const QJsonValue& v, int* out, QString* why, int lo, int hi) {
    if (v.isDouble()) {
        const double d = v.toDouble();
        if (!std::isfinite(d)) {   // floor(inf) == inf: without this inf would pass as whole and be "outside" the range
            *why = QStringLiteral("%1: \"%2\" is not a number").arg(name, shown(d));
            return false;
        }
        return wholeInRange(name, exact(d), d, out, why, lo, hi);
    }
    if (v.isString()) return integer(name, v.toString(), out, why, lo, hi);
    *why = QStringLiteral("%1: \"%2\" is not a whole number").arg(name, jsonText(v));
    return false;
}

}  // namespace clinum
