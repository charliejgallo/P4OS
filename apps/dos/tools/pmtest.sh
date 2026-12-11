#!/bin/sh
# pmtest.sh <out.com>: PMTEST.COM from pmtest.s (GNU as for i686, any target)
set -e
d=$(dirname "$0")
AS=${AS:-i686-w64-mingw32-as}
OBJCOPY=${OBJCOPY:-i686-w64-mingw32-objcopy}
t=$(mktemp -d)
$AS "$d/pmtest.s" -o "$t/pmtest.o"
$OBJCOPY -O binary -j .text "$t/pmtest.o" "$t/pmtest.bin"
tail -c +257 "$t/pmtest.bin" > "$1"            # the COM starts at 100h
rm -rf "$t"
