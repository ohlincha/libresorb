#!/bin/sh
# Builds LibreSorb.exe and LibreSorbCLI.exe for Windows XP (32-bit, static: no DLLs to install) and checks that
# they import only what XP SP3 has. Needs the Qt from build-qt.sh and i686-w64-mingw32-g++ on PATH.
#   packaging/xp/build-xp.sh [BUILD_DIR] [QT_PREFIX]
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
B=${1:-$root/build-xp}
QT=${2:-$HOME/opt/qt56-xp}
mkdir -p "$B"
B=$(cd "$B" && pwd)
QT=$(cd "$QT" && pwd)
v=$(sed -n 's/^project(LibreSorb VERSION \([0-9][0-9.]*\).*/\1/p' "$root/CMakeLists.txt")
mkdir -p "$B/gui" "$B/cli"
# the resources: icon, stylesheet, fonts, examples, NLDFT kernels
{
    echo '<RCC><qresource prefix="/">'
    cd "$root/resources"
    for f in icon.png icon-small.png theme.qss chevron.png fonts/*.ttf fonts/*.txt examples/*.json kernels/*.csv help/*.html; do
        [ -f "$root/resources/$f" ] || { echo "missing resource: $f" >&2; exit 1; }
        echo "<file alias=\"$f\">$root/resources/$f</file>"
    done
    cd - >/dev/null
    echo '</qresource></RCC>'
} > "$B/libresorb-xp.qrc"
for t in gui cli; do
    cp "$B/libresorb-xp.qrc" "$B/$t/"
    pro=$here/libresorb-xp.pro; [ $t = cli ] && pro=$here/libresorb-cli-xp.pro
    (cd "$B/$t" && "$QT/bin/qmake" "LIBRESORB_VERSION=$v" "$pro" && make -j"${JOBS:-$(nproc)}")
done
# every XP build draws smooth fonts: FreeType, whatever the PC's own font smoothing is set to (main.cpp)
grep -aq 'fontengine=freetype' "$B/gui/LibreSorb.exe" || { echo 'no smooth fonts: main.cpp does not choose FreeType' >&2; exit 1; }
mkdir -p "$B/dist/LibreSorb-$v-WindowsXP"
cp "$B/gui/LibreSorb.exe" "$B/cli/LibreSorbCLI.exe" "$B/dist/LibreSorb-$v-WindowsXP/"
i686-w64-mingw32-strip "$B/dist/LibreSorb-$v-WindowsXP/"*.exe
OBJDUMP=${OBJDUMP:-llvm-objdump} "$here/check-imports.sh" "$B/dist/LibreSorb-$v-WindowsXP/"*.exe
# the installer (NSIS; its installers run on XP): makensis on PATH, or NSIS unpacked with NSISDIR set
if command -v "${MAKENSIS:-makensis}" >/dev/null; then
    "${MAKENSIS:-makensis}" -V2 -DAppVersion="$v" -DDistDir="$B/dist/LibreSorb-$v-WindowsXP" \
        -DOutFile="$B/dist/LibreSorb-$v-WindowsXP-Setup.exe" "$here/libresorb-xp.nsi"
    OBJDUMP=${OBJDUMP:-llvm-objdump} "$here/check-imports.sh" "$B/dist/LibreSorb-$v-WindowsXP-Setup.exe"
fi
(cd "$B/dist" && rm -f "LibreSorb-$v-WindowsXP.zip" && zip -qr "LibreSorb-$v-WindowsXP.zip" "LibreSorb-$v-WindowsXP")
echo "$B/dist/LibreSorb-$v-WindowsXP.zip"
