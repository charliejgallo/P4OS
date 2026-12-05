#!/usr/bin/env python3
"""os_bench.py [--host p4os.local] [--boot] [--runs N] LABEL

What the firmware's speed looks like from outside, through the portal, to
compare two builds of the same commit (docs/plan/FLASH.md: -O2 against -Os).
Nothing is installed or changed on the board but a file of its own on the
card (/bench/blob.bin, deleted at the end) and the screen it shows: it opens
a few of the firmware's own apps and goes back home.

  --boot    restarts the board first and reads its boot stages from the log
  --runs N  repeats the whole set N times (default 3); medians are kept

Writes bench-LABEL.json next to the current directory and prints a summary;
compare two with: os_bench.py --compare a.json b.json
"""
import argparse
import http.client
import json
import os
import re
import ssl
import statistics
import sys
import socket
import time
import urllib.request

BLOB = 4 * 1024 * 1024


def url(host, path):
    return "http://%s%s" % (host, path)


def get(host, path, timeout=60):
    with urllib.request.urlopen(url(host, path), timeout=timeout) as r:
        return r.read()


def post(host, path, body=b"", timeout=60):
    req = urllib.request.Request(url(host, path), data=body, method="POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def jget(host, path, timeout=60):
    return json.loads(get(host, path, timeout))


def timed(fn):
    t = time.monotonic()
    fn()
    return (time.monotonic() - t) * 1000.0


def uptime(host):
    try:
        return jget(host, "/api/sysmon?hist=0", 5)["system"]["uptime_s"]
    except Exception:
        return None


def wait_up(host, timeout=180):
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout:
        u = uptime(host)
        if u is not None and u < 300:
            return u
        time.sleep(2)
    raise SystemExit("the board did not come back")


def boot(host):
    """Restart, then the boot stages' times from the new log (ms since reset)."""
    try:
        post(host, "/api/restart", timeout=10)
    except Exception:
        pass
    time.sleep(8)
    wait_up(host)
    time.sleep(40)              # the boot's late stages, and the network's
    log, pos = b"", 0
    for _ in range(50):
        with urllib.request.urlopen(url(host, "/api/log?from=%d" % pos), timeout=30) as r:
            chunk = r.read()
            nxt = r.headers.get("X-Log-Next")
        log += chunk
        if not nxt or int(nxt) == pos:
            break
        pos = int(nxt)
    text = log.decode("utf-8", "replace")
    out = {}
    for m in re.finditer(r"^I \((\d+)\) hal: boot stage: (.+)$", text, re.M):
        out.setdefault("stage " + m.group(2).strip(), int(m.group(1)))
    m = re.search(r"^I \((\d+)\) \w+: P4OS up", text, re.M)
    if m:
        out["P4OS up"] = int(m.group(1))
    m = re.search(r"^I \((\d+)\) .*got ip", text, re.M | re.I)
    if m:
        out["got ip"] = int(m.group(1))
    return out


def wake(host):
    """Out of standby and the lock screen, onto the home screen: a swipe up
    from the bottom edge wakes, unlocks, and at home is only the home
    gesture. Without it the screen measured is the lock screen's photo."""
    for _ in range(2):
        post(host, "/api/touch?x=360&y=1240&x2=360&y2=500&ms=300")
        time.sleep(1.5)
    post(host, "/api/nav?to=home")
    time.sleep(1.5)


def idle_cpu(host, seconds=30):
    wake(host)
    loads, tasks = [], {}
    for _ in range(seconds // 5):
        d = jget(host, "/api/sysmon?hist=0")
        loads.append(sum(d["cpu"]["load"]) / len(d["cpu"]["load"]))
        for t in d.get("tasks") or []:
            if isinstance(t, dict) and t.get("cpu") and not t["name"].startswith("IDLE"):
                tasks.setdefault(t["name"], []).append(t["cpu"])
        time.sleep(5)
    top = sorted(((statistics.mean(v), k) for k, v in tasks.items()), reverse=True)[:6]
    return {"cpu_load_pct": statistics.mean(loads), "top_tasks": {k: round(v, 1) for v, k in top}}


def screens(host):
    """LVGL redrawing the whole screen, on a few screens of the firmware's own."""
    out = {}
    for name, how in (("home", "/api/nav?to=home"), ("settings", "/api/open?id=aos.settings"),
                      ("files", "/api/open?id=aos.files"), ("clock", "/api/open?id=aos.clock"),
                      ("sysmon", "/api/open?id=aos.sysmon")):
        wake(host)
        post(host, how)
        time.sleep(2.5)
        b = jget(host, "/api/display/bench?frames=60", 120)
        out["draw %s ms/frame" % name] = b["ms_per_frame"]
    post(host, "/api/nav?to=home")
    time.sleep(1)
    return out


def transfers(host):
    wake(host)
    out = {}
    blob = os.urandom(BLOB)
    try:
        post(host, "/api/fs/mkdir?path=/bench")
    except Exception:
        pass
    def put():
        req = urllib.request.Request(url(host, "/api/fs/put?path=/bench/blob.bin"), data=blob, method="PUT")
        urllib.request.urlopen(req, timeout=120).read()
    ms = timed(put)
    out["card write over http KB/s"] = BLOB / 1024 / (ms / 1000)
    data = []
    ms = timed(lambda: data.append(get(host, "/api/fs/get?path=/bench/blob.bin", 120)))
    if len(data[0]) != BLOB:
        raise SystemExit("the blob came back with %d bytes" % len(data[0]))
    out["card read over http KB/s"] = BLOB / 1024 / (ms / 1000)
    # TLS: the portal's HTTPS, the board's mbedTLS as the server
    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    hs = []
    for _ in range(5):
        t = time.monotonic()
        c = http.client.HTTPSConnection(host, 443, timeout=30, context=ctx)
        c.connect()
        hs.append((time.monotonic() - t) * 1000)
        c.close()
        time.sleep(0.5)
    out["tls handshake ms"] = statistics.median(hs)
    c = http.client.HTTPSConnection(host, 443, timeout=120, context=ctx)
    t = time.monotonic()
    c.request("GET", "/api/fs/get?path=/bench/blob.bin")
    n = len(c.getresponse().read())
    out["card read over https KB/s"] = n / 1024 / (time.monotonic() - t)
    c.close()
    try:
        post(host, "/api/fs/delete?path=/bench/blob.bin")
        post(host, "/api/fs/delete?path=/bench")
    except Exception:
        pass
    lat = sorted(timed(lambda: get(host, "/api/info")) for _ in range(15))
    out["api/info ms"] = lat[len(lat) // 2]
    out["screenshot ms"] = statistics.median(timed(lambda: get(host, "/api/screen.bmp?fb=1")) for _ in range(3))
    return out


def panel(host):
    p = jget(host, "/api/sysmon?hist=0")["system"]["panel"]
    return {"panel late": p.get("late", 0), "panel underruns": p.get("underruns", 0)}


def run(args):
    info = jget(args.host, "/api/sysmon?hist=0")["system"]
    res = {"label": args.label, "firmware": info.get("firmware"), "app_bytes": info.get("app_bytes"),
           "when": time.strftime("%Y-%m-%d %H:%M"), "runs": []}
    if args.boot:
        res["boot"] = boot(args.host)
        print("boot:", res["boot"])
    p0 = panel(args.host)
    for i in range(args.runs):
        r = {}
        r.update(idle_cpu(args.host))
        r.update(screens(args.host))
        r.update(transfers(args.host))
        res["runs"].append(r)
        print("run %d:" % (i + 1), time.strftime("%H:%M:%S"), json.dumps({k: (round(v, 2) if isinstance(v, float) else v) for k, v in r.items()}))
    p1 = panel(args.host)
    res["panel"] = {k: p1[k] - p0[k] for k in p0}
    keys = [k for k in res["runs"][0] if isinstance(res["runs"][0][k], (int, float))]
    res["median"] = {k: statistics.median(r[k] for r in res["runs"]) for k in keys}
    with open("bench-%s.json" % args.label, "w") as f:
        json.dump(res, f, indent=1)
    print(json.dumps(res["median"], indent=1))


def compare(a_path, b_path):
    a, b = (json.load(open(p)) for p in (a_path, b_path))
    print("%-34s %12s %12s %8s" % ("", a["label"], b["label"], "B/A"))
    print("%-34s %12s %12s" % ("app bytes", a.get("app_bytes"), b.get("app_bytes")))
    rows = list(a["median"].items())
    for k, va in rows:
        vb = b["median"].get(k)
        if vb is None:
            continue
        ratio = vb / va if va else float("nan")
        # higher is better for rates, lower for times and loads
        better_high = k.endswith("KB/s")
        worse = (ratio < 0.95) if better_high else (ratio > 1.05)
        print("%-34s %12.2f %12.2f %7.2f%s" % (k, va, vb, ratio, "  <-- worse" if worse else ""))
    for k in sorted(set(a.get("boot", {})) & set(b.get("boot", {}))):
        print("%-34s %12d %12d" % ("boot: " + k, a["boot"][k], b["boot"][k]))
    print("panel late/underruns during the runs: %s / %s" % (a.get("panel"), b.get("panel")))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("label", nargs="?")
    ap.add_argument("--host", default="p4os.local")
    ap.add_argument("--boot", action="store_true")
    ap.add_argument("--runs", type=int, default=3)
    ap.add_argument("--compare", nargs=2)
    a = ap.parse_args()
    # once: macOS resolves a .local name for every new connection, and each
    # took ~5 s from Python (its IPv6 try), which swamped every timing
    if not a.compare:
        a.host = socket.gethostbyname(a.host)
    if a.compare:
        compare(*a.compare)
    elif a.label:
        run(a)
    else:
        ap.print_help()
