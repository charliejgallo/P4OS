#!/usr/bin/env python3
"""The test CD, tonos.iso: sounds of our own, made here and nobody else's.

    mkcd.py <out.iso>

W8.WAV    8 bits, mono, 11025 Hz: a second each of 300, 600 and 900 Hz
W16.WAV   16 bits, stereo, 22050 Hz: 400, 800 and 1200 Hz
W44.WAV   16 bits, stereo, 44100 Hz: 500, 1000 and 1500 Hz
N.MID     eight notes, half a second each
BACH.MID  the C major prelude, BWV 846 (songs.py)
ELISE.MID the opening of Fuer Elise, WoO 59 (songs.py)
"""
import math
import os
import struct
import subprocess
import sys
import tempfile

SEC = 2048


def wav(rate, bits, ch, tones):
    d = bytearray()
    for f in tones:
        for i in range(rate):
            y = math.sin(2 * math.pi * f * i / rate) * min(1, i / 100, (rate - i) / 100) / 2
            d += (struct.pack("<h", round(y * 32767)) if bits == 16 else bytes((128 + round(y * 127),))) * ch
    a = ch * bits // 8
    h = b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, ch, rate, rate * a, a, bits) + b"data" + struct.pack("<I", len(d))
    d += b"\0" * (len(d) & 1)
    return b"RIFF" + struct.pack("<I", len(h) + len(d)) + h + d


def notes():
    t = b"\0\xff\x51\x03\x07\xa1\x20\0\xc0\x10"
    for n in (60, 64, 67, 72, 69, 65, 62, 57):
        t += bytes((0, 0x90, n, 110, 96, 0x80, n, 0))
    t += b"\x60\xff\x2f\0"
    return b"MThd" + struct.pack(">IHHH", 6, 0, 1, 96) + b"MTrk" + struct.pack(">I", len(t)) + t


def both(fmt, v):
    return struct.pack("<" + fmt, v) + struct.pack(">" + fmt, v)


def iso(files, label):
    """ISO 9660, level 1, everything in the root."""
    date = bytes((126, 12, 24, 0, 0, 0, 0))

    def rec(name, at, size, folder=False):
        r = both("I", at) + both("I", size) + date + bytes((2 if folder else 0, 0, 0)) + both("H", 1) + bytes((len(name),)) + name
        r += b"\0" * (len(r) & 1)
        return bytes((len(r) + 2, 0)) + r

    pad = lambda b: b + b"\0" * (-len(b) % SEC)
    root, first = 20, 21
    at, d, body = first, rec(b"\0", root, SEC, True) + rec(b"\1", root, SEC, True), b""
    for n in sorted(files):
        d += rec(n.encode() + b";1", at, len(files[n]))
        body += pad(files[n])
        at = first + len(body) // SEC
    assert len(d) <= SEC
    path = lambda e: bytes((1, 0)) + struct.pack(e + "IH", root, 1) + b"\0\0"
    s = lambda t, n: t.encode().ljust(n)
    when = b"2026122400000000\0"
    v = b"\1CD001\1\0" + s("", 32) + s(label, 32) + b"\0" * 8 + both("I", at) + b"\0" * 32 + both("H", 1) * 2 + both("H", SEC)
    v += both("I", 10) + struct.pack("<II", 18, 0) + struct.pack(">II", 19, 0) + rec(b"\0", root, SEC, True)
    v += s("", 128) + s("P4OS", 128) + s("", 128) + s("MKCD.PY", 128) + s("", 37 * 3) + when * 2 + b"0" * 16 + b"\0" + when + b"\1"
    return b"\0" * (16 * SEC) + pad(v) + pad(b"\xffCD001\1") + pad(path("<")) + pad(path(">")) + pad(d) + body


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    files = {"W8.WAV": wav(11025, 8, 1, (300, 600, 900)), "W16.WAV": wav(22050, 16, 2, (400, 800, 1200)),
             "W44.WAV": wav(44100, 16, 2, (500, 1000, 1500)), "N.MID": notes()}
    with tempfile.TemporaryDirectory() as t:
        subprocess.check_call([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "songs.py"), t],
                              stdout=subprocess.DEVNULL)
        for n in "BACH.MID", "ELISE.MID":
            files[n] = open(os.path.join(t, n), "rb").read()
    with open(sys.argv[1], "wb") as f:
        f.write(iso(files, "TONOS"))


main()
