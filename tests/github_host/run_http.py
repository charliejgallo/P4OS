"""The checks of the HTTP client against tools/fake_github_api.py: run.sh
starts it (python3 run_http.py BINARY FAKE FOLDER PORT)."""
import json, os, subprocess, sys, time, urllib.request, ssl

exe, fake, out, port = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
A, O = "https://localhost:%d" % port, "https://127.0.0.1:%d" % (port + 1)
FINE, READONLY = "github_pat_FAKE0fine0grained0token", "github_pat_FAKE0read0only0token00"
srv = subprocess.Popen([sys.executable, fake, "--port", str(port), "--certs", out + "/certs"], stdout=subprocess.PIPE, text=True)
srv.stdout.readline(); srv.stdout.readline(); srv.stdout.readline()
ctx = ssl.create_default_context(cafile=out + "/certs/ca.pem")
env = dict(os.environ, GH_SIM_API=A, GH_SIM_RAW=O + "/raw", P4_SIM_EXTRA_CA=out + "/certs/ca.pem")
R = A + "/repos/tide-works/lighthouse"
fails = 0


def state(q=None):
    u = urllib.request.Request(A + "/_fake" + ("?" + q if q else ""), method="POST" if q else "GET")
    return json.loads(urllib.request.urlopen(u, context=ctx).read())


def call(url, *more, m="GET", tok="-", etag="-", max=0, f="-", body="-", e=env):
    p = subprocess.run([exe, m, url, tok, etag, str(max), f, body] + list(more), capture_output=True, text=True, env=e, timeout=40)
    if p.returncode:
        print(p.stdout, p.stderr)
        return {"status": "crashed"}
    r = [json.loads(l) for l in p.stdout.splitlines()]
    return r if more else r[0]


def check(what, ok, r=None):
    global fails
    print("%-64s %s" % (what, "ok" if ok else "FAILED"))
    if not ok:
        fails += 1
        print("    ", r)


try:
    NET, LIMIT, SLOW, AUTH, FORBID, NOTF, BIG, REDIR, TLS = 1, 6, 7, 8, 9, 10, 14, 15, 2
    state("reset=1")
    r = call(R)
    check("a repository", r["ok"] and r["status"] == 200 and r["left"] == 59 and r["limit"] == 60 and r["etag"], r)
    e = r["etag"]
    r = call(R, etag=e)
    check("the same, not changed: 304, and it costs one", r["ok"] and r["status"] == 304 and r["left"] == 58 and r["len"] == 0, r)
    r = call(R, tok=FINE, etag=e)
    left = r["left"]
    r = call(R, tok=FINE, etag=e)
    check("with a token a 304 is free", r["status"] == 304 and r["left"] == left and r["auth"], r)
    r = call(R + "/issues?per_page=30&state=all")
    check("the first page says which is next and the last", r["next"] == 2 and r["last"] == 5, r)
    r = call(R + "/issues?per_page=30&state=all&page=5")
    check("the last page has no next", r["ok"] and r["next"] == 0, r)
    r = call(R, R + "/readme", R + "/contents/src")
    check("three over one connection", len(r) == 3 and all(x["ok"] for x in r) and r[1]["kept"] and r[2]["kept"], r)
    r = call(R + "/contents/src/main.c", f="r")
    check("a file as it is", r["ok"] and r["end"].endswith("}\n}\n"), r)

    state("reset=1&limit=1")
    call(R)
    r = call(R)
    check("nothing left: the limit, not a permission", r["err"] == LIMIT and r["status"] == 403 and r["left"] == 0, r)
    state("reset=1&secondary=1")
    r = call(R)
    check("too fast: wait what it says", r["err"] == SLOW and r["retry"] == 2, r)
    state("reset=1&fail=502&fails=1")
    r = call(R)
    check("a server having a bad moment", r["err"] == 13 and r["status"] == 502, r)
    state("reset=1")
    r = call(A + "/repos/tide-works/harbor")
    check("a private one without a token: 404", r["err"] == NOTF, r)
    r = call(A + "/repos/tide-works/harbor", tok=FINE)
    check("and with one", r["ok"], r)
    r = call(R, tok="ghp_wrong0wrong0wrong0wrong0")
    check("a token that is not good: 401", r["err"] == AUTH, r)

    # compressed on the way
    B = A + "/repos/tide-works/atlas/releases?per_page=3&page="
    state("reset=1&gzip=0")
    p = call(B + "1", max=3 << 20)
    check("without compressing, as it was", p["ok"] and p["len"] > 900000, p)
    state("gzip=1")
    r = call(B + "1", R + "/readme", B + "1", max=3 << 20)
    check("compressed: the same, and the connection goes on", all(x["ok"] for x in r) and r[0]["len"] == r[2]["len"] == p["len"] and
          r[0]["end"] == p["end"] and r[2]["kept"], (p, r))
    state("gzip=2")
    r = call(B + "1", max=3 << 20)
    check("with a name, a comment and the rest in its header", r["ok"] and r["len"] == p["len"], r)
    r = call(B + "3", max=3 << 19)
    check("too long once open, however little it was: too long", r["err"] == BIG, r)
    r = call(A + "/repos/tide-works/atlas/releases?per_page=1&page=8", max=3 << 20)
    check("and one of those alone fits", r["ok"] and r["len"] > 1500000, r)
    state("gzip=3")
    r = call(B + "1", max=3 << 20)
    check("broken half way: an error, not half an answer", not r["ok"] and r["err"] not in (0, BIG), r)
    state("gzip=4")
    r = call(B + "1", max=3 << 20)
    check("one that opens into 64 MB: too long", r["err"] == BIG, r)
    state("gzip=1&cut=1")
    r = call(B + "1", max=3 << 20)
    check("compressed and cut", r["err"] == NET, r)

    # the redirects: the token stays home
    J = R + "/actions/jobs/44001000010/logs"
    state("reset=1")
    r = call(J, tok=FINE, max=2 << 20, f="t")
    s = state()
    check("a log: over to the other host, without the token", r["ok"] and r["hops"] == 1 and not r["auth"] and s["leaks"] == [] and
          r["end"].endswith("Cleaning up orphan processes\n"), (r, s))
    r = call(J, tok=FINE, max=100000, f="t")
    check("a log longer than it keeps: the end of it", r["ok"] and r["cut"] and 40000 < r["len"] <= 100000 and r["end"].endswith("orphan processes\n"), r)
    r = call(J, tok=FINE, max=100000)
    check("and without asking for the end: too long", r["err"] == BIG, r)
    state("redirect=evil")
    r = call(J, tok=FINE, max=2 << 20)
    s = state()
    check("the API's name on another port is another host", r["ok"] and not r["auth"] and s["leaks"] == [], (r, s))
    state("redirect=down")
    r = call(J, tok=FINE, max=2 << 20)
    check("from https down to http: refused", r["err"] == REDIR, r)
    state("redirect=loop")
    r = call(J, tok=FINE)
    check("a loop of redirects", r["err"] == REDIR and r["hops"] <= 6, r)
    state("redirect=expired")
    r = call(J, tok=FINE)
    check("a signed address that expired", r["err"] == NOTF, r)
    r = call(O + "/raw/tide-works/lighthouse/main/README.md", tok=FINE)
    s = state()
    check("the other host asked for directly: no token either", r["ok"] and not r["auth"] and s["leaks"] == [], (r, s))
    state("reset=1")
    r = call(R + "/releases/assets/70011", tok=FINE, f="n")
    check("a release's file: the address, to give to the downloader", r["ok"] and r["location"].startswith(O + "/signed-asset/70011") and
          "FAKE" not in r["location"], r)
    check("no token reached the other host in all of it", state()["leaks"] == [])

    # writing
    b = json.dumps({"body": "h\u00e9 \"q\"\n"})
    r = call(R + "/issues/130/comments", m="POST", tok=FINE, body=b)
    s = state()
    check("a comment: once, as it was written", r["status"] == 201 and len(s["writes"]) == 1 and json.loads(s["writes"][0][2]) == json.loads(b), (r, s))
    r = call(R + "/issues/130/comments", m="POST", tok=READONLY, body=b)
    check("with a token that only reads: 403, a permission", r["err"] == FORBID, r)
    r = call(R + "/issues/130/comments", m="POST", body=b)
    check("without a token: 401", r["err"] == AUTH, r)
    r = call(R + "/actions/runs/15511220002/rerun", m="POST", tok=FINE)
    check("a write without a body", r["status"] == 201, r)
    state("reset=1&cut=1")
    r = call(R + "/issues?per_page=100")
    check("an answer cut half way is not an answer", r["err"] == NET and not r["ok"], r)
    r = call(R, e=dict(env, P4_SIM_EXTRA_CA=""))
    check("a certificate from nobody: refused", r["err"] == TLS, r)
    r = call("https://localhost:1/")
    check("nobody there", r["err"] == NET, r)
finally:
    srv.kill()
sys.exit(1 if fails else 0)
