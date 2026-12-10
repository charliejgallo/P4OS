#!/bin/bash
# Builds tools/amihost (the machine on the Mac) from the app's core, with
# the app's own definitions (core/sources.cmake): amihost.sh [out]
set -e
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
C="$HERE/../core"
OUT="${1:-$HERE/amihost}"
# the board's paths (ESP_PLATFORM: none of esp32ami's desktop debugging
# aids), with an empty sdkconfig.h for the headers that include one
CFG="$(mktemp -d)"
: > "$CFG/sdkconfig.h"
OPT="${OPT:--O2}"
SRCS=""
for f in amiga.c audio.c autoconf.c blitter.c cia.c copper.c cpu_unit.c custom.c display.c floppy.c gayle.c \
         hdboard.c hdf.c input.c rtc.c space.c state.c wait.c am_rp9_none.c; do
    SRCS="$SRCS $C/amiga/$f"
done
cc $OPT -w -DESP_PLATFORM -DAMI_P4OS -DAMI_68000_ONLY -DM68K_NO_FPU -DM68K_NO_BUS_ERRORS -DM68K_PROGRAM_READS -DM68K_PACKED_TABLE -DEMUDBG_OFF \
   -DNDEBUG -I"$C/amiga/include" -I"$C/amiga" -I"$C/musashi" -I"$C/musashi/generated" -I"$C/emudbg" -I"$CFG" \
   -include "$C/am_core_port.h" -c $SRCS "$C/musashi/m68kdasm.c"
mv ./*.o "$(dirname "$OUT")/" 2>/dev/null || true
cc -O2 -Wall -Wextra -I"$C/amiga/include" "$HERE/amihost.c" "$(dirname "$OUT")"/*.o -o "$OUT"
rm -f "$(dirname "$OUT")"/*.o
rm -rf "$CFG"
