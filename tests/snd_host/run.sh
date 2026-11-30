#!/bin/bash
# aos_snd.c on the Mac: an app's sound pulled by the system's thread, against
# a fake speaker drained by the clock.
#
#   tests/snd_host/run.sh
set -e
cd "$(dirname "$0")"
P4=$(cd ../.. && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc -O1 -g -Wall -Wextra -Werror -DAOS_SIM -I"$P4/components/aos_hal/include" \
   -o "$out/t" main.c "$P4/components/aos_hal/aos_snd.c" -lpthread
"$out/t"
