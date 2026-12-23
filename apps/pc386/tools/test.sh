#!/bin/sh
# The tests that need no board and no disk: apps/pc386/tools/test.sh [folder]
#   the 32-bit guest on the PC as the Mac builds it, and as RISC-V code (if
#   ESP-IDF's compiler is there); the disks' files; the maths
D=$(cd "$(dirname "$0")/.." && pwd)
O=${1:-${TMPDIR:-/tmp}/pc386}
mkdir -p "$O"
what=pc
ls "$HOME"/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-gcc >/dev/null 2>&1 && what="pc rv"
make -j4 -C "$D/tools" O="$O" $what > "$O/make.txt" 2>&1 || { tail -20 "$O/make.txt"; exit 1; }
cc -O2 -w "$D/tools/test_files.c" "$D/port/p3c_plat.c" -o "$O/t_files" || exit 1
cc -O2 -w "$D/tools/test_math.c" "$D/port/p3c_math.c" -lm -o "$O/t_math" || exit 1
bad=0; rm -f "$O"/g_*.txt
"$O/pc" -g > "$O/g_mac.txt" 2>&1 & a=$!
"$O/t_files" "$O/t.img" > "$O/files.txt" 2>&1 & b=$!
"$O/t_math" > "$O/math.txt" 2>&1 & c=$!
[ "$what" = pc ] || { "$O/rv32" "$O/rv-pc" -g > "$O/g_rv.txt" 2>&1 & d=$!; }
wait $a || bad=1; wait $b || bad=1; wait $c || bad=1
[ -z "$d" ] || wait $d || bad=1
for f in g_mac g_rv; do
    [ -f "$O/$f.txt" ] || continue
    grep -q "^checks: all ok" "$O/$f.txt" && grep -q "^done" "$O/$f.txt" || { bad=1; cat "$O/$f.txt"; }
    echo "$f: $(grep "^all:" "$O/$f.txt")"
done
echo "files: $(cat "$O/files.txt")"
echo "math: $(cat "$O/math.txt")"
[ $bad = 0 ] && echo "all ok" || echo "FAILED"
exit $bad
