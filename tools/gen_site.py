#!/usr/bin/env python3
"""Builds the project page (site/) for GitHub Pages, against a release.

    python3 tools/gen_site.py --release v0.38.0 --store p4os-store.ndjson \\
        --fw rel --out _site

- `--store` is the release's catalogue (p4os-store.ndjson): the page lists
  its apps by category, in English, and counts them.
- `--fw` is a folder with each `p4os-<profile>-full.zip` of the release
  unpacked into `<profile>/` (rev1_3, rev3_x). Their files are copied to
  `firmware/<profile>/`, at the offsets their `flash_args` gives, and an ESP
  Web Tools manifest is written for each. The binaries have to be on the
  page's own site: GitHub's release downloads send no CORS headers, so a
  page cannot fetch them from there.
- Each app's icon is drawn as the board draws it, by default (without the
  3D toy or Line packs): the rounded square with the app's two colours, and
  on it the app's AIC blob from the catalogue, or the firmware's own table
  for its `icon_vec` (components/aos_ui/aos_icon_tables.c, assembled with
  tools/aic.py), or its glyph. The page interprets the blobs with the
  portal's own components/aos_web/aic.js, copied as it is.
- A tap on an app opens its card, as the Store shows it: its description,
  what it needs, its pictures. The page reads them from apps.json, written
  here from the catalogue. With `--shots`, the Store's pictures are copied
  next to the page (shots/); without it apps.json points at the release's
  own files, which an <img> can show too (no CORS needed), only slower.
- The pictures the page names (`img/<name>`) are copied from docs/img, made
  smaller for the web (Pillow).

.github/workflows/pages.yml runs it when a release is published. Locally,
the same with the release's files downloaded, and
`python3 -m http.server -d _site` to look at it (the install buttons need
HTTPS or localhost).
"""
import argparse
import base64
import datetime
import hashlib
import html
import json
import os
import re
import shutil
import sys
import time
import urllib.request
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import aic  # noqa: E402  the C macros -> AIC bytes
import gen_store  # noqa: E402  icon_names(): AOS_ICON_* -> its number

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "site")
IMG = os.path.join(ROOT, "docs", "img")
BASE = "https://charliejgallo.github.io/P4OS/"
PROFILES = ["rev1_3", "rev3_x"]
AIC_JS = os.path.join(ROOT, "components", "aos_web", "aic.js")
TABLES = os.path.join(ROOT, "components", "aos_ui", "aos_icon_tables.c")

# The Material Design Icons an app of the catalogue uses as its glyph (MDI
# 7.4.47, Pictogrammers Free License), by codepoint. The board draws them
# from its glyph font; the page needs their outline.
MDI = {
    0xF07AE: "M6.03 12.03L8.03 15.5L5.5 18.68L2 12.62L6.03 12.03M17 18V15.29C17.88 14.9 18.5 14.03 18.5 13"
             "C18.5 12.43 18.3 11.9 17.97 11.5L19.94 10.35C20.95 9.76 21.3 8.47 20.71 7.46L19.33 5.06C18.74 4.05 "
             "17.45 3.7 16.44 4.28L8.31 9C7.36 9.53 7.03 10.75 7.58 11.71L9.08 14.31C9.63 15.26 10.86 15.59 11.81 "
             "15.04L13.69 13.96C13.94 14.55 14.41 15.03 15 15.29V18C15 19.1 15.9 20 17 20H22V18H17Z",  # cctv
}

# Pictures: the longest side a portrait or a landscape one keeps on the page
MAX_PORTRAIT_W = 720
MAX_LANDSCAPE_W = 960
MAX_BANNER_W = 1600


def en(d):
    if isinstance(d, dict):
        return d.get("en") or d.get("es") or ""
    return d or ""


def read_store(path):
    with open(path, encoding="utf-8") as f:
        lines = [json.loads(l) for l in f if l.strip()]
    head, items = lines[0], lines[1:]
    cats = [(c["id"], en(c["name"])) for c in head.get("cats", [])]
    apps = [a for a in items if a.get("id") and a.get("cat") and a.get("cat") != "sistema" and not a.get("sys")]
    return head, cats, apps


def builtin_icons():
    """AOS_ICON_* number -> its AIC bytes, from the firmware's tables."""
    text = open(TABLES, encoding="utf-8").read()
    arrays = {m.group(1): m.group(2) for m in
              re.finditer(r"static const uint8_t (ICON_\w+)\[\] = \{(.*?)\};", text, re.S)}
    nums = gen_store.icon_names()
    out = {}
    for enum, arr in re.findall(r"\[(AOS_ICON_\w+)\]\s*=\s*\{\s*(ICON_\w+)\s*,", text):
        blob = bytes(aic.assemble(arrays[arr], arr))
        if len(blob) > 5:              # more than the header and END
            out[nums[enum]] = blob
    return out


def icon_data(a, builtin):
    """What draws an app's icon: its gradient ("bg") and one of "aic" (the
    AIC blob, base64), "path" (an MDI outline) or "text" (a glyph that is
    text). The list's canvases carry it as data- attributes, and apps.json
    for the cards."""
    c = a.get("colors") or ["6A5AF0", "3A2FB0"]
    c1, c2 = c[0], c[1] if len(c) > 1 else c[0]
    d = {"bg": f"linear-gradient(#{c1},#{c2})"}
    if a.get("icon"):
        d["aic"] = a["icon"]
    elif a.get("icon_vec") in builtin:
        d["aic"] = base64.b64encode(builtin[a["icon_vec"]]).decode()
    elif a.get("glyph"):
        g = a["glyph"]
        if len(g) == 1 and ord(g) in MDI:
            d["path"] = MDI[ord(g)]
        elif len(g) == 1 and ord(g) >= 0xF0000:
            print(f"{a['id']}: glyph U+{ord(g):X} has no outline in gen_site.MDI: a plain tile", file=sys.stderr)
        else:
            d["text"] = g
    return d


def icon_html(a, builtin):
    """The tile of an app's icon: a canvas the page draws on (site.js), with
    the gradient behind it in CSS so that it is a tile with no script too."""
    d = icon_data(a, builtin)
    attrs = "".join(f' data-{k}="{html.escape(v)}"' for k, v in d.items() if k != "bg")
    return (f'<canvas class="ico" width="52" height="52" style="background:{d["bg"]}"'
            f'{attrs} aria-hidden="true"></canvas>')


# Apps the page shows in a section of their own rather than in the list:
# Hello, the example app, under "Make your own apps", and the seven old
# computers of 0.40 with the Emulator, Linux, the Atari ST and the PC 386 under "Old computers and
# emulators". Their card stays in apps.json,
# for those sections' buttons, and <!-- @@ICON <id> @@ --> in the page
# draws an app's icon anywhere.
OWN_SECTION = {"demo.hello", "demo.amiga", "demo.c64", "demo.spectrum", "demo.dos",
               "demo.scummvm", "demo.ti99", "demo.arduboy", "demo.emulador", "demo.linux",
               "demo.atarist", "demo.pc386"}


def apps_html(cats, apps, builtin):
    by = {}
    for a in apps:
        if a["id"] in OWN_SECTION:
            continue
        by.setdefault(a["cat"], []).append(a)
    out = []
    for cid, cname in cats:
        group = sorted(by.get(cid, []), key=lambda a: en(a["name"]).lower())
        if not group:
            continue
        out.append(f'  <div class="cat"><h3>{html.escape(cname)} · {len(group)}</h3>\n  <ul class="applist">')
        for a in group:
            name = en(a["name"])
            about = en(a.get("about"))
            out.append(f'    <li><button type="button" class="app" data-id="{html.escape(a["id"])}">'
                       f'{icon_html(a, builtin)}'
                       f'<span class="t"><b>{html.escape(name)}</b><span>{html.escape(about)}</span></span>'
                       f'</button></li>')
        out.append("  </ul></div>")
    return "\n".join(out)


# What the Store's chips say for an app's "feat" and "needs", in English
FEAT = {"pad": "Gamepad", "sound": "Sound", "3d": "3D", "bt": "Bluetooth", "portal": "Portal page",
        "net": "Internet", "packs": "Art packs", "landscape": "Landscape", "portrait": "Portrait"}
NEEDS = {"usb-host": "A device on the USB host", "header": "Parts on the 40-pin header"}


def fetch(url, dst, tries=4):
    for n in range(tries):
        try:
            with urllib.request.urlopen(url, timeout=60) as r, open(dst + ".part", "wb") as f:
                shutil.copyfileobj(r, f)
            os.replace(dst + ".part", dst)
            return
        except OSError as e:
            if n == tries - 1:
                raise SystemExit(f"{url}: {e}")
            time.sleep(2 * (n + 1))


def shots(head, apps, out, cache=None):
    """The Store's pictures of every app, from the releases they are in, to
    out/shots/. A cache folder keeps them between local runs."""
    base = head["base"]
    dst = os.path.join(out, "shots")
    os.makedirs(dst, exist_ok=True)
    if cache:
        os.makedirs(cache, exist_ok=True)
    jobs = []
    for a in apps:
        for sh in a.get("shots") or []:
            name = os.path.basename(sh["url"])
            jobs.append((base + sh["url"], os.path.join(cache or dst, name), os.path.join(dst, name)))

    def one(job):
        url, got, final = job
        if not os.path.exists(got):
            fetch(url, got)
        if got != final:
            shutil.copyfile(got, final)

    with ThreadPoolExecutor(8) as pool:
        list(pool.map(one, jobs))
    return len(jobs)


def apps_json(head, cats, apps, local_shots, builtin):
    """The card of every app, for the page's detail view."""
    cname = dict(cats)
    out = {}
    for a in apps:
        extras = [p for p in a.get("packs") or [] if not p.get("need")]
        need_bytes = sum(p.get("size", 0) for p in a.get("packs") or [] if p.get("need"))
        out[a["id"]] = {
            "name": en(a["name"]),
            "icon": icon_data(a, builtin),
            "about": en(a.get("about")),
            "desc": en(a.get("desc")),
            "cat": cname.get(a["cat"], a["cat"]),
            "ver": a.get("ver", ""),
            # what it takes on the card: the package, and the packs it cannot start without
            "size": (a.get("pkg") or {}).get("installed", 0) + need_bytes,
            "extras": [{"name": en(p.get("name")) or p["file"], "size": p.get("size", 0)} for p in extras],
            "feat": [FEAT[f] for f in a.get("feat") or [] if f in FEAT],
            "needs": [NEEDS.get(n, n) for n in a.get("needs") or []],
            "langs": a.get("langs") or [],
            "license": a.get("license", ""),
            "src": a.get("src", ""),
            "shots": [{"src": ("shots/" + os.path.basename(sh["url"])) if local_shots else head["base"] + sh["url"],
                       "w": sh.get("w", 320), "h": sh.get("h", 560)} for sh in a.get("shots") or []],
        }
    return out


def picture(src, dst):
    """A picture of docs/img, no larger than the page shows it (twice, for a
    sharp screen). JPEGs are encoded again, which also drops their EXIF;
    GIFs and SVGs go as they are."""
    ext = os.path.splitext(src)[1].lower()
    if ext not in (".jpg", ".jpeg", ".png"):
        shutil.copyfile(src, dst)
        return
    from PIL import Image
    im = Image.open(src)
    top = MAX_PORTRAIT_W if im.height > im.width else MAX_LANDSCAPE_W
    if im.width > 2.5 * im.height:
        top = MAX_BANNER_W                         # a banner, shown the page's whole width
    if im.width > top:
        im = im.resize((top, round(im.height * top / im.width)), Image.LANCZOS)
    if ext == ".png":
        im.save(dst, optimize=True)
    else:
        im.convert("RGB").save(dst, quality=82, optimize=True, progressive=True)


def firmware(fw_dir, out, version):
    for p in PROFILES:
        src = os.path.join(fw_dir, p)
        with open(os.path.join(src, "flash_args")) as f:
            args = f.read().split()
        parts = []
        dst = os.path.join(out, "firmware", p)
        os.makedirs(dst, exist_ok=True)
        # "--flash_mode dio ... 0x2000 bootloader/bootloader.bin 0x20000 p4os.bin ..."
        for off, rel in zip(args, args[1:]):
            if not re.fullmatch(r"0x[0-9a-fA-F]+", off):
                continue
            name = os.path.basename(rel)
            shutil.copyfile(os.path.join(src, rel), os.path.join(dst, name))
            parts.append({"path": f"{p}/{name}", "offset": int(off, 16)})
        if not any(x["offset"] == 0x20000 for x in parts):
            raise SystemExit(f"{p}: flash_args names no app at 0x20000")
        manifest = {
            "name": "P4OS",
            "version": version,
            "new_install_prompt_erase": True,
            "new_install_improv_wait_time": 0,
            "builds": [{"chipFamily": "ESP32-P4", "parts": sorted(parts, key=lambda x: x["offset"])}],
        }
        with open(os.path.join(out, "firmware", f"manifest-{p}.json"), "w") as f:
            json.dump(manifest, f, indent=2)
            f.write("\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--release", required=True, help="the release's tag, e.g. v0.38.0")
    ap.add_argument("--store", required=True, help="the release's p4os-store.ndjson")
    ap.add_argument("--fw", help="folder with <profile>/ unpacked from each p4os-<profile>-full.zip")
    ap.add_argument("--out", default="_site")
    ap.add_argument("--base", default=BASE, help="the page's address, ending in /")
    ap.add_argument("--shots", action="store_true", help="copy the Store's pictures next to the page")
    ap.add_argument("--cache", help="a folder that keeps the Store's pictures between runs")
    a = ap.parse_args()

    if os.path.exists(a.out):
        shutil.rmtree(a.out)
    shutil.copytree(SRC, a.out)

    head, cats, apps = read_store(a.store)
    games = sum(1 for x in apps if x["cat"] == "juegos")
    # "more than eighty", as the README says it, rounded down to ten
    count = f"more than {len(apps) // 10 * 10}" if len(apps) % 10 else str(len(apps))

    page = os.path.join(a.out, "index.html")
    with open(page, encoding="utf-8") as f:
        s = f.read()
    builtin = builtin_icons()
    s = s.replace("<!-- @@APPS@@ -->", apps_html(cats, apps, builtin))
    by_id = {x["id"]: x for x in apps}

    def one_icon(m):
        if m.group(1) not in by_id:
            raise SystemExit(f"index.html: @@ICON {m.group(1)}: no such app in the catalogue")
        return icon_html(by_id[m.group(1)], builtin)
    s = re.sub(r"<!-- @@ICON ([\w.]+) @@ -->", one_icon, s)
    s = s.replace("@@APP_COUNT@@", count).replace("@@GAME_COUNT@@", str(games))
    s = s.replace("@@VERSION@@", html.escape(a.release)).replace("@@BASE@@", a.base)
    left = re.findall(r"@@[A-Z_]+@@", s)
    if left:
        raise SystemExit(f"index.html: not filled: {sorted(set(left))}")
    shutil.copyfile(AIC_JS, os.path.join(a.out, "aic.js"))

    # The page's own CSS and scripts, named with a stamp of their content, so a
    # visitor's browser does not keep last week's (Pages caches 10 minutes).
    for name in ("style.css", "site.js", "install.js", "aic.js"):
        with open(os.path.join(a.out, name), "rb") as f:
            stamp = hashlib.sha256(f.read()).hexdigest()[:10]
        s = s.replace(f'"{name}"', f'"{name}?v={stamp}"')

    with open(page, "w", encoding="utf-8") as f:
        f.write(s)
    for name in sorted(set(re.findall(r'(?:src|href)="img/([^"]+)"', s))):
        os.makedirs(os.path.join(a.out, "img"), exist_ok=True)
        picture(os.path.join(IMG, name), os.path.join(a.out, "img", name))

    rob = os.path.join(a.out, "robots.txt")
    with open(rob) as f:
        r = f.read().replace("@@BASE@@", a.base)
    with open(rob, "w") as f:
        f.write(r)

    today = datetime.date.today().isoformat()
    with open(os.path.join(a.out, "sitemap.xml"), "w") as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?>\n'
                '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
                f"  <url><loc>{a.base}</loc><lastmod>{today}</lastmod></url>\n"
                "</urlset>\n")

    # GitHub Pages would otherwise run Jekyll over it
    open(os.path.join(a.out, ".nojekyll"), "w").close()

    n = shots(head, apps, a.out, a.cache) if a.shots else 0
    with open(os.path.join(a.out, "apps.json"), "w", encoding="utf-8") as f:
        json.dump(apps_json(head, cats, apps, a.shots, builtin), f, ensure_ascii=False, separators=(",", ":"))

    if a.fw:
        firmware(a.fw, a.out, a.release)
    print(f"{a.out}: {len(apps)} apps ({games} games), release {a.release}"
          + (", firmware for " + " and ".join(PROFILES) if a.fw else ", no firmware")
          + (f", {n} Store pictures" if a.shots else ""))


if __name__ == "__main__":
    main()
