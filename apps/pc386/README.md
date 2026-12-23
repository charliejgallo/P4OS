# PC 386

A PC with a 386 or a 486, emulated on the board: 32-bit protected mode,
paging, a VGA with VESA modes, IDE disks and a CD, a Sound Blaster 16 and
an AdLib. Id `demo.pc386`. Its aim is Windows 95; the older PC, with
FreeDOS and Windows 3.11, is the DOS app and stays as it is.

**Where it stands (2026-12-22).** The PC runs its own 32-bit test, with all
its checks right, on the Mac, as RISC-V code, and inside the app in the
simulator; the app builds for the board. **It has not booted from a disk
yet**: the BIOS (below) isn't in this folder, so neither FreeDOS nor
Windows has run in it. **Nothing here has run on the board**: every figure
for it is an estimate, and is called one.

- **The PC** (`core/`): Tiny386, with few changes (below). `VENDOR.md` has
  the commit and each file's licence.
- **The port** (`port/`): each file of `core/` compiled through a wrapper
  that gives it P4OS's memory, files, clock and log; `p3c.h` is all the
  app sees of it.
- **The app** (`main/`): the PC in a worker, the picture, the keyboard on
  the screen, the touchpad, mice, gamepads, the menu.

## On the card

```
pc386/*.img          floppies (by their size) and hard disks, up to 2 GB
pc386/*.iso          CDs
pc386/bios.bin       the BIOS and the VGA's, until they come in the app
pc386/vgabios.bin
pc386/ajustes.txt    the settings
```

The menu makes empty disks: a 1.44 MB floppy, or a hard disk of 50 MB to
1 GB. They have no format: FDISK and FORMAT, or Windows's installer.

`test=1` in `ajustes.txt` runs the 32-bit test once at the next opening, as
"Probar la PC" in the menu does: no BIOS and no disks. The results are on
the PC's screen and in the log (`test: ...`).

## Which CPU, and how fast

Tiny386 has three: its first interpreter, `USE_FAST` (another, with the
last pages' addresses at hand) and `FAST_PD` (the same over instructions
decoded once and kept). `tools/guest32` is a 32-bit system of our own, a
few KB: it checks paging, ring 3, faults, virtual-8086 mode, 16-bit
segments and code that changes, and measures eight kinds of work.

| | the Mac (M2) | as RISC-V, simulated | the board, estimated | memory it adds |
|---|---|---|---|---|
| the first interpreter | 126 M/s | 2.1 M/s | ~1.5 M/s | - |
| `USE_FAST` | 280 M/s | 4.8 M/s | ~3.3 M/s | 0.3 MB |
| **`FAST_PD`** (chosen) | 324 M/s | 6.0 M/s | **~4.1 M/s** | 1.1 MB in this test; 2 MB set aside in the app |

Those are Tiny386 as it came, compiled the same for the three. "As
RISC-V, simulated" is `tools/rv32`: the PC compiled for the board's core
and run with a model of its caches and its pipeline. The model is
optimistic: the DOS app's 8086 takes 43 cycles in it and 62 measured on
the board. The estimate is the simulated figure divided by that 1.43. It is
one calibration, with one program; the board may say another thing.

In the app, compiled as a `.so` is (`-fPIC`), `FAST_PD` gives 5.8 M/s
simulated, ~4 M/s estimated: a 386DX of 16 to 20 MHz, about. By kind of
work, simulated and not calibrated:

| sort | crc | calls | blit | walk | syscalls | 16-bit segments | task switches |
|---|---|---|---|---|---|---|---|
| 7.2 | 9.9 | 7.4 | 3.6 | 7.1 | 1.7 | 2.1 | 0.5 |

Changing rings and address spaces is what costs, and Windows 95 does it
all the time: it will be slower than the average says.

How `port/p3c_cpu.c` is compiled (all with `-fPIC` but where said,
simulated): the loader's `-Os` with `O2` by pragma 5.5 M/s; `O3` by pragma
5.7; `O3` without cross-jumping or tail merging, by pragma, 5.8 (chosen);
the same with `-O3` on the command line 6.1, which `project_so()` doesn't
let a file ask for.

## Memory

All of it in PSRAM; nothing is asked of the internal memory. With 8 MB for
the PC: the 8 MB in one block, 2 MB of decoded blocks (made at the first
step), 288 KB of tables of them, the video memory, and the picture.
Without a big enough block the PC starts with less and the app says how
much. On the Mac the PC with the test takes 12,066 KB and gives it all
back. In the simulator, opened and closed four times with the PC running
the test, the free memory after closing is the same each time within 6 KB.

## The disks

`port/p3c_plat.c` reads ahead 32 KB when the PC reads in order and gathers
writes up to 64 KB. They go to the card when the PC has written nothing
for a moment, with the menu or the lock screen up, and when the app closes.
Windows still has to be shut down from its menu: what it keeps in its own
memory is not on any disk.

## Changes to Tiny386

- `vga.c`: a quick way for each line of the 256-colour and 16-bit modes;
  whether anything was drawn; a VESA mode change no longer clears the
  screen's buffer from the PC's thread.
- `fast/fast_pd.h`: a flag that outlived the PC is now put back.
- `ne2000.c` is out: no network card, which Windows 95 crashes with.
- Numbers in `double` and what else the firmware's table lacks are in
  `port/p3c_math.c`: within 3e-16 of the Mac's library.

## Tests

```
apps/pc386/tools/test.sh [folder]
```

10 s: the 32-bit test on the Mac and as RISC-V, 200,000 reads and writes
of a disk against a copy in memory, and the maths against libm. On
2026-12-22, all right.

Tried by hand in the simulator: the picture and the keyboard, upright and
on its side; the menu's three pages; a 50 MB disk made from the menu; the
test; opening and closing. **Not tried yet**, for want of something that
boots: typing into the PC, the mouse and the touchpad, gamepads, the
sound, changing floppies and CDs, writes from a system, Windows.

`tools/pchost.c` is the PC on the Mac with no app, by commands
(`make -C apps/pc386/tools O=<folder> pc`).

## The BIOS

Tiny386 uses SeaBIOS (LGPL-3) with a patch of its own, for its floppies.
It publishes it built, and it can be built from SeaBIOS's source. Neither
is here yet.

## Later: a translator to RISC-V

Not started. `FAST_PD` already keeps instructions decoded by blocks, with
code that changes accounted for by page: the place to put RISC-V code for
the blocks that run most. What it would need:

- `aos_hal_exec_alloc/free/sync` from the firmware (not in a release yet),
  for some 1 MB of code, emptied whole when it is full.
- The eight registers and the lazy flags in fixed registers of the core
  within a block, and in `CPUI386` at its end, so that any instruction can
  still be left to the interpreter.
- Loads and stores with `ftlb`'s look-up in line and a call when it fails;
  a fault has to find EIP: a table from the block's code to its
  instructions.
- Only 32-bit code with flat segments to begin with: it is most of what
  Windows 95 runs, and the rest stays interpreted.

First, the measure on the board: if the time goes in faults, task switches
or the card, a translator won't help there.
