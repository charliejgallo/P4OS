#!/usr/bin/env python3
"""test_video.py <13.bmp> <12.bmp> <101.bmp> <111.bmp>: VIDEO.COM's four pictures, as pchost's `s` writes them."""
import struct
import sys

EGA = [(0, 0, 0), (0, 0, 42), (0, 42, 0), (0, 42, 42), (42, 0, 0), (42, 0, 42), (42, 21, 0), (42, 42, 42),
       (21, 21, 21), (21, 21, 63), (21, 63, 21), (21, 63, 63), (63, 21, 21), (63, 21, 63), (63, 63, 21), (63, 63, 63)]
dac = lambda i: (i >> 2, 63 - (i >> 2), i & 63)
to565 = lambda c: (c[0] >> 1, c[1], c[2] >> 1)
WANT = [
    (320, 200, lambda x, y: to565(dac((x + y) & 255))),
    (640, 480, lambda x, y: to565(EGA[(x // 8 + y // 8) & 15])),
    (640, 480, lambda x, y: to565(dac((x + y) & 255))),
    (640, 480, lambda x, y: ((v := (x + 97 * y) & 0xFFFF) >> 11, v >> 5 & 63, v & 31)),
]


def bmp(p):
    d = open(p, "rb").read()
    off, = struct.unpack("<I", d[10:14])
    w, h = struct.unpack("<ii", d[18:26])
    bpp, = struct.unpack("<H", d[28:30])
    n, st, up = bpp // 8, (w * bpp // 8 + 3) & ~3, h > 0
    h = abs(h)
    def at(x, y):
        o = off + (h - 1 - y if up else y) * st + x * n
        if n == 2:
            v = d[o] | d[o + 1] << 8
            return (v >> 11, v >> 5 & 63, v & 31)
        return (d[o + 2] >> 3, d[o + 1] >> 2, d[o] >> 3)
    return w, h, at


bad = 0
for p, (w, h, f) in zip(sys.argv[1:], WANT):
    W, H, at = bmp(p)
    if W % w or H % h:
        print("FAIL", p, "is", W, "x", H, "for", w, "x", h)
        bad = 1
        continue
    sx, sy = W // w, H // h
    n = sum(max(abs(a - b) for a, b in zip(at(x * sx, y * sy), f(x, y))) > 1 for y in range(h) for x in range(w))
    print("ok" if n == 0 else "FAIL", p.split("/")[-1], "%dx%d shown as %dx%d: %d pixels wrong of %d" % (w, h, W, H, n, w * h))
    bad |= n > 0
sys.exit(bad)
