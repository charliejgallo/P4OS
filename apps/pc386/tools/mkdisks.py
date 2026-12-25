#!/usr/bin/env python3
"""The free disks that come with the app, and the pack the Store hands out.

    mkdisks.py <folder> [pc386_p4.pak]

Made here from apps/dos/freedos (GPL-2) and P4OS's own programs, always the
same byte for byte: disks/README.TXT says what each one is, its licences and
where the source is. Nothing else may go in: no Windows, no Microsoft floppy.

The pack, little-endian, which main/p3_pack.c puts in pc386/p4os/:

    "P4PC3PK1"                 magic
    u32 count, u32 stamp       files; a number that changes with them
    count times:
        char name[24]          zero-padded
        u32 size
        a bitmap of ceil(size / 4096) bits, a byte at a time, and each
        4 KB block whose bit is set (the last one short); the rest are zeros
"""
import os
import struct
import subprocess
import sys
import zlib

D = os.path.dirname(os.path.abspath(__file__))
FD = os.path.join(D, "..", "..", "dos", "freedos", "FREEDOS", "BIN")
TEXT = os.path.join(D, "..", "disks")
BLOCK = 4096
FLOPPIES = {
    "freedos.img": (None, ["CTMOUSE.EXE", "EDIT.EXE", "FORMAT.EXE", "FIND.COM", "MEM.EXE"], []),
    "edit.img": ("CTMOUSE\nEDIT\n", ["CTMOUSE.EXE", "EDIT.EXE", "EDIT.HLP"], []),
    "video.img": ("VIDEO\n", [], ["VIDEO.COM"]),
    "sonido.img": ("SOUND\n", [], ["SOUND.COM"]),
    "cdsetup.img": (open(os.path.join(TEXT, "cdsetup.bat")).read(), ["CHOICE.EXE"], ["CDCOPY.COM"]),
}


def crlf(text):
    return text.replace("\r\n", "\n").replace("\n", "\r\n").encode("ascii")


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    tmp = os.path.join(out, "tmp.txt")
    texts = {n: crlf(open(os.path.join(TEXT, n), encoding="ascii").read()) for n in ("COPYING.TXT", "README.TXT")}
    files = []
    for n, t in texts.items():
        open(os.path.join(out, n), "wb").write(t)
        files.append(n)
    for n, (bat, free, own) in FLOPPIES.items():
        args = ["COPYING.TXT=" + os.path.join(out, "COPYING.TXT")]
        args += [os.path.join(FD, f) for f in free] + [os.path.join(D, f) for f in own]
        made = []
        if bat:
            head = "" if bat.startswith("@") else "@ECHO OFF\nPROMPT $P$G\n"
            open(tmp + ".bat", "wb").write(crlf(head + bat))
            made.append("AUTOEXEC.BAT=" + tmp + ".bat")
        if n == "cdsetup.img":
            open(tmp + ".sys", "wb").write(crlf("IDLEHALT=1\nLASTDRIVE=Z\nFILES=40\nBUFFERS=20\nSHELL=A:\\COMMAND.COM A:\\ /E:512 /P\n"))
            made.append("CONFIG.SYS=" + tmp + ".sys")
        subprocess.check_call([sys.executable, os.path.join(D, "mkfloppy.py"), os.path.join(out, n)] + args + made)
        for m in made:
            os.unlink(m.split("=", 1)[1])
        files.append(n)
    subprocess.check_call([sys.executable, os.path.join(D, "mkcd.py"), os.path.join(out, "tonos.iso")])
    files.append("tonos.iso")
    if len(sys.argv) == 2:
        return
    body, crc = b"", 0
    for n in files:
        d = open(os.path.join(out, n), "rb").read()
        blocks = [d[i:i + BLOCK] for i in range(0, len(d), BLOCK)]
        bits = bytearray((len(blocks) + 7) // 8)
        for i, b in enumerate(blocks):
            if b.count(0) != len(b):
                bits[i >> 3] |= 1 << (i & 7)
        body += n.encode().ljust(24, b"\0") + struct.pack("<I", len(d)) + bytes(bits)
        body += b"".join(b for i, b in enumerate(blocks) if bits[i >> 3] >> (i & 7) & 1)
    open(sys.argv[2], "wb").write(b"P4PC3PK1" + struct.pack("<II", len(files), zlib.crc32(body)) + body)


main()
