#!/bin/sh
# pchost.sh <out-dir>: the PC for the Mac, with each of the three CPUs:
# pchost-n (Tiny386's interpreter), pchost-y (USE_FAST), pchost-pd (FAST_PD)
set -e
d=$(cd "$(dirname "$0")" && pwd)
o=$1
mkdir -p "$o"
CC=${CC:-cc}
F="-O2 -g -w -DBPP=32 -DFULL_UPDATE -DI386_ENABLE_FPU -DUSE_FMOPL -Dputchar=host_putchar -I$d/../core $EXTRA"
R=$(ls "$d"/../core/*.c | grep -v '/i386.c$')
$CC $F "$d/pchost.c" $R "$d/../core/i386.c" -lm -o "$o/pchost-n"
$CC $F -DUSE_FAST "$d/pchost.c" $R "$d/../core/fast/fast.c" -lm -o "$o/pchost-y"
$CC $F -DUSE_FAST -DFAST_PD "$d/pchost.c" $R "$d/../core/fast/fast.c" -lm -o "$o/pchost-pd"
