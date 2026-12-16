#!/bin/bash
#
# Patches ESP-IDF with the fixes P4OS needs and upstream has not shipped.
# Idempotent: says so if a patch is already in. tools/build_fw.sh runs it
# against the Mac's IDF and the CI against the container's, so the board and
# the releases are built from the same IDF (the version is pinned in both:
# docs/BUILDING.md, "ESP-IDF").
#
#   tools/idf-patches/apply.sh            uses $IDF_PATH or ~/esp/esp-idf
#   tools/idf-patches/apply.sh --check    only reports (exit 1 if one is missing)
#
# 0001  spi_bus_lock.c: `acquiring_dev` read once in bg_exit_core()
#       (espressif/esp-idf#18527, closed upstream but still unfixed in v5.5.7).
#       Another core can clear the field between two reads and the SPI ISR
#       dereferences NULL in resume_dev_in_isr(); from AmoledOS, where the
#       panel's SPI flushing with the radio up hit it. P4OS drives SPI too
#       (the W5500, the header's SPI, the flash's bus lock).
#
set -e
IDF=${IDF_PATH:-$HOME/esp/esp-idf}
HERE=$(cd "$(dirname "$0")" && pwd)
CHECK=0; [ "$1" = "--check" ] && CHECK=1
missing=0
for p in "$HERE"/*.patch; do
    name=$(basename "$p")
    # forward first: `patch -R --dry-run` on an unpatched file says "reversed
    # patch detected, assume -R" and exits 0, which read as "already in"
    if (cd "$IDF" && patch -p1 -N --dry-run -s -f < "$p" > /dev/null 2>&1); then
        if [ $CHECK = 1 ]; then echo "  MISSING $name"; missing=1
        else (cd "$IDF" && patch -p1 -N -s -f < "$p") && echo "  applied $name"; fi
    elif (cd "$IDF" && patch -p1 -R -N --dry-run -s -f < "$p" > /dev/null 2>&1); then
        echo "  in      $name"
    else
        echo "  ?? $name does not apply cleanly to $IDF (another IDF version?)" >&2
        exit 2
    fi
done
exit $missing
