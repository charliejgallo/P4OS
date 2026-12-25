# PC 386

A PC with a 386 or a 486, emulated on the board: 32-bit protected mode,
paging, a VGA with VESA modes, IDE disks and a CD, a Sound Blaster 16 and
an AdLib. Id `demo.pc386`. Its aim is Windows 95; the older PC, with
FreeDOS and Windows 3.11, is the DOS app and stays as it is.

**Where it stands (2026-12-25).** On the board it passes its own 32-bit test
at 6.4 M instructions/s, boots FreeDOS in under 7 s, and runs **Windows 95**,
installed on the board itself from the user's CD in 1 h 50 min, with its
sound, used with a finger or a Bluetooth mouse (firmware v0.42.0). On the Mac,
and in the app in the simulator, Windows 95 also reads CDs with its own driver
and runs its heavier programs. Windows needs the user's own copy: nothing of it comes with the
app. The sections below say of each thing where it was tried.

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
pc386/bios.bin       another BIOS or VGA BIOS than the app's (optional)
pc386/vgabios.bin
pc386/ajustes.txt    the settings
```

The menu makes empty disks: a 1.44 MB floppy, or a hard disk of 50 MB to
1 GB. They come formatted, a hard disk as one active FAT16 partition, so that
nobody has to go through FDISK and FORMAT; with no system on it, it hands the
start over to the CD. A disk with nothing in it, made elsewhere, works too:
the installer partitions and formats it, with one restart more.

**Installing Windows 95** from your own CD, step by step:
[WINDOWS95.md](WINDOWS95.md), [en castellano](WINDOWS95.es.md).

The free disks come in the Store's pack, `pc386_p4.pak`, and the app puts them
in `pc386/p4os/` the first time: FreeDOS, its editor, the tests of the picture
and the sound, a CD with sounds, and `cdsetup.img`, which installs Windows 95
from a CD that doesn't boot. `tools/mkdisks.py <folder> <pack>` makes them all;
`VENDOR.md` has the licence of each file. Another floppy with FreeDOS:
`tools/mkfloppy.py out.img [files]`.

`test=1` in `ajustes.txt` runs the 32-bit test once at the next opening, as
"Probar la PC" in the menu does: no BIOS and no disks. The results are on
the PC's screen and in the log (`test: ...`).

## On the board

Measured on 2026-12-22, a 486 with 8 MB, the test's fifteen checks right:

| M instructions/s | sort | crc | calls | blit | walk | syscalls | 16-bit segments | task switches |
|---|---|---|---|---|---|---|---|---|
| the board | 6.49 | 8.78 | 6.96 | 3.48 | 6.09 | 1.64 | 2.01 | 0.51 |
| simulated | 7.2 | 9.9 | 7.4 | 3.6 | 7.1 | 1.7 | 2.1 | 0.5 |

6.44 M/s over five seconds, 55.6 cycles each. The simulation was 0 to 16 %
too kind, not the 43 % the next section feared. FreeDOS is at its prompt in
under 7 s from the opening; at the prompt, 16-bit code, 3.2 to 3.4 M/s; in
EDIT 2.0 to 2.2. The four modes of `VIDEO.COM` look right. Opened six
times, the free PSRAM at each opening stays put from the second on.

At the prompt FreeDOS kept the core at 100 %, asking for a key without
rest. `IDLEHALT=1` in its CONFIG.SYS halts the CPU instead: `mkfloppy.py`
writes it (in the simulator, 0.6 ms of CPU each second against 931). One
made before that line was added takes 97 % of the board's core at the prompt.

A system that never halts still leaves core 0 for a tick every 50 ms: mDNS,
MQTT and the like run there at a lower priority. In the simulator that took
the core from 100 % to 97 %, the Mac's millisecond being a long one; on the
board it should be 1 to 2 %, not measured yet.

What the system puts over the app (a toast, a notification, the lock
screen) LVGL erases with black when it goes, and a toast also blackens the
corner (0, 0) as it comes, where it is laid out before it is moved. A PC at
rest had nothing new to cover that with, and the hole stayed: now the
picture goes up again. Lying down, the toast's is covered when it leaves.

The picture is looked at some 28 times a second and shown only when it
changed: 7 a second at a prompt is the cursor. The log line `shown ... of
... looks` tells the two apart, and what drawing and showing cost.

## Which CPU, and how fast

What was known before the board, and how the CPU was chosen:


Tiny386 has three: its first interpreter, `USE_FAST` (another, with the
last pages' addresses at hand) and `FAST_PD` (the same over instructions
decoded once and kept). `tools/guest32` is a 32-bit system of our own, a
few KB: it checks paging, ring 3, faults, virtual-8086 mode, 16-bit
segments and code that changes, and measures eight kinds of work.

| | the Mac (M2) | as RISC-V, simulated | the board, as estimated then | memory it adds |
|---|---|---|---|---|
| the first interpreter | 126 M/s | 2.1 M/s | ~1.5 M/s | - |
| `USE_FAST` | 280 M/s | 4.8 M/s | ~3.3 M/s | 0.3 MB |
| **`FAST_PD`** (chosen) | 324 M/s | 6.0 M/s | **~4.1 M/s** | 1.1 MB in this test; 2 MB set aside in the app |

Those are Tiny386 as it came, compiled the same for the three. "As
RISC-V, simulated" is `tools/rv32`: the PC compiled for the board's core
and run with a model of its caches and its pipeline. The model is
optimistic: the DOS app's 8086 takes 43 cycles in it and 62 measured on
the board. The estimate is the simulated figure divided by that 1.43. It is
one calibration, with one program, and it was too harsh for this one: see
above.

In the app, compiled as a `.so` is (`-fPIC`), `FAST_PD` gives 5.8 M/s
simulated; the board gave more in its own mix of the test.

Changing rings and address spaces is what costs, and Windows 95 does it
all the time: it will be slower than the average says.

How `port/p3c_cpu.c` is compiled (all with `-fPIC` but where said,
simulated): the loader's `-Os` with `O2` by pragma 5.5 M/s; `O3` by pragma
5.7; `O3` without cross-jumping or tail merging, by pragma, 5.8 (chosen);
the same with `-O3` on the command line 6.1, which `project_so()` doesn't
let a file ask for.

## Memory

All of it in PSRAM; nothing is asked of the internal memory. With 8 MB for
the PC: the 8 MB in one block, the BIOS (170 KB, with the app's code), 2 MB
of decoded blocks (made at the first step), 288 KB of tables of them, the
video memory, and the picture.

The block is taken before anything else the app asks for, and kept until it
closes: asked for after the screen was built, the board's second opening had
7 MB in a piece and not 8. Without a big enough block the PC starts with
less and the app says how much.

On the Mac the PC with the test takes 12,066 KB and gives it all back; with
FreeDOS, 12,162 KB. In the simulator, opened and closed four times with the
PC running the test, the free memory after closing is the same each time
within 6 KB.

## The disks

`port/p3c_plat.c` reads ahead 32 KB when the PC reads in order and gathers
writes up to 64 KB. They go to the card when the PC has written nothing
for a moment, with the menu or the lock screen up, and when the app closes.
Windows still has to be shut down from its menu: what it keeps in its own
memory is not on any disk.

## Windows 95

OSR 2.5, from the user's own CD, installed on 2026-12-23 on the Mac with
`tools/pchost.c`: a 300 MB disk, a 486 with 8 MB, the standard VGA (640x480,
16 colours). It restarts by itself, finishes its setup, gets to the desktop,
opens its menu and switches the PC off. That disk then boots in the app in
the simulator, where Windows at rest leaves the core at 1 %.

From power-on to the desktop, with the PC's clock at 2 to 6 M instructions/s:
135 to 147 M instructions and 13.3 to 13.5 MB read. With 4 MB of memory, 151 M
and 14.9 MB; with 16 MB, 136 M and 12.7 MB. By stages, at 3 M/s: Windows's
first picture at 13 M (0.8 MB read), text again at 52 M (5.6 MB), the
graphics screen at 91 M (8.7 MB), the desktop done at 136 M (13.3 MB).

**On the board** (2026-12-23, `ec5c7bd9`, a 486 with 8 MB, two boots): the
graphics screen at 56 and 41 s, the desktop done at 76 and 68 s, quiet at
111 and 101 s; 1 to 3.3 M instructions/s, 1.7 on average, and 15 to 17 s of
the time is the card. At rest Windows takes 17 to 20 % of core 0, against
the simulator's 1 %, and looking at a picture that didn't change took 11 % of
core 1. It shuts itself off in some 7 s.

**At rest** the 17 % is Windows at work, not the app turning in vain. Its
timer interrupts 73 times a second (counted on the Mac; no other interrupt
does), and each costs some 2,400 instructions spread over 2,700 addresses,
nearly all in ring 0 and with no loop: 0.18 M/s. The board spends 340 to 385
cycles on each, against 102 to 122 when busy. The PC's TLB is not emptied
meanwhile, not once.

What the app added to it is gone. **On the board** (2026-12-24, `cc3a14c7`,
Windows 95 at rest, three windows of 12 s): the PC's task from 17.2-17.6 to
12.7-13.2 % of core 0, LVGL's from 11.2 to 3.0-3.1 % of core 1, and 258 to
272 cycles an instruction where there were 340 to 385, with the same 0.18
M/s: looking at the picture seems to have been spoiling the caches the
interpreter runs from. What changed:

- halted, it sleeps until the PC's next timer or clock event, or the sound's
  turn, and not a millisecond at a time: in the simulator 142 sleeps a second
  where there were some 1,000. A key waits 10 ms at most;
- a graphics picture nobody wrote to is not looked at: 27 looks of 28. When
  something was written, only its 4 KB pieces of the video memory are
  compared. One look in 32 goes through everything all the same;
- a sound card with nothing to play isn't mixed.

As RISC-V, simulated, 15 s at rest went from 10.5 to 8.9 % of the core; that
model has neither the other core nor the picture.

The log says every five seconds where the time goes (`each second: N turns,
N sleeps, woken N times | CPU ms, devices, sound, the rest | timer: N due, N
given, N lost | N looks at the picture, N with nothing new`). Its cycles per
instruction were too few before 2026-12-24: an STI with an interrupt waiting
counted the rest of the turn as done, half again as many as there were with a
MIDI playing.

Give the installer the CD (`X:\WIN95`) when it asks where its files are. With
only part of the CD copied to the hard disk, and the missing files skipped, it
said at 38 % that it couldn't find a file that was there; one of those
installations hung at 91 %. Why was not found. The instructions are not run
wrong by the quick way: it was compared with the reference CPU over that
stretch and they do the same. From the CD it went through at the first try.

### What it does, and what not

On the Mac (`pchost`, at the Mac's speed and at 2.5 to 6 M instructions/s)
and, where it says so, in the app in the simulator, 2026-12-24:

- **Sound.** It doesn't look for the card by itself: Control Panel, Add New
  Hardware, let it search; it finds a Sound Blaster 16 and takes the driver
  from the CD. Then 8 bits at 11 kHz, 16 at 22 and 16 at 44, stereo, come
  out of **the app** at their pitch and with no hole, and a MIDI's eight
  notes by the AdLib (each within 1 %), and Windows's own start-up sound.
- **CD.** Its own protected-mode driver finds the drive and runs a disk's
  autorun. 85 files copied by Windows from the CD, 23.7 MB, are the image's
  byte by byte. Another CD put in from the menu is seen.
- **Floppies.** Seen, changed and written, if there is one in the drive when
  the PC is switched on; if not, `Not ready reading drive A` until it is
  switched on with one. They go through the BIOS: there is no controller.
- **Programs.** Paint, WordPad, Explorer, Control Panel, the CD player,
  Notepad, MS-DOS in a window and full screen with EDIT, a video from the
  CD with its sound; opened and closed in turns, 32 times, with nothing
  wrong on the screen (64 comparisons with it drawn whole). At 2.5 M/s
  WordPad and Paint take 8 to 14 s to open.
- **x87.** The 3D Maze (OpenGL) draws its textures with the coprocessor
  on in the menu. Without it Windows does the sums itself: right, and far
  slower.
- **Keyboard and mouse**, in **the app**: a real keyboard's 95 characters,
  held keys, arrows, Home, End, Ctrl+Esc; a mouse's movement, double and
  right clicks, dragging a window. No wheel: Windows 95 has none for this mouse.
- **16 colours, 640x480**: Windows 95 has no driver of its own for this
  VGA's other modes, so what asks for 256 colours (Hover!, on the CD) says
  so and closes.
- **MIDI in time.** Windows sets the timer to 0.86 ms for it. On the board
  the sound's turn alone takes 1.45 ms, and the ticks that came due in one
  turn were given as one: `BACH.MID` went at 69 % of its speed, and at 80 to
  88 % with shorter turns. Now, while the timer is that quick, the late ones
  are given afterwards, one at a time and never one inside another. On the
  Mac with the board's costs (`pchost -r 1.44 -e`, which gave 84 % before)
  it goes at 100 %, also at 1.0, and each note within 10 ms of the beat. Not
  so the first 2 to 4 s, while the player opens: notes wait up to a second
  and then come together. **On the board** (`424abcf4`) it goes at 97 to 98 %:
  1165 ticks due a second, 1118 to 1132 given, 31 to 47 lost; core 0 at 88 %.
- **Installed whole** (2026-12-24), twice on the Mac at 2 and 2.3 M
  instructions/s, from the CD to the desktop: 16,300 M instructions of copy,
  over two hours of the PC. With the sound card's box marked in the installer
  Windows has sound from its first start.
- **And once in the app**, in the simulator, with the guide alone and only a
  finger, from an empty disk to the desktop, shut down and on again.
- **And once on the board** (2026-12-25, `850ffabb`, 8 MB, a 500 MB disk, OSR
  2.5), by its user with the guide, no cuts and no errors in the log: 18 min up
  to the copy, with the time to answer and type the key; 72 min of copy, 67 MB
  read and 80 written, at 3.7 M instructions/s; 14 and a half to the time zone;
  under 5 more to the desktop, with sound. 1 h 50 min in all. The copy isn't
  even: 15 % in 2 min, 33 % at 18, 80 % at 46, 98 % at 69.
- **Cut while it copies**, at some 40 and 80 % of it: the installer starts from
  the CD again, repairs the disk, offers its Safe Recovery, asks for the key
  once more and copies again (all of it, and 78 %). Both end in the desktop,
  with sound.
- **Not tried**: a cut during the first start; a cut on the board; and
  `cdsetup.img`, for a CD that doesn't boot, past the licence.
- **The installer's hang**: seen three times on the Mac, at "Preparing
  Directory", at "Preparing to copy files" and at 23 % of the copy. In the
  first the cause was seen: an interrupt between `pop ss` and `mov sp` in the
  CD's DOS driver, which a real processor doesn't take, and the stack wrote
  over the driver (below, `fast/fast.h`). `STACKS.COM` tries it.

Nothing of Windows goes in git or in the Store, and an installed disk has its
owner's product key inside.

## Changes to Tiny386

- `vga.c`: a quick way for each line of the 256-colour and 16-bit modes;
  whether anything was drawn; a VESA mode change no longer clears the
  screen's buffer from the PC's thread.
- `vga.c`: what the card says it can show is 800x600 always. It said the
  size of the picture at that moment, none yet when the BIOS asks, and the
  BIOS dropped all its VESA modes.
- `vga.c`: letters loaded into the VGA draw the text screen again. The BIOS
  clears the screen and then loads them, and a picture taken in between, by
  the other thread, kept rows of spaces drawn as the graphics that were
  there: seen on the board on leaving `VIDEO.COM`.
- `pc.c`, `vga.c`: a mark for each write to the video card, and for the 4 KB
  of its memory written, so that what is still isn't compared.
- `fast/fast.h`: emptying the TLB goes through the parts of it in use.
- `fast/fast.h`, `fast/fast_ops.h`: no interrupt between a load of SS and the
  next instruction, also when the turn's steps ran out in the block before;
  and STI no longer counts instructions that weren't run.
- `i8254.c`: a quick timer's late ticks are kept, up to 8, and given one by
  one.
- `sb16.c`: it reads ahead 30 ms, or a quarter of the DMA buffer, and not 2
  to 8 KB: at 11 kHz that was 186 ms, more than Windows 95's driver has
  written, and pieces came twice or not at all. The change to 44,100 Hz
  goes by straight lines and keeps its place between calls.
- `fast/fast_pd.h`: a flag that outlived the PC is now put back.
- `ne2000.c` is out: no network card, which Windows 95 crashes with.
- Numbers in `double` and what else the firmware's table lacks are in
  `port/p3c_math.c`: within 3e-16 of the Mac's library.

## Tests

```
apps/pc386/tools/test.sh [folder]
```

Some 20 s:

- the 32-bit test, on the Mac and as RISC-V;
- 200,000 reads and writes of a disk against a copy in memory;
- the maths against libm;
- FreeDOS formats a 50 MB disk, copies, joins and deletes files on it, and
  `test_disk.py` reads the FATs, the clusters and the contents;
- `SOUND.COM`: the speaker, the AdLib, the Sound Blaster with 8 and with 16
  bits by DMA, each at its pitch;
- `VIDEO.COM`: modes 13h and 12h, and VESA's 640x480 with 256 colours and
  with 16 bits, every pixel as it should be;
- `FONT.COM`: a letter drawn otherwise shows, with the text unchanged;
- `STACKS.COM`: from one stack to another under a timer of 0.1 ms, and no
  interrupt finds SS of one and SP of the other.

On 2026-12-24, all right. Windows 95 besides, by hand: 97 comparisons of its
screen against one drawn whole, from the start-up to its menu, the mouse and
Notepad, no pixel wrong.

In the app, in the simulator: FreeDOS typed at from the keyboard on the
screen; EDIT with the touchpad (moving, a click) and with a gamepad as
keys; the same hard disk formatted and filled, the app closed at the end of
it, and the disk whole; floppies changed from the menu; the four graphics
modes; upright and on its side; an empty disk made; opening and closing.

On the board, Windows 95: its installation from the CD, its MIDI, Start, Run,
Notepad, the keyboard on the screen, the touchpad and a Bluetooth mouse.

**Not tried on the board**: Windows' CD driver once installed and its heavier
programs; a USB or Bluetooth keyboard, a USB mouse. **Nowhere**: a second
hard disk with Windows. In the app in the simulator, `VIDEO.COM` ten times:
the text after it clean each time.

`tools/pchost.c` is the PC on the Mac with no app, by commands
(`make -C apps/pc386/tools O=<folder> pc`); with `L<fifo>` it takes them from a
FIFO while the PC runs, to install a system screen by screen. A `P` there keeps the
PC as it is, first disk included, and goes on in a child: when that one ends, the
next line starts another from the same point (with `-r`, instruction by
instruction the same). `c` compares what is on the screen with a picture drawn
whole. As RISC-V (`rv-pc` under `tools/rv32`), `p<name>` says which functions
the cycles went to since the last one.

## The BIOS

SeaBIOS and its VGA BIOS (LGPL-3), as Tiny386 builds them, 170 KB inside
the `.so`: `bios/README.md` has where they come from, their checksums and
their source.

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

The board does 6 to 9 M/s in plain 32-bit code, 1.6 in system calls and 0.5
in task switches: a translator helps the first, not the others.
