#!/usr/bin/env python3
"""A bootable 1.44 MB floppy with FreeDOS and some files.

    mkfloppy.py <out.img> [file or NAME=file ...]

KERNEL.SYS and COMMAND.COM come from apps/dos/freedos (GPL-2, see its
README); the boot sector is boot.S, kept built in boot.bin (`mkfloppy.py
--boot` builds it again, with mingw's gcc). Files go in the root; one called
AUTOEXEC.BAT or CONFIG.SYS replaces the plain one made here.
"""
import os
import struct
import subprocess
import sys
import tempfile
import zlib

D = os.path.dirname(os.path.abspath(__file__))
DOS = os.path.join(D, "..", "..", "dos", "freedos")
SEC, TOTAL, FATS, ROOT = 512, 2880, 9, 224
DATA = 1 + 2 * FATS + ROOT * 32 // SEC


def build_boot():
    cc = os.environ.get("CC", "i686-w64-mingw32-gcc")
    with tempfile.TemporaryDirectory() as t:
        o, e = os.path.join(t, "b.o"), os.path.join(t, "b.exe")
        subprocess.check_call([cc, "-c", os.path.join(D, "boot.S"), "-o", o])
        subprocess.check_call([cc, "-nostdlib", "-Wl,-e,_start", "-Wl,--image-base,0", "-Wl,-Ttext,0", o, "-o", e])
        subprocess.check_call([cc.replace("gcc", "objcopy"), "-O", "binary", "-j", ".text", e, os.path.join(D, "boot.bin")])
    b = open(os.path.join(D, "boot.bin"), "rb").read()[:SEC]
    assert b[510:512] == b"\x55\xaa", "the boot sector is not 512 bytes"
    open(os.path.join(D, "boot.bin"), "wb").write(b)


def name83(n):
    a, _, b = n.upper().partition(".")
    if not 1 <= len(a) <= 8 or len(b) > 3 or "." in b:
        sys.exit("not an 8.3 name: " + n)
    return (a.ljust(8) + b.ljust(3)).encode("ascii")


def main():
    if sys.argv[1:] == ["--boot"]:
        return build_boot()
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    rd = lambda p: open(p, "rb").read()
    files = {"KERNEL.SYS": rd(os.path.join(DOS, "KERNEL.SYS")), "COMMAND.COM": rd(os.path.join(DOS, "COMMAND.COM")),
             "CONFIG.SYS": b"IDLEHALT=1\r\nLASTDRIVE=Z\r\nFILES=20\r\nSHELL=A:\\COMMAND.COM A:\\ /E:512 /P\r\n",
             "AUTOEXEC.BAT": b"@ECHO OFF\r\nPROMPT $P$G\r\n"}
    for a in sys.argv[2:]:
        n, _, p = a.rpartition("=")
        files[(n or os.path.basename(p)).upper()] = rd(p)
    fat, root, data, clus = [0xFF0, 0xFFF], b"", b"", 2
    for n, d in files.items():
        k = (len(d) + SEC - 1) // SEC
        root += name83(n) + struct.pack("<B10xHHHI", 0x20, 0x6000, 0x5D96, clus if k else 0, len(d))
        fat += [clus + i + 1 for i in range(k - 1)] + ([0xFFF] if k else [])
        data += d.ljust(k * SEC, b"\0")
        clus += k
    if DATA * SEC + len(data) > TOTAL * SEC or len(root) > ROOT * 32:
        sys.exit("it doesn't fit")
    fat += [0] * (len(fat) & 1)
    fb = b"".join(struct.pack("<I", fat[i] | fat[i + 1] << 12)[:3] for i in range(0, len(fat), 2)).ljust(FATS * SEC, b"\0")
    boot = bytearray(rd(os.path.join(D, "boot.bin")))
    boot[3:62] = b"P4OS    " + struct.pack("<HBHBHHBHHHIIBBBI11s8s", SEC, 1, 1, 2, ROOT, TOTAL, 0xF0, FATS, 18, 2, 0, 0, 0, 0,
                                          0x29, zlib.crc32(data), b"PC386      ", b"FAT12   ")
    boot[504:508] = struct.pack("<HH", DATA, (len(files["KERNEL.SYS"]) + SEC - 1) // SEC)
    open(sys.argv[1], "wb").write((bytes(boot) + fb * 2 + root.ljust(ROOT * 32, b"\0") + data).ljust(TOTAL * SEC, b"\0"))


main()
