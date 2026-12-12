#!/usr/bin/env python3
"""P4OS - Linux: the pack the Store hands out, from a system's folder.

    mkpak.py <system folder> <out.pak> [--part-mb 7]

The pack holds a system (the folder mkimage.sh leaves: Image, rootfs.ext4,
name, cmdline.txt) for the app to put in linux/<folder>/ on the card the
first time (main/lnx_pack.c). Its format, little-endian:

    "P4LNXPK1"                 magic
    u32 count, u32 stamp       files; a number that changes with the pack
    count times:
        char name[48]          "p4os/Image", zero-padded
        u32 size               the file's bytes
        u32 sparse             1: in 4 KB blocks, the all-zero ones left out
                               (disk.ver: the disk's CRC, for the app to know it)
        [sparse: a bitmap of ceil(size / 4096) bits, a byte at a time,
         then each block whose bit is set, 4096 bytes (the last one short)]
        [not sparse: the bytes]

A disk image is mostly zeros: its 32 MB go in a few. Packs over 8 MB are
cut into parts (x.pak, x.pak.1, ...), as tools/install_apps.sh and the
Store expect; the app reads them as one.
"""
import os
import struct
import sys
import zlib

BLOCK = 4096


def entry(name, data, sparse):
    out = bytearray()
    nb = name.encode()
    assert len(nb) < 48
    out += nb + b"\0" * (48 - len(nb))
    out += struct.pack("<II", len(data), 1 if sparse else 0)
    if not sparse:
        out += data
        return out
    nblocks = (len(data) + BLOCK - 1) // BLOCK
    bits = bytearray((nblocks + 7) // 8)
    blocks = []
    for i in range(nblocks):
        b = data[i * BLOCK:(i + 1) * BLOCK]
        if b.count(0) != len(b):
            bits[i >> 3] |= 1 << (i & 7)
            blocks.append(b)
    out += bits
    for b in blocks:
        out += b
    return out


def main():
    args = sys.argv[1:]
    part_mb = 7
    if "--part-mb" in args:
        i = args.index("--part-mb")
        part_mb = int(args[i + 1])
        del args[i:i + 2]
    if len(args) != 2:
        print(__doc__)
        return 2
    src, out = args
    folder = os.path.basename(os.path.normpath(src))
    files = []
    for name in ("Image", "rootfs.ext4", "rootfs.ext2", "disk.img", "name", "cmdline.txt"):
        p = os.path.join(src, name)
        if os.path.isfile(p):
            with open(p, "rb") as f:
                files.append((f"{folder}/{name}", f.read(), name.startswith(("rootfs.", "disk."))))
    # which disk this is: the app offers it in place of the one on the card
    # when it changes (main/lnx_pack.c)
    for n, d, sp in list(files):
        if sp:
            files.append((f"{folder}/disk.ver", b"%08x\n" % (zlib.crc32(d) & 0xFFFFFFFF), False))
            break
    if not any(n.endswith("/Image") for n, _, _ in files):
        print("mkpak: no Image in", src)
        return 1
    body = bytearray()
    for n, d, sp in files:
        body += entry(n, d, sp)
    stamp = zlib.crc32(body) & 0xFFFFFFFF
    pak = b"P4LNXPK1" + struct.pack("<II", len(files), stamp) + body
    # the parts: x.pak, x.pak.1, ... (old ones first removed)
    base = out
    d = os.path.dirname(base) or "."
    for f in os.listdir(d):
        if f.startswith(os.path.basename(base) + "."):
            os.remove(os.path.join(d, f))
    size = part_mb << 20
    for i in range(0, max(1, (len(pak) + size - 1) // size)):
        name = base if i == 0 else f"{base}.{i}"
        with open(name, "wb") as f:
            f.write(pak[i * size:(i + 1) * size])
    for n, dd, sp in files:
        print(f"  {n}: {len(dd)} bytes{' (sparse)' if sp else ''}")
    print(f"{out}: {len(pak)} bytes in {(len(pak) + size - 1) // size} part(s), stamp {stamp:08x}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
