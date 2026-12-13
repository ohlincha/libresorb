#!/bin/sh
# Fail if a PE file imports a function that Windows XP SP3 does not export, or if its OS/subsystem version is
# above 5.1 (XP refuses to start it). xp-exports.txt: "dll function" pairs read from an XP SP3 system32.
# Usage: packaging/xp/check-imports.sh LibreSorb.exe   (OBJDUMP: llvm-objdump or i686-w64-mingw32-objdump)
set -e
here=$(dirname "$0")
OBJDUMP=${OBJDUMP:-llvm-objdump}
status=0
for f in "$@"; do
    dump=$("$OBJDUMP" -p "$f")
    imports=$(printf '%s\n' "$dump" | awk '/DLL Name:/ {d = tolower($3)} /^ +[0-9]+ +[A-Za-z_?@]/ && d {print d, $2}')
    bad=$(printf '%s\n' "$imports" | grep -v '^$' | grep -vxF -f "$here/xp-exports.txt" || true)
    dlls=$(printf '%s\n' "$imports" | awk '{print $1}' | sort -u | tr '\n' ' ')
    for k in MajorOSystemVersion MajorSubsystemVersion; do
        v=$(printf '%s\n' "$dump" | awk -v k=$k '$1 == k {print $2}')
        if [ "$v" -gt 5 ]; then echo "$f: $k is $v, must be at most 5"; status=1; fi
    done
    if [ -n "$bad" ]; then
        echo "$f: imports that Windows XP SP3 lacks:"
        printf '%s\n' "$bad" | sed 's/^/  /'
        status=1
    else
        echo "$f: $(printf '%s\n' "$imports" | grep -c .) imports from $dlls- all present on Windows XP SP3"
    fi
done
exit $status
