#!/usr/bin/env python3
"""fake_netaudio.py: network speakers that are not there, for P4OS's
network audio (components/aos_hal/aos_netout*.c) to be tried against.

  --dlna    a UPnP MediaRenderer: answers SSDP on 127.0.0.1:1900, serves its
            description, takes SetAVTransportURI / Play / Stop /
            GetTransportInfo, and on Play fetches the URL it was given.
  --cast    a Google Cast device: CASTV2 over TLS (a self-signed
            certificate, as the real ones), registered with dns-sd as
            _googlecast._tcp; LAUNCH and LOAD, then fetches the URL.
  --airplay an AirPlay 1 receiver: RTSP, RTP audio as uncompressed ALAC,
            the sync and timing packets, registered as _raop._tcp with et=0.
  --airplay-rsa  the same, asking for the RSA kind of encryption (et=1):
            the AES key from the ANNOUNCE decrypted with the AirPort
            Express's private key, each packet's whole blocks with AES-CBC
            (needs pycryptodome).

Every receiver measures what it got: seconds of audio, the rate it came at
against the clock, gaps, and the frequency of the tone (the test plays a
sine). One line "RESULT kind seconds=... realtime=... freq=..." each few
seconds and at the end.

Only the loopback and the Mac's own Bonjour: nothing on the network is
contacted. Name: "Fake <kind>" (the board's local test mode keeps only
those).
"""
import argparse
import http.server
import math
import os
import re
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request

LOG_LOCK = threading.Lock()


def log(*a):
    with LOG_LOCK:
        print(time.strftime("%H:%M:%S"), *a, flush=True)


class Channel:
    """One channel's samples: zero crossings and peak."""

    def __init__(self):
        self.cross = 0
        self.last = 0
        self.peak = 0

    def add(self, s):
        if (self.last < 0) != (s < 0):
            self.cross += 1
        self.last = s
        if abs(s) > self.peak:
            self.peak = abs(s)


class Meter:
    """What a receiver heard: stereo int16 frames at 'rate'."""

    def __init__(self, kind, rate):
        self.l, self.r = Channel(), Channel()
        self.kind, self.rate = kind, rate
        self.n = 0
        self.t0 = None
        self.t_last = None
        self.cross = 0
        self.last = 0
        self.peak = 0

    def add(self, left, right):
        if self.t0 is None:
            self.t0 = time.time()
        self.t_last = time.time()
        for s in left:
            self.l.add(s)
        for s in right:
            self.r.add(s)
        self.n += len(left)

    def line(self):
        secs = self.n / self.rate
        # the clock up to the last sample: a line after the stream stopped
        # still says how fast it came
        wall = (self.t_last - self.t0) if self.t0 else 0
        fl = self.l.cross / 2 / secs if secs else 0
        fr = self.r.cross / 2 / secs if secs else 0
        return "RESULT %s seconds=%.1f realtime=%.2f rate=%d freqL=%.0f freqR=%.0f peak=%d" % (
            self.kind, secs, secs / wall if wall else 0, self.rate, fl, fr, max(self.l.peak, self.r.peak))


def fetch_wav(url, meter, stop):
    """The live WAV: its header, then 16-bit samples (the left channel kept)."""
    try:
        r = urllib.request.urlopen(url, timeout=10)
        head = r.read(44)
        ch = struct.unpack("<H", head[22:24])[0]
        rate = struct.unpack("<I", head[24:28])[0]
        meter.rate = rate
        log(meter.kind, "stream: %d Hz, %d channels" % (rate, ch))
        last = time.time()
        while not stop.is_set():
            b = r.read(rate // 10 * 2 * ch)
            if not b:
                break
            v = struct.unpack("<%dh" % (len(b) // 2), b[: len(b) // 2 * 2])
            meter.add(v[::ch], v[1::ch] if ch > 1 else v[::ch])
            if time.time() - last > 2:
                last = time.time()
                log(meter.line())
        r.close()
    except Exception as e:
        log(meter.kind, "stream:", e)
    log(meter.line())


# ---- DLNA --------------------------------------------------------------------

DESC = """<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0"><specVersion><major>1</major><minor>0</minor></specVersion>
<device><deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>
<friendlyName>Fake DLNA &amp; Co</friendlyName><UDN>uuid:fake-dlna-1</UDN>
<serviceList>
<service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType><controlURL>/ctl/rc</controlURL></service>
<service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><controlURL>ctl/avt</controlURL></service>
</serviceList></device></root>"""


def dlna(args):
    state = {"uri": None, "state": "STOPPED", "stop": threading.Event(), "thread": None}
    meter = Meter("dlna", 48000)

    class H(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def do_GET(self):
            if self.path == "/desc.xml":
                b = DESC.encode()
                self.send_response(200)
                self.send_header("Content-Type", "text/xml")
                self.send_header("Content-Length", str(len(b)))
                self.end_headers()
                self.wfile.write(b)
            else:
                self.send_error(404)

        def do_POST(self):
            n = int(self.headers.get("Content-Length", 0))
            body = self.rfile.read(n).decode()
            action = (self.headers.get("SOAPACTION", "").strip('"').split("#") + [""])[1]
            out = ""
            if action == "SetAVTransportURI":
                m = re.search(r"<CurrentURI>(.*?)</CurrentURI>", body)
                state["uri"] = m.group(1) if m else None
                meta = "audio/wav" in body
                log("dlna: SetAVTransportURI", state["uri"], "metadata ok" if meta else "NO METADATA")
            elif action == "Play":
                log("dlna: Play")
                state["state"] = "PLAYING"
                state["stop"] = threading.Event()
                t = threading.Thread(target=fetch_wav, args=(state["uri"], meter, state["stop"]), daemon=True)
                state["thread"] = t
                t.start()
            elif action == "Stop":
                log("dlna: Stop")
                state["state"] = "STOPPED"
                state["stop"].set()
            elif action == "GetTransportInfo":
                out = "<CurrentTransportState>%s</CurrentTransportState>" % state["state"]
            b = ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>'
                 '<u:%sResponse xmlns:u="urn:schemas-upnp-org:service:AVTransport:1">%s</u:%sResponse>'
                 '</s:Body></s:Envelope>' % (action, out, action)).encode()
            self.send_response(200)
            self.send_header("Content-Type", 'text/xml; charset="utf-8"')
            self.send_header("Content-Length", str(len(b)))
            self.end_headers()
            self.wfile.write(b)

    srv = http.server.ThreadingHTTPServer(("127.0.0.1", args.http_port), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()

    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, "SO_REUSEPORT"):
        u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    u.bind(("127.0.0.1", 1900))
    log("dlna: SSDP on 127.0.0.1:1900, description on :%d" % args.http_port)
    while True:
        data, peer = u.recvfrom(2048)
        if b"M-SEARCH" in data and b"MediaRenderer" in data:
            r = ("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\n"
                 "LOCATION: http://127.0.0.1:%d/desc.xml\r\nSERVER: Fake/1.0 UPnP/1.0\r\n"
                 "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n"
                 "USN: uuid:fake-dlna-1::urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n" % args.http_port)
            u.sendto(r.encode(), peer)
            log("dlna: answered an M-SEARCH from", peer)


# ---- Google Cast ---------------------------------------------------------------

def pb_varint(v):
    out = b""
    while v >= 0x80:
        out += bytes([(v & 0x7F) | 0x80])
        v >>= 7
    return out + bytes([v])


def pb_msg(src, dst, ns, payload):
    def s(f, t):
        b = t.encode()
        return bytes([f << 3 | 2]) + pb_varint(len(b)) + b
    m = bytes([1 << 3, 0]) + s(2, src) + s(3, dst) + s(4, ns) + bytes([5 << 3, 0]) + s(6, payload)
    return struct.pack(">I", len(m)) + m


def pb_parse(b):
    out, i = {}, 0
    while i < len(b):
        key = 0
        sh = 0
        while True:
            c = b[i]; i += 1
            key |= (c & 0x7F) << sh; sh += 7
            if not c & 0x80:
                break
        f, wt = key >> 3, key & 7
        v = 0; sh = 0
        while True:
            c = b[i]; i += 1
            v |= (c & 0x7F) << sh; sh += 7
            if not c & 0x80:
                break
        if wt == 2:
            out[f] = b[i:i + v].decode(errors="replace")
            i += v
        else:
            out[f] = v
    return out


def register(name, kind, port, txt):
    """A service in the Mac's own Bonjour, for as long as this runs."""
    return subprocess.Popen(["dns-sd", "-R", name, kind, "local", str(port)] + txt,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def cast(args):
    import json
    d = tempfile.mkdtemp()
    key, crt = os.path.join(d, "k.pem"), os.path.join(d, "c.pem")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", crt,
                    "-days", "2", "-subj", "/CN=fake-cast"], check=True, capture_output=True)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(crt, key)
    ls = socket.socket()
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind(("0.0.0.0", args.cast_port))
    ls.listen(2)
    reg = register("Fake-Cast-1", "_googlecast._tcp", args.cast_port, ["id=fakecast1", "fn=Fake Cast", "md=Fake"])
    log("cast: TLS on :%d, registered as _googlecast._tcp" % args.cast_port)
    meter = Meter("cast", 48000)
    try:
        while True:
            c, peer = ls.accept()
            try:
                t = ctx.wrap_socket(c, server_side=True)
            except Exception as e:
                log("cast: TLS:", e)
                continue
            log("cast: connection from", peer)
            stop = threading.Event()
            buf = b""
            app = False
            while True:
                try:
                    data = t.recv(65536)
                except Exception:
                    data = b""
                if not data:
                    break
                buf += data
                while len(buf) >= 4 and len(buf) >= 4 + struct.unpack(">I", buf[:4])[0]:
                    n = struct.unpack(">I", buf[:4])[0]
                    m = pb_parse(buf[4:4 + n])
                    buf = buf[4 + n:]
                    src, dst, ns, js = m.get(2, ""), m.get(3, ""), m.get(4, ""), json.loads(m.get(6, "{}"))
                    ty = js.get("type")
                    if ty == "PING":
                        t.sendall(pb_msg(dst, src, ns, '{"type":"PONG"}'))
                    elif ty == "LAUNCH":
                        log("cast: LAUNCH", js.get("appId"))
                        app = True
                        st = {"type": "RECEIVER_STATUS", "requestId": js.get("requestId", 0), "status": {"applications": [
                            {"appId": js.get("appId"), "transportId": "web-5", "sessionId": "sess-1", "displayName": "Default"}]}}
                        t.sendall(pb_msg("receiver-0", src, "urn:x-cast:com.google.cast.receiver", json.dumps(st)))
                    elif ty == "LOAD":
                        media = js.get("media", {})
                        log("cast: LOAD", media.get("contentId"), media.get("contentType"), media.get("streamType"))
                        st = {"type": "MEDIA_STATUS", "requestId": js.get("requestId", 0),
                              "status": [{"mediaSessionId": 1, "playerState": "BUFFERING"}]}
                        t.sendall(pb_msg("web-5", src, "urn:x-cast:com.google.cast.media", json.dumps(st)))
                        threading.Thread(target=fetch_wav, args=(media.get("contentId"), meter, stop), daemon=True).start()
                    elif ty == "STOP":
                        log("cast: STOP")
                        stop.set()
                        app = False
                        st = {"type": "RECEIVER_STATUS", "requestId": js.get("requestId", 0), "status": {"applications": []}}
                        t.sendall(pb_msg("receiver-0", src, "urn:x-cast:com.google.cast.receiver", json.dumps(st)))
                    elif ty == "CLOSE":
                        log("cast: CLOSE")
            stop.set()
            t.close()
            log("cast: connection closed")
    finally:
        reg.kill()


# ---- AirPlay 1 (RAOP) ------------------------------------------------------------

class BitReader:
    def __init__(self, b):
        self.b, self.i = b, 0

    def read(self, n):
        v = 0
        for _ in range(n):
            byte = self.b[self.i >> 3] if (self.i >> 3) < len(self.b) else 0
            v = (v << 1) | ((byte >> (7 - (self.i & 7))) & 1)
            self.i += 1
        return v


def alac_uncompressed(payload):
    """The 'not compressed' ALAC frame the board sends: left channel, or None."""
    r = BitReader(payload)
    ch = r.read(3) + 1
    r.read(4); r.read(8); r.read(4)
    hassize = r.read(1)
    r.read(2)
    if r.read(1) != 1:
        return None
    frames = r.read(32) if hassize else 352
    left, right = [], []
    for _ in range(frames):
        smp = []
        for _c in range(ch):
            v = r.read(16)
            smp.append(v - 65536 if v >= 32768 else v)
        left.append(smp[0])
        right.append(smp[-1])
    if r.read(3) != 7:
        return None
    return left, right


# The AirPort Express's RSA key, the private half every AirPlay 1 receiver
# holds; as published by shairport-sync (common.c, MIT licence: Copyright
# (c) James Laird 2013, Mike Brady 2014-). Only this fake uses it: the board
# carries the public half (aos_netout_raop.c).
AIRPORT_KEY = """-----BEGIN RSA PRIVATE KEY-----
MIIEpQIBAAKCAQEA59dE8qLieItsH1WgjrcFRKj6eUWqi+bGLOX1HL3U3GhC/j0Qg90u3sG/1CUt
wC5vOYvfDmFI6oSFXi5ELabWJmT2dKHzBJKa3k9ok+8t9ucRqMd6DZHJ2YCCLlDRKSKv6kDqnw4U
wPdpOMXziC/AMj3Z/lUVX1G7WSHCAWKf1zNS1eLvqr+boEjXuBOitnZ/bDzPHrTOZz0Dew0uowxf
/+sG+NCK3eQJVxqcaJ/vEHKIVd2M+5qL71yJQ+87X6oV3eaYvt3zWZYD6z5vYTcrtij2VZ9Zmni/
UAaHqn9JdsBWLUEpVviYnhimNVvYFZeCXg/IdTQ+x4IRdiXNv5hEewIDAQABAoIBAQDl8Axy9XfW
BLmkzkEiqoSwF0PsmVrPzH9KsnwLGH+QZlvjWd8SWYGN7u1507HvhF5N3drJoVU3O14nDY4TFQAa
LlJ9VM35AApXaLyY1ERrN7u9ALKd2LUwYhM7Km539O4yUFYikE2nIPscEsA5ltpxOgUGCY7b7ez5
NtD6nL1ZKauw7aNXmVAvmJTcuPxWmoktF3gDJKK2wxZuNGcJE0uFQEG4Z3BrWP7yoNuSK3dii2jm
lpPHr0O/KnPQtzI3eguhe0TwUem/eYSdyzMyVx/YpwkzwtYL3sR5k0o9rKQLtvLzfAqdBxBurciz
aaA/L0HIgAmOit1GJA2saMxTVPNhAoGBAPfgv1oeZxgxmotiCcMXFEQEWflzhWYTsXrhUIuz5jFu
a39GLS99ZEErhLdrwj8rDDViRVJ5skOp9zFvlYAHs0xh92ji1E7V/ysnKBfsMrPkk5KSKPrnjndM
oPdevWnVkgJ5jxFuNgxkOLMuG9i53B4yMvDTCRiIPMQ++N2iLDaRAoGBAO9v//mU8eVkQaoANf0Z
oMjW8CN4xwWA2cSEIHkd9AfFkftuv8oyLDCG3ZAf0vrhrrtkrfa7ef+AUb69DNggq4mHQAYBp7L+
k5DKzJrKuO0r+R0YbY9pZD1+/g9dVt91d6LQNepUE/yY2PP5CNoFmjedpLHMOPFdVgqDzDFxU8hL
AoGBANDrr7xAJbqBjHVwIzQ4To9pb4BNeqDndk5Qe7fT3+/H1njGaC0/rXE0Qb7q5ySgnsCb3DvA
cJyRM9SJ7OKlGt0FMSdJD5KG0XPIpAVNwgpXXH5MDJg09KHeh0kXo+QA6viFBi21y340NonnEfdf
54PX4ZGS/Xac1UK+pLkBB+zRAoGAf0AY3H3qKS2lMEI4bzEFoHeK3G895pDaK3TFBVmD7fV0Zhov
17fegFPMwOII8MisYm9ZfT2Z0s5Ro3s5rkt+nvLAdfC/PYPKzTLalpGSwomSNYJcB9HNMlmhkGzc
1JnLYT4iyUyx6pcZBmCd8bD0iwY/FzcgNDaUmbX9+XDvRA0CgYEAkE7pIPlE71qvfJQgoA9em0gI
LAuE4Pu13aKiJnfft7hIjbK+5kyb3TysZvoyDnb3HOKvInK7vXbKuU4ISgxB2bB3HcYzQMGsz1qJ
2gG0N5hvJpzwwhbhXqFKA4zaaSrw622wDniAK5MlIE0tIAKKP4yxNGjoD2QYjhBGuhvkWKY=
-----END RSA PRIVATE KEY-----"""


def airplay(args):
    rsa = getattr(args, "airplay_rsa", False)
    aes = {"key": None, "iv": None}
    if rsa:
        from Crypto.Cipher import AES   # loaded before the first packet, not on it (it fell behind)
    meter = Meter("airplay-rsa" if rsa else "airplay", 44100)
    st = {"seq": None, "lost": 0, "syncs": 0, "first_sync": None, "bad": 0, "timing_ok": 0,
          "peer": None, "ctl": 0, "tim": 0, "volume": None}
    base = args.airplay_port
    ua = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); ua.bind(("0.0.0.0", base + 10))
    ua.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
    uc = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); uc.bind(("0.0.0.0", base + 11))
    ut = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); ut.bind(("0.0.0.0", base + 12))

    def audio():
        while True:
            pkt, peer = ua.recvfrom(4096)
            seq = struct.unpack(">H", pkt[2:4])[0]
            if st["seq"] is not None and seq != (st["seq"] + 1) & 0xFFFF:
                st["lost"] += (seq - st["seq"] - 1) & 0xFFFF
            st["seq"] = seq
            payload = pkt[12:]
            if rsa:
                if not aes["key"]:
                    st["bad"] += 1
                    continue
                n = len(payload) & ~15
                payload = AES.new(aes["key"], AES.MODE_CBC, aes["iv"]).decrypt(payload[:n]) + payload[n:]
            smp = alac_uncompressed(payload)
            if smp is None:
                st["bad"] += 1
                continue
            meter.add(*smp)

    def control():
        while True:
            pkt, peer = uc.recvfrom(256)
            if pkt[1] & 0x7F == 0x54:
                st["syncs"] += 1
                if st["first_sync"] is None:
                    st["first_sync"] = pkt[0] == 0x90

    def timing():
        while True:
            if st["peer"] and st["tim"]:
                q = bytes([0x80, 0xd2, 0x00, 0x07]) + bytes(20) + struct.pack(">Q", int(time.time() * 2**32))
                ut.sendto(q, (st["peer"], st["tim"]))
                ut.settimeout(1)
                try:
                    r, _ = ut.recvfrom(64)
                    if r[1] == 0xd3 and r[8:16] == q[24:32]:
                        st["timing_ok"] += 1
                except socket.timeout:
                    pass
            time.sleep(2)

    def report():
        while True:
            time.sleep(2)
            if meter.n:
                log(meter.line() + " lost=%d bad=%d syncs=%d first_sync_marked=%s timing_answers=%d volume=%s" % (
                    st["lost"], st["bad"], st["syncs"], st["first_sync"], st["timing_ok"], st["volume"]))

    for f in (audio, control, timing, report):
        threading.Thread(target=f, daemon=True).start()

    ls = socket.socket()
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind(("0.0.0.0", base))
    ls.listen(2)
    reg = register("AABBCCDDEEFE@Fake AirPlay RSA" if rsa else "AABBCCDDEEFF@Fake AirPlay", "_raop._tcp", base,
                   ["txtvers=1", "ch=2", "cn=0,1", "et=1" if rsa else "et=0", "sv=false", "da=true", "sr=44100", "ss=16",
                    "pw=false", "vn=65537", "tp=UDP", "md=0,1,2", "am=Fake"])
    log("airplay: RTSP on :%d, audio :%d, registered as _raop._tcp" % (base, base + 10))
    try:
        while True:
            c, peer = ls.accept()
            st["peer"] = peer[0]
            log("airplay: connection from", peer)
            f = c.makefile("rb")
            while True:
                line = f.readline().decode(errors="replace")
                if not line:
                    break
                method = line.split(" ")[0]
                hdr = {}
                while True:
                    h = f.readline().decode(errors="replace").strip()
                    if not h:
                        break
                    k, _, v = h.partition(":")
                    hdr[k.strip().lower()] = v.strip()
                body = f.read(int(hdr.get("content-length", 0))).decode(errors="replace") if hdr.get("content-length") else ""
                extra = ""
                if method == "ANNOUNCE":
                    ok = "AppleLossless" in body and "fmtp:96 352" in body and "44100" in body
                    if rsa:
                        import base64
                        from Crypto.Cipher import PKCS1_OAEP
                        from Crypto.PublicKey import RSA
                        b64 = lambda v: base64.b64decode(v + "=" * (-len(v) % 4))
                        mk = re.search(r"a=rsaaeskey:(\S+)", body)
                        mi = re.search(r"a=aesiv:(\S+)", body)
                        try:
                            aes["key"] = PKCS1_OAEP.new(RSA.import_key(AIRPORT_KEY)).decrypt(b64(mk.group(1)))
                            aes["iv"] = b64(mi.group(1))
                            log("airplay: the AES key decrypted, %d bytes, IV %d bytes" % (len(aes["key"]), len(aes["iv"])))
                        except Exception as e:
                            ok = False
                            log("airplay: NO AES KEY in the ANNOUNCE (%s)" % e)
                    log("airplay: ANNOUNCE", "sdp ok" if ok else "SDP WRONG: " + body)
                elif method == "SETUP":
                    t = hdr.get("transport", "")
                    m = re.search(r"control_port=(\d+)", t); st["ctl"] = int(m.group(1)) if m else 0
                    m = re.search(r"timing_port=(\d+)", t); st["tim"] = int(m.group(1)) if m else 0
                    log("airplay: SETUP", t)
                    extra = ("Transport: RTP/AVP/UDP;unicast;mode=record;server_port=%d;control_port=%d;timing_port=%d\r\n"
                             "Session: 1\r\n" % (base + 10, base + 11, base + 12))
                elif method == "RECORD":
                    log("airplay: RECORD", hdr.get("rtp-info"))
                    extra = "Audio-Latency: 11025\r\n"
                elif method == "SET_PARAMETER":
                    st["volume"] = body.strip()
                elif method == "TEARDOWN":
                    log("airplay: TEARDOWN")
                r = "RTSP/1.0 200 OK\r\nCSeq: %s\r\nServer: AirTunes/105.1\r\n%s\r\n" % (hdr.get("cseq", "0"), extra)
                c.sendall(r.encode())
            c.close()
            log("airplay: connection closed")
            log(meter.line() + " lost=%d bad=%d syncs=%d" % (st["lost"], st["bad"], st["syncs"]))
    finally:
        reg.kill()


def main():
    import signal
    # killed by the test: the finally blocks run, and dns-sd goes with us
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(0))
    ap = argparse.ArgumentParser()
    ap.add_argument("--dlna", action="store_true")
    ap.add_argument("--cast", action="store_true")
    ap.add_argument("--airplay", action="store_true")
    ap.add_argument("--airplay-rsa", action="store_true")
    ap.add_argument("--http-port", type=int, default=18200)
    ap.add_argument("--cast-port", type=int, default=18009)
    ap.add_argument("--airplay-port", type=int, default=18700)
    args = ap.parse_args()
    if args.dlna:
        dlna(args)
    elif args.cast:
        cast(args)
    elif args.airplay or args.airplay_rsa:
        airplay(args)
    else:
        ap.print_help()


if __name__ == "__main__":
    main()
