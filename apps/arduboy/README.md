# Arduboy

The Arduboy on the board: the little 8-bit console's games from the card,
on a console drawn in the user's colours, with palettes and screen effects
for its 128x64 picture. An app of the card (`arduboy.so`, id `demo.arduboy`).

| Playing | The picture menu | The list |
|---|---|---|
| <img src="../../docs/img/app-arduboy.png" width="180"> | <img src="../../docs/img/app-arduboy-menu.png" width="180"> | <img src="../../docs/img/app-arduboy-lib.png" width="180"> |

<img src="../../docs/img/land-arduboy.png" width="560">

*The simulator, with free games: CastleBoy (MIT), Dark & Under (BSD-3,
Game Boy palette with the LCD grid) and Hollow Seeker (MIT, amber with
scanlines), lying down.*

## On the card

```
/sdcard/arduboy/
    *.hex, *.arduboy        the games: loose, or a folder per game (one level)
    ajustes.txt             the picture's and the console's settings
    recientes.txt           the order the games were last played in
    .cfg/<game>.txt         a game's own settings, when it has them
    .save/<game>.eep        its EEPROM (1 KB, as the Arduboy's)
    .save/<game>.fxs        its save area in the FX flash
    .save/<game>.st         where it was left (the whole machine, 17 KB)
    .cache/<game>.png       the picture taken out of a package
```

- **`.hex`**: the Intel HEX file the Arduino IDE makes. In a folder of its
  own the folder's name is the game's, and a picture beside it (a
  `banner*` first, else any `.png`, `.jpg` or `.bmp`) is its card in the
  list. This is how the community's collections come.
- **`.arduboy`**: the community's package, a zip with an `info.json` (title,
  author, the binaries), the `.hex` and its pictures. The first binary is
  played; its `banner`, `cartimage` or first screenshot is the card.
- **FX games**: the package's `flashdata` and `flashsave`, or beside a
  `.hex` a `<name>.bin` / `<name>-data.bin` / `fxdata.bin` with
  `<name>-save.bin` / `fxsave.bin`. The data goes at the end of the FX
  chip's 16 MB, as the FX tools put a single game; what the game writes to
  its save area is kept in `.save/<game>.fxs`.

No game comes with the app. Each game keeps its own EEPROM (on a real
Arduboy all of them share one), so their saves never step on each other.

## Playing

- **The list**: a card per game, the last played first, one column upright
  and two lying down. ↻ reads the card again.
- **The console**: the cross on the left, A and B on the right (A low, B
  high, as the Arduboy has them; a thumb between them presses both), ≡ the
  menu. The cross takes eight directions from the thumb's angle. Leaving
  the game (Quit, or closing the app) keeps it where it was, and it carries
  on from there next time; Restart starts it over.
- **Gamepad** (`aos_pad.h`, `docs/GAMEPAD.md`): the D-pad or the stick,
  A and B, START the menu. In the menu the D-pad and A go through it, B or
  START go back to the game, L and R change the tab. In the list the
  D-pad and A pick a game.
- **Keyboard**: the arrows, Z or J for A, X or K for B, Esc the menu.

## The menu

A sheet beside the paused game, never over its picture (below it upright,
to its right lying down), so each choice is seen at once on the game's last
frame. Every choice is saved at once; **"These settings apply to"** says
whether to the game's own file or to everyone's.

- **Game**: continue, restart, quit, the volume.
- **Picture** (`main/ab_view.c`): the palette (OLED, black and white, amber,
  monitor green, Game Boy, blue LCD, paper, or a custom ink and background),
  the LCD grid, scanlines, ghosting (each pixel follows the machine
  slowly, as an LCD's crystals do; it also blends the games that draw grey
  by flickering), brightness, and the scale: whole (crisp: 5x upright, 6x
  lying down) or filling.
- **Console**: the colour of the body, of A and B and of the cross, the size
  of the controls, their height (upright and lying down apart), and lying
  down which side the cross is on.

## How it is made

| File | What |
|---|---|
| `main/ab_avr.c` | the machine: the ATmega32U4 and what the Arduboy hangs on it |
| `main/ab_run.c` | the machine in the worker, paced by the clock and the speaker |
| `main/ab_view.c` | the picture's palettes and effects |
| `main/ab_game.c` | the game screen: the console, fingers, gamepad, presenting |
| `main/ab_menu.c` | the pause menu |
| `main/ab_lib.c`, `main/ab_files.c`, `main/ab_zip.c` | the list, the card, the packages |
| `tools/abhost.c` | the machine on the Mac, without the app |

**The machine** is written for this app (no emulator's code in it):

- The **AVR core**: the whole AVRe+ instruction set of the 32U4 with its
  cycle counts. The flash is decoded once into a table of operations
  (relative jumps already turned into their targets, the branches on C and
  Z into operations of their own) and **pre-threaded**: each entry carries
  its handler's address, the program counter is a pointer into the table,
  and every handler ends with its own dispatch (load, load, indirect
  jump; GCC's cross-jumping is off for this file, or it would fold the 90
  dispatches into one that no branch predictor can learn).
- **SREG is lazy**: C and Z are kept as values, H as the last add's or
  subtract's d ^ s ^ r, and N, V, S as the kind of the last instruction
  that set them with its operands; a flag is worked out only when
  something reads it (a branch on it, IN SREG, an interrupt's way out).
  Most instructions set flags and few read them.
- The **peripherals** are lazy: a timer is brought up to date when the
  program touches it or when its next event is due, and the interpreter
  runs flat out between events. `SLEEP` jumps to the next event, which is
  where most of an Arduboy's frame goes (Arduboy2's `idle()`).
- **Timers** 0, 1, 3 and 4, every waveform mode, their interrupts, and the
  compare outputs that drive the speaker (OC3A on PC6, OC4A and its
  complement on PC7/PC6, timer 4 also from the PLL). **SPI**, with the
  **SSD1306** behind it (its command set: addressing modes, windows,
  contrast, inversion, flips, start line) and the **FX flash** (a W25Q128:
  read, fast read, JEDEC id, status, page program, sector erase).
  **EEPROM** with its write timing, the **ADC** (noise: Arduboy2's random
  seed), the **PLL**, the **watchdog** (its interrupt and its reset), and
  the USB device registers the Arduino core touches at start. A byte
  written to the USART goes to a hook (tests, debugging).
- **Sound**: the level of PC6 minus PC7 integrated over each sample, at
  31250 Hz (512 cycles a sample); a PWM output counts as its duty, so the
  ATMlib-style 8-bit sample players sound as they should. `ab_run.c` takes
  the edge off the square waves with a one-pole low-pass, removes the
  constant part and sends it to the system's streaming speaker.
- **The picture**: the display RAM is copied each time the game's write
  pointer wraps (a frame), and the frames of each sixtieth are averaged,
  so flicker-grey games come out grey.

**Checked on the Mac** (`tools/abhost.c`): an instruction test built with
avr-gcc (32-bit multiplication and division, signed and unsigned 16- and
8-bit arithmetic, shifts, comparisons, `pgm_read_byte`, floats, `sprintf`)
prints the same results as the same C on the Mac; ten games of the
community start and play (title screens, menus, gameplay with buttons
pressed, sound), FX data included.

```
cc -O2 -o abhost apps/arduboy/tools/abhost.c apps/arduboy/main/ab_avr.c
./abhost game.hex -n 600 -p 120:A:10 -p 300:RIGHT:60 -s 590:last.pgm -w out.wav [-f fx.bin]
```

On the Mac the machine runs 40 to 200 times faster than real time depending
on how much the game sleeps; the busiest games (no `idle()`) are the worst
case.

**Speed** (2026-12-09). On the board the first version did not keep up when
a game never sleeps: Ardu-Racer ran 35-38 steps a second of 60, Hollow
Seeker 36-42, CastleBoy 49-53, the emulated CPU at 100% of a core: about
57 P4 cycles per AVR instruction (Ardu-Racer executes 11.4 million a
second). What changed, and what it measured on the Mac (`tools/abhost.c`,
the best of seven runs of 60 s of play, times real time):

| | Ardu-Racer | Hollow Seeker | CastleBoy |
|---|---|---|---|
| before | 31.9x | 63.0x | 60.1x |
| after | 43.0x | 87.8x | 90.1x |

- lazy SREG: ADD and CP compiled to ~45 RV32 instructions with their
  flags and the shared dispatch, now 23 (LDI 10, MOV/MOVW 13, DEC 15,
  CPC 25, LDD 31), each with its own dispatch;
- the pre-threaded table (8 bytes an entry, 128 KB in PSRAM) and the
  register pairs read as halfwords;
- the wait for the SPI (`in SPSR; sbrs 7; rjmp`, a third of CastleBoy's
  instructions) passes the byte's time at once;
- I/O accesses do not put SREG together unless SREG is the one touched;
- the machine's state (~12 KB: registers, I/O, SRAM) in internal RAM when
  more than 96 KB of it are free, else PSRAM (the log says which);
- the worker only copies the display's frames: turning them into pixels
  (`ab_screen_render`) is done on LVGL's core, with the palette and the
  effects; a picture unchanged for 32 frames (menus, a paused game) is not
  drawn or uploaded again.

The Mac gains less than the P4 should: its out-of-order core hid much of
what the in-order one pays. The ten test games give the same screens and
sound byte for byte, over 25 s with buttons pressed, before and after
(with the SPI shortcut off, which moves timing by a few cycles).

## Not yet

- **The optimised interpreter is not measured on the board yet.** The app
  logs every five seconds how much of real time the machine took ("cpu N%
  of real time"), how much the game slept, and where the machine's state
  went: a game over 100% still runs slow rather than skipping.
- **Games designed upright** (some FX games, 1nvader) play sideways, as on
  the real console: turning the picture is a possible setting.
- The USB serial (`Serial`) goes nowhere: the multiplayer of some games
  over a cable is not there.
- An optional Store pack with one or two free games (CastleBoy, MIT;
  Hollow Seeker, MIT) is possible; it is not made.

## Licences

- The app, its machine included, is P4OS's (the repository's licence).
- `third/tinfl.c` and `third/tinfl.h`: **miniz**'s inflate (Rich Geldreich,
  RAD Game Tools, Valve; MIT), the same copy the Emulador, Oficina and VNC
  carry, compiled under the name `ab_tinfl_decompress`; its notice stays in
  the files.
- **No game is included.** The screenshots show games under free licences:
  CastleBoy by jlauener (MIT), Dark & Under by Press Play On Tape (BSD-3)
  and Hollow Seeker by OBONO (MIT, ArduboyWorks).
- "Arduboy" is the name of the console made by Arduboy Inc.; this app is not
  theirs. Nothing of theirs is drawn (the console on the screen carries no
  logo).
