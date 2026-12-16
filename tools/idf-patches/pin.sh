#!/bin/bash
#
# Puts ESP-IDF at the commit P4OS is built with (IDF_COMMIT, beside this
# script) and applies the patches (apply.sh). The CI runs it in its container
# before building; on the Mac it moves ~/esp/esp-idf (or $IDF_PATH) the same
# way, so the board's builds and the releases come from one IDF.
#
# Why a commit and not a tag (2026-12-16): release/v5.5 at a45de8cc
# (v5.5.6-436, 2026-11-15) has the ESP32-P4 fixes after v5.5.6 (the L1 cache
# left stale by the bootloader that broke esp_mmu_map_init, PMP and PSRAM XIP
# with older bootloaders, the DSI clock on rev 1.3) and still mbedtls before
# 3.6.8. v5.5.7 moved to mbedtls 3.6.8, and esp-zigbee-lib 2.1.x (a binary
# built on v5.5.6) then faults in crypto_secure_msg as soon as the board's
# Zigbee network runs: the firmware made with v5.5.7 rolled back on the
# board. Move on when esp-zigbee-lib ships a build for the newer IDF.
#
#   tools/idf-patches/pin.sh           check out, submodules, patches
#   tools/idf-patches/pin.sh --check   only says whether IDF is at the commit
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
IDF=${IDF_PATH:-$HOME/esp/esp-idf}
WANT=$(head -1 "$HERE/IDF_COMMIT")
HAVE=$(git -C "$IDF" rev-parse HEAD 2>/dev/null || echo none)
if [ "$1" = "--check" ]; then
    [ "$HAVE" = "$WANT" ] && { echo "  IDF at $WANT"; exit 0; }
    echo "  IDF at $HAVE, P4OS wants $WANT (tools/idf-patches/pin.sh)"; exit 1
fi
if [ "$HAVE" != "$WANT" ]; then
    git config --global --add safe.directory "$IDF" 2>/dev/null || true
    # the patched files would block the checkout: back to clean first
    git -C "$IDF" checkout -q -- . 2>/dev/null || true
    git -C "$IDF" cat-file -e "$WANT^{commit}" 2>/dev/null || git -C "$IDF" fetch -q --depth 1 origin "$WANT"
    git -C "$IDF" checkout -q "$WANT"
    git -C "$IDF" submodule update -q --init --recursive --depth 1
    echo "  IDF moved to $WANT"
fi
"$HERE/apply.sh"
