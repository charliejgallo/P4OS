# FreeDOS, as the DOS app brings it

These files are FreeDOS 1.3's, taken unchanged from its official packages
by `apps/dos/tools/mkfreedos.py` (the checksums of the packages are in
`SHA256SUMS`). The app writes them to the card's `dos/c/` the first time it
opens, and `freedos.cmake` turns them into C for the `.so`.

The only change: two bytes of `KERNEL.SYS`'s configuration area, the one
FreeDOS's own `SYS CONFIG` edits (`SkipConfigSeconds` and
`InitDiskShowDriveAssignment` set to 0), so the boot does not wait for F5/F8
nor list the drives.

All of them are free software under the GNU General Public License,
version 2. Their source is in each package, from the FreeDOS project's
mirror: `https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/repositories/1.3/base/<package>.zip`
(the `SOURCE/` folder inside).

| File on C: | Package | Version | Licence |
|---|---|---|---|
| `KERNEL.SYS` (`KERNL86.SYS`), `FREEDOS/BIN/SYS.COM` | kernel | 2043 | GPL-2 |
| `COMMAND.COM` | freecom | 0.85a | GPL-2 |
| `FREEDOS/BIN/CTMOUSE.EXE` | ctmouse (CuteMouse) | 2.1 beta 4 | GPL-2 |
| `FREEDOS/BIN/MEM.EXE` | mem | 1.12 | GPL-2 |
| `FREEDOS/BIN/EDIT.EXE`, `EDIT.HLP` | edit | 0.9b | GPL-2 |
| `FREEDOS/BIN/MORE.EXE` | more | 4.3a | GPL-2 |
| `FREEDOS/BIN/CHOICE.EXE` | choice | 4.4a | GPL-2 |
| `FREEDOS/BIN/XCOPY.EXE` | xcopy | 1.7 | GPL-2 |
| `FREEDOS/BIN/DELTREE.COM` | deltree | 1.02g | GPL-2 |
| `FREEDOS/BIN/FIND.COM` | find | 3.0b | GPL-2 |
| `FREEDOS/BIN/MODE.COM` | mode | 2015-11-25a | GPL-2 |
| `FREEDOS/BIN/ATTRIB.COM` | attrib | 2.1a | GPL-2 |
| `FREEDOS/BIN/MOVE.EXE` | move | 3.3b | GPL-2 |
| `FREEDOS/BIN/TREE.COM` | tree | 3.7.2a | GPL-2 |
| `FREEDOS/BIN/FORMAT.EXE` | format | 0.92 | GPL |
| `FREEDOS/BIN/KEYB.EXE`, `KEYBOARD.SYS` | keyb, keyb_lay | 2.11, 3.1a | GPL-2 |

The versions are those of FreeDOS 1.3's repository, as each package's
`APPINFO/*.LSM` gives them. The app's code (`apps/dos/main`) is not
derived from any of them: FreeDOS runs inside the emulated PC as its data.
