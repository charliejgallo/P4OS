#!/bin/sh
# P4OS - Linux: builds the guest (kernel and disk) with buildroot, in a
# Linux VM (Lima), and leaves it as a system for the card.
#
#   apps/linux/tools/mkimage.sh [step]
#
#   steps: setup     the VM's packages and buildroot (once)
#          config    the kernel's config from board/linux.fragment
#                    (allnoconfig with the fragment, and the fragment again
#                    for the choices allnoconfig leaves at their default),
#                    into board/linux.config
#          build     buildroot, all of it
#          out       the system's folder: $OUT/p4os (Image, rootfs.ext4,
#                    name) and the sources' list (legal-info)
#          all       config, build, out (the default)
#
# The VM is "p4linux" (limactl), with ~/p4os-linux mounted: the external
# tree is copied there (the VM only reads it), buildroot's output stays in
# the VM's own disk (~/br/out, case-sensitive and fast) and comes back with
# limactl cp. Nothing here goes to git but board/linux.config.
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
    vm "set -e; cd $O/build/linux-[0-9]*/ && \
        export ARCH=riscv CROSS_COMPILE=$O/host/bin/riscv32-buildroot-linux-musl-; \
        make KCONFIG_ALLCONFIG=$EXT/board/linux.fragment allnoconfig >/dev/null && \
        scripts/kconfig/merge_config.sh -m .config $EXT/board/linux.fragment >/dev/null && \
        make olddefconfig >/dev/null && \
        cp .config ~/br/linux.config && \
        grep -E '^CONFIG_[A-Z0-9_]+=' $EXT/board/linux.fragment | while IFS== read k v; do \
            if [ \"\$v\" = n ]; then grep -q \"^\$k=\" .config && echo \"  still on: \$k\"; \
            else grep -q \"^\$k=\$v\\\$\" .config || echo \"  not taken: \$k=\$v\"; fi; done || true"
    limactl cp "$VM:br/linux.config" "$HERE/buildroot/board/linux.config"
    sync_ext
    echo "board/linux.config: $(grep -c '^CONFIG_' "$HERE/buildroot/board/linux.config") options on"
}

step_build() {
    step_defconfig
    # linux-reconfigure: board/linux.config may have changed (buildroot does
    # not look); the rest only builds what changed
    vm "cd $BR && make O=$O linux-reconfigure all 2>&1 | tail -5"
}

step_out() {
    mkdir -p "$OUT/p4os"
    vm "cd $BR && make O=$O legal-info >/dev/null 2>&1; true"
    rm -f "$OUT/p4os/rootfs.ext2"
    limactl cp "$VM:br/out/images/Image" "$OUT/p4os/Image"
    # rootfs.ext4 is a link to rootfs.ext2 in the VM: the file itself
    limactl cp "$VM:br/out/images/rootfs.ext2" "$OUT/p4os/rootfs.ext4"
    limactl cp "$VM:br/out/legal-info/manifest.csv" "$OUT/p4os-manifest.csv" || true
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
