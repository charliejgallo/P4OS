#!/bin/sh
# P4OS - Linux: builds the guest (kernel and disk) with buildroot, in a
# Linux VM (Lima), and leaves it as a system for the card.
#
#   apps/linux/tools/mkimage.sh [step]
#
#   steps: setup     the VM's packages and buildroot (once)
#          config    the kernel's config from board/linux.fragment
#                    (allnoconfig + the fragment), into board/linux.config
#          build     buildroot, all of it
#          out       the system's folder: $OUT/p4os (Image, rootfs.ext2,
#                    name, cmdline.txt) and the sources' list (legal-info)
#          all       config, build, out (the default)
#
# The VM is "p4linux" (limactl), with ~/p4os-linux mounted (writable): the
# external tree is copied there, buildroot's output stays in the VM's own
# disk (~/br/out, case-sensitive and fast). Nothing here goes to git but
# board/linux.config.
#
# What it downloads, the first time: buildroot $BR_VER (~7 MB) and the
# sources it builds from (~300 MB: gcc, binutils, musl, Linux 6.12,
# busybox, ncurses, htop...). See apps/linux/README.md, "The guest".
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
VM=${VM:-p4linux}
BR_VER=${BR_VER:-2026.02.3}
SHARE=${SHARE:-$HOME/p4os-linux}
OUT=${OUT:-$SHARE/out}
EXT=$SHARE/br-ext
BR=\$HOME/br/buildroot-$BR_VER
O=\$HOME/br/out

vm() { limactl shell "$VM" -- bash -c "$1"; }

sync_ext() {
    mkdir -p "$EXT"
    rsync -a --delete "$HERE/buildroot/" "$EXT/"
    [ -f "$EXT/board/linux.config" ] || : > "$EXT/board/linux.config"
}

step_setup() {
    vm "sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -qq build-essential libncurses-dev bc cpio \
        rsync unzip wget file python3 git flex bison libssl-dev libelf-dev e2fsprogs >/dev/null
        mkdir -p ~/br && cd ~/br && [ -d buildroot-$BR_VER ] || \
        { wget -q https://buildroot.org/downloads/buildroot-$BR_VER.tar.xz && tar xf buildroot-$BR_VER.tar.xz; }"
}

step_defconfig() {
    sync_ext
    vm "cd $BR && make O=$O BR2_EXTERNAL=$EXT p4os_rv32_defconfig >/dev/null"
}

step_config() {
    step_defconfig
    vm "cd $BR && make O=$O toolchain linux-extract >/dev/null"
    vm "set -e; cd $O/build/linux-*/ && \
        make ARCH=riscv CROSS_COMPILE=$O/host/bin/riscv32-buildroot-linux-musl- \
             KCONFIG_ALLCONFIG=$EXT/board/linux.fragment allnoconfig >/dev/null && \
        cp .config $EXT/board/linux.config && \
        grep -E '^CONFIG_[A-Z0-9_]+=' $EXT/board/linux.fragment | while IFS== read k v; do \
            if [ \"\$v\" = n ]; then grep -q \"^\$k=\" .config && echo \"  still on: \$k\"; \
            else grep -q \"^\$k=\$v\\\$\" .config || echo \"  not taken: \$k=\$v\"; fi; done; true"
    cp "$EXT/board/linux.config" "$HERE/buildroot/board/linux.config"
    echo "board/linux.config: $(grep -c '^CONFIG_' "$HERE/buildroot/board/linux.config") options on"
}

step_build() {
    step_defconfig
    vm "cd $BR && make O=$O 2>&1 | tail -5"
}

step_out() {
    mkdir -p "$OUT/p4os"
    vm "cp $O/images/Image $O/images/rootfs.ext2 $OUT/p4os/ && cd $BR && make O=$O legal-info >/dev/null 2>&1; \
        cp $O/legal-info/manifest.csv $OUT/p4os-manifest.csv; cp $O/legal-info/host-manifest.csv $OUT/p4os-host-manifest.csv"
    echo "P4OS Linux" > "$OUT/p4os/name"
    ls -la "$OUT/p4os"
}

case "${1:-all}" in
    setup) step_setup ;;
    config) step_config ;;
    build) step_build ;;
    out) step_out ;;
    all) step_config; step_build; step_out ;;
    *) echo "usage: $0 [setup|config|build|out|all]"; exit 2 ;;
esac
