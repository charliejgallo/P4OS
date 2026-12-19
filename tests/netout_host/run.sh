#!/bin/bash
# Network speakers against tools/fake_netaudio.py, on the Mac, loopback and
# the Mac's own Bonjour only (P4_SIM_NETOUT_LOCAL).
#
#   tests/netout_host/run.sh [dlna|cast|airplay|airplay-rsa ...]     (brew: mbedtls; airplay-rsa: pycryptodome)
set -e
cd "$(dirname "$0")"
P4=$(cd ../.. && pwd)
MB=${MBEDTLS:-/opt/homebrew/opt/mbedtls}
out=$(mktemp -d)
H=$P4/components/aos_hal
CJ=$P4/managed_components/espressif__cjson/cJSON       # the firmware's (a firmware build fetches it)
[ -f "$CJ/cJSON.c" ] || CJ=${IDF_PATH:-$HOME/esp/esp-idf}/components/json/cJSON
cc -O1 -g -Wall -Wextra -DAOS_SIM -Wno-unused-parameter -Wno-missing-field-initializers \
   -I"$H/include" -I"$H" -I"$P4/components/aos_ui/include" -I"$MB/include" -I"$CJ" \
   -o "$out/t" main.c ../fetch_host/fakes.c \
   "$H/aos_netout.c" "$H/aos_netout_disc.c" "$H/aos_netout_dlna.c" "$H/aos_netout_cast.c" "$H/aos_netout_raop.c" \
   "$H/aos_tcp.c" "$H/aos_http.c" "$H/aos_tls.c" "$H/aos_crypto.c" "$CJ/cJSON.c" \
   -L"$MB/lib" -lmbedtls -lmbedx509 -lmbedcrypto -lpthread -Wl,-undefined,dynamic_lookup
kinds=${*:-dlna cast airplay}
rc=0
for kk in $kinds; do
    k=${kk%:*}; mode=music
    [ "$kk" != "$k" ] && mode=${kk#*:}
    echo "== $k"
    python3 -u "$P4/tools/fake_netaudio.py" --$k > "$out/fake-$k.log" 2>&1 &
    F=$!
    sleep 1.5
    echo "   ($mode)"
    "$out/t" $k 8 $mode || rc=1
    sleep 1
    kill $F 2>/dev/null || true
    echo "-- the fake:"
    grep -E 'RESULT|answered|Set|Play|Stop|LOAD|LAUNCH|RECORD|SETUP|ANNOUNCE|stream' "$out/fake-$k.log" | tail -8
    last=$(grep RESULT "$out/fake-$k.log" | tail -1)
    echo "$last" | MODE=$mode python3 -c 'import sys,re,os
l=sys.stdin.read(); m=dict(re.findall(r"(\w+)=([0-9.]+)",l))
want_r = 660 if os.environ["MODE"].startswith("music") else 440
ok = (float(m.get("seconds",0))>=4 and 0.9<=float(m.get("realtime",0))<=1.1 and float(m.get("rate",0))==44100
      and abs(float(m.get("freqL",0))-440)<15 and abs(float(m.get("freqR",0))-want_r)<20)
print(("ok   " if ok else "FAIL ")+"the fake heard: "+l.strip()); sys.exit(0 if ok else 1)' || rc=1
done
rm -rf "$out"
exit $rc
