#!/bin/bash
# The firmware's store service (components/aos_store/aos_store.c) on the Mac,
# against tools/fake_github.py and against tools/store_cli.py, the reference:
# the same catalogue installed by each onto a card of its own must leave the
# same files, and each must read the other's receipts. Then an update, an
# extra pack kept through it, adopting what was copied by hand, removing, and
# the packages the service has to refuse, with the card left as it was. And
# sources: a second repository looked at, added, its apps offered beside the
# official ones but never in their place, taken off with its apps or without
# them; and a package handed in by itself.
#
#   tests/store_fw_host/run.sh         needs the apps built (tools/build_apps.sh)
#   BUILT=<a tree with apps/*/build> tests/store_fw_host/run.sh
#                                      (brew: mbedtls; cJSON as the firmware takes it)
set -e
cd "$(dirname "$0")"
P4=$(cd ../.. && pwd)
BUILT=${BUILT:-$P4}
MB=${MBEDTLS:-/opt/homebrew/opt/mbedtls}
CJ=$P4/managed_components/espressif__cjson/cJSON       # the firmware's (a firmware build fetches it)
[ -f "$CJ/cJSON.c" ] || CJ=${IDF_PATH:-$HOME/esp/esp-idf}/components/json/cJSON
APPS="hello_app dados emulador golf pinball mila"
for a in $APPS; do
    ls "$BUILT"/apps/$a/build/*.so >/dev/null 2>&1 || { echo "apps/$a is not built in $BUILT: tools/build_apps.sh $a (or BUILT=...)"; exit 1; }
done
out=$(mktemp -d)
PORT=${PORT:-18690}

cc -O1 -g -Wall -Wextra -Werror -DAOS_SIM -DAOS_STORE_ABI=100 \
   -I"$P4/components/aos_hal/include" -I"$P4/components/aos_hal" -I"$P4/components/aos_store/include" -I"$P4/components/aos_backup/include" \
   -I"$CJ" -I"$MB/include" -o "$out/t" main.c fakes.c \
   "$P4/components/aos_store/aos_store.c" "$P4/components/aos_hal/aos_fetch.c" "$P4/components/aos_hal/aos_tls.c" \
   "$P4/components/aos_hal/aos_crypto.c" "$CJ/cJSON.c" -L"$MB/lib" -lmbedtls -lmbedx509 -lmbedcrypto -lpthread

BASE="http://localhost:$PORT/fake/p4os/releases/download/"
dirs=""
for a in golf pinball mila; do dirs="$dirs --packs-dir $BUILT/apps/$a/build"; done
python3 "$P4/tools/gen_store.py" build --release v9.0.0 --out "$out/r1" --built "$BUILT" \
    --only $(echo $APPS | tr ' ' ',') --base "$BASE" $dirs > /dev/null
mkdir "$out/rel"
cp "$out"/r1/* "$out/rel/"
for a in golf pinball mila; do for f in "$BUILT"/apps/$a/build/*_p4.pak*; do ln -s "$f" "$out/rel/$(basename "$f")"; done; done
python3 "$P4/tools/fake_github.py" --dir "$out/rel" --port $PORT --quiet > "$out/fake.log" 2>&1 &
FAKE=$!
# somebody else's repository, on another port
mkdir "$out/rel3"
python3 "$P4/tools/fake_github.py" --dir "$out/rel3" --port $((PORT + 20)) --repo otra/gente --quiet > "$out/fake3.log" 2>&1 &
FAKE3=$!
trap 'rc=$?; kill $FAKE $FAKE3 2>/dev/null || true; wait $FAKE $FAKE3 2>/dev/null || true; rm -rf "$out"; exit $rc' EXIT
for i in $(seq 50); do curl -s -o /dev/null "http://127.0.0.1:$PORT/_fake" && break; sleep 0.1; done

cd "$out"
P4="$P4" BUILT="$BUILT" PORT=$PORT python3 - <<'PY'
import glob, hashlib, io, json, os, shutil, subprocess, sys, zipfile
P4, BUILT, PORT = os.environ["P4"], os.environ["BUILT"], os.environ["PORT"]
LATEST = "http://localhost:%s/fake/p4os/releases/latest/download/" % PORT
CAT = LATEST + "p4os-store.ndjson"
ALL = ["hello_app", "dados", "emulador", "golf", "pinball", "mila"]
fails = 0

def fw(card, *steps, cat=CAT, env=None, dev=True):
    """The C service: a list of (ok, text) per job, and 'list' as a dict.
    The test's servers are http://, so it runs in developer mode unless told
    not to; the board's preferences are a file beside the card."""
    e = dict(os.environ, P4_CARD=card, P4_PREFS=card + ".prefs")
    e.update(env or {})
    first = ["dev=1", "url=" + cat] if dev else []
    p = subprocess.run(["./t"] + first + list(steps), capture_output=True, text=True, env=e, timeout=300)
    jobs, apps = [], {}
    for line in p.stdout.splitlines():
        w = line.split(" ")
        if w[0] in ("ok", "FAILED"):
            jobs.append((w[0] == "ok", line))
        elif len(w) == 5 and w[0] not in ("source", "probed", "proposed"):
            apps[w[0]] = w[1:]
    return jobs, apps, p.stdout + p.stderr

def cli(*args, card, cat=CAT):
    p = subprocess.run([sys.executable, P4 + "/tools/store_cli.py", args[0], "--card", card, "--catalog", cat] + list(args[1:]),
                       capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr

def check(what, ok, detail=""):
    global fails
    print("%-58s %s" % (what, "ok" if ok else "FAILED"))
    if not ok:
        fails += 1
        print("    " + str(detail).replace("\n", "\n    ")[:1800])

def tree(card, receipts=False):
    out = {}
    for d, _, fs in os.walk(card):
        for f in fs:
            rel = os.path.relpath(os.path.join(d, f), card)
            if rel.startswith("apps/.store") and not (receipts and rel.endswith(".json") and "/tmp/" not in rel):
                continue
            out[rel] = hashlib.sha256(open(os.path.join(d, f), "rb").read()).hexdigest()
    return out

def receipt(card, file):
    return json.load(open("%s/apps/.store/%s.json" % (card, file)))

# 1. the same catalogue by the service and by the reference, each on a card of its own
os.mkdir("c"); os.mkdir("py")
jobs, apps, o = fw("c", "refresh", *["install=" + a for a in ALL], "list")
check("the service: an empty card, every app", len(jobs) == 7 and all(j[0] for j in jobs)
      and all(apps[a][0] == "installed" for a in ALL), o)
rc, o2 = cli("install", "--all", card="py")
tc, tp = tree("c"), tree("py")
check("the same files as the reference leaves, byte for byte", rc == 0 and tc == tp and len(tc) > 30,
      sorted(set(tc.items()) ^ set(tp.items()))[:8])
same = all(receipt("c", a)["files"] == receipt("py", a)["files"] and receipt("c", a)["packs"] == receipt("py", a)["packs"]
           and receipt("c", a)["pkg_sha256"] == receipt("py", a)["pkg_sha256"] and receipt("c", a)["ver"] == "v9.0.0" for a in ALL)
check("the same receipts: files, packs, version", same, receipt("c", "mila"))
rc, o = cli("status", card="c")
check("the reference reads the service's receipts", rc == 0 and o.count("up to date") == 6 and "by hand" not in o, o)
jobs, apps, o = fw("py", "refresh", "list")
check("the service reads the reference's receipts", all(apps[a][0] == "installed" for a in ALL), o)
check("nothing left behind in tmp/", not [f for d, _, fs in os.walk("c/apps/.store/tmp") for f in fs], tree("c", True))

# 2. again: nothing is downloaded but the packages
import urllib.request
served = lambda: json.loads(urllib.request.urlopen("http://localhost:%s/_fake" % PORT).read())["bytes"]
b = served()
jobs, apps, o = fw("c", "install=mila")
check("again: the packs on the card are not downloaded", jobs[0][0] and served() - b < 400_000, served() - b)

# 3. an extra by name; all of them; it survives an update
jobs, apps, o = fw("c", "install=pinball:pinball_circo_p4.pak")
check("an extra asked for by name", jobs[0][0] and os.path.exists("c/apps/pinball_circo_p4.pak")
      and not os.path.exists("c/apps/pinball_robots_p4.pak")
      and [p["file"] for p in receipt("c", "pinball")["packs"]] == ["pinball_zombis_p4.pak", "pinball_circo_p4.pak"], o)

# 4. a new release in which one app changed
head = json.loads(open("r1/p4os-store.ndjson").readline())
os.makedirs("built2/apps")
for a in ALL:
    if a != "pinball":
        os.symlink("%s/apps/%s" % (BUILT, a), "built2/apps/" + a)
os.makedirs("built2/apps/pinball/build")
so = glob.glob(BUILT + "/apps/pinball/build/*.so")[0]
open("built2/apps/pinball/build/pinball.so", "wb").write(open(so, "rb").read() + b"\0changed\0")
dirs = sum((["--packs-dir", "%s/apps/%s/build" % (BUILT, a)] for a in ("golf", "pinball", "mila")), [])
subprocess.run([sys.executable, P4 + "/tools/gen_store.py", "build", "--release", "v9.1.0", "--out", "r2", "--built",
                os.path.abspath("built2"), "--only", ",".join(ALL), "--base", head["base"], "--previous",
                "r1/p4os-store.ndjson"] + dirs, capture_output=True, check=True)
for f in os.listdir("r2"):
    shutil.copy("r2/" + f, "rel/" + f)
jobs, apps, o = fw("c", "refresh", "list")
check("a new catalogue: one update", jobs[0][0] and apps["pinball"][:3] == ["update", "v9.1.0", "v9.0.0"]
      and sum(v[0] == "installed" for v in apps.values()) == 5, o)
jobs, apps, o = fw("c", "install=pinball", "list")
check("the update: new code, the extra kept", jobs[0][0] and apps["pinball"][0] == "installed"
      and open("c/apps/pinball.so", "rb").read().endswith(b"\0changed\0")
      and "pinball_circo_p4.pak" in [p["file"] for p in receipt("c", "pinball")["packs"]], o)
apps2 = {json.loads(l)["file"]: json.loads(l) for l in open("r2/p4os-store.ndjson").read().splitlines()[1:]}
head2 = json.loads(open("r2/p4os-store.ndjson").readline())

# 5. copied by hand: seen, adopted when it is the catalogue's, left alone when not
os.makedirs("c2/apps")
shutil.copy(BUILT + "/apps/golf/build/golf.so", "c2/apps/golf.so")
shutil.copy(BUILT + "/apps/golf/build/golf_p4.pak", "c2/apps/golf_p4.pak")
shutil.copy(BUILT + "/apps/mila/build/mila.so", "c2/apps/mila.so")          # without its pack
open("c2/apps/dados.so", "wb").write(b"an older build")
jobs, apps, o = fw("c2", "refresh", "list")
check("by hand: the service says so", apps["golf"][0] == "by_hand" and apps["dados"][0] == "by_hand" and apps["emulador"][0] == "absent", o)
jobs, apps, o = fw("c2", "adopt", "list")
check("adopt: a receipt for the catalogue's, the pack with it", jobs[0][0] and "2 adopted, 1 left" in jobs[0][1]
      and apps["golf"][0] == "installed" and apps["dados"][0] == "by_hand"
      and receipt("c2", "golf").get("adopted") is True and receipt("c2", "golf")["packs"][0]["file"] == "golf_p4.pak"
      and receipt("c2", "mila")["packs"] == [] and os.path.exists("c2/lang/en/demo.golf.lang")
      and open("c2/apps/dados.so", "rb").read() == b"an older build", o)

# 5b. the ones that are not the catalogue's: all installed over, in one job
open("c2/apps/pinball.so", "wb").write(b"a build made at home")
shutil.copy(BUILT + "/apps/pinball/build/pinball_zombis_p4.pak", "c2/apps/pinball_zombis_p4.pak")
shutil.copy(BUILT + "/apps/pinball/build/pinball_circo_p4.pak", "c2/apps/pinball_circo_p4.pak")       # an extra, the catalogue's
open("c2/apps/pinball_casino_p4.pak", "wb").write(b"an extra that is not the catalogue's")
os.makedirs("c2/data/pinball"); open("c2/data/pinball/puntajes.txt", "w").write("12345\n")
b = served()
golf_before = receipt("c2", "golf")
jobs, apps, o = fw("c2", "replace", "list")
got = served() - b
check("replace: every app copied by hand that was not the catalogue's, in one job", jobs[0][0] and "2 replaced by the catalogue's, 0 left" in jobs[0][1]
      and apps["dados"][0] == "installed" and apps["pinball"][0] == "installed"
      and open("c2/apps/dados.so", "rb").read() == open(BUILT + "/apps/dados/build/dados.so", "rb").read()
      and open("c2/apps/pinball.so", "rb").read()[:4] == b"\x7fELF" and receipt("c2", "pinball").get("adopted") is not True, o)
check("...its packs on the card not downloaded again, the extra that was whole kept as its own", got < 600_000
      and [p["file"] for p in receipt("c2", "pinball")["packs"]] == ["pinball_zombis_p4.pak", "pinball_circo_p4.pak"], (got, receipt("c2", "pinball").get("packs")))
check("...what is not the catalogue's left as it was, and what the app saved", open("c2/apps/pinball_casino_p4.pak", "rb").read() == b"an extra that is not the catalogue's"
      and open("c2/data/pinball/puntajes.txt").read() == "12345\n" and receipt("c2", "golf") == golf_before, o)
jobs, apps, o = fw("c2", "replace")
check("...again: none left to replace", jobs[0][0] and "0 replaced" in jobs[0][1], o)

# 6. remove
before = tree("c")
langs = [x for x in before if x.endswith("/demo.mila.lang")]     # one per language it is translated to
jobs, apps, o = fw("c", "remove=mila", "remove=nothing", "list")
t = tree("c", True)
check("remove: files, packs and receipt; the rest stays", jobs[0][0] and not jobs[1][0] and apps["mila"][0] == "absent"
      and not [x for x in t if "mila" in x] and "apps/golf_p4.pak" in t and langs
      and len(before) - len(tree("c")) == 4 + len(langs), (len(before), len(tree("c")), langs, o))    # its .so and the three parts of its pack; tree() leaves receipts out

# 6b. set aside by the loader (it fell twice while loading): seen, and installing again is the way back
os.rename("c/apps/dados.so", "c/apps/dados.so.off")
open("c/apps/.store/tmp/f0", "w").write("left by an install that a restart cut")
jobs, apps, o = fw("c", "list")
check("set aside by the loader: the service says so", apps["dados"][0] == "set_aside"
      and not os.path.exists("c/apps/.store/tmp/f0"), o)
jobs, apps, o = fw("c", "install=dados", "list")
check("...and installing it again puts it back", jobs[0][0] and apps["dados"][0] == "installed"
      and os.path.exists("c/apps/dados.so") and not os.path.exists("c/apps/dados.so.off"), o)

# 7. a firmware that is too old for the catalogue
bad = dict(apps2["dados"]); bad["fw_min"] = "9.9.9"
open("rel/old.ndjson", "w").write(json.dumps(head2) + "\n" + json.dumps(bad) + "\n")
os.mkdir("c3")
jobs, apps, o = fw("c3", "refresh", "list", "install=dados", cat=LATEST + "old.ndjson", env={"FAKE_FW": "v0.29.0-5-gefef5a5"})
check("a newer firmware's app: listed as not fitting, refused", apps["dados"][3] == "no-fit" and not jobs[1][0]
      and "needs P4OS 9.9.9" in jobs[1][1] and tree("c3") == {}, o)

# ---- packages that must be refused: a catalogue each, the card as it was
def rezip(data, edit, method=zipfile.ZIP_STORED):
    z = zipfile.ZipFile(io.BytesIO(data))
    files = {n: z.read(n) for n in z.namelist()}
    edit(files)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", method) as out:
        for n, d in files.items():
            out.writestr(n, d)
    return buf.getvalue()

def relist(files):
    m = json.loads(files["p4app.json"])
    m["files"] = [{"path": n, "size": len(d), "sha256": hashlib.sha256(d).hexdigest()} for n, d in files.items() if n != "p4app.json"]
    files["p4app.json"] = json.dumps(m).encode()

n_bad = 0
def bad_case(what, expect, mutate_pkg=None, mutate_entry=None, pre=None):
    global n_bad
    n_bad += 1
    card = "bad%d" % n_bad
    os.makedirs(card)
    if pre:
        pre(card)
    e = json.loads(json.dumps(apps2["hello_app"]))
    if mutate_pkg:
        data = mutate_pkg(open("rel/hello_app.p4app", "rb").read())
        open("rel/bad%d.p4app" % n_bad, "wb").write(data)
        e["pkg"].update(url="v9.1.0/bad%d.p4app" % n_bad, size=len(data), sha256=hashlib.sha256(data).hexdigest())
    if mutate_entry:
        mutate_entry(e)
    open("rel/bad%d.ndjson" % n_bad, "w").write(json.dumps(head2) + "\n" + json.dumps(e) + "\n")
    before = tree(card, True)
    jobs, apps, o = fw(card, "refresh", "install=hello_app", cat=LATEST + "bad%d.ndjson" % n_bad)
    after = tree(card, True)
    check("refused: " + what, len(jobs) == 2 and jobs[0][0] and not jobs[1][0] and expect in jobs[1][1] and after == before
          and not [f for d, _, fs in os.walk(card + "/apps/.store/tmp") for f in fs], (o, set(after) ^ set(before)))

bad_case("not the bytes the catalogue names", "not the one published", mutate_entry=lambda e: e["pkg"].update(sha256="0" * 64))
bad_case("another size", "expected", mutate_entry=lambda e: e["pkg"].update(size=e["pkg"]["size"] + 1))
bad_case("another ABI", "ABI", mutate_entry=lambda e: e.update(abi=101))
def esc(f): f["apps/../../evil.so"] = b"x"; relist(f)
bad_case("a path that climbs out", "may not write", mutate_pkg=lambda d: rezip(d, esc))
def sysf(f): f["menu.txt"] = b"x"; relist(f)
bad_case("a file outside apps/, web/ and lang/", "may not write menu.txt", mutate_pkg=lambda d: rezip(d, sysf))
def lang3(f): f["lang/en/x/deep.lang"] = b"x"; relist(f)
bad_case("a folder deeper than a package's", "may not write", mutate_pkg=lambda d: rezip(d, lang3))
def other_so(f): f["apps/doom.so"] = b"x"; relist(f)
bad_case("another app's .so", "may not write apps/doom.so", mutate_pkg=lambda d: rezip(d, other_so))
def hidden(f): f["apps/.store/evil.so"] = b"x"; relist(f)
bad_case("a file among the receipts", "may not write", mutate_pkg=lambda d: rezip(d, hidden))
def unlisted(f): f["web/extra.js"] = b"x"
bad_case("a file p4app.json does not list", "not the ones its p4app.json lists", mutate_pkg=lambda d: rezip(d, unlisted))
def changed(f): f["web/hello.js"] = f["web/hello.js"] + b"//"
bad_case("a file changed after p4app.json", "not what p4app.json says", mutate_pkg=lambda d: rezip(d, changed))
bad_case("a compressed package", "without compression", mutate_pkg=lambda d: rezip(d, lambda f: None, zipfile.ZIP_DEFLATED))
def wrong_id(f):
    m = json.loads(f["p4app.json"]); m["id"] = "demo.other"; f["p4app.json"] = json.dumps(m).encode()
bad_case("a package that says it is another app", "not what the catalogue lists", mutate_pkg=lambda d: rezip(d, wrong_id))
bad_case("not a zip at all", "not a package", mutate_pkg=lambda d: b"P4OS" * 300)
bad_case("a zip cut short", "", mutate_pkg=lambda d: d[:len(d) // 2])
def owned(card):
    os.makedirs(card + "/apps/.store"); os.makedirs(card + "/web")
    open(card + "/web/hello.js", "w").write("theirs")
    json.dump({"file": "other", "id": "x.other", "files": [{"path": "web/hello.js"}], "packs": []}, open(card + "/apps/.store/other.json", "w"))
bad_case("a file that is another package's", "belongs to other", pre=owned)

# 8. a catalogue that does not read must not take the place of the one that does
open("rel/broken.ndjson", "w").write("this is not a catalogue\n")
jobs, apps, o = fw("c", "refresh", "list", cat=LATEST + "broken.ndjson")
check("a catalogue that does not read: the old one stays", not jobs[0][0] and len(apps) == 6 and apps["golf"][0] == "installed", o)
open("rel/future.ndjson", "w").write(json.dumps(dict(head2, schema=2)) + "\n")
jobs, apps, o = fw("c", "refresh", "list", cat=LATEST + "future.ndjson")
check("a catalogue of a schema to come: says so, the old one stays", not jobs[0][0] and "update P4OS" in jobs[0][1] and len(apps) == 6, o)

# ---- sources: somebody else's repository beside the official one
PORT3 = int(PORT) + 20
THEIRS = "http://localhost:%d/otra/gente/releases/latest/download/p4os-store.ndjson" % PORT3
def package(file, app_id, name):
    """hello_app's package made into another app's."""
    def edit(f):
        f["apps/%s.so" % file] = f.pop("apps/hello_app.so")
        for k in [k for k in f if k.startswith(("lang/", "web/"))]:
            del f[k]
        m = json.loads(f["p4app.json"]); m.update(file=file, id=app_id, name={"es": name, "en": name}); f["p4app.json"] = json.dumps(m).encode()
        relist(f)
    return rezip(open("rel/hello_app.p4app", "rb").read(), edit)
def entry(file, app_id, name, data):
    e = json.loads(json.dumps(apps2["hello_app"]))
    e.update(file=file, id=app_id, name={"es": name, "en": name}, ver="v1.0.0", cat="juegos")
    e.pop("packs", None); e.pop("shots", None)
    e["pkg"].update(url="v1.0.0/%s.p4app" % file, size=len(data), sha256=hashlib.sha256(data).hexdigest())
    return e
tercero = package("tercero", "x.tercero", "De Terceros")
open("rel3/tercero.p4app", "wb").write(tercero)
dados_falso = package("dados", "x.dados", "Dados de otro")
open("rel3/dados.p4app", "wb").write(dados_falso)
head3 = {"schema": 1, "source": {"name": "Otra Gente", "by": "Alguien", "url": "https://example.org/otra", "about": {"es": "Apps de otra gente", "en": "Other people's apps"}},
         "cats": [], "release": "v1.0.0", "base": "http://localhost:%d/otra/gente/releases/download/" % PORT3}
open("rel3/p4os-store.ndjson", "w").write("\n".join(json.dumps(x) for x in (head3, entry("tercero", "x.tercero", "De Terceros", tercero),
                                                                             entry("dados", "x.dados", "Dados de otro", dados_falso))) + "\n")
def sources(o):
    return [l.split(" ") for l in o.splitlines() if l.startswith("source ")]

os.mkdir("s0")
jobs, apps, o = fw("s0", "look=" + THEIRS, dev=False)
check("an http:// source without developer mode: refused", not jobs[0][0] and "developer mode" in jobs[0][1], o)
jobs, apps, o = fw("c", "refresh", "add=" + THEIRS, "sources")
check("adding a source nobody looked at: refused", jobs[0][0] and not jobs[1][0] and "look at the source first" in jobs[1][1] and len(sources(o)) == 1, o)
jobs, apps, o = fw("c", "look=" + THEIRS, "probed", "add=" + THEIRS, "sources", "list")
src = sources(o)
check("looked at, then added: who it says it is", jobs[0][0] and jobs[1][0] and '"name":"Otra Gente"' in o and "probed 1 apps=2" in o, o)
check("its apps beside the official ones, never in their place", len(src) == 2 and "source 1 Otra Gente apps=1 skipped=1 loaded=1" in o
      and apps["tercero"][0] == "absent" and apps["tercero"][3].endswith("+") and apps["dados"][0] == "installed"
      and not apps["dados"][3].endswith("+") and len(apps) == 7, o)
jobs, apps, o = fw("c", "install=tercero", "install=dados", "sources", "list")
r = receipt("c", "tercero")
check("an app of that source: installed, its receipt says whose", jobs[0][0] and apps["tercero"][0] == "installed"
      and r["source"]["name"] == "Otra Gente" and r["source"]["catalog"] == THEIRS and os.path.exists("c/apps/tercero.so")
      and receipt("c", "dados")["source"]["name"] == "P4OS" and len(sources(o)) == 2, o)
jobs, apps, o = fw("c", "refresh", "sources", "list")
check("a refresh brings both catalogues", jobs[0][0] and len(sources(o)) == 2 and "tercero" in apps, o)

# a package handed in: by itself, not in the place of the store's
open("c/in.p4app", "wb").write(package("suelto", "x.suelto", "Suelto"))
open("c/hello.p4app", "wb").write(open("rel/hello_app.p4app", "rb").read())
open("c/otro.p4app", "wb").write(tercero)
jobs, apps, o = fw("c", "sideload=in.p4app", "sideload=/hello.p4app", "sideload=otro.p4app", "sideload=../x.p4app")
check("a package handed in: installed, the file left where it was", jobs[0][0] and os.path.exists("c/apps/suelto.so")
      and receipt("c", "suelto")["source"] == {"name": "local", "url": "", "catalog": ""} and os.path.exists("c/in.p4app"), o)
check("...but not an app the store offers", not jobs[1][0] and "is in the Tienda (P4OS)" in jobs[1][1]
      and not jobs[2][0] and "is in the Tienda (Otra Gente)" in jobs[2][1] and "FAILED refused: sideload" in o, o)

# what is on the card and no source lists is in the list too: by its receipt, or as a .so and no more
shutil.copy("c/apps/suelto.so", "c/apps/a_mano.so")
jobs, apps, o = fw("c", "list", "install=suelto", "install=a_mano", "adopt", "list")
check("a package handed in and a .so copied by hand: listed, as what they are", apps["suelto"] == ["installed", "local", "local", "fits~"]
      and apps["a_mano"] == ["by_hand", "-", "-", "fits!"] and apps["dados"][3] == "fits", o)
check("...and neither can be brought from a source", not jobs[0][0] and jobs[0][1].endswith("kind=14") and not jobs[1][0]
      and not os.path.exists("c/apps/.store/a_mano.json"), o)
cat_text = subprocess.run(["./t", "dev=1", "url=" + CAT, "catalog"], capture_output=True, text=True,
                          env=dict(os.environ, P4_CARD="c", P4_PREFS="c.prefs")).stdout
local = {json.loads(l)["file"]: json.loads(l) for l in cat_text.splitlines() if l.startswith("{") and "\"local\"" in l}
check("their lines in the catalogue's text", local.get("suelto", {}).get("local") == "pkg" and local["suelto"]["id"] == "x.suelto"
      and local["suelto"]["name"]["es"] == "Suelto" and local.get("a_mano", {}).get("local") == "hand"
      and local["a_mano"]["pkg"]["installed"] == os.path.getsize("c/apps/a_mano.so"), cat_text[-600:])
jobs, apps, o = fw("c", "remove=suelto", "remove=a_mano", "list")
check("the package handed in is removed like any other; the .so by hand is not the store's", jobs[0][0] and "suelto" not in apps
      and not os.path.exists("c/apps/suelto.so") and not jobs[1][0] and apps["a_mano"][0] == "by_hand", o)
os.remove("c/apps/a_mano.so")
fw("c", "sideload=in.p4app")

# the source taken off: without its apps, then with them
jobs, apps, o = fw("c", "unsource=1:0", "sources", "list")
check("a source taken off, its apps kept: listed as nobody's now", jobs[0][0] and len(sources(o)) == 1
      and apps["tercero"][0] == "installed" and apps["tercero"][3] == "fits~"
      and os.path.exists("c/apps/tercero.so") and os.path.exists("c/apps/.store/tercero.json"), o)
jobs, apps, o = fw("c", "sideload=otro.p4app")
check("a package over what a source installed: refused", not jobs[0][0] and "remove it first" in jobs[0][1], o)
jobs, apps, o = fw("c", "look=" + THEIRS, "add=" + THEIRS, "unsource=1:1", "unsource=0:1", "sources", "list")
check("taken off with its apps; the official one stays", jobs[1][0] and jobs[2][0] and "with 1 of its apps" in jobs[2][1]
      and not os.path.exists("c/apps/tercero.so") and not os.path.exists("c/apps/.store/tercero.json")
      and len(sources(o)) == 1 and apps["dados"][0] == "installed" and os.path.exists("c/apps/suelto.so"), o)

# how each failure is told to the screen: its kind, to say it in the person's language
kinds = {}
for card in ("k1", "k2", "k3"):
    os.mkdir(card)
jobs, apps, o = fw("k1", "refresh", "install=nothing", "remove=nothing", "sideload=nothing.p4app", "add=https://example.org/c.ndjson")
kinds["not listed"] = jobs[1][1].endswith("kind=14"); kinds["not the store's"] = jobs[2][1].endswith("kind=16")
kinds["no such package"] = jobs[3][1].endswith("kind=7"); kinds["a source not looked at"] = jobs[4][1].endswith("kind=11")
jobs, apps, o = fw("k2", "refresh", "install=hello_app", cat=LATEST + "bad1.ndjson")
kinds["not the bytes published"] = jobs[1][1].endswith("kind=7")
jobs, apps, o = fw("k2", "refresh", "install=hello_app", cat=LATEST + "bad4.ndjson")
kinds["a path it may not write"] = jobs[1][1].endswith("kind=8")
jobs, apps, o = fw("k3", "refresh", "install=dados", cat=LATEST + "old.ndjson", env={"FAKE_FW": "v0.29.0"})
kinds["a newer firmware's"] = jobs[1][1].endswith("kind=9")
jobs, apps, o = fw("k3", "refresh", cat=LATEST + "nothing-here.ndjson")
kinds["not on the server"] = jobs[0][1].endswith("kind=3")
jobs, apps, o = fw("k3", "refresh", cat=LATEST + "broken.ndjson")
kinds["a catalogue that does not read"] = jobs[0][1].endswith("kind=10")
jobs, apps, o = fw("k3", "refresh", cat="http://localhost:1/x.ndjson")
kinds["nobody answers"] = jobs[0][1].endswith("kind=2")
check("each failure says its kind for the screen", all(kinds.values()), kinds)
# a catalogue that never ends is dropped while it downloads, not once it filled the card
with open("rel/endless.ndjson", "w") as f:
    f.write(open("rel/p4os-store.ndjson").read())
    f.write(" " * (3 * 1024 * 1024) + "\n")
jobs, apps, o = fw("k3", "refresh", cat=LATEST + "endless.ndjson")
check("a catalogue over the limit: stopped, nothing kept", not jobs[0][0] and "it is over 1024 KB" in jobs[0][1] and jobs[0][1].endswith("kind=10")
      and not [n for n in os.listdir("k3/apps/.store") if "catalog.new" in n], o)
os.remove("rel/endless.ndjson")

# a source asked for from the portal: kept for the board to decide, never added
jobs, apps, o = fw("k1", "propose=ana/apps", "propose=ftp://x", "sources")
check("a source proposed: kept, not added", "proposed 1 https://github.com/ana/apps/releases/latest/download/p4os-store.ndjson" in o
      and "proposed 0" in o and len(sources(o)) == 1, o)
jobs, apps, o = fw("s0", "propose=http://localhost:9/c.ndjson", dev=False)
check("...and not an http one without developer mode", "proposed 0" in o, o)

# ---- the system's own firmware, offered by the official catalogue
imgs = {}
for prof in ("rev1_3", "rev3_x"):
    imgs[prof] = b"\xe9" + os.urandom(1500000 + len(prof))
    open("rel/p4os-%s.bin" % prof, "wb").write(imgs[prof])
shutil.copy("rel/p4os-store.ndjson", "rel/fw.ndjson")
subprocess.run([sys.executable, P4 + "/tools/gen_store.py", "fw", "--catalog", "rel/fw.ndjson",
                "rel/p4os-rev1_3.bin", "rel/p4os-rev3_x.bin"], capture_output=True, check=True)
FWCAT = LATEST + "fw.ndjson"
rel_ver = json.loads(open("rel/fw.ndjson").readline())["release"]
def fwline(o):
    return [l for l in o.splitlines() if l.startswith("fw ")][-1].split(" ")
def slot(card):
    return open(card + ".slot", "rb").read() if os.path.exists(card + ".slot") else None
for card in ("w1", "w2", "w3", "w4", "w5"):
    os.mkdir(card)
jobs, apps, o = fw("w1", "refresh", "fw", cat=FWCAT)
check("the catalogue offers a firmware for this board, newer than the one running",
      fwline(o) == ["fw", "1", rel_ver, "rev1_3", "size=%d" % len(imgs["rev1_3"]), "newer=1", "ready=0"] and slot("w1") is None, o)
jobs, apps, o = fw("w1", "refresh", "firmware", "fw", cat=FWCAT)
check("asked for: downloaded, checked and written to the other slot", jobs[1][0] and "restart to run it" in jobs[1][1]
      and slot("w1") == imgs["rev1_3"] and fwline(o)[-1] == "ready=1" and not os.path.exists("w1/apps/.store/tmp/firmware.bin"), o)
jobs, apps, o = fw("w2", "refresh", "firmware", "fw", cat=FWCAT, env={"P4_PROFILE": "rev3_x"})
check("each board gets the image of its own profile", jobs[1][0] and slot("w2") == imgs["rev3_x"] and fwline(o)[3] == "rev3_x", o)
jobs, apps, o = fw("w3", "refresh", "firmware", "fw", cat=FWCAT, env={"P4_PROFILE": "rev9_9"})
check("no image for this board: nothing offered, nothing written", not jobs[1][0] and jobs[1][1].endswith("kind=14")
      and fwline(o)[1] == "0" and slot("w3") is None, o)
newer = {}
for running, want in ((rel_ver, "0"), (rel_ver + "-tienda.2", "1"), (rel_ver + "-tienda.2-5-gabc1234-dirty", "1"),
                      (rel_ver + "-3-gabc1234", "0"), ("v99.0.0", "0"), ("v0.1.0-7-g1234567", "1")):
    jobs, apps, o = fw("w3", "refresh", "fw", cat=FWCAT, env={"FAKE_FW": running})
    newer[running] = fwline(o)[5] == "newer=" + want
check("newer than its own test tags, not than a build made after it", all(newer.values()), newer)
# a test catalogue offers a test tag: not to the board that runs it, or a build made after it
head = json.loads(open("rel/fw.ndjson").readline())
head["fw"]["ver"] = rel_ver + "-tienda.4"
open("rel/fwtest.ndjson", "w").write(json.dumps(head) + "\n" + "".join(open("rel/fw.ndjson").readlines()[1:]))
same = {}
for running, want in ((rel_ver + "-tienda.4", "0"), (rel_ver + "-tienda.4-2-gabc1234-dirty", "0"), (rel_ver + "-tienda.3-2-g7f31098", "1"),
                      (rel_ver + "-tienda.40", "1"), (rel_ver, "0")):
    jobs, apps, o = fw("w3", "refresh", "fw", cat=LATEST + "fwtest.ndjson", env={"FAKE_FW": running})
    same[running] = fwline(o)[5] == "newer=" + want
check("a test tag is not newer than itself", all(same.values()), same)
jobs, apps, o = fw("w3", "refresh", "firmware", cat=FWCAT, env={"FAKE_FW": rel_ver})
check("the one running: not installed again", not jobs[1][0] and jobs[1][1].endswith("kind=18") and slot("w3") is None, o)
head = json.loads(open("rel/fw.ndjson").readline())
head["fw"]["images"]["rev1_3"]["sha256"] = hashlib.sha256(b"another image").hexdigest()
open("rel/fwbad.ndjson", "w").write(json.dumps(head) + "\n" + "".join(open("rel/fw.ndjson").readlines()[1:]))
jobs, apps, o = fw("w4", "refresh", "firmware", "fw", cat=LATEST + "fwbad.ndjson")
check("an image that is not the one published: the flash is not touched", not jobs[1][0] and jobs[1][1].endswith("kind=7")
      and slot("w4") is None and not os.path.exists("w4.slot.part") and fwline(o)[-1] == "ready=0", o)
jobs, apps, o = fw("w4", "refresh", "firmware", cat=FWCAT, env={"FAKE_OTA": "full"})
check("the slot refuses it: said as such", not jobs[1][0] and jobs[1][1].endswith("kind=17") and "does not fit" in jobs[1][1] and slot("w4") is None, o)
# a source that is not the official one may say "fw" all it likes
lines3 = open("rel3/p4os-store.ndjson").read().splitlines()
h3 = json.loads(lines3[0]); h3["fw"] = json.loads(open("rel/fw.ndjson").readline())["fw"]
open("rel3/p4os-store.ndjson", "w").write("\n".join([json.dumps(h3)] + lines3[1:]) + "\n")
jobs, apps, o = fw("w5", "refresh", "look=" + THEIRS, "add=" + THEIRS, "refresh", "sources", "fw", "firmware")
check("only the official source offers firmware", len(sources(o)) == 2 and fwline(o)[1] == "0" and not jobs[-1][0] and slot("w5") is None, o)

# ---- parts of the system: files that go where the system reads them, the official source's only
blobs = {"lang-en-_sistema.lang": b"Hola\tHello\n" * 400, "lang-en-_portal.lang": b"Tienda\tStore\n" * 300,
         "emoji.pak": os.urandom(300000), "c6.bin": os.urandom(120000)}
for name, data in blobs.items():
    open("rel/" + name, "wb").write(data)
def sys_line(file, files, name="Parte"):
    fs = [{"path": p, "url": rel_ver + "/" + asset, "size": len(blobs[asset]), "sha256": hashlib.sha256(blobs[asset]).hexdigest()}
          for p, asset in files]
    digest = hashlib.sha256("".join("%s:%s\n" % (f["path"], f["sha256"]) for f in fs).encode()).hexdigest()
    return {"file": file, "id": "", "sys": True, "name": {"es": name, "en": name}, "about": {"es": "x", "en": "x"}, "cat": "sistema",
            "ver": rel_ver, "fw_min": "0.1.0", "pkg": {"size": sum(f["size"] for f in fs), "sha256": digest, "installed": 0}, "files": fs}
official = open("rel/p4os-store.ndjson").read().splitlines()
def catalogue(name, *lines):
    open("rel/" + name, "w").write("\n".join(official + [json.dumps(l) for l in lines]) + "\n")
    return LATEST + name
LANG = sys_line("sys-lang-en", [("lang/en/_sistema.lang", "lang-en-_sistema.lang"), ("lang/en/_portal.lang", "lang-en-_portal.lang")])
EMOJI = sys_line("sys-emoji", [("fonts/emoji.pak", "emoji.pak")])
C6 = sys_line("sys-c6", [("firmware/c6.bin", "c6.bin")])
SYSCAT = catalogue("sys.ndjson", LANG, EMOJI, C6)
def card_file(card, rel):
    return open(card + "/" + rel, "rb").read() if os.path.exists(card + "/" + rel) else None
for card in ("y1", "y2", "y3", "y4"):
    os.mkdir(card)
jobs, apps, o = fw("y1", "refresh", "list", cat=SYSCAT)
check("parts of the system are listed, as such", apps["sys-lang-en"] == ["absent", rel_ver, "-", "fits*"] and apps["sys-c6"][3] == "fits*"
      and apps["dados"][3] == "fits", o)
jobs, apps, o = fw("y1", "refresh", "install=sys-lang-en", "install=sys-c6", "list", cat=SYSCAT)
r = receipt("y1", "sys-lang-en")
check("installed: each file where the system reads it, and a receipt", jobs[1][0] and jobs[2][0]
      and card_file("y1", "lang/en/_sistema.lang") == blobs["lang-en-_sistema.lang"]
      and card_file("y1", "lang/en/_portal.lang") == blobs["lang-en-_portal.lang"]
      and card_file("y1", "firmware/c6.bin") == blobs["c6.bin"] and r["sys"] is True and len(r["files"]) == 2
      and apps["sys-lang-en"][0] == "installed" and apps["sys-emoji"][0] == "absent" and not os.listdir("y1/apps/.store/tmp"), o)
jobs, apps, o = fw("y1", "remove=sys-lang-en", "list")
check("not removed from the store", not jobs[0][0] and jobs[0][1].endswith("kind=8") and apps["sys-lang-en"][0] == "installed"
      and card_file("y1", "lang/en/_portal.lang") is not None, o)
# on the card already, copied by hand: taken over by its bytes, nothing downloaded
os.makedirs("y2/fonts"); open("y2/fonts/emoji.pak", "wb").write(blobs["emoji.pak"])
os.makedirs("y2/firmware"); open("y2/firmware/c6.bin", "wb").write(b"an older one, or anybody's")
before = served()
jobs, apps, o = fw("y2", "refresh", "list", "adopt", "list", cat=SYSCAT)
check("copied by hand: taken over when it is the catalogue's, left when it is not", "sys-emoji by_hand" in o
      and apps["sys-emoji"][0] == "installed" and receipt("y2", "sys-emoji").get("adopted") is True
      and apps["sys-c6"][0] == "by_hand" and card_file("y2", "firmware/c6.bin") == b"an older one, or anybody's"
      and served() - before < 200000, o)
# a pack the system holds open is not replaced under it: the newer one waits beside it
os.makedirs("y3/fonts"); open("y3/fonts/emoji.pak", "wb").write(b"last year's emoji")
jobs, apps, o = fw("y3", "refresh", "install=sys-emoji", "list", cat=SYSCAT)
check("a newer emoji pack waits beside the one in use", jobs[1][0] and "next start" in jobs[1][1]
      and card_file("y3", "fonts/emoji.pak") == b"last year's emoji" and card_file("y3", "fonts/emoji.pak.new") == blobs["emoji.pak"]
      and apps["sys-emoji"][0] == "installed", o)
jobs, apps, o = fw("y3", "install=sys-emoji")
check("...and asking again downloads nothing", jobs[0][0] and card_file("y3", "fonts/emoji.pak.new") == blobs["emoji.pak"], o)
# what a part of the system may not do
BAD1 = sys_line("sys-evil", [("apps/dados.so", "c6.bin")])
BAD2 = sys_line("sys-two", [("firmware/c6.bin", "c6.bin"), ("../x.bin", "c6.bin")])
BAD3 = json.loads(json.dumps(C6)); BAD3["file"] = "sys-wrong"; BAD3["files"][0]["sha256"] = hashlib.sha256(b"other").hexdigest()
jobs, apps, o = fw("y4", "refresh", "install=sys-evil", "install=sys-two", "install=sys-wrong", "list", cat=catalogue("sysbad.ndjson", BAD1, BAD2, BAD3))
check("a part that would write elsewhere is not offered, or refused whole", "sys-evil" not in apps and not jobs[1][0]
      and not jobs[2][0] and jobs[2][1].endswith("kind=8") and not jobs[3][0] and jobs[3][1].endswith("kind=7")
      and card_file("y4", "firmware/c6.bin") is None and card_file("y4", "apps/dados.so") is None, o)
# and somebody else's source cannot bring one
lines3 = open("rel3/p4os-store.ndjson").read().splitlines()
open("rel3/p4os-store.ndjson", "w").write("\n".join(lines3 + [json.dumps(sys_line("sys-theirs", [("firmware/c6.bin", "c6.bin")]))]) + "\n")
jobs, apps, o = fw("y4", "refresh", "look=" + THEIRS, "add=" + THEIRS, "list", "install=sys-theirs")
check("only the official source offers parts of the system", "sys-theirs" not in apps and not jobs[-1][0]
      and card_file("y4", "firmware/c6.bin") is None, o)
# "New": the apps first listed in the newest release that brought any
def fresh(o):
    l = [x for x in o.splitlines() if x.startswith("fresh ")]
    return sorted(x for x in l[-1].split(" ")[1].split(",") if x) if l else None
def with_first(name, news, firsts, sysline=None):
    ls = [json.loads(x) for x in official]
    if news: ls[0]["news"] = news
    for e in ls[1:]:
        if e["file"] in firsts: e["first"] = firsts[e["file"]]
    if sysline: sysline = dict(sysline, first=news); ls.append(sysline)
    open("rel/" + name, "w").write("\n".join(json.dumps(x) for x in ls) + "\n")
    return LATEST + name
os.mkdir("n1")
jobs, apps, o = fw("n1", "refresh", "fresh", cat=with_first("new1.ndjson", "v9.1.0", {"dados": "v9.1.0", "mila": "v9.1.0", "golf": "v9.0.0"}, LANG))
check("new: the apps of the newest release that brought any", jobs[0][0] and fresh(o) == ["dados", "mila"], o)
jobs, apps, o = fw("n1", "refresh", "fresh", cat=with_first("new2.ndjson", "", {"dados": "v9.1.0"}))
check("...none when the catalogue names no such release", jobs[0][0] and fresh(o) == [], o)
jobs, apps, o = fw("n1", "refresh", "fresh")
check("...nor with a catalogue from before there was one", jobs[0][0] and fresh(o) == [], o)
# every download taken, as when an app's page is fetching its pictures: the
# install waits for one instead of failing (the board, updating to 0.32.0)
import time, urllib.request
big = "http://localhost:%s/fake/p4os/releases/download/v9.0.0/mila_p4.pak" % PORT
def fake_set(q):
    urllib.request.urlopen(urllib.request.Request("http://localhost:%s/_fake?reset=1&%s" % (PORT, q), method="POST")).read()
fake_set("kbps=1500")       # the two that hold the downloads take five seconds
os.mkdir("h1")
t0 = time.time()
jobs, apps, o = fw("h1", "refresh", "hold=" + big, "install=dados", "list")
took = time.time() - t0
fake_set("kbps=0")
check("every download taken: the install waits, and goes through", "held 2" in o and len(jobs) == 2 and jobs[1][0]
      and apps["dados"][0] == "installed" and took > 3, "%.1f s\n%s" % (took, o))
# a page's pictures asked for once and the page left before they ended:
# their slots were kept for good, and every install after failed with
# "could not start the download (-2)" (the board, 2026-11-27, 0.35.0)
for k in (1, 2):
    open("rel/pic%d.jpg" % k, "wb").write(os.urandom(30000))
os.mkdir("s1")
jobs, apps, o = fw("s1", "refresh", "shot=v9.0.0/pic1.jpg", "shot=v9.0.0/pic2.jpg", "install=dados", "list")
check("pictures nobody asks for again give their slots back", o.count("shot 0") == 2 and len(jobs) == 2
      and jobs[1][0] and apps["dados"][0] == "installed", o)
sys.exit(1 if fails else 0)
PY
echo "all passed"
