#!/bin/bash
# build_fw.sh [rev3_x|rev1_3] [idf.py args...]     (default: rev3_x build)
# One build directory per chip profile (docs/hw/waveshare/CI.md): a stale
# sdkconfig of one profile must never leak into the other.
set -e
cd "$(dirname "$0")/.."
profile=${1:-rev3_x}; shift || true
# an environment with ESP-IDF already exported (the CI's container) keeps it
command -v idf.py >/dev/null || source ~/esp/esp-idf/export.sh >/dev/null 2>&1
# the fixes upstream has not shipped, into this IDF (idempotent; the CI does
# the same to its container's): tools/idf-patches/apply.sh
tools/idf-patches/pin.sh --check >/dev/null || echo "warning: ESP-IDF is not at tools/idf-patches/IDF_COMMIT (tools/idf-patches/pin.sh)"
tools/idf-patches/apply.sh >/dev/null || { echo "tools/idf-patches: a patch does not apply to this IDF"; exit 1; }
dir="build/$profile"
# app-flash writes the app into ota_0, but after an update over Wi-Fi
# (tools/ota.sh) otadata may point at ota_1, and the board would go on
# booting the old image from there: an app-flash also erases otadata, so the
# board boots ota_0, the one just written.
args=()
for a in "$@"; do
  args+=("$a")
  [ "$a" = "app-flash" ] && args+=("erase-otadata")
done
idf.py -B "$dir" -D "SDKCONFIG=$PWD/$dir/sdkconfig" \
  -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.$profile" \
  "${args[@]:-build}"
# the Programmer's stubs are a deflated copy of the library's: stop if it moved on
python3 tools/gen_flasher_stubs.py --check
# an image going onto the board: keep its ELF for its core dumps
for a in "$@"; do case "$a" in flash|app-flash) tools/elf_keep.sh "$profile" ;; esac; done
