#!/usr/bin/env python3
"""
P4OS - DOS: the FreeDOS the app brings, into apps/dos/freedos/.

    python3 apps/dos/tools/mkfreedos.py [--cache <dir>]

Downloads FreeDOS 1.3's packages from ibiblio (the official mirror),
checks them against the SHA-256 below, and takes from each the files the
app installs on the card's dos/c/ the first time (FREEDOS/BIN, the kernel,
the shell). All of them GPL-2, unchanged but for two bytes of the kernel's
configuration area (the one FreeDOS's own SYS CONFIG edits): no pause for
F5/F8 at the boot and no list of the drives, so it starts at once.

The binaries are kept in git (a few hundred KB, the way apps/spectrum keeps
its ROMs) so the app builds without the network; this script is how they
were made, and how to update them. freedos.cmake turns them into C.
"""
import argparse
import hashlib
import io
import os
import sys
import urllib.request
import zipfile

BASE = 'https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/repositories/1.3/base/'
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'freedos')

# package -> [(file in the zip, where it goes on C:)]
FILES = {
    'kernel': [('BIN/KERNL86.SYS', 'KERNEL.SYS'), ('BIN/SYS.COM', 'FREEDOS/BIN/SYS.COM')],
    'freecom': [('BIN/COMMAND.COM', 'COMMAND.COM')],
    'ctmouse': [('BIN/CTMOUSE.EXE', 'FREEDOS/BIN/CTMOUSE.EXE')],
    'mem': [('BIN/MEM.EXE', 'FREEDOS/BIN/MEM.EXE')],
    'edit': [('BIN/EDIT.EXE', 'FREEDOS/BIN/EDIT.EXE'), ('BIN/EDIT.HLP', 'FREEDOS/BIN/EDIT.HLP')],
    'more': [('BIN/MORE.EXE', 'FREEDOS/BIN/MORE.EXE')],
    'choice': [('BIN/CHOICE.EXE', 'FREEDOS/BIN/CHOICE.EXE')],
    'xcopy': [('BIN/XCOPY.EXE', 'FREEDOS/BIN/XCOPY.EXE')],
    'deltree': [('BIN/DELTREE.COM', 'FREEDOS/BIN/DELTREE.COM')],
    'find': [('BIN/FIND.COM', 'FREEDOS/BIN/FIND.COM')],
    'mode': [('BIN/MODE.COM', 'FREEDOS/BIN/MODE.COM')],
    'attrib': [('BIN/ATTRIB.COM', 'FREEDOS/BIN/ATTRIB.COM')],
    'move': [('BIN/MOVE.EXE', 'FREEDOS/BIN/MOVE.EXE')],
    'tree': [('BIN/TREE.COM', 'FREEDOS/BIN/TREE.COM')],
    'format': [('BIN/FORMAT.EXE', 'FREEDOS/BIN/FORMAT.EXE')],
    'keyb': [('BIN/KEYB.EXE', 'FREEDOS/BIN/KEYB.EXE')],
    'keyb_lay': [('BIN/KEYBOARD.SYS', 'FREEDOS/BIN/KEYBOARD.SYS')],
}

SHA256 = {}  # filled from freedos/SHA256SUMS when present: name.zip -> hash


def fetch(name, cache):
    path = os.path.join(cache, name + '.zip') if cache else None
    if path and os.path.exists(path):
        return open(path, 'rb').read()
    data = urllib.request.urlopen(BASE + name + '.zip').read()
    if path:
        os.makedirs(cache, exist_ok=True)
        open(path, 'wb').write(data)
    return data


def patch_kernel(k):
    """No wait for F5/F8 (SkipConfigSeconds) and no drive list (InitDiskShowDriveAssignment)."""
    k = bytearray(k)
    i = k.find(b'CONFIG')
    assert 0 < i < 16, 'the kernel has no configuration area where expected'
    k[i + 8 + 1] = 0      # InitDiskShowDriveAssignment
    k[i + 8 + 2] = 0      # SkipConfigSeconds
    return bytes(k)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--cache', help='keep the downloaded zips here')
    args = ap.parse_args()
    sums_path = os.path.join(OUT, 'SHA256SUMS')
    if os.path.exists(sums_path):
        for line in open(sums_path):
            h, n = line.split()
            SHA256[n] = h
    sums = []
    for pkg, files in FILES.items():
        data = fetch(pkg, args.cache)
        h = hashlib.sha256(data).hexdigest()
        if pkg + '.zip' in SHA256 and SHA256[pkg + '.zip'] != h:
            sys.exit(f'{pkg}.zip: the checksum changed ({h})')
        sums.append(f'{h}  {pkg}.zip')
        z = zipfile.ZipFile(io.BytesIO(data))
        names = {n.upper(): n for n in z.namelist()}
        for src, dst in files:
            b = z.read(names[src.upper()])
            if dst == 'KERNEL.SYS':
                b = patch_kernel(b)
            p = os.path.join(OUT, dst)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, 'wb').write(b)
            print(f'{dst:28} {len(b):7} bytes  ({pkg})')
    open(sums_path, 'w').write('\n'.join(sums) + '\n')


if __name__ == '__main__':
    main()
