# LibreSorb for Windows XP: Qt 5.6 (static, 32-bit), built with qmake. Use packaging/xp/build-xp.sh.
TEMPLATE = app
TARGET = LibreSorb
QT += core gui widgets network serialport
CONFIG += release static
CONFIG -= debug_and_release
ROOT = $$PWD/../..
INCLUDEPATH += $$ROOT/src $$PWD/include
SOURCES += $$files($$ROOT/src/core/*.cpp) $$files($$ROOT/src/gui/*.cpp) $$PWD/xpcompat.c
HEADERS += $$files($$ROOT/src/core/*.h) $$files($$ROOT/src/gui/*.h)
RESOURCES += $$OUT_PWD/libresorb-xp.qrc
RC_ICONS = $$ROOT/resources/icon.ico
DEFINES += LIBRESORB_VERSION=\\\"$$LIBRESORB_VERSION\\\" LIBRESORB_XP
# Qt 5.6 maps its C++11 setting to a flag; make that C++17
QMAKE_CXXFLAGS_CXX11 = -std=gnu++17
QMAKE_CXXFLAGS_GNUCXX11 = -std=gnu++17
QMAKE_CXXFLAGS += -Wno-deprecated-declarations -include $$PWD/qt5compat.h
QMAKE_CFLAGS += -O2
QMAKE_LFLAGS += -static -Wl,--major-os-version=5,--minor-os-version=1,--major-subsystem-version=5,--minor-subsystem-version=1
