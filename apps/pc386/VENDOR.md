# Where PC 386's code comes from

`core/` is **Tiny386**, https://github.com/hchunhui/tiny386, at commit
`10003c36b948662e5851cff5ca448aaeea78c207` (2026-12-20). The first commit
of this app has its files as they are there; what P4OS changed since is
the difference with it (`git log -p apps/pc386/core`), and is summed up in
the README.

Not taken: its own programs for the desktop, the web and the ESP32-S3
(`main.c`, `esp/`...), `term.c`, `ini.c`, the network card (`ne2000.c`,
in the first commit still) and the amd64 CPU.

| files | from | licence |
|---|---|---|
| `i386.c`, `i386ins.def`, `simd.inc`, `fpu.c`, `fast/*`, `pc.c`, `misc.c`, `ini.h` and what isn't below | Tiny386, (c) Chunhui He and contributors | BSD-3-Clause (`core/LICENSE`) |
| `vga.c`, `ide.c`, `pci.c` | TinyEMU, (c) Fabrice Bellard | MIT (in each file) |
| `i8042.c`, `i8254.c`, `i8257.c`, `i8259.c`, `sb16.c`, `adlib.c`, `pcspk.c` | QEMU, (c) Fabrice Bellard, Vassili Karpov, Joachim Henke | MIT (in each file) |
| `fmopl.c`, `fmopl.h` | Tatsuyuki Satoh's YM3812 (MAME), by way of QEMU | LGPL-2.1 or later |
| `vgafont.c` | SeaBIOS's VGA BIOS | public domain |

`fmopl` is only for the AdLib: without `USE_FMOPL` the PC is complete but
for it.

`bios/` is **SeaBIOS** and its VGA BIOS, LGPL-3, as Tiny386 publishes them
built, in `tiny386.tar.xz` (SHA-256
`7f20119ecb80b0f76cb8c60198412f2d8cecf5aa091c5b7c3b7ed9b067f66965`):
`bios/README.md` has the files' checksums, the commit and the patch.

`tools/SOUND.COM`, `tools/VIDEO.COM`, `tools/CDCOPY.COM` and `tools/boot.bin`
are built from the `.S` or `.c` beside them (`tools/mkcom.sh`,
`tools/mkfloppy.py --boot`), and `port/p3c_mbr.h` from `tools/mbr.S`.

## The disks that come with it

`tools/mkdisks.py` makes them, and the Store's pack `pc386_p4.pak`, the same
byte for byte each time. `disks/README.TXT` goes with them and says all this;
the GPL's text is in `disks/COPYING.TXT` and on each floppy.

| on them | from | licence |
|---|---|---|
| `KERNEL.SYS`, `COMMAND.COM`, `CTMOUSE.EXE`, `EDIT.EXE`, `EDIT.HLP`, `FORMAT.EXE`, `FIND.COM`, `MEM.EXE`, `CHOICE.EXE` | FreeDOS 1.3's packages, by way of `apps/dos/freedos`, whose README has versions, checksums and where the source of each is | GPL-2 (`FORMAT`'s package says only "GPL") |
| the boot sector, `SOUND.COM`, `VIDEO.COM`, `CDCOPY.COM` | P4OS's own, `tools/` | MIT |
| `tonos.iso`: tones, a scale, Bach's BWV 846 and Beethoven's WoO 59, typed in for P4OS | `tools/mkcd.py`, `tools/songs.py` | MIT; the pieces are in the public domain |

Looked at and left out: SHSUCDX (its source says "copyright reserved, free
use", beside a zlib licence for a part), UDVD2 and UIDE ("free with sources",
no terms), FreeDOS's FDISK, GCDROM and HIMEMX (free, but not needed: the disks
come formatted, `CDCOPY.COM` reads the CD through the BIOS, and the installer
gets to its licence with no memory driver). Nothing of Microsoft's is or may
be in them.

`main/`, `port/`, `tools/guest32`, `tools/rv32` and `tools/*.c` are P4OS's own.
