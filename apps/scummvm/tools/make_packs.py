#!/usr/bin/env python3
"""P4OS - ScummVM: the Store's packs of the games ScummVM may give away.

Downloads each game as ScummVM's own site publishes it (freeware, see the
licence that goes inside each pack), and repacks it as the app unpacks it
(main/svm_files.c): a zip WITHOUT compression whose files are under the
game's folder ("sky/sky.dsk"), with the engine's data file (sky.cpt,
queen.tbl, lure.dat, drascula.dat, from ScummVM 2.9.1's sources) and the
game's licence. Past 8 MB a pack goes in parts (<name>.pak, .pak.1, ...) as
the Store and tools/install_apps.sh want.

    python3 apps/scummvm/tools/make_packs.py <out_dir> [--cache <dir>] [pack ...]

Nothing of this goes into git: the packs are files of a release
(store/packs.json, which the main session keeps).
"""
import argparse
import io
import os
import sys
import urllib.request
import zipfile

SITE = "https://downloads.scummvm.org/frs/extras/"
DATA = "https://raw.githubusercontent.com/scummvm/scummvm/v2.9.1/dists/engine-data/"
PART = 8 * 1000 * 1000

# pack -> (folder in the card's scummvm/, [(zip on the site, files to take)], engine data, licence note)
# "files to take": None takes every file of the zip (without its folders).
PACKS = {
    "sky": ("sky", [("Beneath%20a%20Steel%20Sky/bass-cd-1.2.zip", None)], ["sky.cpt"]),
    "queen": ("queen", [("Flight%20of%20the%20Amazon%20Queen/FOTAQ_Talkie-1.1.zip", None)], ["queen.tbl"]),
    "lure": ("lure", [("Lure%20of%20the%20Temptress/lure-1.1.zip", None)], ["lure.dat"]),
    "lure_es": ("lure-es", [("Lure%20of%20the%20Temptress/lure-es-1.1.zip", None)], ["lure.dat"]),
    "drascula": ("drascula", [
        ("Drascula_%20The%20Vampire%20Strikes%20Back/drascula-1.0.zip", None),
        ("Drascula_%20The%20Vampire%20Strikes%20Back/drascula-int-1.1.zip", None),
        ("Drascula_%20The%20Vampire%20Strikes%20Back/drascula-audio-2.0.zip", None),
    ], ["drascula.dat"]),
    # the engines' data files alone, into scummvm/ itself: for the games the
    # person brings (their own copies need them as much as these)
    "datos": ("", [], ["sky.cpt", "queen.tbl", "lure.dat", "drascula.dat"]),
}

# never in a pack: macOS's leftovers and the copy-protection sheets and
# manuals (ScummVM skips the protection; the manuals are on ScummVM's site)
SKIP_EXT = (".pdf",)


def fetch(url, cache):
    name = url.rsplit("/", 1)[1]
    path = os.path.join(cache, name) if cache else None
    if path and os.path.exists(path):
        with open(path, "rb") as f:
            return f.read()
    print("  downloading", url, file=sys.stderr)
    req = urllib.request.Request(url, headers={"User-Agent": "p4os-make-packs"})
    with urllib.request.urlopen(req) as r:
        data = r.read()
    if path:
        with open(path, "wb") as f:
            f.write(data)
    return data


def build(name, out, cache):
    folder, zips, data = PACKS[name]
    files = {}
    for z, take in zips:
        blob = fetch(SITE + z, cache)
        with zipfile.ZipFile(io.BytesIO(blob)) as zf:
            for info in zf.infolist():
                if info.is_dir() or "__MACOSX" in info.filename:
                    continue
                base = info.filename.rsplit("/", 1)[-1]
                if base.startswith(".") or base.lower().endswith(SKIP_EXT):
                    continue
                if take is not None and base not in take:
                    continue
                # a game's licence and readme keep a name of their own per zip
                if base.lower() in ("readme.txt", "readme", "license.txt") and base in files:
                    base = z.rsplit("/", 1)[1].replace(".zip", "") + "-" + base
                files[base] = zf.read(info)
    for d in data:
        files[d] = fetch(DATA + d, cache)
    pak = "scummvm_%s_p4.pak" % name
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_STORED) as zf:
        for base in sorted(files):
            zf.writestr((folder + "/" if folder else "") + base, files[base])
    blob = buf.getvalue()
    # the parts: <pak>, <pak>.1, <pak>.2 ...
    for old in os.listdir(out):
        if old == pak or old.startswith(pak + "."):
            os.remove(os.path.join(out, old))
    parts = [blob[i:i + PART] for i in range(0, len(blob), PART)] or [b""]
    for i, p in enumerate(parts):
        with open(os.path.join(out, pak if i == 0 else "%s.%d" % (pak, i)), "wb") as f:
            f.write(p)
    print("%-28s %6.1f MB  %d part(s)  %d files" % (pak, len(blob) / 1e6, len(parts), len(files)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--cache", help="a folder that keeps the downloads between runs")
    ap.add_argument("packs", nargs="*", help="sky queen lure lure_es drascula datos (all if none)")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    if a.cache:
        os.makedirs(a.cache, exist_ok=True)
    for name in a.packs or list(PACKS):
        if name not in PACKS:
            sys.exit("no such pack: %s" % name)
        build(name, a.out, a.cache)


if __name__ == "__main__":
    main()
