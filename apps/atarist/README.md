# Atari ST

An Atari 520 or 1040 ST on the board: a 68000 at 8 MHz, the GLUE and the
MMU, the Shifter's three resolutions (320 x 200 in 16 colours, 640 x 200 in
4, 640 x 400 monochrome), the MFP 68901 with its four timers, the YM2149,
the keyboard's 6850 ACIA and the IKBD with its mouse and two joysticks, and
the WD1772 with its DMA and two floppy drives; 512 KB to 4 MB. An STE as
well (its blitter, DMA sound and hardware scrolling). The floppies come
from the card; the TOS is EmuTOS, free, from the app's pack, or the user's
own.

![EmuTOS's GEM desktop with the app's demo disk open in A:, the ST's keyboard below](../../docs/img/app-atarist.png)
![The demo disk's MUSICA.PRG lying down: colour bars and a tune on the YM2149, the joystick beside it](../../docs/img/land-atarist.png)

*The simulator, with the app's own demo disk (`tools/mkdemo.py`): EmuTOS
1.4's desktop with drive A: opened by a double tap on the picture, and,
lying down, its MUSICA.PRG playing a tune on the YM2149 over colour bars.*

## The core

esp32ste (MIT, Robert Lucencic): an Atari ST, STE and Mega STE written for
the ESP32-P4 itself (the M5Stack Tab5) on Musashi's 68000, esp32ami's
sibling on the same runtime. It runs the STE at 100 % of real time on the
Tab5 at 360 MHz and measures 99 % of a real STE in GEMBench. It is the
Amiga app's story again: the same author, the same 68000 (the Amiga's copy
of Musashi, with its P4OS changes), the same lessons for a card app. What
was taken and changed is in `core/README.md`.

## The speed (2026-12-19)

**Measured on the Mac** (Apple M2, one core, `tools/sthost`: the app's own
core and flags, 3000 frames, the process's CPU time, the sound rendered
every frame as the app does):

| What runs | Emulation (68000 + chips + YM) |
|---|---|
| EmuTOS 1.4's GEM desktop, colour, idle (its loop polls flat out) | 0.135-0.141 ms a frame |
| The demo disk's MUSICA.PRG (Vsync waits, the YM's two channels) | 0.076-0.077 ms |
| EmuTOS's desktop on the monochrome monitor (71 Hz) | 0.118 ms |

A 50 Hz frame is 20 ms. **Estimated for the board**: the Amiga measured
some 125 times its Mac figures on the board (its core in a card app, from
PSRAM), so the desktop would take ~17-18 ms of the 20, on one core (the
worker's), and the picture is drawn on the other. Tight, as the Amiga was
at first; **to be measured on the board**: the app logs `[atarist] <disk>:
N frames/s (50 Hz), N ms a frame (worst N), cpu N% of real time` every five
seconds, and `shown N/s (...)` for the picture.

On the Mac the top of the profile is the chips' timing (the YM's samples,
the GLUE's display enable, the MFP's timers), not the 68000's handlers: the
first levers if the board comes up short are the YM's rendering
(`psg_render`) and, as the Amiga did, the 68000 and the memory in one
compilation unit (the bus callbacks inline). Already done: the core's
symbols hidden (no GOT), the hot functions first in the text (`core/hot.ld`),
the packed opcode table, the picture drawn only for lines that changed
(`st_line_key`).

## The TOS: EmuTOS, or the user's

**EmuTOS** (GPL-2.0, emutos.sourceforge.io) is a free TOS, made to be
compatible with Atari's. The Store's pack `atarist_p4.pak` brings its 192 KB
images (an ST's ROM, at $FC0000) in the languages P4OS speaks (US and UK
English, German, French, Spanish, Italian), its licence and its readme;
`tools/mkpak.py` makes it from the release's `emutos-192k-<version>.zip`.
The app picks the system's language by itself (the menu offers the others).
It is not in git.

**The user's own TOS** (Atari's, copyrighted: not in the app, the
repository or any pack) goes in the card's `atarist/tos/`, under any name:
the app tells them apart by their headers (the version, the country,
EmuTOS's "ETOS"). With one there, it is preferred: the newest an ST runs
(1.04, 1.02, 1.00, then 2.06). TOS 1.62 and 1.06 are an STE's and start the
STE whatever the model says. 192 KB images (at $FC0000) and 256 KB ones (at
$E00000).

## On the card

```
/sdcard/atarist/
    *.st *.msa *.stx *.zip      the floppies (a zip may hold several disks
                                of a game)
    <game>/                     or a folder per game: its disks, and a
                                picture (<game>.png or cover.png)
    <disk>.png, .jpg            a picture beside a disk, for the list
    tos/                        the user's own TOS images
    c/                          drive C: (GEMDOS: its files as they are)
    ajustes.txt                 the settings for every disk
    recientes.txt               the order they were last played in
    .cfg/<disk>.txt             a disk's own settings
    .save/<disk>.st             the copy the ST reads and writes (.msa and
                                .stx keep their kind)
```

**The card's disks are never written.** The first time a disk goes in, the
app copies it (or unpacks it from its zip) to `.save/`, and the ST writes
there: high scores, saved games, a formatted disk. An .st is written
through; an .msa's tracks are kept unpacked beside it and packed again a
few seconds after the drive goes quiet, when the disk comes out and when
the app leaves; an .stx (Pasti, the originals with their protection) keeps
its written sectors in a side file. The Disks tab's "Start from scratch
with the original disk" drops the copy.

**Drive C:** is the card's `atarist/c` folder at file level (esp32ste's
GEMDOS drive): programs and their files copied there from a computer show
on the desktop as drive C:, no disk image needed. The floppy in A: still
boots, as games expect.

Not offered: ACSI hard disk images (the core has them; the app's list
does not), save states (esp32ste has none), the STE's joypad ports, MIDI.

## Using it

- **The list**: "No disk" (the GEM desktop) heads it, then the disks, the
  last played first. A tap starts the ST with that disk in A: (a disk in A:
  at power-on boots).
- **The mouse**: the picture is always a touchpad, as a laptop's: slide to
  move the pointer (across the picture is across the screen, a count a
  pixel of the resolution: GEM moves its pointer a pixel a count); a tap is
  a click (two taps, a double click); tap and touch again to drag with the
  left button held; a finger held still half a second, or two fingers,
  press the right button. A USB mouse (`aos_ui_hwmouse_handler`) is the ST's
  mouse as it is.
- **Under the picture**, swapped from the toolbar: the ST's keyboard, a
  touchpad with the two buttons, a joystick (the cross, FIRE and three keys
  of the user's choosing, Space, Esc and Return at first) in port 1, or
  nothing. The keyboard shows by itself always, never or only while no USB
  keyboard is plugged in.
- **The keyboard on the screen**: the ST's US layout, six rows (the keypad
  left out): the ten function keys, Help, Undo, Insert, Clr/Home and the
  cursor keys. Shift, Control and Alternate stay down for the next key when
  tapped alone; Control, Alternate and Delete reset the ST, as on the real
  one. Caps Lock is a key as any other (TOS turns it on and off).
- **A USB keyboard** is the ST's, key by key by position (US): the keypad is
  the keypad, F11 Undo, Page Up Help, Page Down Undo. F12 opens the menu.
- **A gamepad** (`docs/GAMEPAD.md`): the cross and A are the joystick in
  port 1, B, L and R what the menu says, START the menu.
- **The toolbar's "A:"** opens the menu on its disks; beside it, the power
  light and the drive's (green while a drive's light is on, "A:" or "B:").

**The menu** sits beside the paused machine, never over its picture:

| Tab | What |
|---|---|
| Machine | continue, reset, quit; the volume; the TOS, the model (ST or STE), the memory (512 KB, 1, 2 or 4 MB), the monitor (colour SC1224 or monochrome SM124) and 50 or 60 Hz (these start the machine again); the floppy drive fast, automatic or like the real one; drive C:; whether the settings are this disk's own |
| Disks | what is in A: and B: and out with it; this game's disks (its zip's or folder's) and the card's, each into either drive, while it runs; the disk as it came |
| Controls | what goes under the picture, the keyboard on the screen, the touchpad's speed, what B, L and R do, the joystick's size |
| Picture | the borders (always, or when a program opens them), scanlines (soft, strong), a CRT's aperture grille, the scale (fill or whole), frames drawn (all, automatic, half) |

Whatever the monitor, the desktop's Set Preferences offers all three
resolutions, and the picture follows the one the ST picks, as a multisync
monitor (esp32ste's `any_resolution`).

## How it is made

| File | What |
|---|---|
| `main/atarist.c` | the app: life cycle, icon |
| `main/ats_run.c` | the machine in the worker (core 0): the TOS, the memory, pacing by the clock and the speaker, disks, the input handed to the core between frames |
| `main/ats_view.c` | the picture (on LVGL's core 1, from the core's lines): borders, scanlines, the grille |
| `main/ats_game.c` | the screen: layout, the toolbar, the touchpad, the joystick, fingers, mice, gamepads, presenting with the PPA |
| `main/ats_kbd.c` | the ST's keyboard on the screen, a USB keyboard's keys to the ST's scancodes |
| `main/ats_menu.c` | the pause menu |
| `main/ats_lib.c` | the list |
| `main/ats_files.c` | the card: disks, copies, TOS images, settings, recents |
| `main/ats_pack.c` | the Store's pack: EmuTOS's images |
| `main/ats_zip.c`, `ats_tinfl.c` | zips, unpacked into `.save/` |
| `main/ats_port.c` | what the core asks of the app: PSRAM, the log, the card's size, the clock, libgcc's bit counting |
| `core/` | the machine: esp32ste and Musashi, `core/README.md` |
| `tools/sthost.c`, `sthost.sh` | the machine on the Mac: the speed test, pictures, sound, a script of mouse, keys and joystick |
| `tools/mkdemo.py`, `m68kasm.py` | the app's own demo disk, and the small 68000 assembler (the Amiga app's) it is made with |
| `tools/mkpak.py` | the Store's pack from EmuTOS's release |

The screen is the Amiga app's, as its files are: the same touchpad,
joystick, toolbar, flipper (the PPA's scaling and the flip in a thread of
their own on core 0) and menu, with the ST's machine, keyboard and picture
in place of the Amiga's.

**Two cores.** The 68000 and the chips run a frame at a time in the HAL's
worker on core 0; LVGL's timer on core 1 turns the newest frame's changed
lines into pixels, which the PPA scales into the panel's free buffer
before the flip. In the simulator, a canvas.

**Memory** (PSRAM): the ST's RAM (512 KB to 4 MB), the ROM's working copy
(192 or 256 KB), the 68000's opcode tables (320 KB, packed), the core's
line records (~145 KB) and two pictures of 832 x 553 (920 KB each).
Internal RAM: none of the app's own.

**Sound**: the YM2149 (and the STE's DMA sound) rendered at 25 033 Hz
stereo after each frame, in the worker, mixed to the speaker's one
channel. The worker's pace follows the speaker's queue. The simulator's
speaker does not play: `ATS_SIM_WAV=<file>` writes what would have gone to
it.

## Trying it

```
python3 apps/atarist/tools/mkdemo.py sim/sim_fs/atarist          # demo.st
python3 apps/atarist/tools/mkpak.py <emutos-192k-1.4> sim/sim_fs/apps/atarist_p4.pak
apps/atarist/tools/sthost.sh /tmp/sthost
/tmp/sthost etos192us.img 3000 out.ppm                         # the speed, a picture
```

`sthost` takes `ST_A`, `ST_B` (floppies), `ST_C` (a folder as drive C:),
`ST_RAM_KB`, `ST_MODEL=ste`, `ST_MONO=1`, `ST_60HZ=1`, `ST_WAV` (the sound)
and `ST_SCRIPT` ("<frame> m dx dy; <frame> l 1; ..." for the mouse, keys,
typed text, the joystick and pictures at chosen frames).

In the simulator the picture, the touchpad, the keyboard, the menu and the
sound (by `ATS_SIM_WAV`) were tried with the demo disk: EmuTOS to the GEM
desktop, drive A: opened and MUSICA.PRG started by double taps, the tune
recorded.
