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
- The screenshots the page names (`img/<name>`) are copied from docs/img.

.github/workflows/pages.yml runs it when a release is published. Locally,
the same with the release's files downloaded, and
`python3 -m http.server -d _site` to look at it (the install buttons need
HTTPS or localhost).
"""
import argparse
import datetime
import html
import json
import os
import re
import shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "site")
IMG = os.path.join(ROOT, "docs", "img")
BASE = "https://charliejgallo.github.io/P4OS/"
PROFILES = ["rev1_3", "rev3_x"]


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


def apps_html(cats, apps):
    by = {}
    for a in apps:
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
            c = a.get("colors") or ["6A5AF0", "3A2FB0"]
            c1, c2 = c[0], c[1] if len(c) > 1 else c[0]
            letter = html.escape(name[:1].upper() or "?")
            out.append(
                f'    <li><span class="ico" style="background:linear-gradient(135deg,#{c1},#{c2})" aria-hidden="true">{letter}</span>'
                f'<div><b>{html.escape(name)}</b><span>{html.escape(about)}</span></div></li>')
        out.append("  </ul></div>")
    return "\n".join(out)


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
    s = s.replace("<!-- @@APPS@@ -->", apps_html(cats, apps))
    s = s.replace("@@APP_COUNT@@", count).replace("@@GAME_COUNT@@", str(games))
    s = s.replace("@@VERSION@@", html.escape(a.release)).replace("@@BASE@@", a.base)
    left = re.findall(r"@@[A-Z_]+@@", s)
    if left:
        raise SystemExit(f"index.html: not filled: {sorted(set(left))}")
    with open(page, "w", encoding="utf-8") as f:
        f.write(s)

    for name in sorted(set(re.findall(r'src="img/([^"]+)"', s))):
        os.makedirs(os.path.join(a.out, "img"), exist_ok=True)
        shutil.copyfile(os.path.join(IMG, name), os.path.join(a.out, "img", name))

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

    if a.fw:
        firmware(a.fw, a.out, a.release)
    print(f"{a.out}: {len(apps)} apps ({games} games), release {a.release}"
          + (", firmware for " + " and ".join(PROFILES) if a.fw else ", no firmware"))


if __name__ == "__main__":
    main()
