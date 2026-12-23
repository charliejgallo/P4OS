#!/bin/zsh
#
# Uploads the built .so files, and each app's pack, to the board over Wi-Fi,
# without taking the card out, and restarts it so it registers them.
#
#   ./tools/install_apps.sh p4os.local            all of them
#   ./tools/install_apps.sh p4os.local turbo mila just these
#   NORESTART=1 ./tools/install_apps.sh ...       upload only
#
# build_apps.sh BUILDS but does not install: it leaves the .so files in
# apps/<x>/build/. Forget this step and the board goes on running the old
# binaries, and the symptom misleads: the firmware looks updated and the apps
# do not.
#
# What goes to /apps on the card:
#   apps/<x>/build/<x>.so
#   apps/<x>/build/<x>_p4.pak and its parts (.pak.1, .pak.2...) when the app
#   has a pack (monsterhop, turbo, mila, golf). The game reads parts until
#   one is missing, so the parts on the card that this build does not have
#   are deleted first: a stale .pak.2 would be read as the end of the pack.
# And to /web, the app's own portal page: apps/<x>/web/*.js
# (docs/PORTAL-PAGES.md). The portal loads it from there: a page needs no
# restart, only a reload of the portal in the browser, so when nothing but
# pages goes up the board is not restarted.
# And the modules an app loads itself, apps/<x>/build/modules/*.so, to the
# card's apps/<x>/ (aos_hal_module_open: an emulator's cores).
# And the app's catalogues, lang/<code>/aos.<x>.lang (or demo.<x>) and web.<x>.lang, to the
# card's /lang/<code>/, for each language the card has (its _sistema.lang):
# the card's catalogue beats the one the .so carries, so an older one there
# left the app's new texts in Spanish (2026-12-07, the USB analyser). The
# Store brings them with the app; this did not.
#
# It speaks the P4 portal: PUT /api/fs/put?path= (the body is the file,
# streamed, any size), POST /api/fs/delete?path=, POST /api/restart. The
# firmware reads the .so files once at startup, hence the restart.
# The portal's token, for a board that asks for its password here
# (Settings, Portal web; docs/SECURITY.md): P4OS_TOKEN=<token> tools/...
[ -n "$P4OS_TOKEN" ] && curl() { command curl -H "Authorization: Bearer $P4OS_TOKEN" "$@"; }

set -e
ROOT=${0:a:h:h}
HOST=${1:?usage: install_apps.sh <ip-or-name> [app...]}
shift
WANT=("$@")
B="http://$HOST"

files=()
paks=()
webs=()
mods=()
langs=()
for d in $ROOT/apps/*(/); do
    name=${d:t}
    (( ${#WANT[@]} )) && [[ ${WANT[(Ie)$name]} -eq 0 ]] && continue
    so=($d/build/*.so(.N))
    (( ${#so[@]} )) && files+=($so[1])
    for pak in $d/build/*_p4.pak(.N); do
        paks+=(${pak:t})
        files+=($pak $pak.<1-99>(.N))
    done
    webs+=($d/web/*.(js|mjs)(.N))
    # modules the app loads itself (aos_hal_module_open), for apps/<app>/
    for m in $d/build/modules/*.so(.N); do mods+=("$name/${m:t}:$m"); done
    (( ${#so[@]} )) && langs+=($ROOT/lang/*/(aos|demo|web).$name.lang(.N))
done
(( ${#files[@]} + ${#webs[@]} + ${#mods[@]} )) || { echo "nothing built - run ./tools/build_apps.sh first"; exit 1; }

if (( ${#mods[@]} )); then
    echo "== ${#mods[@]} modules -> $HOST/apps/<app>/ =="
    for e in $mods; do
        dst=${e%%:*}; src=${e#*:}
        curl -4 -s -o /dev/null --max-time 10 -X POST "$B/api/fs/mkdir?path=/apps/${dst%/*}" || true
        code=$(curl -4 -sS -o /dev/null -w '%{http_code}' --max-time 600 \
            -X PUT "$B/api/fs/put?path=/apps/$dst" --data-binary "@$src") || code=000
        [[ $code == 2* ]] || { printf "   %-24s FAILED (HTTP %s)\n" $dst $code; exit 1; }
        printf "   %-24s %9s B  ok\n" $dst $(wc -c < $src | tr -d ' ')
    done
    # a module is opened when its app wants it: no restart for these alone
    (( ${#files[@]} + ${#webs[@]} )) || { echo "only modules: no restart needed"; exit 0; }
fi

if (( ${#webs[@]} )); then
    echo "== ${#webs[@]} portal pages -> $HOST/web =="
    curl -4 -s -o /dev/null --max-time 10 -X POST "$B/api/fs/mkdir?path=/web" || true
    for f in $webs; do
        code=$(curl -4 -sS -o /dev/null -w '%{http_code}' --max-time 60 \
            -X PUT "$B/api/fs/put?path=/web/${f:t}" --data-binary "@$f") || code=000
        [[ $code == 2* ]] || { printf "   %-24s FAILED (HTTP %s)\n" ${f:t} $code; exit 1; }
        printf "   %-24s %9s B  ok\n" ${f:t} $(wc -c < $f | tr -d ' ')
    done
    (( ${#files[@]} )) || { echo "only pages: no restart, reload the portal in the browser"; exit 0; }
fi

if (( ${#langs[@]} )); then
    echo "== the apps' catalogues -> $HOST/lang, for the languages on the card =="
    typeset -A have
    for f in $langs; do
        code=${f:h:t}
        if [[ -z ${have[$code]} ]]; then
            have[$code]=no
            got=$(curl -4 -s -o /dev/null -w '%{http_code}' --max-time 10 -r 0-0 \
                "$B/api/fs/get?path=/lang/$code/_sistema.lang") || got=000
            [[ $got == 2* ]] && have[$code]=yes
        fi
        [[ ${have[$code]} == yes ]] || continue
        got=$(curl -4 -sS -o /dev/null -w '%{http_code}' --max-time 60 \
            -X PUT "$B/api/fs/put?path=/lang/$code/${f:t}" --data-binary "@$f") || got=000
        [[ $got == 2* ]] || { printf "   %-32s FAILED (HTTP %s)\n" $code/${f:t} $got; exit 1; }
        printf "   %-32s ok\n" $code/${f:t}
    done
fi

# stale parts of the packs being replaced
for p in $paks; do
    for i in {1..9}; do
        curl -4 -s -o /dev/null --max-time 10 -X POST "$B/api/fs/delete?path=/apps/$p.$i" || true
    done
done

echo "== ${#files[@]} files -> $HOST =="
total=0
for f in $files; do
    name=${f:t}
    size=$(wc -c < $f | tr -d ' ')
    code=$(curl -4 -sS -o /dev/null -w '%{http_code}' --max-time 600 \
        -X PUT "$B/api/fs/put?path=/apps/$name" --data-binary "@$f") || code=000
    if [[ $code == 2* ]]; then
        printf "   %-24s %9s B  ok\n" $name $size
        (( total += size ))
    else
        printf "   %-24s %9s B  FAILED (HTTP %s)\n" $name $size $code
        exit 1
    fi
done
echo "   $total bytes in total"

if [[ -n $NORESTART ]]; then
    echo "not restarting (NORESTART): the board registers them at its next start"
    exit 0
fi
echo "restarting the board (the .so files are read at startup)..."
curl -4 -s -o /dev/null --max-time 10 -X POST "$B/api/restart" || true
for i in {1..60}; do
    sleep 1
    curl -4 -s -o /dev/null --max-time 2 "$B/api/apps" && { echo "   back after ${i} s"; exit 0; }
done
echo "   the board did not answer within a minute: look at it"
exit 1
