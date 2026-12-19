# Amiga

An Amiga 500 on the board: a 68000 at 7.09 MHz with the OCS or ECS chips
(Agnus with the copper and the blitter, Denise with its sprites, HAM and
interlace, Paula's four sound channels and its disk controller, the two
8520 CIAs), 512 KB of chip RAM and 512 KB of slow RAM (or 1 MB of chip RAM,
or 2 MB of fast RAM more), PAL or NTSC, and two floppy drives. The disks
come from the card; the Kickstart is the user's, or AROS's free one.

![The app's own paint disk, "P4OS" written with the touchpad](../../docs/img/app-amiga.png)
![Amiga Test Kit's keyboard test lying down, AMIGA typed on the screen's A500 keyboard](../../docs/img/land-amiga.png)

*The simulator, with the app's own paint disk (`tools/mkdemo.py`): "P4OS"
written with the touchpad (tap, then touch again and slide). Lying down,
Keir Fraser's Amiga Test Kit (public domain) testing the keyboard: AMIGA
typed on the screen's A500 keyboard, its raw codes below.*

## The speed test (2026-12-09)

The Amiga was the list's limit (`docs/plan/RETRO.md`, point 6), so the
first step was to measure before building the app.

**The core.** Not UAE4ALL, UAE or PUAE: UAE4ALL's fast 68000 is Cyclone, ARM
assembly, and the others are far heavier. esp32ami (MIT) is an Amiga written
for the ESP32-P4 itself, on Musashi's 68000 in C, and it already runs at the
Amiga's full speed on two P4 boards: the M5Stack Tab5 at 360 MHz ("Kick Off
2's credits: the emulation core about half idle") and the Tanmatsu badge,
whose port (tanmatsu-amiga, 0.3.x) measured 100 % speed with its core busy
25 to 83 % in Everyway, 27 to 68 % in State of the Art and up to 95 % in
Desert Dream (two-disk demo), drawing every 2nd frame in that one's
heaviest parts. Its patches (speed, two hang fixes, save states) are MIT
too and came along (`core/README.md`).

**Measured on the Mac** (Apple M2, one core, `tools/amihost`: the app's own
core and flags, 1500 frames, the process's CPU time):

| Disk | Emulation (68000 + chips) | Picture to RGB565 (lores path) |
|---|---|---|
| Kickstart 1.3, no disk | 0.128 ms a frame | 0.046 ms |
| Amiga Test Kit 1.21 | 0.149 ms | 0.076 ms |
| `pintar.adf` (the app's paint disk) | 0.115 ms | 0.057 ms |
| `carga.adf`: 5 bitplanes, the blitter on three of them every frame, a copper move every line, 4 sound channels, the 68000 flat out (EOR and MULU over a plane) | 0.136 ms | 0.057 ms |
| AROS's ROM booting its floppy | 0.160 ms | 0.094 ms |

A PAL frame is 20 ms. The 68000 is busy in every case (Kickstart's idle
loop and a game's waits poll the chips): what changes from one program to
another is the chips' work, which is why the heaviest load is only ~25 %
over the lightest.

**Estimated for the P4.** The other machines measured on the board give the
Mac's ratio to it, for code in a card app (it runs from PSRAM through the
cache): Neo Geo in the Emulador (another 68000 in C, Generator, with a Z80
and the YM2610) takes 0.24 ms a frame on this Mac and 13 to 17 ms on the
board, 55 to 70 times. So: **emulation 6 to 11 ms of the 20** (one core, the worker's)
and the picture 3 to 7 ms on the other core (LVGL's), with the PPA doing
the scaling. It fits, with room, and agrees with what tanmatsu-amiga
measured on its P4 at 360 MHz. The board's 400 MHz is a little more.
Demos that push the chips hardest (Desert Dream on the Tanmatsu) can need
fewer frames drawn: the menu has "frames drawn", automatic by default
(below).

**Measured on the board** (2026-12-09, Kickstart 1.3, `carga.adf`,
upright; the session that installed it): 50 frames a second, **17.3 to
18.2 ms a frame** of emulation (86-91 % of real time, the worst 23 to 33
ms), and 9.25 ms a picture on the other core. Some 125 times the Mac, not
55 to 70: the board runs at 360 MHz, not 400, and the core lost what
esp32ami has on the Tab5 and the Tanmatsu, its hot functions in IRAM and
the 68000's state reached from `gp`, which a card app (a shared object,
its code and data in PSRAM) cannot have. So, after that measurement:

- **No GOT.** Built position independent with default visibility, every
  access to a global (Musashi's `m68ki_cpu` in every handler, esp32ami's
  `ami`) went through the GOT: a load from memory more, 5152 of them in
  `cpu_unit.c`. The core's symbols are now hidden
  (`core/am_core_port.h`): PC-relative, none left.
- **The hot code together.** The ~200 functions a frame uses (67 KB of
  the core's 430 KB) come first in its text, in one section
  (`core/hot.ld`), instead of spread among 2600 others: fewer cache lines
  and pages for the 16 KB instruction cache and the 256 KB second level.
- **The picture drawn in place.** The core's lines go straight into the
  picture the PPA scales (`amiga_render_line_rgb565_direct()`, its rows
  as wide as the core's line, the shown part by its stride), not through
  the core's own line and a copy each: two copies of every line through
  PSRAM less (about 0.4 MB a frame) while the panel and the PPA read it.
- Before, the picture's records went from 7.1 MB to 3.1 MB (smaller
  records, fewer cache misses when they are drawn).

The output is the same, frame for frame (`HASH=1` over the test disks).
On the Mac (where none of the three costs anything) the emulation stays
at 0.14 ms a frame and the picture's conversion goes from 0.055 to 0.051
ms.

**On the board at the end (00c4c93d, Kickstart 1.3, frames drawn
automatic):**

| Disk | Frames a second | ms a frame (emulation) | Pictures shown |
|---|---|---|---|
| `carga.adf` (Stress test) | 50 | 17.4-17.9 (87-90 %) | 49.8-49.9 (all) |
| James Pond's intro | 48.7-50 | 19.5-19.8 (96-98 %) | 24.4-25 (every other) |
| Pinball Magic | 48.8-49.9 | 17.9-20 (89-97 %) | 19.4-24.4 (every other; see below) |

A picture is 7.6-8 ms of drawing (13.2 in James Pond's intro, its sprites
27 % of that) and 7.5-8.2 ms of the PPA's scaling, done by the flipper
(below). The 68000 takes 60 % of a heavy game's frame, most of it working
out its waits on the chip bus; what is left there to win is 1-2 % a
change. The app logs its figures every five seconds (`[amiga] <disk>:
50.0 frames/s, N ms a frame (worst N), cpu N% of real time`, the split by
part, `shown N/s ...` and the flip's parts).

## The Kickstart: the user's, or AROS

The Kickstart ROM is copyrighted (Commodore, now Cloanto) and **is not in
the app, the repository or any pack**. The user copies their own to the
card's `amiga/bios/`, with any name: the app tells them apart by what is in
them (the version in the header, checked). Kickstart 1.3 (34.5) is the
best for an A500's games and is chosen by itself; 1.2, 2.04, 2.05 and the
A500/A600's 3.1 (40.63) also run. The A1200's and A4000's (3.0, 3.1 40.68)
start a 68020 and are refused, said so in the menu. Amiga Forever's
encrypted ROMs (with `rom.key`) need decrypting first.

**AROS**, the free alternative (AROS Public License): its two halves,
`aros-rom.bin` and `aros-ext.bin`, from an AROS m68k build
(aros.sourceforge.io: `boot/amiga/` in the `amiga-m68k-boot-iso`), go in
the same folder, under any names (recognised by their "AROS ROM" and
"AROS EXT" headers). With no other Kickstart the app picks AROS. Tried in the
simulator with the 2026-12-09 nightly: it boots, and its emergency floppy
(`Emergency-Boot.adf` from the same ISO) starts AROS's shell and asks for
the rest of the system ("AROS Live CD"), which needs a hard disk the app
does not offer. AROS runs many AmigaDOS programs and games; trackloaders
that call the Kickstart's ROM routines directly and some demos do not.

The list says what is missing; a Kickstart in the folder that cannot be
used says why. A disk of AROS's own (its volume's name says AROS, as the
emergency floppy's "AROS Kickstart") boots only with AROS's ROM: with the
Kickstart on automatic the app picks AROS for it, and says so when AROS is
not on the card (with Kickstart 1.3 its startup stops at "Unable to load
boot/amiga/AROSBootstrap").

## On the card

```
/sdcard/amiga/
    *.adf *.adz *.zip           the disks (an .adz is a gzipped .adf; a zip
                                may hold several disks of a game); an .adf
                                may be UAE's extended one (below)
    <game>/                     or a folder per game: its disks, and a
                                picture (<game>.png or cover.png)
    <disk>.png, .jpg            a picture beside a disk, for the list
    bios/                       the Kickstarts, AROS's two halves
    ajustes.txt                 the settings for every disk
    recientes.txt               the order they were last played in
    .cfg/<disk>.txt             a disk's own settings
    .save/<disk>.adf            the copy the Amiga reads and writes
    .save/<disk>.st             where it was left (the whole machine)
    .save/<disk>_1.st           the menu's "save here"
```

**The card's disks are never written.** The first time a disk goes in, the
app copies it (or unpacks it from its zip or .adz) to `.save/`, and the
Amiga writes there: high scores, saved games, a formatted disk. The
written tracks reach the file when the disk comes out, when the app
leaves, and a few seconds after the drive goes quiet. The Disks tab's
"Start from scratch with the original disk" drops the copy and the save.

Not offered: hard disks, DMS and IPF images, Amiga Forever's RP9
packages, WHDLoad.

**Disk images that are not the disk.** A plain .adf holds AmigaDOS tracks
only. A game whose loader reads a track of its own format or its copy
protection (Rob Northen's Copylock looks for sync word $8914) does not find
it there, and fails: a Guru, a black screen. The `Disk.N` files of WHDLoad
installs are such images (WHDLoad's slave reads them by offset and skips
the protection), and so are copies made without the protection: on the
board, Rainbow Islands' (Guru #0000000B: Copylock, $8914) and Xenon 2's
(its own raw tracks, then $8A91: a black screen) do this, while Altered
Beast, Speedball 2, Magic Pockets, F29 Retaliator, Wings of Fury, RoboCop
3, James Pond and Pinball Magic from the same installs run. When a program
looks for a sync word a plain .adf cannot hold, the screen says so once.
UAE's extended ADF (raw tracks) holds them: a faithful copy of the
original disk works.

**Extended ADFs.** Both of UAE's are read, named .adf like any other (loose,
in a zip or gzipped): "UAE-1ADF", per track AmigaDOS sectors or raw MFM of
its own length and bits, and the older "UAE--ADF", per track a sync word
(0: AmigaDOS's sectors) and raw MFM after it (WinUAE's `disk.cpp`). The
older one is laid out again as a UAE-1ADF when it goes in, its raw
tracks with their sync word first; the copy in `.save/` becomes one only
if the Amiga writes to the disk. An extended disk always turns at a real
drive's speed (the fast floppy is for plain AmigaDOS disks): a protected
loader times its reads. Tried with `tools/mkext.py` (our own disks, no
game's): Paint and Amiga Test Kit turned into both formats, with
AmigaDOS and with raw tracks, boot as the plain .adf does; `proteccion.adf`,
whose bootblock reads track 2 through the disk DMA with sync $8914 as
Copylock does, turns the screen green from either extended format and
stays grey and then blue from a plain .adf. Before, the core took only
UAE-1ADF, and a raw track kept over more than one turn (its entry's
revolutions byte) came out blank.

## Using it

- **The list**: "No disk" (Kickstart's hand with the disk, or AROS's start)
  heads it, then the disks, the last played first. A tap starts it where
  it was left, if it was played before.
- **The mouse**: the picture is always a touchpad, as a laptop's: slide to
  move the pointer (a count a lores pixel at the normal speed); a tap is a
  click (two taps, a double click); tap and touch again to drag with the
  left button held; a finger held still half a second, or two fingers,
  press the right button (Workbench's menus: hold, slide to the item,
  lift). The same as esp32ami's touchpad on the Tab5. A USB mouse
  (`aos_ui_hwmouse_handler`) is the Amiga's mouse as it is; a Bluetooth
  one will be too once the firmware takes Bluetooth mice as input (today
  the board is a Bluetooth mouse, not a host for one: asked in
  `docs/internal/HANDOFF-NUEVAS-APPS.md`).
- **Under the picture**, swapped from the toolbar: the A500's keyboard, a
  touchpad with the two buttons, a joystick (the cross, FIRE and three keys
  of the user's choosing, FIRE 2, Space and Return at first) in port 2, or
  nothing. The keyboard shows by itself always, never or only while no USB
  keyboard is plugged in (the menu; watched as it runs).
- **The keyboard on the screen**: the A500's US layout, six rows (the
  keypad left out). Shift, Ctrl, Alt and the Amiga keys stay down for the
  next key when tapped alone; Caps Lock locks. Ctrl and both Amiga keys
  reset the Amiga, as on the real one.
- **A USB keyboard** is the Amiga's, key by key by position (US): the
  keypad is the keypad, the Windows keys the Amiga keys, Insert and End
  Help, Caps Lock a lock. F12 opens the menu. (Bluetooth keyboards: when
  the firmware takes them as input, `docs/internal/HANDOFF-NUEVAS-APPS.md`.)
- **A gamepad** (`docs/GAMEPAD.md`): the cross and A are the joystick in
  port 2, B, L and R what the menu says, START the menu.
- **The toolbar's "DF0:"** opens the menu on its disks.

**The menu** sits beside the paused machine, never over its picture:

| Tab | What |
|---|---|
| Machine | continue, reset, quit; save here and back to the save; the volume; the Kickstart, the memory and PAL/NTSC (these start the machine again); the floppy drive fast (AmigaDOS disks 8x) or like the real one; whether the settings are this disk's own |
| Disks | what is in DF0: and DF1: and out with it; this game's disks (its zip's or folder's) and the card's, each into either drive, while it runs; the disk as it came |
| Controls | what goes under the picture, the keyboard on the screen, the touchpad's speed, what B, L and R do, the joystick's size |
| Picture | the overscan (all, normal, tight 320 x 256), scanlines (soft, strong), a CRT's aperture grille, a PAL monitor's colours, the scale (fill or whole), frames drawn (all, automatic, half) |

## How it is made

| File | What |
|---|---|
| `main/amigaapp.c` | the app: life cycle, icon |
| `main/am_run.c` | the machine in the worker (core 0): the Kickstart, the memory, pacing by the clock and the speaker, disks, states |
| `main/am_view.c` | the picture (on LVGL's core 1, from the core's line records): overscan, scanlines, the grille |
| `main/am_game.c` | the screen: layout, the toolbar, the touchpad, the joystick, fingers, mice, gamepads, presenting with the PPA |
| `main/am_kbd.c` | the A500's keyboard on the screen, a USB keyboard's keys to the Amiga's |
| `main/am_menu.c` | the pause menu |
| `main/am_lib.c` | the list |
| `main/am_files.c` | the card: disks, copies, Kickstarts, settings, recents |
| `main/am_zip.c`, `am_tinfl.c` | zips and .adz, unpacked into `.save/` |
| `main/am_port.c` | what the core asks of the app: PSRAM, the log, libgcc's bit counting |
| `core/` | the machine: esp32ami and Musashi, `core/README.md` |
| `tools/amihost.c`, `amihost.sh` | the machine on the Mac: the speed test, pictures, sound |
| `tools/mkdemo.py`, `m68kasm.py` | the app's own test disks, and the small 68000 assembler they are made with |

**Two cores.** As esp32ami splits it on the Tab5: the 68000 and the chips
run a frame at a time in the HAL's worker on core 0; the core keeps three
frames of line records, and LVGL's timer on core 1 pins the newest and
turns its lines into pixels (only when the frame changed), which the PPA
scales into the panel's free buffer before the flip. In the simulator, a
canvas.

**Memory** (PSRAM, from `am_psram()`; the core's own allocations too,
`core/am_core_port.h`): the picture's line records 3.1 MB (three frames of
two fields; 7.1 MB as esp32ami sizes them for AGA, which did not fit
beside AROS's two ROMs on the board), chip RAM 512 KB or 1 MB, slow RAM
512 KB, fast RAM 2 MB if chosen, Musashi's tables 320 KB, the Kickstart
256 or 512 KB (AROS 1 MB with its extension), read straight into the
working copy; the picture the screen scales 1.6 MB, twice (one drawn
while the other is scaled; the second once the board has flipped one), a state 1.1 to 1.3 MB
while it is written. The worker logs what it took and what is left
(`memory: ...`), and which allocation failed if one does.

**Where the time goes, on the board.** Every five seconds the worker logs,
beside the frames' times, how they split (the core's own count: the
processor's cycle counter read between the parts of each line; a blit is
done whole when it starts and counted apart): `<disk>: 68000 N%, fetch N%,
copper N%, blitter N%, line end N%, line start N%, Paula N%, rest N%`. The
68000's share holds its waits for the bus and the chips' registers it
writes. On the Mac, Pinball Magic: 68000 57 %, Agnus's fetch 11 %, Paula
10.5 %, Denise's line end 6.5 %, the copper 2 %, the blitter 0.4 %.

**The 68000's dispatch.** Musashi finds an instruction's handler and its
cycles in two tables (256 KB of pointers, 64 KB of cycles, in PSRAM on the
board): the app builds esp32emu's packed table instead, one 32-bit word an
opcode (the handler's offset in 2-byte units and its cycles), so each
instruction loads once (`M68K_PACKED_TABLE`, the quick loop's own path;
the core's log says "68000 dispatch: one packed table").

**The worker and the other tasks.** The machine runs in the app's worker,
on core 0 at priority 3, above the tasks that share that core with it:
the hang watchdog's beat (`main.c`'s tick, priority 1) among them. When
the machine keeps up it sleeps until each frame is due; when it cannot
(James Pond's intro, 99 % of real time) it still sleeps a millisecond
every 100 (`YIELD_MS`): with one a second, as before, the beat went 30 s
without the processor and the watchdog restarted the board (2026-12-09);
with one every 40, James Pond lost 2 to 4 frames a second.
Leaving waits up to 15 s for the state saved on the way out (1.2 MB to the
card, 2 to 3 s on the board; the HAL gives up on a worker after 3), and
leaves the machine's memory alone if it is still writing.

**Sprites in the picture.** A lores line's sprites are laid out one lores
pixel a cell, their empty words skipped, only their own cells visited
after, and the playfields' priority read straight from the line's planes
(`display.c`, `draw_sprites()`): James Pond's intro (its balls are
sprites, 3.6 a line) went from 0.24 to 0.15 ms a picture on the Mac, the
same pixels (`HASH=1`). On the board 18 ms, then 14 with the first half
of it, beside the stress disk's 7.9.

**The picture's log** says, beside the drawing's time, what scaling and
flipping it took (`ms to flip it`, with `aos_hal_display_back()`'s wait
for a free buffer in it) and how many frames the machine made that were
never shown (`frames missed`): Pinball Magic drew in 7.7 ms and showed 38
to 44 of 49. A second line splits the flip (`scaling` is the PPA's, `flip`
the hand-over to the panel, `LVGL` its redraw of what is over the picture,
`the rest` the copies from the front buffer) and gives the sprites' share
of the drawing (`amiga_render_profile()`, the core's cycle count). On the
board (9b3ee600) the flip took 7 to 8 ms in every game, none of it
waiting: whether the PPA's DMA or the CPU's cache work, this says. If it
is the PPA, the flip can move to a thread of its own while LVGL draws the
next picture. It was all the PPA (b73386ef: scaling 6.9 to 8.3 ms, the
flip 0.02), so now it does: **the flipper**, a thread on core 0 at
priority 4, takes the picture once LVGL has drawn it and written it back
from the cache, starts the PPA, sleeps while it scales (core 0 goes back
to the 68000) and flips; LVGL draws the next picture into a second buffer
meanwhile (1.6 MB more PSRAM; without it, LVGL does it all as before).
Whatever needs LVGL (its redraw over the picture, copies from the front
buffer while the on-screen controls change, a toast, the menu) is still
done in LVGL's task, once the flipper is idle. The log's second line adds
how many pictures the flipper showed and how long LVGL waited for it.

**Frames drawn: automatic** (the default). Drawing on core 1 slows the
machine on core 0: the cores share 16 KB of instruction cache, 32 KB of
data cache and the PSRAM. James Pond's intro (825316fb) ran 21.0 to 21.6
ms a frame with every picture drawn, 46 frames a second, and 19.4 ms with
every other one, 50, the same split by part. So each second the worker
checks the last one: under 96 % of real time, the pictures go to every
other frame (`[amiga] <disk>: behind (N% of real time): every other
picture drawn`); once its frames take under 85 % of the time, after 5 s
at least, they all are again (`caught up`). It is not judged in the
first 3 s after the start or a pause, and only after two slow seconds in
a row: with 00c4c93d Pinball Magic, which keeps up with every picture
drawn, went to every other one early and stayed there. "All" and "half"
stay as they were.

**Built as** a static library of its own (`-O2`, position independent)
linked into `amiga.so` (1.9 MB; the app's files `-Os`), with only the
core's `amiga_*` functions global; in the simulator the same, linked with
`-r` into one object (`sim.cmake`).

### The app's own disks

`python3 tools/mkdemo.py <dir>` writes two bootblock disks, assembled with
the small 68000 assembler beside it (`m68kasm.py`); tried with Kickstart
1.3 and with AROS (they take the machine over from the bootblock, so any
Kickstart that boots a floppy will do):

- `pintar.adf`: a pointer (sprite 0) that follows the mouse, the left
  button paints, the right one clears (with the blitter); colour bars the
  blitter keeps moving at the top and a copper gradient behind. For
  trying the mouse and for the pictures.
- `carga.adf`: the speed test's load: five bitplanes, the blitter on three
  of them every frame, a copper move on every line, four sound channels,
  the 68000 flat out until the frame's end.

### On the Mac

```
apps/amiga/tools/amihost.sh /tmp/amihost
/tmp/amihost kick13.rom 1500 disk.adf out.ppm         # LORES=1, WAV=, INPUT=, KEYS=: see amihost.c
apps/amiga/tools/mkext.py ext1 disk.adf disk-ext.adf raw   # an extended ADF of a plain one (ext0: UAE--ADF)
apps/amiga/tools/mkext.py protect /tmp/ext                 # proteccion.adf: the raw-track test
```

## Tried

- The simulator (`sim/build-amiga`, `-DP4OS_SIM_APPS="hello_app;amiga"`,
  port 8171): the list with pictures; Kickstart 1.3 and AROS booting;
  `pintar.adf` painted with the touchpad (tap, touch again and slide; the
  touchpad's left button), `carga.adf`, Amiga Test Kit 1.21 (its keyboard
  test reading the screen's keyboard right), AROS's emergency disk to its
  shell; upright and lying down; the keyboard, the touchpad and the
  joystick under the picture; the menu's four tabs; scanlines and the
  grille; saving on the way out and going on where it was (a 1.3 MB state);
  English. The simulator's mouse is the finger there.
- `tools/build_apps.sh amiga`: `amiga.so` 1.9 MB, ABI 100, 177 symbols,
  all in the firmware's table.
- **Not on the board**: nothing installed (the speed there, a real USB
  mouse and keyboard, the PPA's path, the sound).

## Licences

| Part | Files | Licence |
|---|---|---|
| The app | `main/`, `tools/` | MIT, as the repository |
| esp32ami (Robert Lucencic) | `core/amiga/` | MIT (`core/LICENSE.esp32ami`) |
| Musashi (Karl Stenerud), as esp32emu carries it | `core/musashi/`, `core/emudbg/` | MIT (`core/musashi/readme.txt`, `core/LICENSE.esp32emu`) |
| tanmatsu-amiga's patches (Anne Jan Brouwer, Robert Lucencic) | applied in `core/` | MIT |
| P4OS's changes to the core | `core/`, marked `(P4OS)` | MIT |
| miniz's inflate (tinfl) | `third/tinfl.c`, `third/tinfl.h` | MIT (in the files) |

Not in the repository, used to try the app: Kickstart 1.3 (the user's own,
on the Mac only), AROS's ROMs and emergency disk (APL, the 2026-12-09
nightly) and Keir Fraser's Amiga Test Kit 1.21 (public domain). A pack of
freely distributable disks could come later, each with its licence; none is
offered now. Amiga, Kickstart and Workbench are trademarks of their
owners; the app contains no Commodore code.
