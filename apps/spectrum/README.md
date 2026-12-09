# ZX Spectrum

The ZX Spectrum on the board: the 48K, the 128K, the +2 and the +2A/+3,
with their tapes, snapshots and disks from the card. An app of the card
(`spectrum.so`, `demo.spectrum`); the machine is its own code, and it
carries the Spectrum's ROMs, which Amstrad lets emulators distribute
(`roms/README.md`).

| Playing, with the keyboard | The list | The menu |
|---|---|---|
| <img src="../../docs/img/app-spectrum.png" width="200"> | <img src="../../docs/img/app-spectrum-lib.png" width="200"> | <img src="../../docs/img/app-spectrum-menu.png" width="200"> |

<img src="../../docs/img/land-spectrum.png" width="560">

*The simulator, with GLAZX (Eugeny Novikov: code MIT, art CC-BY-SA 3.0)
on the 128K; lying down with the joystick on the screen, scanlines and
the TV mask.*

## What it does

- **The machines:** 48K, 128K, +2, +2A and +3, each with its own ROMs,
  timing (69888 or 70908 T-states a frame), memory contention, paging and
  ports. The 128K and later have the AY-3-8912; the +3 its disk drive.
- **The programs**, from the card's `spectrum/` folder: tapes (`.tap`,
  `.tzx`), snapshots (`.z80` versions 1 to 3, `.sna` 48K and 128K), +3
  disks (`.dsk`, plain and extended), loose, in a `.zip` (each one it
  holds) or a folder per game. The list shows each one with its loading
  screen (the SCREEN$ its tape carries, or the snapshot's screen). Above
  it, the bare 48K, 128K and +3 to type BASIC into.
- **Loading:** a tape loads by itself (`LOAD ""` typed on the 48K, the
  menu's loader on the others). The fast load traps the ROM's loader and
  copies standard blocks at once; turbo blocks (and everything with the
  fast load off) play as a real tape, the machine running as fast as it
  can while they do (silent), or at its speed with the tape's sound when
  the fast load is off. The tape starts by itself when a program listens
  as a loader does, and stops when nobody does: the games that load
  levels find it where they left it. Play, stop and rewind are in the
  toolbar and the menu. A disk loads through the +3's own Loader.
- **Where it was left:** leaving a program keeps the whole machine
  (`.save/<game>.st`) and opening it again carries on. A disk the program
  wrote to is kept apart (`.save/<game>.dsk`); the original is never
  touched.
- **The keyboard on the screen:** the Spectrum's forty keys with what
  SYMBOL SHIFT gives in red and the cursor keys over the digits. Several
  fingers press several keys; CAPS SHIFT and SYMBOL SHIFT tapped alone
  latch for the next key. It shows always, never, or only while no
  keyboard is plugged into the board (the default; watched while playing),
  and the toolbar's key shows and hides it at any time. Instead of it, a
  stick and two buttons (fire, and a key of the program's choosing), or
  nothing and a bigger picture.
- **A real keyboard** (USB) is the Spectrum's: letters, digits, ENTER and
  SPACE; Shift is CAPS SHIFT, Ctrl or Alt SYMBOL SHIFT; Backspace is
  DELETE; `, . - = / ; '` type what they look like (with SYMBOL SHIFT);
  the arrows and the right Ctrl/Alt are the joystick; Esc the menu.
- **A gamepad** (`aos_pad.h`): the d-pad and A are the joystick, through
  the interface the program expects (Kempston, Sinclair 1 and 2, cursor or
  QAOP); B, L and R press keys chosen per program (by default SPACE,
  fire and ENTER); START opens the menu.
- **The picture:** six palettes (standard, vivid, an old TV's, greys, green
  and amber phosphor), scanlines, a CRT's aperture-grille mask, brightness,
  the border whole, normal (4:3), thin or none, and a whole or filling
  scale. Drawn at a whole factor and scaled by the PPA, as Arduboy does.
- **Settings** for every program or just one, in plain files.

## On the card

```
/sdcard/spectrum/
    *.tap *.tzx *.z80 *.sna *.dsk *.zip   the programs (one folder down too)
    ajustes.txt                           the settings
    recientes.txt                         the order they were played in
    .cfg/<game>.txt                       a program's own settings
    .save/<game>.st                       where it was left
    .save/<game>.dsk                      a disk as the program left it
    .cache/<game>.scr                     its loading screen, for the list
```

## How it is made

| File | What |
|---|---|
| `main/zx_z80.c` | the Z80, an instruction at a time, with every access contended as the ULA does it |
| `main/zx_mach.c` | memory and paging, the ULA (picture by character cells as the beam goes, border, keyboard, floating bus), the ports, the sound |
| `main/zx_ay.c` | the AY-3-8912 |
| `main/zx_tape.c` | `.tap` and `.tzx` (also turbo, pure tone, pulses, direct recording, generalized data, loops and jumps) as edges on the EAR, and the ROM loader's trap |
| `main/zx_fdc.c` | the +3's uPD765 and `.dsk` images |
| `main/zx_snap.c` | `.z80`, `.sna` and the saved state |
| `main/zx_type.c` | typing `LOAD ""` (or the menu's loader) by itself |
| `main/zx_run.c` | the machine in the worker, paced by the speaker; the tape's turbo and its automatic start and stop |
| `main/zx_view.c` | palettes and effects |
| `main/zx_game.c`, `zx_kbd.c` | the game screen, the keyboard on it, fingers, gamepads, a real keyboard |
| `main/zx_menu.c`, `zx_lib.c`, `zx_files.c` | the menu, the list, the card |
| `roms/`, `roms.cmake` | the ROMs, compiled in from the binaries at configure time |
| `tools/zxhost.c` | the machine on the Mac, without the app, for testing |

The machine is written for this app (no other emulator's code). The Z80
passes Patrik Rak's **z80test** suite (z80full, z80ccf and z80memptr:
every instruction, flag and MEMPTR against a real Spectrum's Zilog CPU),
run with `tools/zxhost.c`:

```
cc -O2 -DAOS_SIM -I main -o zxhost tools/zxhost.c main/zx_z80.c main/zx_mach.c \
   main/zx_ay.c main/zx_tape.c main/zx_snap.c main/zx_type.c main/zx_fdc.c
./zxhost -m 48 -roms roms -f 40000 -enter 4000 -ppm out.ppm z80full.tap
```

On the Mac the machine runs at about 200 times real time on one core.
**Not yet measured on the board:** the app logs `frames/s` and `cpu N% of
real time` every five seconds.

Not emulated: the 128K's snow, the +2A/+3's floating bus, copy-protected
disks (weak sectors), the ZX Printer and the Interface 1.

## Licences

- The app: Apache-2.0, as P4OS.
- `roms/`: copyright Amstrad, distributed with their permission (see
  `roms/README.md`). *Amstrad have kindly given their permission for the
  redistribution of their copyrighted material but retain that copyright.*
- `third/tinfl.*`: miniz's inflate, MIT (as in the Emulador and Arduboy).
- No program comes with the app. Free ones used to test it, not in git:
  GLAZX (Eugeny Novikov; code MIT, art CC-BY-SA 3.0), Znake (Chris Wyatt,
  Apache-2.0) and z80test (Patrik Rak, MIT).
