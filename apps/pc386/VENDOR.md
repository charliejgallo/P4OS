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

`tools/SOUND.COM`, `tools/VIDEO.COM` and `tools/boot.bin` are built from the
`.S` beside them (`tools/mkcom.sh`, `tools/mkfloppy.py --boot`).

`main/`, `port/`, `tools/guest32`, `tools/rv32` and `tools/*.c` are P4OS's own.
