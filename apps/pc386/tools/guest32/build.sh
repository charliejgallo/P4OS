#!/bin/sh
# build.sh <out.bin>: guest32 as a flat file, loaded at 10000h
set -e
d=$(dirname "$0")
CC=${CC:-i686-w64-mingw32-gcc}
OBJCOPY=${OBJCOPY:-i686-w64-mingw32-objcopy}
t=$(mktemp -d)
$CC -march=i386 -mtune=i486 -O2 -Wall -ffreestanding -fno-builtin -fno-pic -fno-asynchronous-unwind-tables \
    -mno-stack-arg-probe -fno-tree-loop-distribute-patterns -mpreferred-stack-boundary=2 -nostdlib \
    -Wl,-T,"$d/guest32.ld" -Wl,-e,_start -Wl,--image-base,0 -Wl,--disable-reloc-section "$d/guest32.c" -o "$t/g.exe"
$OBJCOPY -O binary -j .text "$t/g.exe" "$1"
rm -rf "$t"
