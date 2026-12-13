// Included first in every file of the Windows XP build (Qt 5.6): Qt functions added after 5.6 that the code
// uses, written with what 5.6 has. Names and behaviour as in later Qt.
#pragma once
#ifdef __cplusplus
#include <QByteArray>
#include <QString>
#include <QtEndian>
#include <QtGlobal>

// Qt 5.7+: the byte-order helpers also take char pointers
template <typename T> inline void qToLittleEndian(T v, char* p) { qToLittleEndian(v, reinterpret_cast<uchar*>(p)); }
template <typename T> inline void qToBigEndian(T v, char* p) { qToBigEndian(v, reinterpret_cast<uchar*>(p)); }
template <typename T> inline T qFromLittleEndian(const char* p) { return qFromLittleEndian<T>(reinterpret_cast<const uchar*>(p)); }
template <typename T> inline T qFromBigEndian(const char* p) { return qFromBigEndian<T>(reinterpret_cast<const uchar*>(p)); }

// Qt 5.10
inline QString qEnvironmentVariable(const char* name, const QString& def = QString()) {
    return qEnvironmentVariableIsSet(name) ? QString::fromLocal8Bit(qgetenv(name)) : def;
}
#endif
