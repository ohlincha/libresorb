# LibreSorbCLI for Windows XP (see libresorb-xp.pro)
TEMPLATE = app
TARGET = LibreSorbCLI
QT = core network serialport
CONFIG += release static console
CONFIG -= debug_and_release app_bundle
ROOT = $$PWD/../..
INCLUDEPATH += $$ROOT/src $$PWD/include
SOURCES += $$files($$ROOT/src/core/*.cpp) $$ROOT/src/cli/main.cpp $$PWD/xpcompat.c
HEADERS += $$files($$ROOT/src/core/*.h)
RESOURCES += $$OUT_PWD/libresorb-xp.qrc
DEFINES += LIBRESORB_VERSION=\\\"$$LIBRESORB_VERSION\\\" LIBRESORB_XP
# Qt 5.6 maps its C++11 setting to a flag; make that C++17
QMAKE_CXXFLAGS_CXX11 = -std=gnu++17
QMAKE_CXXFLAGS_GNUCXX11 = -std=gnu++17
QMAKE_CXXFLAGS += -Wno-deprecated-declarations -include $$PWD/qt5compat.h
QMAKE_LFLAGS += -static -Wl,--major-os-version=5,--minor-os-version=1,--major-subsystem-version=5,--minor-subsystem-version=1
