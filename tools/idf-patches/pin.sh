#!/bin/bash
#
# Puts ESP-IDF at the commit P4OS is built with (IDF_COMMIT, beside this
# script) and applies the patches (apply.sh). The CI runs it in its container
# before building; on the Mac it moves ~/esp/esp-idf (or $IDF_PATH) the same
# way, so the board's builds and the releases come from one IDF.
#
# Why components/mbedtls from another commit (2026-12-16): v5.5.7 moved to
# mbedtls 3.6.8, and esp-zigbee-lib 2.1.x, a binary built on v5.5.6, then
# faults in crypto_secure_msg as soon as the board's Zigbee network runs (the
# firmware rolled back on the board). With components/mbedtls as it was at
# MBEDTLS_FROM (release/v5.5 a45de8cc, mbedtls 3.6.7) and the rest v5.5.7,
# Zigbee forms its network and runs. Espressif's workaround (2026-12-17, an
# ABI change in GCM) is CONFIG_MBEDTLS_HARDWARE_AES off: Zigbee runs with
# 3.6.8 that way, but HTTPS goes 25-35 % slower, so the pin stays (BUILDING.md).
# Drop MBEDTLS_FROM when esp-zigbee-lib
# ships a build for the newer IDF (asked in espressif/esp-zigbee-sdk#957).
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
    git -C "$IDF" checkout -q HEAD -- . 2>/dev/null || true
    git -C "$IDF" cat-file -e "$WANT^{commit}" 2>/dev/null || git -C "$IDF" fetch -q --depth 1 origin "$WANT"
    git -C "$IDF" checkout -q "$WANT"
    git -C "$IDF" submodule update -q --init --recursive --depth 1
    echo "  IDF moved to $WANT"
fi
if [ -f "$HERE/MBEDTLS_FROM" ]; then
    MB=$(head -1 "$HERE/MBEDTLS_FROM")
    git -C "$IDF" cat-file -e "$MB^{commit}" 2>/dev/null || git -C "$IDF" fetch -q --depth 1 origin "$MB"
    git -C "$IDF" checkout -q "$MB" -- components/mbedtls
    SUB=$(git -C "$IDF" ls-tree "$MB" components/mbedtls/mbedtls | awk '{print $3}')
    if [ "$(git -C "$IDF/components/mbedtls/mbedtls" rev-parse HEAD 2>/dev/null)" != "$SUB" ]; then
        git -C "$IDF/components/mbedtls/mbedtls" fetch -q --depth 1 origin "$SUB"
        git -C "$IDF/components/mbedtls/mbedtls" checkout -q "$SUB"
    fi
    echo "  components/mbedtls from $MB"
fi
"$HERE/apply.sh"
