# The PC's BIOS

`bios.bin` and `vgabios.bin` are **SeaBIOS** and its VGA BIOS, as Tiny386
publishes them built: taken on 2026-12-22 from `tiny386.tar.xz`, 2,100,204
bytes,
`https://github.com/hchunhui/tiny386/releases/download/continuous/tiny386.tar.xz`
(that address is overwritten with each build of theirs). Nothing else of
that file is used here.

| file | bytes | SHA-256 |
|---|---|---|
| `tiny386.tar.xz` | 2,100,204 | `7f20119ecb80b0f76cb8c60198412f2d8cecf5aa091c5b7c3b7ed9b067f66965` |
| `bios.bin` | 131,072 | `e7dc12d6fc8b73526bfbcb1181f2fdaef94561d0f2e2a878ca080041318935f9` |
| `vgabios.bin` | 39,424 | `eb08c66cec4d3e4f46bd21f1a8f4b2cc236070651ec5f6f5d9df2fb18c3e422c` |

**Licence:** GNU LGPL version 3 (SeaBIOS, (c) Kevin O'Connor and others).

**Source:** https://github.com/coreboot/seabios, commit `28aa4634` (what the
BIOS says of itself: `rel-1.17.0-24-g28aa4634-dirty`, "dirty" for the
patch), with `seabios.patch` over it (Tiny386's: floppies through a port of
the emulator's, and APM's shutdown) and `seabios.config` as `.config`. Those
two are copied here from Tiny386 at the commit in `../VENDOR.md`.

`bios.cmake` turns the two into C for the `.so` and the simulator. Files of
the same names in the card's `pc386/` are used instead, if they are there:
another build of SeaBIOS goes in without building the app.
