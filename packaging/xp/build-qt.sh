#!/bin/sh
# Builds a static Qt 5.6.3 (qtbase + qtserialport) for 32-bit Windows XP with MinGW GCC (win32 threads).
# Qt 5.6 is the last Qt that runs on Windows XP. Run on Linux:
#   packaging/xp/build-qt.sh [SRC_DIR] [PREFIX]
# needs: i686-w64-mingw32-g++ (Debian's g++-mingw-w64-i686-win32, or unpacked from it) on PATH, curl, perl, make.
set -e
SRC=${1:-$HOME/src/qt56}
PREFIX=${2:-$HOME/opt/qt56-xp}
JOBS=${JOBS:-$(nproc)}
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$SRC"
cd "$SRC"
u=https://download.qt.io/archive/qt/5.6/5.6.3/submodules
for m in qtbase qtserialport; do
    [ -d $m-opensource-src-5.6.3 ] || { curl -sLO $u/$m-opensource-src-5.6.3.tar.xz; tar xf $m-opensource-src-5.6.3.tar.xz; }
done
cd qtbase-opensource-src-5.6.3
[ -f .patched ] || { for p in "$here"/qt56-patches/*.patch; do [ -f "$p" ] && patch -p1 < "$p"; done; touch .patched; }
./configure -prefix "$PREFIX" -xplatform win32-g++ -device-option CROSS_COMPILE=i686-w64-mingw32- \
    -static -release -opensource -confirm-license -nomake examples -nomake tests \
    -no-opengl -no-icu -no-dbus -no-openssl -no-sql-sqlite -no-sql-odbc \
    -qt-zlib -qt-pcre -qt-libpng -qt-libjpeg -qt-freetype -qt-harfbuzz -no-compile-examples
make -j"$JOBS"
make install
cd ../qtserialport-opensource-src-5.6.3
"$PREFIX/bin/qmake" && make -j"$JOBS" && make install
echo "Qt for Windows XP in $PREFIX"
