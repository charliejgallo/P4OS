#!/bin/sh
# names.sh: writes port/p3c_names.h, a prefix for every global of core/
# (the simulator links all the apps together). After a new core.
set -e
d=$(cd "$(dirname "$0")/.." && pwd)
t=$(mktemp -d)
h=$d/port/p3c_names.h
echo "/* written by tools/names.sh: core/'s globals, with a prefix */" > "$h"
for f in "$d"/port/*.c; do cc -c -w -I"$d/core" "$f" -o "$t/$(basename "$f" .c).o"; done
nm -g "$t"/*.o | awk 'NF==3 && $2!="U" {print $3}' | sed 's/^_//' | grep -vE '^p3c_|^cpui386_(step|reset)$' | sort -u |
    awk '{printf "#define %s p3c_%s\n", $1, $1}' > "$t/n"
cat "$t/n" >> "$h"
rm -rf "$t"
wc -l "$h"
