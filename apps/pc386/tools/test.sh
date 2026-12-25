#!/bin/sh
# The tests that need no board: apps/pc386/tools/test.sh [folder]
#   the 32-bit guest on the PC as the Mac builds it, and as RISC-V code (if
#   ESP-IDF's compiler is there); the disks' files; the maths; and FreeDOS
#   (apps/dos/freedos) booted from floppies made here: it formats and fills a
#   hard disk, plays SOUND.COM, shows VIDEO.COM and FONT.COM, and STACKS.COM
#   changes stacks under a fast timer. The PC of those goes by the
#   Mac's clock: some 20 s.
D=$(cd "$(dirname "$0")/.." && pwd)
O=${1:-${TMPDIR:-/tmp}/pc386}
T=$D/tools
B=$D/../dos/freedos/FREEDOS/BIN
mkdir -p "$O"
what=pc
ls "$HOME"/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-gcc >/dev/null 2>&1 && what="pc rv"
make -j4 -C "$T" O="$O" $what > "$O/make.txt" 2>&1 || { tail -20 "$O/make.txt"; exit 1; }
cc -O2 -w "$T/test_files.c" "$D/port/p3c_plat.c" -o "$O/t_files" || exit 1
cc -O2 -w "$T/test_math.c" "$D/port/p3c_math.c" -lm -o "$O/t_math" || exit 1
rm -f "$O"/g_*.txt "$O"/v?.bmp "$O/hd.img" "$O/snd.wav"

python3 "$T/test_disk.py" make "$O/hd.img" "$O/hd.bat" &&
python3 "$T/mkfloppy.py" "$O/hd_a.img" AUTOEXEC.BAT="$O/hd.bat" "$B/FORMAT.EXE" "$B/EDIT.EXE" "$B/EDIT.HLP" "$B/MEM.EXE" || exit 1
for x in SOUND VIDEO FONT STACKS; do
    printf '@ECHO OFF\r\n%s\r\n' $x > "$O/$x.bat"
    python3 "$T/mkfloppy.py" "$O/$x.img" AUTOEXEC.BAT="$O/$x.bat" "$T/$x.COM" || exit 1
done

bad=0
"$O/pc" -g > "$O/g_mac.txt" 2>&1 & a=$!
"$O/t_files" "$O/t.img" > "$O/files.txt" 2>&1 & b=$!
"$O/t_math" > "$O/math.txt" 2>&1 & c=$!
[ "$what" = pc ] || { "$O/rv32" "$O/rv-pc" -g > "$O/g_rv.txt" 2>&1 & d=$!; }
wait $a || bad=1; wait $b || bad=1; wait $c || bad=1
[ -z "$d" ] || wait $d || bad=1
PC="$O/pc -B $D/bios -m 8 -b fd"
$PC -a "$O/hd_a.img" -c "$O/hd.img" 'w(YES/NO)?' 'tYES\n' wFINISHED v > "$O/hd.txt" 2>&1 & a=$!
$PC -A -a "$O/SOUND.img" -w "$O/snd.wav" wSABWOK > "$O/snd.txt" 2>&1 & b=$!
$PC -a "$O/VIDEO.img" f5000 "s$O/v1.bmp" 't ' f1500 "s$O/v2.bmp" 't ' f1500 "s$O/v3.bmp" 't ' f1500 "s$O/v4.bmp" > "$O/vid.txt" 2>&1 & c=$!
$PC -a "$O/FONT.img" f6000 c 't ' f500 c > "$O/font.txt" 2>&1 & d=$!
$PC -r 2 -a "$O/STACKS.img" wSTACKS f200 v > "$O/stacks.txt" 2>&1 & e=$!
wait $a || bad=1; wait $b || bad=1; wait $c || bad=1; wait $d || bad=1; wait $e || bad=1

for f in g_mac g_rv; do
    [ -f "$O/$f.txt" ] || continue
    grep -q "^checks: all ok" "$O/$f.txt" && grep -q "^done" "$O/$f.txt" || { bad=1; cat "$O/$f.txt"; }
    echo "$f: $(grep "^all:" "$O/$f.txt")"
done
echo "files: $(cat "$O/files.txt")"
echo "math: $(cat "$O/math.txt")"
echo "FreeDOS, a hard disk: $(python3 "$T/test_disk.py" check "$O/hd.img" 2>&1 | tail -1)" | tee "$O/r1.txt"
echo "FreeDOS, the sound: $(python3 "$T/test_sound.py" "$O/snd.wav" 2>&1 | tail -1)" | tee "$O/r2.txt"
python3 "$T/test_video.py" "$O"/v1.bmp "$O"/v2.bmp "$O"/v3.bmp "$O"/v4.bmp 2>&1 | tee "$O/r3.txt"
echo "FreeDOS, other letters: $(grep compared "$O/font.txt" | tail -1)"
echo "FreeDOS, an interrupt between SS and SP: $(grep -a "^STACKS" "$O/stacks.txt" | tail -1)"
grep -qa "^STACKS OK" "$O/stacks.txt" || bad=1
[ "$(cat "$O"/r?.txt | grep -c "ok")" = 6 ] || bad=1
[ $bad = 0 ] && echo "all ok" || echo "FAILED"
exit $bad
