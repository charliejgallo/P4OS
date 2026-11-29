#!/bin/bash
# aos_i18n.c on the Mac: an app's _() in the app's own catalogue even when
# another app is in front (the owner hook, aos_i18n_set_owner); and the
# firmware's English, which travels compressed.
#
#   tests/i18n_host/run.sh
set -e
cd "$(dirname "$0")"
P4=$(cd ../.. && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc -O1 -g -Wall -Wextra -Werror -DAOS_SIM \
   -I"$P4/components/aos_ui/include" -I"$P4/components/aos_ui" -I"$P4/components/aos_hal/include" \
   -o "$out/t" main.c "$P4/components/aos_ui/aos_i18n.c" -lz
mkdir -p "$out/lang"
"$out/t" "$out/lang"
# the firmware's embedded English, compressed (tools/gen_lang.py embed en)
cc -O1 -g -Wall -Wextra -Werror -DAOS_SIM -DREAL_EMBED -Wno-unused-function \
   -I"$P4/components/aos_ui/include" -I"$P4/components/aos_ui" -I"$P4/components/aos_hal/include" \
   -o "$out/e" main.c "$P4/components/aos_ui/aos_i18n.c" "$P4/components/aos_ui/aos_lang_embedded.c" -lz
mkdir -p "$out/lang2"
"$out/e" "$out/lang2"
