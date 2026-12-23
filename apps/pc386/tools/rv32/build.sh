#!/bin/sh
# build.sh <out-dir>: rv32, and pchost for RISC-V with each CPU, as the app is
# compiled for the board (-Os and the pragmas of its files; OPT changes it)
set -e
d=$(cd "$(dirname "$0")" && pwd)
o=$1
mkdir -p "$o"
cc -O2 -w "$d/rv32.c" -lm -o "$o/rv32"
G=${RVGCC:-$(ls -d ~/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-gcc | tail -1)}
F="-march=rv32imafc_zicsr_zifencei -mabi=ilp32f ${OPT:--O2} -w -DBPP=16 -DRV32 -DI386_ENABLE_FPU -Dputchar=host_putchar -I$d/stub -I$d/../../core $EXTRA -nostartfiles -static -Wl,-Ttext-segment=0x10000000"
R=$(ls "$d"/../../core/*.c | grep -v '/i386.c$')
b() { $G $F $2 "$d/sys.c" "$d/../pchost.c" $R "$d/../../core/$3" -lm -o "$o/rv-$1"; }
b n "" i386.c &
b y "-DUSE_FAST" fast/fast.c &
b pd "-DUSE_FAST -DFAST_PD" fast/fast.c &
wait
ls -l "$o"/rv-*
$G -march=rv32imafc_zicsr_zifencei -mabi=ilp32f -Os -w -nostartfiles -static -Wl,-Ttext-segment=0x10000000 -I"$d/../../../dos/main" \
    "$d/sys.c" "$d/calib.c" "$d/../../../dos/main/xt_cpu.c" "$d/../../../dos/main/xt_pm.c" -lm -o "$o/rv-calib"
