#!/bin/sh
# Fail if a PE file imports a function that Windows XP SP3 does not export, imports anything by ordinal only, or
# declares an OS/subsystem version above 5.1 (XP refuses to start it). xp-exports.txt: "dll function" pairs read
# from an XP SP3 system32 (forwarded exports included).
# Usage: packaging/xp/check-imports.sh LibreSorb.exe ...   OBJDUMP: an llvm-objdump (its output format is parsed)
set -e
here=$(dirname "$0")
OBJDUMP=${OBJDUMP:-llvm-objdump}
"$OBJDUMP" --version 2>/dev/null | grep -q LLVM || { echo "OBJDUMP=$OBJDUMP is not llvm-objdump" >&2; exit 2; }
status=0
for f in "$@"; do
    dump=$("$OBJDUMP" -p "$f")
    # rows after "Hint/Ord  Name" in an import table: "<hint>  <name>"; a row with only a number is an ordinal import
    rows=$(printf '%s\n' "$dump" | awk '
        /DLL Name:/ {d = tolower($3); t = 0; next}
        /Hint\/Ord +Name/ && d {t = 1; next}
        t && NF == 0 {t = 0; next}
        t && NF >= 2 && $1 ~ /^[0-9]+$/ {print d, $2; next}
        t && NF == 1 && $1 ~ /^[0-9]+$/ {print d, "#ordinal-" $1}')
    n=$(printf '%s\n' "$rows" | grep -c . || true)
    if [ "$n" -eq 0 ]; then echo "$f: no imports parsed"; status=1; continue; fi
    bad=$(printf '%s\n' "$rows" | grep -vxF -f "$here/xp-exports.txt" || true)
    for k in OSystem Subsystem; do
        ma=$(printf '%s\n' "$dump" | awk -v k="Major${k}Version" '$1 == k {print $2}')
        mi=$(printf '%s\n' "$dump" | awk -v k="Minor${k}Version" '$1 == k {print $2}')
        if [ -z "$ma" ] || [ -z "$mi" ] || [ "$ma" -gt 5 ] || { [ "$ma" -eq 5 ] && [ "$mi" -gt 1 ]; }; then
            echo "$f: ${k} version is ${ma:-?}.${mi:-?}, must be at most 5.1"; status=1
        fi
    done
    if [ -n "$bad" ]; then
        echo "$f: imports that Windows XP SP3 lacks (or by ordinal only):"
        printf '%s\n' "$bad" | sed 's/^/  /'
        status=1
    else
        dlls=$(printf '%s\n' "$rows" | awk '{print $1}' | sort -u | tr '\n' ' ')
        echo "$f: $n imports from $dlls- all present on Windows XP SP3"
    fi
done
exit $status
