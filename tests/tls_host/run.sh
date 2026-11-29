#!/bin/bash
# aos_tls.c's STARTTLS and the server's certificate, and aos_hal_ping
# (aos_nettools.c), against tools/fake_mail.py on local ports.
#
#   tests/tls_host/run.sh            (brew: mbedtls; openssl for the certificates)
set -e
cd "$(dirname "$0")"
P4=$(cd ../.. && pwd)
MB=${MBEDTLS:-/opt/homebrew/opt/mbedtls}
out=$(mktemp -d)
BASE=${BASE:-17000}
# aos_nettools.c is the Red app's whole toolbox: only aos_hal_ping is called,
# so what else it names stays unresolved until something calls it (never)
cc -O1 -g -Wall -Wextra -DAOS_SIM -Wno-unused-parameter \
   -I"$P4/components/aos_hal/include" -I"$P4/components/aos_hal" -I"$P4/components/aos_apps" \
   -I"$P4/components/aos_apps/include" -I"$P4/components/aos_ui/include" -I"$P4/components/aos_io/include" \
   -I"$MB/include" -o "$out/t" main.c ../fetch_host/fakes.c \
   "$P4/components/aos_hal/aos_tls.c" "$P4/components/aos_apps/aos_nettools.c" \
   -L"$MB/lib" -lmbedtls -lmbedx509 -lmbedcrypto -lpthread -Wl,-undefined,dynamic_lookup
python3 "$P4/tools/fake_mail.py" --base $BASE --certs "$out/certs" > "$out/mail.log" 2>&1 &
MAIL=$!
trap 'kill $MAIL 2>/dev/null; rm -rf "$out"' EXIT
for i in $(seq 1 50); do nc -z 127.0.0.1 $((BASE + 587)) 2>/dev/null && break; sleep 0.1; done
P4_SIM_EXTRA_CA="$out/certs/ca.pem" "$out/t" $((BASE + 587))
