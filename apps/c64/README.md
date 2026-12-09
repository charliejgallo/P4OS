# Commodore 64

The Commodore 64 on the board: its disks, tapes, cartridges and programs
from the card, with the C64's keyboard on the screen (or a USB one), a
joystick of fingers or a gamepad, the SID's sound, and palettes and CRT
effects for the picture. An app of the card (`c64.so`, id `demo.c64`).

| Running, with the keyboard | The picture menu | The list |
|---|---|---|
| <img src="../../docs/img/app-c64.png" width="180"> | <img src="../../docs/img/app-c64-menu.png" width="180"> | <img src="../../docs/img/app-c64-lib.png" width="180"> |

<img src="../../docs/img/land-c64.png" width="560">

*The simulator, with the app's own demo (`tools/mkdemo.py`): raster bars in
the border, a sprite and a tune on the SID; lying down, with the joystick.*

## The ROMs: the user's

The KERNAL, BASIC and character ROMs (and the 1541's DOS) are copyrighted
and **are not in the app, the repository or any pack**. The user copies
them to the card's `c64/bios/`; the list says which are missing. Any names
that say what they are will do, as another emulator has them:

| ROM | size | found by a name with |
|---|---|---|
| KERNAL | 8 KB | `kernal`, `kernel` or `901227` |
| BASIC | 8 KB | `basic` or `901226` |
| CHARGEN | 4 KB | `char` or `901225` |
| 1541 DOS (only for the exact load) | 16 KB (or a 32 KB 1541-II image) | `1541`, `dos15` or `drive` |

VICE's files (`kernal`, `basic`, `chargen`, `dos1541`) are found as they
are.

**MEGA65's Open ROMs** (free, `kernal_generic.rom`, `basic_generic.rom`,
`chargen_openroms.rom`, found by `open`, `generic` or `mega65` in the name
and used only when the originals are not there): the machine boots with
them and runs what does not depend on the original KERNAL's insides. The
fast drive then only does LOAD, caught at the KERNAL's jump table
(`$FFD5`), which every KERNAL keeps; OPEN, the directory through channels
and SAVE need the exact drive (and the 1541's ROM, which the Open ROMs do
not replace). Measured with a KERNAL that is not the original (the
original with three bytes changed): LOAD from the fast drive works. Not
tried with the real Open ROMs files: they were not at hand.

## On the card

```
/sdcard/c64/
    *.d64 *.t64 *.tap *.prg *.p00 *.crt *.zip
                            loose, or a folder per game (one level), with a
                            picture beside them (same name, the folder's,
                            or cover.png) for the list
    bios/                   the ROMs (above)
    ajustes.txt             the settings for everything
    recientes.txt           the order they were last played in
    .cfg/<key>.txt          a program's own settings
    .save/<key>.st          where it was left (the whole machine, 68 KB)
    .save/<key>_1.st        the menu's "Save here"
    .save/<key>.d64         a disk as the program left it, if it wrote to it
```

A zip may hold one medium or several disks (a game's sides): the first is
played and the others are offered by the menu's disk change. The original
files are never written: a disk the C64 wrote to is kept in `.save/` and
is the one put in the next time.

## What it does

- **The machine** (`main/c64_*.c`, written for the app): the 6510 with every
  undocumented opcode; the VIC-II a raster line at a time but drawn lazily
  up to the cycle a register changes, so splits, raster bars and opened
  borders land where they should, with badlines and sprite DMA stealing
  the CPU's cycles, the eight sprites with their expansion, priorities and
  collisions, all the graphics modes; both CIAs with timers by events, TOD,
  the keyboard matrix and the joysticks; the SID a sample at a time (44.1
  kHz) with the real envelope rates, hard sync, ring modulation, the
  filter of each model and the 6581's volume DC (digis play); PAL (312
  lines of 63 cycles) or NTSC (263 of 65).
- **The disk drive, two ways.** *Fast*: the KERNAL's serial routines are
  traps to a little DOS that reads and writes the .d64 (files, `$`, the
  command channel, SAVE, scratch), and LOAD from the drive puts the whole
  file in memory at once. *Exact*: the 1541's 6502 runs its ROM with both
  VIAs, the disk turned into GCR turning under the head at the speed of
  each density zone, the serial bus between them; it writes back to the
  GCR and that is decoded into the .d64. Fast loaders and IRQ loaders that
  talk to the drive need the exact one (Arkanoid loads with it in a couple
  of minutes, as on the real machine, or much less with the warp). The
  drive sleeps while it has nothing to do.
- **Tapes:** `.tap` pulse by pulse into CIA1's FLAG, the motor from the
  processor port, PLAY in the menu (pressed by itself on autostart); turbo
  loaders read it the same. `.t64` is read like a container: LOAD from
  device 1 takes the program from it at once.
- **Cartridges (`.crt`):** normal 8 and 16 KB and Ultimax, Ocean, Fun Play,
  Super Games, Epyx FastLoad (always on), Westermann, C64 Game System,
  Dinamic, Magic Desk, Simons' BASIC and EasyFlash (its RAM; the flash is
  not written). Action Replay, Final Cartridge and the other freezers are
  refused with a message.
- **Starting:** a disk types `LOAD"*",8,1` and `RUN`, a tape `LOAD` and
  `RUN`, a program goes into memory at READY and is RUN (or SYS'ed), a
  cartridge resets into itself. BASIC, at the top of the list, starts the
  machine alone. Each one goes on from where it was left.
- **The keyboard on the screen** (`cx_kbd.c`): the C64's layout row by row,
  the F keys in their column, RESTORE, RUN/STOP, SHIFT LOCK, the cursor
  keys. Several fingers at once (SHIFT held with one, a key with another);
  SHIFT, C= and CTRL tapped alone wait lit for the next key. It shows
  always, never, or only while no USB keyboard is plugged in (the menu),
  and the ⌨ key shows or hides it at any time.
- **A USB keyboard:** letters, digits, RETURN, DEL, the cursors (Left and Up
  are the C64's SHIFT+cursor), F1-F8 (F2, F4... with SHIFT), Esc for
  RUN/STOP, PageUp for RESTORE, Tab for CTRL, Ctrl/Alt for C=, Home for
  CLR/HOME, Insert for INST, F12 the menu, by where they are; symbols by what
  they are, whatever the keyboard's layout (`+` types the C64's `+`). A
  Bluetooth keyboard: the firmware does not read one yet (the board is a
  Bluetooth keyboard for a computer, not the other way round), so "only
  without a keyboard" counts USB ones.
- **The joystick:** the cross, FIRE and three keys (SPACE, F1 and RUN/STOP
  at first; the menu chooses from 16), in port 2 or 1 (the J2 key changes
  it on the fly). A USB gamepad (`aos_pad.h`): the directions and A are the
  joystick, B, L and R the three keys, START the menu.
- **The picture** (`cx_view.c`): palettes (Pepto's PAL and NTSC, Colodore,
  Community Colors, green and amber monitors, black and white), the border
  whole, thin or none, scanlines, a CRT shadow mask, the TV's soft colours,
  brightness, saturation, filling or whole scale. Settings for everything
  or for one program.

## Speed

Measured on the Mac (`tools/c64host.c`, Apple silicon, -O2, CPU time of the
process; the board is not measured yet):

| | µs a frame |
|---|---|
| BASIC idle | 150 |
| games in their intros and title screens (15 disks) | 140-220 |
| Bruce Lee, Aliens playing | 190-200 |
| the exact 1541 loading, on top | +90 |
| the app's demo (raster bars, a sprite, the SID) | 150 |

The Emulador's cores measured the same way give the ratio to the board:
the Neo Geo's heavy frame is 0.24 ms on the Mac and Metal Slug runs at
13-17 ms a frame on the board; Snes9x is 0.07-0.17 ms on the Mac and plays
at full speed there. A C64 frame at 0.15-0.22 ms on the Mac should be
some 10-15 ms on the P4, of the 20 ms a PAL frame has (16.7 NTSC): it
should run at full speed, with the exact drive the tighter case. The app
logs it every five seconds (`ms a frame`, `cpu % of real time`): **to be
confirmed on the board**.

Where the time goes on the Mac: the VIC ~65 % (drawing the line, the
sprites), the 6510 ~15 %, the SID ~10 %. The core is compiled -O2 with
jump tables (the IDF turns them off for everything, for code in IRAM; the
app's code runs from PSRAM, where they are fine and the CPU's switch
needs them).

If the board falls short, the next steps are: the SID on the other core
(`aos_hal_worker_split`, from a log of register writes), and drawing only
every other frame's pixels while still counting the VIC's work.

## Limits

- Not exact to the cycle: the CPU's interrupts and the VIC's cycle
  stealing are per instruction, so stable-raster tricks, VSP, FLI's first
  columns and side-border sprites in demos may be off. Games are fine as
  far as tried.
- The SID's combined waveforms are the AND of each (the real ones are
  quieter in places); no paddles; no REU, 1571, 1581 or GEOS's mouse.
- Cartridge freezers and EasyFlash's flash writes are not there.
- The C128 is not a mode of this app: it would need the Z80, the 8563 VDC
  and the C128's MMU, a machine of its own (RETRO.md, number 7). The C64
  side here is the base for it.

## Tests

- `tools/c64host.c` on the Mac with the user's own ROMs and disks (never
  in git): 15 commercial disks boot to their crack intros and title
  screens in the fast drive; Arkanoid loads with the exact 1541 too; a
  `.t64` and a `.tap` (KERNAL format, made by `tools/mkdemo.py`) load and
  run; a minimal `.crt` boots; NTSC runs; the SID's output has the
  expected level, without clipping.
- The simulator (`sim/build-c64`, port 8164): the list, BASIC typed on the
  screen's keyboard (`LIST`), the demo and the maze, the menu's four tabs,
  the joystick, upright and lying down, the keyboard shown and hidden.
- `tools/build_apps.sh c64`: `c64.so` 192 KB, every symbol in the
  firmware's table.

## The app's own programs

`tools/mkdemo.py <dir>` assembles (with the 6502 assembler in it) and writes
`demo.prg` (raster bars, a bouncing sprite, a tune), `laberinto.prg` (the
one-line maze in BASIC), `p4os-demo.d64` with both and `demo.tap`. They are
the app's, Apache-2.0, free to share; the screenshots show them.

## Licences

- The app and the machine (`main/`, `tools/`): Apache-2.0, as P4OS. Written
  for the app; no code from other emulators. Christian Bauer's text on the
  VIC-II was the map for its counters.
- `third/tinfl.c`, `tinfl.h`: miniz's inflater (MIT), as the Emulador and
  the VNC viewer carry it.
- The palettes' colours: Philip "Pepto" Timmermann's measurements (PAL,
  NTSC and Colodore) and the Community Colors palette, as published.
- The C64's and the 1541's ROMs: Commodore's, the user's own copies, not
  here. MEGA65's Open ROMs are under their own licence, also the user's to
  bring.
