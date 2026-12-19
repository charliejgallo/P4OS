#!/bin/bash
# Builds tools/sthost (the machine on the Mac) from the app's core, with the
# app's own definitions (core/sources.cmake): sthost.sh [out]
set -e
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
C="$HERE/../core"
OUT="${1:-$HERE/sthost}"
OPT="${OPT:--O2}"
OBJ="$(mktemp -d)"
DEFS=$(sed -n '/^set(ST_CORE_DEFINES/,/)/p' "$C/sources.cmake" | grep -v 'set(\|)' | sed 's/^ */-D/' | tr '\n' ' ')
SRCS=$(sed -n '/^set(ST_CORE_SRCS/,/)/p' "$C/sources.cmake" | grep -o '/[^ )]*\.c' | sed "s|^|$C|")
INCS="-I$C/st/include -I$C/st -I$C/diskspace/include -I$C/musashi -I$C/musashi/generated -I$C/emudbg"
(cd "$OBJ" && cc $OPT -w $DEFS $INCS -include "$C/st_core_port.h" -c $SRCS)
cc -O2 -Wall -Wextra -I"$C/st/include" "$HERE/sthost.c" "$OBJ"/*.o -o "$OUT"
rm -rf "$OBJ"
