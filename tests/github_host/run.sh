#!/bin/bash
# The GitHub client (apps/github) on the Mac, with the sanitizers on: its
# readers against input written by hand, random and huge (readers.c), and its
# HTTP client against tools/fake_github_api.py (http.c, run_http.py): paging,
# 304, the two limits, redirects, and above all that the token never reaches
# a host that is not the API. The two at the same time, half a minute in all.
# Nothing leaves this machine.
#
#   tests/github_host/run.sh [seed]        (brew: mbedtls)
set -e
cd "$(dirname "$0")"
P4=$(cd ../.. && pwd)
A="$P4/apps/github/main"
MB=${MBEDTLS:-/opt/homebrew/opt/mbedtls}
PORT=${PORT:-18643}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
CF="-std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Werror -DGH_HOST_TEST -DAOS_SIM -fsanitize=address,undefined -fno-sanitize-recover=undefined"

cc $CF -I"$A" -o "$out/readers" readers.c "$A"/{gh_util,gh_json,gh_rules,gh_hl,gh_lines,md_read}.c &
B1=$!
cc $CF -I"$A" -I"$P4/components/aos_hal/include" -I"$P4/components/aos_hal" -I"$MB/include" -o "$out/http" \
   http.c ../fetch_host/fakes.c "$A"/{gh_http,gh_tinfl,gh_rules,gh_util}.c "$P4"/components/aos_hal/{aos_tls,aos_crypto}.c \
   -L"$MB/lib" -lmbedtls -lmbedx509 -lmbedcrypto -lpthread
wait $B1

"$out/readers" "${1:-1}" > "$out/readers.log" 2>&1 &
R=$!
rc=0
python3 run_http.py "$out/http" "$P4/tools/fake_github_api.py" "$out" "$PORT" || rc=1
wait $R || rc=1
cat "$out/readers.log"
[ $rc = 0 ] && echo "all passed"
exit $rc
