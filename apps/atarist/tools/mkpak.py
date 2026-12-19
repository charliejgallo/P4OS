#!/usr/bin/env python3
"""P4OS - Atari ST: the pack the Store hands out, with EmuTOS.

    mkpak.py <emutos-192k folder> <out.pak> [--version 1.4] [--langs us,uk,de,fr,es,it]

EmuTOS (GPL-2.0, emutos.sourceforge.io) is the free TOS the app boots when
the user has none of their own. Its 192 KB images (an ST's ROM, at $FC0000)
come one per language; the pack takes the languages P4OS speaks, and the
app picks the system's (main/ats_files.c, ats_tos_pick). Its licence and
the readme go along. Its format, little-endian:

    "P4STPAK1"                 magic
    u32 count
    count times:               the directory
        char name[32]          "etos192us.img", zero-padded
        u32 offset, u32 size   from the pack's start
    the files' bytes
"""
import os
import struct
import sys


def main():
    args = sys.argv[1:]
    version, langs = "1.4", "us,uk,de,fr,es,it"
    if "--version" in args:
        i = args.index("--version")
        version = args[i + 1]
        del args[i:i + 2]
    if "--langs" in args:
        i = args.index("--langs")
        langs = args[i + 1]
        del args[i:i + 2]
    if len(args) != 2:
        sys.exit(__doc__)
    src, out = args
    files = [("VERSION", version.encode() + b"\n")]
    for lang in langs.split(","):
        name = "etos192%s.img" % lang
        data = open(os.path.join(src, name), "rb").read()
        assert len(data) == 192 * 1024 and data[0x2C:0x30] == b"ETOS", name
        files.append((name, data))
    for name, path in (("LICENSE.txt", "doc/license.txt"), ("README.txt", "readme.txt")):
        p = os.path.join(src, path)
        if os.path.exists(p):
            files.append((name, open(p, "rb").read()))
    head = b"P4STPAK1" + struct.pack("<I", len(files))
    off = len(head) + len(files) * 40
    dir_ = b""
    for name, data in files:
        nb = name.encode()
        assert len(nb) < 32
        dir_ += nb + b"\0" * (32 - len(nb)) + struct.pack("<II", off, len(data))
        off += len(data)
    with open(out, "wb") as f:
        f.write(head + dir_)
        for _, data in files:
            f.write(data)
    print("%s: %d files, %d bytes" % (out, len(files), off))


if __name__ == "__main__":
    main()
