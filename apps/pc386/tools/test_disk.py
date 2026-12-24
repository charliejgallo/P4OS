#!/usr/bin/env python3
"""A hard disk for the boot test, and what DOS left on it.

    test_disk.py make <hd.img> <autoexec.bat>   50 MB with one FAT16 partition, not formatted
    test_disk.py check <hd.img>                 the FATs, the files DOS copied, those deleted
"""
import os
import struct
import sys

DOS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "dos", "freedos")
START = 63
BAT = """@ECHO OFF
PROMPT $P$G
FORMAT C: /Q /V:PC386
MD C:\\D
COPY A:\\*.* C:\\D
FOR %%I IN (1 2 3 4 5 6 7 8 9) DO COPY /B C:\\D\\EDIT.EXE+C:\\D\\KERNEL.SYS C:\\BIG%%I.BIN
DEL C:\\BIG4.BIN
ECHO OK > C:\\DONE.TXT
ECHO FINISHED
"""


def make(img, bat):
    cyl = 50 * 2048 // (16 * 63)
    m = bytearray(512)
    m[446:462] = struct.pack("<B3sB3sII", 0x80, bytes([1, 1, 0]), 6, bytes([15, 63, cyl - 1]), START, cyl * 16 * 63 - START)
    m[510:] = b"\x55\xaa"
    with open(img, "wb") as f:
        f.write(m)
        f.truncate(50 << 20)
    open(bat, "w", newline="").write(BAT.replace("\n", "\r\n"))


def check(img):
    d = open(img, "rb").read()[START * 512:]
    if d[510:512] != b"\x55\xaa":
        return "not formatted"
    bps, spc, rs, nf, re = struct.unpack("<HBHBH", d[11:19])
    fs, = struct.unpack("<H", d[22:24])
    fats = [d[(rs + i * fs) * bps:(rs + (i + 1) * fs) * bps] for i in range(nf)]
    if fats[0] != fats[1]:
        return "the two FATs differ"
    fat = struct.unpack("<%dH" % (len(fats[0]) // 2), fats[0])
    root = (rs + nf * fs) * bps
    data = root + re * 32
    used = set()

    def rd(c, n):
        o = []
        while 2 <= c < 0xFFF8:
            if c in used:
                raise ValueError("a cluster in two files")
            used.add(c)
            o.append(d[data + (c - 2) * spc * bps:data + (c - 1) * spc * bps])
            c = fat[c]
        return b"".join(o)[:n]

    def ls(b):
        r = {}
        for i in range(0, len(b), 32):
            e = b[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5 or e[11] & 8 or e[0] == 46:
                continue
            n = (e[:8].strip() + b"." + e[8:11].strip()).decode("latin1")
            c, z = struct.unpack("<HI", e[26:32])
            r[n] = rd(c, 1 << 30 if e[11] & 16 else z)
        return r
    r = ls(d[root:data])
    s = ls(r["D."])
    ed = open(os.path.join(DOS, "FREEDOS", "BIN", "EDIT.EXE"), "rb").read()
    k = open(os.path.join(DOS, "KERNEL.SYS"), "rb").read()
    want = {"D.", "DONE.TXT"} | {"BIG%d.BIN" % i for i in (1, 2, 3, 5, 6, 7, 8, 9)}
    if set(r) != want:
        return "the files are " + " ".join(sorted(r))
    if s["EDIT.EXE"] != ed or s["KERNEL.SYS"] != k or any(r["BIG%d.BIN" % i] != ed + k for i in (1, 2, 3, 5, 6, 7, 8, 9)):
        return "a file is not what was copied"
    if {i for i, v in enumerate(fat[2:], 2) if v} != used:
        return "clusters lost"
    return None


if len(sys.argv) == 4 and sys.argv[1] == "make":
    make(sys.argv[2], sys.argv[3])
elif len(sys.argv) == 3 and sys.argv[1] == "check":
    e = check(sys.argv[2])
    print("FAIL: " + e if e else "ok: formatted, copied and deleted by FreeDOS, all in its place")
    sys.exit(e is not None)
else:
    sys.exit(__doc__)
