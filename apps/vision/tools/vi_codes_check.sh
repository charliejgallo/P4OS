#!/bin/bash
#
# P4OS - Vision: the code readers on pictures, on the Mac
# (tools/vi_codes_check.c). The same files the app builds: main/vi_codes.c
# and quirc; aos_hal is not needed by them in the simulator's build.
#
#   apps/vision/tools/vi_codes_check.sh a.ppm b.ppm ...
set -euo pipefail
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=$HERE/build/check
mkdir -p "$OUT"
LV=$(cd "$HERE/../.." && pwd)/sim/lvgl
cc -O2 -DAOS_SIM -w -I"$HERE/main" -I"$HERE/../../components/aos_hal/include" -I"$LV" -I"$LV/.." \
   -I"$HERE/../../sim" "$HERE/tools/vi_codes_check.c" "$HERE/main/vi_codes.c" "$HERE"/main/quirc/*.c \
   -o "$OUT/vi_codes_check" -lm
exec "$OUT/vi_codes_check" "$@"
