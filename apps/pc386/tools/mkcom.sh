#!/bin/sh
# mkcom.sh <sound|video|font|stacks|cdcopy> <OUT.COM>: tools/<it>.S, or .c, as a DOS program (mingw's gcc)
set -e
D=$(cd "$(dirname "$0")" && pwd); CC=${CC:-i686-w64-mingw32-gcc}; t=$(mktemp -d)
if [ -f "$D/$1.c" ]; then
    $CC -m16 -march=i386 -Os -Wall -ffreestanding -fno-pic -fno-asynchronous-unwind-tables -fno-ident \
        -mno-stack-arg-probe -c "$D/$1.c" -o "$t/s.o"
    ${CC%gcc}ld --image-base 0 --section-alignment 4 --file-alignment 4 -T "$D/com.ld" "$t/s.o" -o "$t/s.exe"
    ${CC%gcc}objcopy -O binary -j .text "$t/s.exe" "$2"
else
    $CC -c "$D/$1.S" -o "$t/s.o"
    $CC -nostdlib -Wl,-e,_start -Wl,--image-base,0 -Wl,-Ttext,0 "$t/s.o" -o "$t/s.exe"
    ${CC%gcc}objcopy -O binary -j .text "$t/s.exe" "$t/s.bin"
    dd if="$t/s.bin" of="$2" bs=1 skip=256 2>/dev/null
fi
rm -rf "$t"
