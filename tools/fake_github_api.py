#!/usr/bin/env python3
"""A made-up GitHub for the simulator and the tests of apps/github: the part
of the REST API the app uses, with repositories, people and logs that do not
exist. (tools/fake_github.py is another thing: the releases the Tienda
downloads from.)

    python3 tools/fake_github_api.py --port 18443 --certs /tmp/ghcerts
    GH_SIM_API=https://localhost:18443 GH_SIM_RAW=https://127.0.0.1:18444/raw \\
        P4_SIM_EXTRA_CA=/tmp/ghcerts/ca.pem sim/build-github/p4os_sim

Two servers, as in the real thing: the API on --port, and on the next port
"the other host", where the files of the releases, the logs of the jobs and
the raw files are. The second one writes down every Authorization header it
gets: there must never be one (GET /_fake says "leaks").

Tokens it knows (none is real):
    github_pat_FAKE0fine0grained0token      fine-grained, may write
    github_pat_FAKE0read0only0token00      fine-grained, read only
    ghp_FAKE0classic0token000000000000      classic: notifications too

GET  /_fake             what it was asked, what is left, the leaks, the writes
POST /_fake?k=v&...     limit=N (left of the hour), slow=MS, fail=STATUS,
                        fails=N, live=1 (the run that is going starts again),
                        redirect=evil|down|loop|expired (what the logs and the
                        files answer), secondary=1 (the next one), cut=1 (the
                        next body stops half way), reset=1, gzip=N (1 the
                        answers go compressed to who takes it, as GitHub's,
                        0 never, 2 with all the optional parts of the header,
                        3 broken half way, 4 one that opens into 64 MB)

--local owner/name=FOLDER adds a repository with the README of a folder of
this computer and the files its README shows: how a real one looks and what
its pictures take, without asking anybody.
"""
import argparse, base64, gzip, hashlib, json, math, os, random, re, ssl, struct, subprocess, sys, threading, time, zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, quote, unquote, urlsplit

FINE = "github_pat_FAKE0fine0grained0token"
READONLY = "github_pat_FAKE0read0only0token00"
CLASSIC = "ghp_FAKE0classic0token000000000000"

NOW = time.time()
lock = threading.RLock()


def iso(ago):
    return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(NOW - ago))


# ---- pictures, without any library -----------------------------------------------------------------

def png(w, h, f):
    rows = b"".join(b"\0" + b"".join(bytes(f(x, y)) for x in range(w)) for y in range(h))
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + \
        chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b"")


def tide_picture(w=640, h=300):
    def f(x, y):
        def wave(k, a, p):
            return h * 0.62 + a * math.sin(x / w * 2 * math.pi * k + p)
        s = min(1.0, max(0.0, (y - wave(1.5, 38, 0.4)) / 2 + 0.5))
        t = min(1.0, max(0.0, (y - wave(2.2, 22, 2.1) - 46) / 2 + 0.5))
        top = (246 - y * 60 // h, 214 - y * 40 // h, 170 + y * 40 // h)
        d = math.hypot(x - w * 0.74, y - h * 0.3)
        m = min(1.0, max(0.0, 35 - d))
        c = [a + (b - a) * m for a, b in zip(top, (255, 250, 236))]
        c = [a + (b - a) * s for a, b in zip(c, (44, 120, 160))]
        c = [a + (b - a) * t for a, b in zip(c, (22, 72, 112))]
        return tuple(int(v) for v in c)
    return png(w, h, f)


def dial_picture(n=220):
    def f(x, y):
        dx, dy = x - n / 2, y - n / 2
        r, a = math.hypot(dx, dy), math.degrees(math.atan2(dy, dx)) % 30
        if r > n * 0.47:
            return (255, 255, 255)
        if r > n * 0.43 or (r > n * 0.37 and (a < 2.2 or a > 27.8)):
            return (38, 50, 56)
        if abs(dx * 0.5 + dy * 0.86) < 3 and dx * 0.86 - dy * 0.5 > -8 and r < n * 0.33:
            return (214, 72, 60)
        return (238, 242, 244)
    return png(n, n, f)


# ---- the repositories --------------------------------------------------------------------------------

README = """<p align="center">
  <img src="docs/tide.png" alt="A tide drawn at dusk" width="640">
</p>

# Lighthouse

[![build](https://img.example.org/build.svg)](https://github.com/tide-works/lighthouse/actions)
[![license](https://img.example.org/mit.svg)](LICENSE)
![version](https://img.example.org/v2.3.svg)

A **tide clock** for small e-paper displays. It works out the tides on the device, *without a network*, and wakes up once an hour to draw them. :ocean:

## What it does

- Tides for any port with known harmonics
- Sleeps at `12 uA` between two drawings
- Three faces:
  1. the dial
  2. the week
  3. plain numbers
- [x] Daylight saving
- [ ] Moon phases (#41)

> **Note**
> The predictions are not for navigation.

## Install

```sh
git clone https://github.com/tide-works/lighthouse
cd lighthouse
make flash PORT=/dev/ttyUSB0   # the board's port
```

Then give it a port:

```c
#include "lighthouse.h"

int main(void)
{
    lh_port_t p = lh_port("Puerto Azul");
    lh_run(&p, LH_FACE_DIAL);   /* never comes back */
    return 0;
}
```

## Boards

| Board | Panel | Battery | Works |
|:------|:-----:|--------:|:-----:|
| Pebble 2 | 200x200 | 14 months | yes |
| Slate 4 | 400x300 | 9 months | yes |
| Slate 7 | 800x480 | 5 months | not yet |

![The dial](docs/dial.png)

## Thanks

The method is in [docs/method.md](docs/method.md). See also [the first release](https://github.com/tide-works/lighthouse/releases/tag/v1.0.0), #57 and @mira-ok.

---

MIT, see [LICENSE](LICENSE).
"""

MAIN_C = '''/*
 * Lighthouse - a tide clock for e-paper displays
 */
#include <math.h>
#include <stdint.h>
#include "lighthouse.h"

#define HOUR   3600
#define FACES  3

static const char *const NAMES[FACES] = { "dial", "week", "plain" };

/* The height of the water at time t, in centimetres: a sum of cosines,
 * one for each pull of the moon and the sun. */
float lh_height(const lh_port_t *p, uint32_t t)
{
    float h = p->mean;
    for (int i = 0; i < p->n; i++) {
        const lh_wave_t *w = &p->wave[i];
        h += w->amp * cosf(w->speed * (float)(t - p->epoch) / 3600.0f - w->phase);
    }
    return h;
}

static int next_turn(const lh_port_t *p, uint32_t t, uint32_t *when)
{
    float a = lh_height(p, t), b = lh_height(p, t + 60);
    int up = b > a;             // rising now
    for (uint32_t k = 0; k < 14 * HOUR; k += 60) {
        a = b;
        b = lh_height(p, t + k + 120);
        if ((b > a) != up) {
            *when = t + k + 60;
            return up ? LH_HIGH : LH_LOW;
        }
    }
    return LH_NONE;
}

void lh_run(const lh_port_t *p, int face)
{
    if (face < 0 || face >= FACES) face = 0;
    lh_log("face: %s", NAMES[face]);
    for (;;) {
        uint32_t now = lh_clock(), turn = 0;
        int kind = next_turn(p, now, &turn);
        lh_draw(face, p, now, kind, turn);
        lh_sleep(HOUR - now % HOUR);
    }
}
'''

PORTS_PY = '''"""Turns a table of harmonics into the C the firmware carries."""
import csv
import sys

SPEEDS = {"M2": 28.984104, "S2": 30.0, "N2": 28.43973, "K1": 15.041069, "O1": 13.943036}


def port(row):
    # one line of the table: name, mean, then amplitude and phase of each wave
    name, mean, *rest = row
    waves = [(k, float(a), float(g)) for k, a, g in zip(SPEEDS, rest[::2], rest[1::2])]
    return f'{{ "{name}", {float(mean):.1f}f, {len(waves)} }},'


if __name__ == "__main__":
    for r in csv.reader(open(sys.argv[1])):
        print(port(r))
'''

METHOD = """# The method

The height of the water is a sum of cosines:

`h(t) = mean + sum(amp * cos(speed * t - phase))`

| Wave | Speed | Comes from |
|---|--:|---|
| M2 | 28.984 | the moon |
| S2 | 30.000 | the sun |

![dial](dial.png)

Back to [the start](../README.md).
"""

CI_YML = """name: build
on: [push, pull_request]
jobs:
  test:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - name: Run the tests
        run: make test   # on the host
"""

FILES = {
    "README.md": README.encode(),
    "LICENSE": b"MIT License\n\nCopyright (c) 2026 The people of Tide Works\n\nPermission is hereby granted, free of charge...\n",
    "Makefile": b"PORT ?= /dev/ttyUSB0\n\nall: build/lighthouse.bin\n\ntest:\n\t$(CC) -o build/t tests/*.c && build/t\n\nflash: all\n\ttools/flash.sh $(PORT)\n",
    ".github/workflows/build.yml": CI_YML.encode(),
    "src/main.c": MAIN_C.encode(),
    "src/lighthouse.h": b"#pragma once\n#include <stdint.h>\n\ntypedef struct { float amp, speed, phase; } lh_wave_t;\n\ntypedef struct {\n    const char *name;\n    float mean;\n    int n;\n    uint32_t epoch;\n    const lh_wave_t *wave;\n} lh_port_t;\n",
    "src/faces/dial.c": b"/* the dial */\n#include \"../lighthouse.h\"\n",
    "src/faces/week.c": b"/* seven days, a curve each */\n#include \"../lighthouse.h\"\n",
    "tools/ports.py": PORTS_PY.encode(),
    "tools/flash.sh": b"#!/bin/sh\nset -e\nport=${1:-/dev/ttyUSB0}\necho \"to $port\"\nesptool --port \"$port\" write_flash 0 build/lighthouse.bin\n",
    "docs/method.md": METHOD.encode(),
    "docs/tide.png": None,
    "docs/dial.png": None,
    "data/ports.csv": b"Puerto Azul,212,88.1,143,19.2,201,17.5,120,9.1,88,14.0,31\nCabo Gris,180,61.0,99,12.2,160,11.9,71,8.0,75,12.4,20\n",
    "data/tables.bin": bytes(range(256)) * 40,
    "data/harmonics.json": json.dumps({"ports": [{"name": "Port %d" % i, "mean": i * 1.5, "ok": True, "old": None} for i in range(3000)]}, indent=1).encode(),
}


def pictures():
    FILES["docs/tide.png"] = tide_picture()
    FILES["docs/dial.png"] = dial_picture()


def user(n):
    return {"login": n, "type": "Bot" if n.endswith("[bot]") else "User"}


def repo(full, desc, lang, stars, private=False, **k):
    o, n = full.split("/")
    r = {"id": int(hashlib.md5(full.encode()).hexdigest()[:8], 16), "name": n, "full_name": full, "private": private,
         "owner": user(o), "description": desc, "language": lang, "stargazers_count": stars, "forks_count": stars // 11,
         "open_issues_count": 0, "subscribers_count": stars // 40, "default_branch": "main", "archived": False,
         "fork": False, "has_issues": True, "license": {"spdx_id": "MIT", "name": "MIT License"}, "size": 1840,
         "topics": [], "homepage": None, "pushed_at": iso(5400), "updated_at": iso(3000), "html_url": "https://github.com/" + full,
         "permissions": {"admin": private, "push": private, "pull": True}}
    r.update(k)
    return r


REPOS = {r["full_name"].lower(): r for r in [
    repo("tide-works/lighthouse", "A tide clock for small e-paper displays that needs no network", "C", 2384,
         topics=["e-paper", "tides", "embedded", "low-power"], homepage="https://lighthouse.example.org", open_issues_count=74),
    repo("tide-works/buoy", "Measure waves with a phone in a bottle", "Python", 311, pushed_at=iso(86400 * 4)),
    repo("mira-ok/pocket-synth", "Four voices, one knob, no screen", "Rust", 978, pushed_at=iso(86400 * 21)),
    repo("nordlys/paper-maps", "Maps drawn to be printed", "TypeScript", 15230, pushed_at=iso(7200)),
    repo("nordlys/empty-one", None, None, 0, pushed_at=iso(86400 * 300), open_issues_count=0),
    repo("old-harbour/tidecalc", "Tide tables for DOS, kept for history", "Pascal", 42, archived=True, has_issues=False, pushed_at=iso(86400 * 3000)),
    repo("tide-works/atlas", "A chart for every port, each release with all of them", "C", 57, pushed_at=iso(3600)),
    repo("tide-works/harbor", "What is not ready to be seen", "C", 0, private=True, pushed_at=iso(1800)),
]}

PEOPLE = ["mira-ok", "jonas-w", "tealeaf", "ines-r", "okonkwo-d", "pixelotter", "sam-holm"]
LABELS = [("bug", "d73a4a"), ("enhancement", "a2eeef"), ("good first issue", "7057ff"), ("docs", "0075ca"), ("hardware", "fbca04"),
          ("wontfix", "ffffff")]
TITLES = ["The week view cuts the last hour off", "Moon phases on the dial", "Slate 7: the panel stays grey after waking up",
          "Add Cabo Gris to the list of ports", "Battery lasts half of what it says", "The build fails with GCC 15",
          "Explain how to read the harmonics table", "Wrong high tide on the day the clock changes", "A face for the kitchen: bigger numbers",
          "ports.py: accept a comma as the decimal point", "Draw the curve with grey levels", "The drawing is mirrored on Pebble 1"]

ISSUES, COMMENTS, PULLS = {}, {}, {}


def build_issues():
    rnd = random.Random(7)
    for n in range(1, 131):
        pr = n % 5 == 2
        closed = n < 60 and n % 4 != 1
        lab = [LABELS[(n * 7 + k) % len(LABELS)] for k in range(n % 3)]
        body = None if n % 9 == 0 else "Seen on version 2.%d.\n\n1. Turn it on\n2. Wait for the hour\n\nIt draws the hour before.\n" % (n % 4)
        ISSUES[n] = {"number": n, "title": TITLES[n % len(TITLES)], "state": "closed" if closed else "open", "state_reason": "completed" if closed else None,
                     "user": user(PEOPLE[n % len(PEOPLE)]), "labels": [{"name": a, "color": b} for a, b in lab], "comments": rnd.choice([0, 0, 1, 2, 3]),
                     "created_at": iso(86400 * (131 - n) + 4000), "updated_at": iso(3600 * (131 - n) + 900), "closed_at": iso(3600) if closed else None,
                     "assignees": [], "milestone": None, "locked": n == 60, "body": body, "author_association": "NONE",
                     "html_url": "https://github.com/tide-works/lighthouse/%s/%d" % ("pull" if pr else "issues", n)}
        if pr:
            ISSUES[n]["pull_request"] = {"merged_at": iso(4000) if closed and n % 10 == 2 else None}
            ISSUES[n]["draft"] = n % 20 == 7
        COMMENTS[n] = [{"id": n * 1000 + k, "user": user(PEOPLE[(n + k + 1) % len(PEOPLE)]), "created_at": iso(3600 * (131 - n) + 3000 - k * 600),
                        "body": ["It happens here too.", "Which board is it? The log says more with `make log`.", "Fixed in the last version, **thanks**."][k % 3],
                        "author_association": "MEMBER" if k == 1 else "NONE"} for k in range(ISSUES[n]["comments"])]
    ISSUES[130].update(title="Wrong high tide on the day the clock changes", state="open", comments=3, user=user("ines-r"),
                       labels=[{"name": "bug", "color": "d73a4a"}, {"name": "good first issue", "color": "7057ff"}],
                       assignees=[user("mira-ok")], milestone={"title": "2.4"},
                       body="On the day the clocks go back the dial shows the high tide **an hour late** until midnight.\n\n"
                            "## How to see it\n\n1. Set the date to October 25\n2. Look at the dial at 02:30\n\n"
                            "```\nface: dial\nturn: 1793237400 (high)\nlocal: 03:10   <- should be 02:10\n```\n\n"
                            "| Board | Version | Wrong |\n|---|---|:-:|\n| Pebble 2 | 2.3.0 | yes |\n| Slate 4 | 2.3.0 | yes |\n| Slate 4 | 2.2.1 | no |\n\n"
                            "It looks like it came with #127.")
    COMMENTS[130] = [
        {"id": 1, "user": user("jonas-w"), "created_at": iso(5200), "author_association": "MEMBER",
         "body": "Good catch. `lh_local()` keeps the offset it had when it woke up:\n\n```c\nstatic int off;          /* never asked again */\nif (!off) off = tz_offset(t);\n```"},
        {"id": 2, "user": user("mira-ok"), "created_at": iso(3100), "author_association": "OWNER",
         "body": "> keeps the offset it had when it woke up\n\nThen it is wrong for a whole hour in *spring* too. I'll take it."},
        {"id": 3, "user": user("ines-r"), "created_at": iso(1500), "author_association": "NONE", "body": "Happy to test it on both boards :tada:"}]
    ISSUES[127].update(title="Local time without the C library", state="open", comments=1, user=user("jonas-w"), draft=False,
                       pull_request={"merged_at": None}, labels=[{"name": "enhancement", "color": "a2eeef"}],
                       body="Takes 9 KB off the firmware.\n\n- [x] The rules of the time zones\n- [x] Tests\n- [ ] The changelog\n\nCloses #98.",
                       html_url="https://github.com/tide-works/lighthouse/pull/127")
    COMMENTS[127] = [{"id": 127001, "user": user("tealeaf"), "created_at": iso(20000), "author_association": "NONE", "body": "Works on my Slate 4."}]
    ISSUES[128].pop("pull_request", None)


PATCH_TZ = """@@ -12,9 +12,14 @@ static const char *const NAMES[FACES] = { "dial", "week", "plain" };
 
 /* The offset of the local time at 't', in seconds. */
-static int lh_local(uint32_t t)
+static int lh_local(uint32_t t, const lh_zone_t *z)
 {
-    time_t s = t;
-    struct tm tm;
-    localtime_r(&s, &tm);
-    return (int)tm.tm_gmtoff;
+    /* The rule of the zone says when it changes: no table, no C library */
+    int year = lh_year(t);
+    uint32_t on = lh_rule(year, &z->on), off = lh_rule(year, &z->off);
+    bool summer = on < off ? t >= on && t < off : t >= on || t < off;
+    return z->std + (summer ? 3600 : 0);
 }
 
 static int next_turn(const lh_port_t *p, uint32_t t, uint32_t *when)
@@ -61,5 +66,6 @@ void lh_run(const lh_port_t *p, int face)
         uint32_t now = lh_clock(), turn = 0;
         int kind = next_turn(p, now, &turn);
-        lh_draw(face, p, now, kind, turn);
+        now += lh_local(now, &p->zone);
+        lh_draw(face, p, now, kind, turn);     /* in local time */
         lh_sleep(HOUR - now % HOUR);
     }
"""

LONG_PATCH = "@@ -1,2 +1,4000 @@\n one\n two\n" + "".join("+line %d of a table that nobody reads, {%d, %d, %d},\n" % (i, i, i * 3, i * 7) for i in range(3998))

CHANGED = [
    {"filename": "src/main.c", "status": "modified", "additions": 9, "deletions": 6, "patch": PATCH_TZ},
    {"filename": "src/zone.c", "status": "added", "additions": 4, "deletions": 0,
     "patch": "@@ -0,0 +1,4 @@\n+#include \"lighthouse.h\"\n+\n+/* the last Sunday of a month, and its like */\n+uint32_t lh_rule(int year, const lh_when_t *w);\n\\ No newline at end of file"},
    {"filename": "tests/zone.c", "previous_filename": "tests/time.c", "status": "renamed", "additions": 0, "deletions": 0},
    {"filename": "docs/dial.png", "status": "modified", "additions": 0, "deletions": 0},
    {"filename": "data/zones.inc", "status": "added", "additions": 3998, "deletions": 0, "patch": LONG_PATCH},
]
for i in range(40):
    CHANGED.append({"filename": "data/ports/%02d.csv" % i, "status": "modified", "additions": 1, "deletions": 1,
                    "patch": "@@ -1 +1 @@\n-Port %d,212\n+Port %d,213\n" % (i, i)})

MSGS = ["The week view starts on the day it is", "ports.py: a comma as the decimal point\n\nSome tables come like that.", "Slate 4: wait for the panel before sleeping",
        "Merge pull request #122 from tealeaf/cabo-gris", "Cabo Gris", "The dial's hand is drawn last", "Tests for the day the clocks change",
        "docs: where the harmonics come from", "Less current while the panel draws", "Version 2.3.0"]


def sha(i, salt=""):
    return hashlib.sha1(("%s%d" % (salt, i)).encode()).hexdigest()


COMMITS = [{"sha": sha(i), "commit": {"message": MSGS[i % len(MSGS)], "author": {"name": PEOPLE[i % 7].title(), "date": iso(5400 + i * 20000)},
                                      "committer": {"date": iso(5400 + i * 20000)}},
            "author": user(PEOPLE[i % 7]) if i % 6 else None, "parents": [{"sha": sha(i + 1)}],
            "html_url": "https://github.com/tide-works/lighthouse/commit/" + sha(i)} for i in range(124)]

BRANCHES = ["main", "local-time", "slate-7", "week-view"] + ["try/%d" % i for i in range(37)]

STEPS = ["Set up job", "Check out", "Install the tools", "Build for the board", "Run the tests", "Keep the firmware", "Complete job"]
live_from = [NOW]


def run(i, name, title, status, concl, branch, ago, event="push", n=300):
    return {"id": 15511220000 + i, "name": name, "display_title": title, "status": status, "conclusion": concl, "head_branch": branch, "head_sha": sha(i),
            "event": event, "run_number": n - i, "run_attempt": 1, "actor": user(PEOPLE[i % 7]), "created_at": iso(ago), "run_started_at": iso(ago),
            "updated_at": iso(max(0, ago - 190)), "html_url": "https://github.com/tide-works/lighthouse/actions/runs/%d" % (15511220000 + i)}


RUNS = [run(0, "build", "Local time without the C library", "in_progress", None, "local-time", 40, "pull_request"),
        run(1, "build", "Tests for the day the clocks change", "completed", "failure", "local-time", 3900, "pull_request"),
        run(2, "build", "The week view starts on the day it is", "completed", "success", "main", 5400),
        run(3, "docs", "docs: where the harmonics come from", "completed", "success", "main", 5500),
        run(4, "nightly", "nightly", "completed", "cancelled", "main", 40000, "schedule")]
RUNS += [run(i, "build", MSGS[i % len(MSGS)].split("\n")[0], "completed", "failure" if i % 9 == 0 else "success", "main", 40000 + i * 9000) for i in range(5, 64)]


def jobs_of(r):
    i = r["id"] - 15511220000
    out = []
    for k, (name, secs) in enumerate([("test (ubuntu)", 7), ("firmware", 9)]):
        steps, state, concl = [], "completed", "success"
        t0 = time.time() - live_from[0]
        start = NOW - 3900 if i else live_from[0]
        for s, title in enumerate(STEPS):
            st, co = "completed", "success"
            a, b = start + s * secs, start + (s + 1) * secs - 1
            if i == 0:
                if t0 < s * secs: st, co = "queued", None
                elif t0 < (s + 1) * secs: st, co = "in_progress", None
            if r["conclusion"] == "failure" and k == 0 and s >= 4:
                co = "failure" if s == 4 else "success" if s == 6 else "skipped"
            if r["conclusion"] == "cancelled" and s >= 2:
                co = "cancelled" if s == 2 else "skipped"
            z = lambda t: time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(t))
            steps.append({"name": title, "number": s + 1, "status": st, "conclusion": co, "started_at": z(a) if st != "queued" else None,
                          "completed_at": z(b) if st == "completed" else None})
        if any(s["status"] != "completed" for s in steps): state, concl = "in_progress", None
        elif any(s["conclusion"] == "failure" for s in steps): concl = "failure"
        elif any(s["conclusion"] == "cancelled" for s in steps): concl = "cancelled"
        out.append({"id": 44001000000 + i * 10 + k, "run_id": r["id"], "name": name, "status": state, "conclusion": concl, "steps": steps,
                    "started_at": steps[0]["started_at"], "completed_at": steps[-1]["completed_at"], "runner_name": "machine %d" % k,
                    "labels": ["ubuntu-latest"]})
    return out


def live_run(r):
    if r["id"] == 15511220000:
        js = jobs_of(r)
        r = dict(r)
        if all(j["status"] == "completed" for j in js):
            r.update(status="completed", conclusion="success")
        r["run_started_at"] = r["created_at"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(live_from[0]))
        r["updated_at"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    return r


def job_log(jid, lines=4000):
    """the log of a job whose fifth step failed; long, as they are"""
    start = NOW - 3900
    out = []
    def put(step, text, k=0.0):
        t = start + step * 7 + k
        out.append(time.strftime("%Y-%m-%dT%H:%M:%S", time.gmtime(t)) + ".%07dZ " % int((t % 1) * 1e7) + text)
    put(0, "Current runner version: '2.330.0'")
    put(0, "##[group]Operating System"); put(0, "Ubuntu"); put(0, "24.04.3"); put(0, "##[endgroup]")
    put(1, "##[group]Run actions/checkout@v4"); put(1, "with:"); put(1, "  fetch-depth: 1"); put(1, "##[endgroup]")
    put(1, "HEAD is now at %s Tests for the day the clocks change" % sha(1)[:7])
    put(2, "\x1b[36;1mapt-get install gcc-riscv\x1b[0m")
    for i in range(lines):
        put(3, "[%4d/%d] CC build/obj/%s_%d.o" % (i + 1, lines, ["wave", "port", "face", "zone"][i % 4], i), 6.0 * i / lines)
    put(3, "##[warning]src/faces/week.c:31: unused variable 'left'", 6.1)
    put(4, "##[group]Run make test"); put(4, "\x1b[36;1mmake test\x1b[0m"); put(4, "shell: /usr/bin/bash -e {0}"); put(4, "##[endgroup]")
    for i in range(38): put(4, "\x1b[32mok\x1b[0m   %2d  %s" % (i + 1, ["heights", "turns", "ports", "faces"][i % 4]), 1)
    put(4, "\x1b[31mFAIL\x1b[0m 39  the day the clocks go back", 2)
    put(4, "     tests/zone.c:88: expected 02:10, got 03:10", 2)
    put(4, "make: *** [Makefile:6: test] Error 1", 2)
    put(4, "##[error]Process completed with exit code 2.", 3)
    put(6, "Post job cleanup."); put(6, "Cleaning up orphan processes")
    return ("\n".join(out) + "\n").encode()


FIRMWARE = random.Random(3).randbytes(1_400_000)


def release(i, tag, name, body, ago, assets, pre=False):
    return {"id": 9000 + i, "tag_name": tag, "name": name, "body": body, "draft": False, "prerelease": pre, "published_at": iso(ago), "created_at": iso(ago),
            "author": user("mira-ok"), "html_url": "https://github.com/tide-works/lighthouse/releases/tag/" + tag,
            "assets": [{"id": 70000 + i * 10 + k, "name": n, "size": len(d), "download_count": 900 - 100 * k, "state": "uploaded", "content_type": "application/octet-stream",
                        "digest": ("sha256:" + hashlib.sha256(d).hexdigest()) if k != 1 else None,
                        "browser_download_url": "https://github.com/tide-works/lighthouse/releases/download/%s/%s" % (tag, n)} for k, (n, d) in enumerate(assets)]}


NOTES_24 = """## New

- **The week view** starts on the day it is
- Cabo Gris, by @tealeaf (#122)
- `ports.py` takes a comma as the decimal point

## Fixed

- The panel of the Slate 4 no longer stays half drawn

> Update from 2.2 keeps your port.

| File | For |
|---|---|
| `lighthouse-pebble2.bin` | Pebble 2 |
| `lighthouse-slate4.bin` | Slate 4 |
"""
ASSETS = {}
RELEASES = [release(0, "v2.4.0-beta1", "2.4.0 beta 1", "Local time without the C library. **To try, not to keep.**", 86400, [("lighthouse-slate4.bin", FIRMWARE)], True),
            release(1, "v2.3.0", "2.3.0 - The week", NOTES_24, 86400 * 9, [("lighthouse-pebble2.bin", FIRMWARE[:600000]), ("lighthouse-slate4.bin", FIRMWARE), ("ports.csv", b"a,b\n" * 900)])]
RELEASES += [release(2 + i, "v2.2.%d" % (9 - i) if i < 10 else "v1.%d.0" % (45 - i), None, "", 86400 * (30 + 20 * i), []) for i in range(43)]
RELEASES.append(release(60, "v1.0.0", "The first one", "It tells the tide.", 86400 * 900, []))


def heavy(i):
    """a release as those of a store of apps: hundreds of files, and in each
    the whole of who uploaded it, as GitHub sends it"""
    r = release(200 + i, "v0.%d.0" % (60 - i), "Charts %d" % (60 - i), NOTES_24, 86400 * (3 + 9 * i), [])
    u = {k: "https://api.github.com/users/mira-ok/" + k for k in ("followers_url", "following_url", "gists_url", "starred_url", "subscriptions_url",
         "organizations_url", "repos_url", "events_url", "received_events_url")}
    r["assets"] = [{"url": "https://api.github.com/repos/tide-works/atlas/releases/assets/%d" % (800000 + i * 2000 + k), "id": 800000 + i * 2000 + k,
                    "node_id": "RA_" + sha(k, "n")[:24], "name": "port-%04d.chart" % k, "label": "", "uploader": dict(user("mira-ok"), **u, type="User", site_admin=False),
                    "content_type": "application/octet-stream", "state": "uploaded", "size": 9000 + 13 * k, "digest": "sha256:" + hashlib.sha256(b"%d" % k).hexdigest(),
                    "download_count": k % 7, "created_at": iso(9000), "updated_at": iso(9000),
                    "browser_download_url": "https://github.com/tide-works/atlas/releases/download/v0.%d.0/port-%04d.chart" % (60 - i, k)} for k in range(1400 if i == 7 else 250)]
    return r


ATLAS = []
LOCAL = {}
for _r in RELEASES:
    for _a in _r["assets"]:
        ASSETS[_a["id"]] = FIRMWARE[:_a["size"]] if _a["name"].endswith(".bin") else (b"a,b\n" * 900)

NOTES = [{"id": "8100", "reason": "review_requested", "unread": True, "updated_at": iso(900), "last_read_at": None,
          "subject": {"title": "Local time without the C library", "type": "PullRequest", "url": "https://api.github.com/repos/tide-works/lighthouse/pulls/127"},
          "repository": {"full_name": "tide-works/lighthouse", "private": False}},
         {"id": "8101", "reason": "mention", "unread": True, "updated_at": iso(4200), "last_read_at": None,
          "subject": {"title": "Wrong high tide on the day the clock changes", "type": "Issue", "url": "https://api.github.com/repos/tide-works/lighthouse/issues/130"},
          "repository": {"full_name": "tide-works/lighthouse", "private": False}},
         {"id": "8102", "reason": "ci_activity", "unread": True, "updated_at": iso(9000), "last_read_at": None,
          "subject": {"title": "build workflow run failed for local-time branch", "type": "CheckSuite", "url": None},
          "repository": {"full_name": "tide-works/harbor", "private": True}}]

REVIEWS = [{"id": 1, "user": user("mira-ok"), "state": "CHANGES_REQUESTED", "body": "Almost. The southern hemisphere has its summer the other way round: `on > off`.", "submitted_at": iso(30000)},
           {"id": 2, "user": user("tealeaf"), "state": "COMMENTED", "body": "", "submitted_at": iso(20000)},
           {"id": 3, "user": user("mira-ok"), "state": "APPROVED", "body": "", "submitted_at": iso(3000)}]
LINE_COMMENTS = [{"id": 1, "user": user("mira-ok"), "path": "src/main.c", "line": 20, "original_line": 20, "created_at": iso(30000), "pull_request_review_id": 1,
                  "diff_hunk": "@@ -12,9 +12,14 @@\n+    int year = lh_year(t);\n+    bool summer = t >= on && t < off;", "body": "This is never true in `Puerto Azul`."},
                 {"id": 2, "user": user("jonas-w"), "path": "src/main.c", "line": 20, "original_line": 20, "created_at": iso(25000), "pull_request_review_id": 2, "in_reply_to_id": 1,
                  "diff_hunk": "@@ -12,9 +12,14 @@\n+    int year = lh_year(t);\n+    bool summer = t >= on && t < off;", "body": "Right, both orders now."}]

# ---- the servers ---------------------------------------------------------------------------------------

S = {}


def reset():
    S.update(gzip=1, limit=60, used=0, slow=0, fail=0, fails=0, redirect="", secondary=0, cut=0, log=[], leaks=[], writes=[], starred=set(), left_forced=None)


reset()
BASE = {}


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "fake"
    disable_nagle_algorithm = True

    def log_message(self, *a):
        pass

    def tok(self):
        a = self.headers.get("Authorization", "")
        return a.split(" ", 1)[1] if " " in a else ""

    def raw(self, status, body=b"", headers=None, ctype="application/json; charset=utf-8"):
        self.send_response(status)
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        mode = S["gzip"] if len(body) > 600 and "gzip" in self.headers.get("Accept-Encoding", "") and self.command != "HEAD" else 0
        if mode:                    # compressed, and in pieces: nobody knows how long it will be
            z = gzip.compress(bytes(64 << 20) if mode == 4 else body)
            if mode == 2: z = z[:3] + b"\x1f" + z[4:10] + b"\x05\x00extra" + b"a name\0" + b"a comment\0" + b"\x12\x34" + z[10:]
            if mode == 3: z = z[:len(z) // 2] + bytes(200) + z[len(z) // 2 + 200:]
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Encoding", "gzip")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            n = len(z)
            if S["cut"]:
                S["cut"] -= 1
                n, self.close_connection = n // 2, True
            for i in range(0, n, 3001):
                p = z[i:min(n, i + 3001)]
                self.wfile.write(b"%x\r\n" % len(p) + p + b"\r\n")
            if n == len(z): self.wfile.write(b"0\r\n\r\n")
            self.wfile.flush()
            return
        if status not in (204, 205, 304):
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if status in (204, 205, 304) or self.command == "HEAD":
            return
        if S["cut"] and not self.path.startswith("/_fake"):
            S["cut"] -= 1
            self.wfile.write(body[:len(body) // 2])
            self.wfile.flush()
            self.close_connection = True
            return
        self.wfile.write(body)

    def rate(self):
        big = bool(self.tok())
        lim = 5000 if big else 60
        left = max(0, (S["left_forced"] if S["left_forced"] is not None else lim) - S["used"])
        return {"X-RateLimit-Limit": lim, "X-RateLimit-Remaining": left, "X-RateLimit-Used": lim - left, "X-RateLimit-Reset": int(time.time()) + 1500,
                "X-RateLimit-Resource": "core"}

    def out(self, obj, status=200, headers=None, ctype="application/json; charset=utf-8"):
        body = obj if isinstance(obj, bytes) else json.dumps(obj).encode()
        h = dict(self.rate())
        h.update(headers or {})
        if status == 200 and self.command == "GET":
            tag = 'W/"%s"' % hashlib.sha1(body).hexdigest()
            h["ETag"] = tag
            h["Cache-Control"] = "public, max-age=60, s-maxage=60"
            if self.headers.get("If-None-Match") == tag:
                if self.tok():      # a 304 is free only with an account
                    S["used"] -= 1
                    h.update(self.rate())
                return self.raw(304, b"", h)
        self.raw(status, body, h, ctype)

    def err(self, status, msg, headers=None):
        self.out({"message": msg, "documentation_url": "https://docs.github.com/rest"}, status, headers)

    def page(self, items, wrap=None):
        n = min(100, int(self.q.get("per_page", 30)))
        p = max(1, int(self.q.get("page", 1)))
        last = max(1, (len(items) + n - 1) // n)
        links = []
        def link(k, rel):
            q = dict(self.q, page=k, per_page=n)
            return '<%s%s?%s>; rel="%s"' % (BASE["api"], self.path_only, "&".join("%s=%s" % (a, quote(str(b))) for a, b in q.items()), rel)
        if p > 1: links += [link(p - 1, "prev"), link(1, "first")]
        if p < last: links = links + [link(p + 1, "next"), link(last, "last")]
        part = items[(p - 1) * n:p * n]
        self.out(wrap(part) if wrap else part, headers={"Link": ", ".join(links)} if links else None)

    def fake(self):
        q = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
        with lock:
            if self.command == "POST":
                if q.pop("reset", None): reset()
                if q.pop("live", None): live_from[0] = time.time()
                for k, v in q.items():
                    if k == "limit": S["left_forced"], S["used"] = int(v), 0
                    else: S[k] = v if k == "redirect" else int(v)
            b = json.dumps({"asked": S["log"], "used": S["used"], "leaks": S["leaks"], "writes": S["writes"]}).encode()
        self.raw(200, b)

    def do_GET(self):
        u = urlsplit(self.path)
        self.path_only = u.path
        self.q = {k: v[0] for k, v in parse_qs(u.query, keep_blank_values=True).items()}
        n = int(self.headers.get("Content-Length") or 0)
        self.body = self.rfile.read(n) if n else b""
        if u.path == "/_fake":
            return self.fake()
        with lock:
            S["log"].append("%s %s" % (self.command, self.path))
        if S["slow"]:
            time.sleep(S["slow"] / 1000)
        try:
            self.serve([unquote(x) for x in u.path.strip("/").split("/")])
        except (BrokenPipeError, ConnectionResetError, ssl.SSLError):
            self.close_connection = True

    do_POST = do_PATCH = do_PUT = do_DELETE = do_HEAD = do_GET


class Other(H):
    """the other host: raw files, release files, logs. No token may get here."""

    def serve(self, p):
        if self.headers.get("Authorization"):
            S["leaks"].append(self.path)
        if p[0] == "raw":
            full = "/".join(p[1:3]).lower()
            r = REPOS.get(full)
            data = files_of(r).get("/".join(p[4:])) if r and not r["private"] else None
            if data is None:
                return self.raw(404, b"404: Not Found", ctype="text/plain")
            return self.raw(200, data, {"ETag": '"%s"' % hashlib.sha1(data).hexdigest()}, "text/plain")
        if p[0] == "signed-log":
            return self.raw(200, job_log(int(p[1]), int(os.environ.get("FAKE_LOG_LINES", "4000"))), ctype="text/plain")
        if p[0] == "signed-asset":
            d = ASSETS.get(int(p[1]))
            if d is None: return self.raw(404, b"")
            m = self.headers.get("Range")
            if m and m.startswith("bytes="):
                a = int(m[6:].split("-")[0])
                if a >= len(d): return self.raw(416, b"", {"Content-Range": "bytes */%d" % len(d)})
                return self.raw(206, d[a:], {"Content-Range": "bytes %d-%d/%d" % (a, len(d) - 1, len(d))}, "application/octet-stream")
            return self.raw(200, d, ctype="application/octet-stream")
        if p[0] == "loop":
            return self.raw(302, b"", {"Location": "/loop"})
        self.raw(404, b"")


def files_of(r):
    if not r or r["name"] == "empty-one": return {}
    if r["name"] == "lighthouse": return FILES
    if r["full_name"].lower() in LOCAL: return LOCAL[r["full_name"].lower()]
    return {"README.md": ("# %s\n\n%s.\n\nThere is nothing else here yet.\n" % (r["name"], r["description"])).encode(), "src/main.txt": b"nothing\n"}


class Api(H):
    def serve(self, p):
        t = self.tok()
        with lock:
            if S["fail"] and S["fails"]:
                S["fails"] -= 1
                return self.raw(S["fail"], b"<html>unicorn</html>", ctype="text/html")
            if t and t not in (FINE, READONLY, CLASSIC):
                return self.err(401, "Bad credentials")
            if not self.headers.get("User-Agent"):
                return self.raw(403, b"Request forbidden by administrative rules.", ctype="text/plain")
            if self.headers.get("X-GitHub-Api-Version") not in ("2022-11-28", "2026-03-10"):
                return self.err(400, "The version is not one of those supported")
            if p != ["rate_limit"]:
                if S["secondary"]:
                    S["secondary"] -= 1
                    return self.err(403, "You have exceeded a secondary rate limit. Please wait a few minutes before you try again.", {"Retry-After": 2})
                if int(self.rate()["X-RateLimit-Remaining"]) <= 0:
                    return self.err(403, "API rate limit exceeded for 203.0.113.9.")
                S["used"] += 1
        write = self.command not in ("GET", "HEAD")
        if write:
            if not t: return self.err(401, "Requires authentication")
            if t == READONLY: return self.err(403, "Resource not accessible by personal access token")
            with lock: S["writes"].append([self.command, self.path_only, self.body.decode("utf-8", "replace")])
        if p == ["rate_limit"]:
            r = self.rate()
            return self.out({"resources": {"core": {"limit": r["X-RateLimit-Limit"], "remaining": r["X-RateLimit-Remaining"], "reset": r["X-RateLimit-Reset"]}}})
        if p == ["user"]:
            return self.out({"login": "sam-holm", "name": "Sam Holm", "public_repos": 3}) if t else self.err(401, "Requires authentication")
        if p == ["user", "repos"]:
            if not t: return self.err(401, "Requires authentication")
            return self.page([r for r in REPOS.values() if r["owner"]["login"] == "tide-works"])
        if p == ["search", "repositories"]:
            w = self.q.get("q", "").lower().split()
            m = [r for r in REPOS.values() if (not r["private"] or t) and all(k in (r["full_name"] + " " + (r["description"] or "")).lower() for k in w if ":" not in k)]
            if w == ["many"]: m = [repo("many/repo-%d" % i, "One of many", "C", 1000 - i) for i in range(250)]
            return self.page(m, lambda x: {"total_count": len(m), "incomplete_results": False, "items": x})
        if p[0] == "notifications":
            if not t: return self.err(401, "Requires authentication")
            if t != CLASSIC: return self.err(403, "Resource not accessible by personal access token")
            if self.command == "PUT":
                for n in NOTES: n["unread"] = False
                return self.raw(205, b"", self.rate())
            if self.command == "PATCH":
                for n in NOTES:
                    if n["id"] == p[2]: n["unread"] = False
                return self.raw(205, b"", self.rate())
            return self.page([n for n in NOTES if n["unread"] or self.q.get("all") == "true"])
        if p[0] != "repos" or len(p) < 3:
            return self.err(404, "Not Found")
        r = REPOS.get(("%s/%s" % (p[1], p[2])).lower())
        if not r or (r["private"] and not t):
            return self.err(404, "Not Found")
        lh = r["name"] in ("lighthouse", "harbor")
        F = files_of(r)
        p = p[3:]
        raw = "raw" in self.headers.get("Accept", "")
        if not p:
            return self.out(r)
        if p[0] == "readme":
            d = F.get("README.md")
            if d is None: return self.err(404, "Not Found")
            return self.out(d, ctype="application/vnd.github.raw+json; charset=utf-8") if raw else self.out({"name": "README.md", "path": "README.md", "size": len(d), "content": base64.b64encode(d).decode()})
        if p[0] == "contents":
            path = "/".join(p[1:])
            if self.q.get("ref", "main") not in BRANCHES and len(self.q.get("ref", "main")) != 40 and not self.q["ref"].startswith("v"):
                return self.err(404, "No commit found for the ref " + self.q["ref"])
            if path in F:
                return self.out(F[path], ctype="application/vnd.github.raw+json") if raw else self.out({"name": p[-1], "path": path, "size": len(F[path]), "type": "file"})
            pre = path + "/" if path else ""
            seen = {}
            for f, d in F.items():
                if f.startswith(pre):
                    n, _, more = f[len(pre):].partition("/")
                    seen[n] = {"name": n, "path": pre + n, "type": "dir" if more else "file", "size": 0 if more else len(d), "sha": sha(0, n)}
            if not seen: return self.err(404, "This repository is empty." if not F else "Not Found")
            return self.out(sorted(seen.values(), key=lambda e: e["name"]))
        if p[0] == "branches":
            return self.page([{"name": b, "commit": {"sha": sha(i)}, "protected": b == "main"} for i, b in enumerate(BRANCHES if lh else ["main"])])
        if p[0] == "tags":
            return self.page([{"name": x["tag_name"], "commit": {"sha": sha(9)}} for x in RELEASES] if lh else [])
        if p[0] == "commits":
            if not F: return self.err(409, "Git Repository is empty.")
            if len(p) == 1:
                c = COMMITS if lh else COMMITS[:3]
                if self.q.get("path"): c = c[::7]
                if self.q.get("sha", "main") != "main": c = c[1:40]
                return self.page(c)
            c = next((c for c in COMMITS if c["sha"].startswith(p[1])), None)
            if not c: return self.err(422, "No commit found for SHA: " + p[1])
            fs = CHANGED[:3] if c is not COMMITS[4] else CHANGED
            return self.out(dict(c, stats={"additions": sum(f["additions"] for f in fs), "deletions": sum(f["deletions"] for f in fs)}, files=fs))
        if p[0] == "releases":
            if r["name"] == "atlas":
                if not ATLAS: ATLAS.extend(heavy(i) for i in range(12))
                if len(p) == 1: return self.page(ATLAS)
                x = next((x for x in ATLAS if p[1] == "latest" or x["tag_name"] == p[-1]), None)
                return self.out(x) if x else self.err(404, "Not Found")
            if len(p) == 1: return self.page(RELEASES if lh else [])
            if p[1] == "latest": return self.out(RELEASES[1]) if lh else self.err(404, "Not Found")
            if p[1] == "tags":
                x = next((x for x in RELEASES if x["tag_name"] == p[2]), None) if lh else None
                return self.out(x) if x else self.err(404, "Not Found")
            if p[1] == "assets":
                a = int(p[2])
                if a not in ASSETS: return self.err(404, "Not Found")
                return self.away("/signed-asset/%d?sig=abc123" % a)
            return self.err(404, "Not Found")
        if p[0] == "issues":
            if not r["has_issues"]: return self.err(410, "Issues are disabled for this repo")
            return self.issues(p[1:], lh)
        if p[0] == "pulls":
            return self.pulls(p[1:], lh)
        if p[0] == "actions":
            return self.actions(p[1:], lh, t, r)
        self.err(404, "Not Found")

    def away(self, path):
        k = S["redirect"]
        to = {"": BASE["other"] + path, "evil": BASE["other"].replace("127.0.0.1", "localhost") + path, "down": BASE["other"].replace("https", "http") + path,
              "loop": BASE["other"] + "/loop", "expired": BASE["other"] + "/gone"}[k]
        self.raw(302, b"", dict(self.rate(), Location=to))

    def issues(self, p, lh):
        if not p and self.command == "POST":
            if not lh: return self.err(404, "Not Found")
            try: b = json.loads(self.body); title = b["title"].strip()
            except Exception: return self.err(400, "Problems parsing JSON")
            if not title: return self.err(422, "Validation Failed")
            n = max(ISSUES) + 1
            ISSUES[n] = dict(ISSUES[min(ISSUES)], number=n, title=title, body=b.get("body") or "", user=user("sam-holm"), labels=[], assignees=[], milestone=None, comments=0,
                             state="open", locked=False, created_at=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), author_association="MEMBER")
            ISSUES[n].pop("pull_request", None)
            COMMENTS[n] = []
            return self.out(ISSUES[n], 201)
        if not p:
            s = self.q.get("state", "open")
            lab = [x for x in self.q.get("labels", "").split(",") if x]
            m = [i for i in sorted(ISSUES.values(), key=lambda i: -i["number"]) if (s == "all" or i["state"] == s) and all(any(l["name"] == x for l in i["labels"]) for x in lab)] if lh else []
            return self.page(m)
        n = int(p[0]) if p[0].isdigit() else 0
        i = ISSUES.get(n) if lh else None
        if not i: return self.err(404, "Not Found")
        if len(p) == 1:
            if self.command == "PATCH":
                b = json.loads(self.body)
                if b.get("state") not in ("open", "closed"): return self.err(422, "Validation Failed")
                i["state"] = b["state"]
                i["state_reason"] = b.get("state_reason")
                return self.out(i)
            return self.out(i)
        if p[1] == "comments":
            if self.command == "POST":
                try: b = json.loads(self.body)["body"]
                except Exception: return self.err(400, "Problems parsing JSON")
                if i["locked"]: return self.err(403, "Unable to create comment because issue is locked.")
                c = {"id": int(time.time()), "user": user("sam-holm"), "created_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), "body": b, "author_association": "MEMBER"}
                COMMENTS[n].append(c)
                i["comments"] = len(COMMENTS[n])
                return self.out(c, 201)
            return self.page(COMMENTS[n])
        self.err(404, "Not Found")

    def pulls(self, p, lh):
        prs = [i for i in sorted(ISSUES.values(), key=lambda i: -i["number"]) if "pull_request" in i] if lh else []
        def full(i):
            m = i["pull_request"]["merged_at"]
            return dict(i, merged_at=m, merged=bool(m), draft=i.get("draft", False), mergeable=True if i["state"] == "open" else None, mergeable_state="clean",
                        head={"ref": "local-time", "sha": sha(1), "label": i["user"]["login"] + ":local-time"}, base={"ref": "main", "sha": sha(2)}, commits=4,
                        changed_files=len(CHANGED), additions=sum(f["additions"] for f in CHANGED), deletions=sum(f["deletions"] for f in CHANGED), requested_reviewers=[user("sam-holm")])
        if not p:
            s = self.q.get("state", "open")
            return self.page([full(i) for i in prs if s == "all" or i["state"] == s])
        i = next((i for i in prs if str(i["number"]) == p[0]), None)
        if not i: return self.err(404, "Not Found")
        if len(p) == 1: return self.out(full(i))
        if p[1] == "files": return self.page(CHANGED)
        if p[1] == "reviews": return self.page(REVIEWS if i["number"] == 127 else [])
        if p[1] == "comments": return self.page(LINE_COMMENTS if i["number"] == 127 else [])
        if p[1] == "commits": return self.page(COMMITS[:4])
        self.err(404, "Not Found")

    def actions(self, p, lh, t, repo):
        runs = RUNS if lh else []
        if p == ["runs"]:
            m = [live_run(r) for r in runs]
            if self.q.get("status"): m = [r for r in m if self.q["status"] in (r["status"], r["conclusion"])]
            if self.q.get("branch"): m = [r for r in m if r["head_branch"] == self.q["branch"]]
            return self.page(m, lambda x: {"total_count": len(m), "workflow_runs": x})
        if p[0] == "runs" and len(p) > 1:
            r = next((r for r in runs if str(r["id"]) == p[1]), None)
            if not r: return self.err(404, "Not Found")
            if len(p) == 2: return self.out(live_run(r))
            if p[2] == "jobs":
                j = jobs_of(r)
                return self.page(j, lambda x: {"total_count": len(j), "jobs": x})
            if p[2] in ("rerun", "rerun-failed-jobs") and self.command == "POST":
                if live_run(r)["status"] != "completed": return self.err(403, "This workflow is already running")
                r["run_attempt"] += 1
                return self.out({}, 201)
        if p[0] == "jobs" and len(p) > 2 and p[2] == "logs":
            if not t: return self.err(403, "Must have admin rights to Repository.")
            i = (int(p[1]) - 44001000000) // 10
            if i > 40: return self.err(410, "Gone")
            return self.away("/signed-log/%s?sig=abc123" % p[1])
        self.err(404, "Not Found")


def make_certs(d):
    """a throwaway authority, and a certificate for this machine's two names"""
    os.makedirs(d, exist_ok=True)
    f = lambda n: os.path.join(d, n)
    if os.path.exists(f("srv.pem")) and time.time() - os.path.getmtime(f("srv.pem")) < 20 * 86400:
        return f("srv.pem"), f("srv.key")
    run = lambda *a: subprocess.run(["openssl"] + list(a), check=True, stderr=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    ec = ["-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes"]
    run("req", "-x509", *ec, "-days", "30", "-subj", "/CN=fake API test CA", "-keyout", f("ca.key"), "-out", f("ca.pem"))
    run("req", *ec, "-subj", "/CN=localhost", "-keyout", f("srv.key"), "-out", f("srv.csr"))
    open(f("ext"), "w").write("subjectAltName=DNS:localhost,DNS:127.0.0.1,IP:127.0.0.1\nextendedKeyUsage=serverAuth\n")
    run("x509", "-req", "-in", f("srv.csr"), "-CA", f("ca.pem"), "-CAkey", f("ca.key"), "-CAcreateserial", "-days", "30", "-extfile", f("ext"), "-out", f("srv.pem"))
    return f("srv.pem"), f("srv.key")


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        pass


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=18443)
    ap.add_argument("--certs", required=True, help="folder for the throwaway certificates")
    ap.add_argument("--local", action="append", default=[], metavar="owner/name=FOLDER")
    a = ap.parse_args()
    for l in a.local:
        full, d = l.split("=", 1)
        md = open(os.path.join(d, "README.md"), "rb").read()
        REPOS[full.lower()] = repo(full, "From this computer", "C", 0)
        LOCAL[full.lower()] = {"README.md": md}
        for f in re.findall(rb"[\w./-]+\.(?:png|jpe?g|gif|svg)", md):
            f = f.decode()
            if ".." not in f and os.path.isfile(os.path.join(d, f)): LOCAL[full.lower()][f] = open(os.path.join(d, f), "rb").read()
    pictures()
    build_issues()
    cert, key = make_certs(a.certs)
    BASE["api"] = "https://localhost:%d" % a.port
    BASE["other"] = "https://127.0.0.1:%d" % (a.port + 1)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(cert, key)
    for port, h in ((a.port + 1, Other), (a.port, Api)):
        s = Server(("127.0.0.1", port), h)
        s.socket = ctx.wrap_socket(s.socket, server_side=True, do_handshake_on_connect=False)
        threading.Thread(target=s.serve_forever, daemon=True).start()
    print("API   %s\nother %s\nCA    %s" % (BASE["api"], BASE["other"], os.path.join(a.certs, "ca.pem")), flush=True)
    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
