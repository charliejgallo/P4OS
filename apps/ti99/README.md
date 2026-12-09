# TI-99/4A

Texas Instruments' TI-99/4A on the board, with the 32K memory expansion
and TI's disk controller: its cartridges and disks from the card. An app
of the card (`ti99.so`, `demo.ti99`); the machine is its own code. **The
system ROMs belong to Texas Instruments and do not come with the app**:
the user puts them on the card (below), and the app says what is missing.

| Playing, with the keyboard | The list | The menu |
|---|---|---|
| <img src="../../docs/img/app-ti99.png" width="200"> | <img src="../../docs/img/app-ti99-lib.png" width="200"> | <img src="../../docs/img/app-ti99-menu.png" width="200"> |

<img src="../../docs/img/land-ti99.png" width="560">

*The simulator, with the app's own demo cartridges (`tools/mkdemo.py`):
lying down with the joystick on the screen, scanlines and the TV mask.*

## What it does

- **The machine:** the TMS9900 at 3 MHz (every instruction, with the
  console's wait states on each access outside its 16-bit ROM and
  scratchpad, and the slow GROMs'), the TMS9918A (graphics I, bitmap,
  text and multicolour, 32 sprites with four a line, the fifth-sprite and
  collision flags, the frame interrupt), the TMS9919 sound chip (three
  tones and the noise, made as the CPU's clock goes, 48 kHz), the console
  GROMs and a cartridge's, the TMS9901 (keyboard, joysticks, interrupts,
  its timer), the 32K expansion and TI's disk controller card (its DSR
  ROM and an FD1771 with three drives). 60 frames a second, NTSC.
- **Cartridges**, from the card's `ti99/` folder: MAME's `.rpk` (boards
  standard, paged, paged378/377 and paged379i, minimem) and the loose
  `.bin` files the other emulators use, by the letter before the
  extension: C the CPU ROM (more than 8K: banks), D its second bank, G
  the GROMs, 3 or 9 a ROM banked backwards, 8 forwards. Loose, in a
  `.zip` or a folder per game. The console's menu is answered by itself
  (a key, then 2), as a person would; a setting turns it off.
- **Disks** (`.dsk`, V9T9 sector dumps, 90K single sided or 180K double):
  up to three, DSK1-DSK3, chosen in the menu and changed while the
  machine runs. What the machine writes on a disk is kept apart
  (`.save/<disk>.dsk`); the original is never touched. "New disk" makes a
  blank formatted one on the card, to SAVE TI BASIC programs on. A disk
  opened from the list goes in DSK1 with the cartridge chosen for disks
  (Extended BASIC, say, which runs DSK1.LOAD by itself).
- **Where it was left:** leaving keeps the whole machine
  (`.save/<key>.st`) and its last screen for the list; opening it again
  carries on. A MiniMemory's RAM is kept too.
- **The keyboard on the screen:** the 4A's 48 keys, with what SHIFT types
  over the digits and symbols and, in amber, what FCTN does (DEL, INS,
  ERASE, CLEAR, BEGIN, PROC'D, AID, REDO, BACK, QUIT, the arrows, the
  symbols TI put on the keys' fronts). Several fingers press several
  keys; SHIFT, CTRL and FCTN tapped alone hold for the next key; ALPHA
  LOCK locks. It shows always, never, or only while no keyboard is
  plugged into the board (the default; watched while playing), and the
  toolbar's key shows and hides it at any time. Instead of it, a stick,
  its fire button and a second button that presses a key of the
  program's choosing, or nothing and a bigger picture.
- **A real keyboard** (USB; Bluetooth the day the system takes keyboards
  through the same calls) is the TI's: letters, digits and their symbols,
  Enter, space; Shift, Ctrl, Alt as FCTN, Caps Lock as ALPHA LOCK; the
  symbols a PC keyboard has where the TI wants FCTN (`' " [ ] { } \ | ~
  ` ? _`) typed as the TI types them; Backspace, Delete, Insert and the
  arrows as FCTN's (or the arrows as joystick 1, a setting); F1-F9 as
  FCTN 1-9 and F10 as QUIT; Esc the menu.
- **Gamepads** (`aos_pad.h`'s roles, pad by pad): the first is joystick 1
  (or 2), a second one the other; the d-pad and A the stick and its fire,
  B, L and R keys chosen per program (by default ENTER, fire and SPACE),
  START the menu.
- **The picture:** six palettes (the TMS9918A's, vivid, an old TV's,
  greys, green and amber phosphor), scanlines, a CRT's aperture-grille
  mask, brightness, the border whole, normal, thin or none, and a whole or
  filling scale. Drawn at a whole factor and scaled by the PPA, as the
  Spectrum and Arduboy do.
- **Settings** for every program or just one, in plain files.

What it does not have: the cassette, the Speech Synthesizer (its ROM
would be the user's too; the TMS5220's LPC synthesis is a piece of work of
its own), the RS232 and other cards, GRAM and the cartridge boards that
write to GROM (GRAM Kracker, MBX, the p-code card), double-density disks
(TI's controller never read them).

## The ROMs, on the card

```
/sdcard/ti99/bios/
    994arom.bin       the console's ROM (8K)       or 994a_rom_hb.u610 + 994a_rom_lb.u611
    994agrom.bin      the console's GROMs (24K)    or 994a_grom0.u500, _grom1.u501, _grom2.u502
    disk.bin          the disk controller's DSR    or fdc_dsr.u26 + fdc_dsr.u27
```

Loose or inside the zip files MAME keeps them in (`ti99_4a.zip`,
`ti99_fdc.zip`): the app reads them from there. Without the disk DSR there
are no disks; without the console's ROM and GROMs nothing runs, and the
list says so.

## On the card

```
/sdcard/ti99/
    *.rpk *C.bin *G.bin ... *.dsk *.zip   cartridges and disks (one folder down too)
    ajustes.txt                           the settings
    cartucho-discos.txt                   the cartridge disks go with
    recientes.txt                         the order they were played in
    .cfg/<key>.txt                        a program's own settings
    .cfg/<key>.media                      its cartridge and disks, when chosen
    .save/<key>.st                        where it was left
    .save/<disk>.dsk                      a disk as the machine left it
    .save/<cart>.ram                      a MiniMemory's RAM
    .cache/<key>.px                       its last screen, for the list
```

## How it is made

| File | What |
|---|---|
| `main/ti_cpu.c` | the TMS9900: an instruction at a time, the data manual's cycles, every access the chip makes (the read before a write included) |
| `main/ti_bus.h` | the memory as the CPU sees it: words, big-endian, the 16-bit pages without wait states |
| `main/ti_mach.c` | the memory map and its ports, the GROMs, the cartridge's banks, the CRU, the TMS9901, a frame |
| `main/ti_vdp.c` | the TMS9918A, a line at a time as the beam passes |
| `main/ti_snd.c` | the TMS9919 |
| `main/ti_fdc.c` | TI's disk controller: the FD1771 and the `.dsk` images, blank disks |
| `main/ti_state.c` | the machine's state |
| `main/ti_type.c` | typing by itself (the console's menu; the tests) |
| `main/ti_media.c` | the ROMs from `bios/`, a cartridge's files (`.rpk`, `.bin`), a disk's bytes |
| `main/ti_files.c` | the card: the list, saves, settings, palettes |
| `main/ti_run.c` | the machine in the worker (core 0), paced by the clock and the speaker |
| `main/ti_game.c` | the game screen: picture, toolbar, fingers, gamepads, a real keyboard |
| `main/ti_kbd.c` | the TI's keyboard on the screen |
| `main/ti_view.c` | the picture's palettes and CRT effects |
| `main/ti_menu.c`, `main/ti_lib.c` | the menu, the list |
| `main/ti_zip.c`, `main/ti_tinfl.c` | zip files (miniz's inflate, `third/`) |

The app's layer (list, game screen, menu, picture, zip) is the ZX
Spectrum app's, adapted; nothing was moved to a common place. The
Emulador's TMS9918 (its ColecoVision) is SMS Plus's, GPL-2 and tied to its
own structures: this one is new and smaller.

## Tests on the Mac

```
cc -O2 -I main -o tihost tools/tihost.c main/ti_cpu.c main/ti_mach.c main/ti_vdp.c \
   main/ti_snd.c main/ti_fdc.c main/ti_state.c main/ti_type.c
./tihost -bios <folder with the ROMs> -f 3000 -type ' \x011\x01PRINT 3*4;SQR(2)\n' -ppm out.ppm -wav out.wav
python3 tools/mkdemo.py <folder>     # the demo cartridges, assembled with tools/tiasm.py
./tihost -bios <roms> -cart <folder>/p4osC.bin -type ' 2' -f 400 -ppm demo.ppm
```

`tihost` runs the machine as fast as the Mac goes (some 0.05 ms a frame:
three hundred times real time), types what it is told (waiting until the
program reads the keyboard), and writes the picture, the sound, DSK1 back
(`-blank1 -out1`) and a state saved and loaded into a second machine
(`-state`). What was checked with the user's ROMs (not in git): the title
screen and the menu; TI BASIC (arithmetic and its floating point, SQR,
INT, loops, CALL CLEAR, CALL SOUND at 440.4 Hz and the noise); SAVE,
NEW, OLD and RUN on a blank disk through TI's own DSR; the state saved
and resumed; both demo cartridges (graphics I and sprites with the
four-a-line limit, joystick 1 through the CRU, the sound chip; bitmap
mode and the bank switching, as `.bin` and as an `.rpk`). In the
simulator: the list, the console menu answered by itself, the keyboard
and the joystick on the screen, the menu's tabs, a disk into DSK1 and a
new blank one into DSK2 while running, leaving and resuming, upright and
lying down, the missing-ROM screens.

**Not tried on the board.** The log says "frames/s, cpu N% of real time
(ms a frame)" every five seconds; by the other apps' ratio (Mac to P4)
the machine should take some 4 ms of the 16.7 a frame has.

## Licences

- The app's code: Apache-2.0, as the rest of P4OS.
- `third/tinfl.c`, `third/tinfl.h`: miniz's inflate (MIT, Rich Geldreich
  and others; the notice is in the file), as the Emulador and the
  Spectrum carry it.
- The ROMs: Texas Instruments'. Not in git and not in any pack; the user
  brings them.
- The demo cartridges (`tools/mkdemo.py`) are this app's own and the
  font in them too; they are built for testing and are not shipped.
