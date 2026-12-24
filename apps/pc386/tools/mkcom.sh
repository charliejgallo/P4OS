#!/bin/sh
# mkcom.sh <sound|video|font> <OUT.COM>: tools/<it>.S as a DOS program (mingw's gcc)
set -e
D=$(cd "$(dirname "$0")" && pwd); CC=${CC:-i686-w64-mingw32-gcc}; t=$(mktemp -d)
$CC -c "$D/$1.S" -o "$t/s.o"
$CC -nostdlib -Wl,-e,_start -Wl,--image-base,0 -Wl,-Ttext,0 "$t/s.o" -o "$t/s.exe"
${CC%gcc}objcopy -O binary -j .text "$t/s.exe" "$t/s.bin"
dd if="$t/s.bin" of="$2" bs=1 skip=256 2>/dev/null
rm -rf "$t"
