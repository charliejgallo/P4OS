# ScummVM

The graphic adventures of the eighties and nineties on P4OS with
[ScummVM](https://www.scummvm.org) 2.9.1. ScummVM does not emulate a PC: it
runs each game with an engine written for it, so the board plays them at
their own speed. Upright and lying down; by finger, USB or Bluetooth mouse,
or joystick; with an on-screen keyboard that comes when it is wanted.

![The game, upright](../../docs/img/app-scummvm.jpg)
![Lying down](../../docs/img/land-scummvm.jpg)

## What it plays

| Engine | Module | Games |
|---|---|---|
| SCUMM v0-v6 | `scumm.so` | LucasArts: Maniac Mansion, Zak McKracken, Indiana Jones and the Last Crusade, Loom, The Secret of Monkey Island 1 and 2, Fate of Atlantis, Day of the Tentacle, Sam & Max (not v7/v8: Full Throttle, The Dig, Curse; not the Humongous games) |
| AGI | `agi.so` | Sierra's first: King's Quest 1-3, Space Quest 1-2, Police Quest, Leisure Suit Larry... |
| SCI 0-1.1 | `sci.so` | Sierra's second: King's Quest 4-6, Space Quest 3-5, Quest for Glory 1-3, Gabriel Knight (floppy)... (not SCI32) |
| Sky | `sky.so` | Beneath a Steel Sky (free) |
| Queen | `queen.so` | Flight of the Amazon Queen (free) |
| Lure | `lure.so` | Lure of the Temptress (free) |
| Drascula | `drascula.so` | Drascula: The Vampire Strikes Back (free) |

Music: AdLib (MAME's OPL), the PC speaker, or none. Compressed sound: Ogg
Vorbis (Tremor) and MP3 (minimp3), as most people's copies have it (the
SCUMM talkies' `.sog`/`.so3`, CD tracks as `.ogg`/`.mp3`); FLAC is not in.
No MT-32 or General MIDI synthesizer.

## On the card

```
/sdcard/scummvm/<game>/          a folder per game, its files as they come
/sdcard/scummvm/sky.cpt ...      the engines' data files, for your own copies
/sdcard/scummvm/.juegos.txt      what ScummVM named each folder (a cache)
/sdcard/scummvm/.paks.txt        the Store's packs already unpacked
/sdcard/data/scummvm/scummvm.ini ScummVM's configuration: a target per game
/sdcard/data/scummvm/partidas/   the saved games
/sdcard/apps/scummvm/*.so        ScummVM itself (tools/install_apps.sh)
```

A new or changed folder is named by ScummVM's own detection when the app
opens (`detect.so`, in a thread: the list says what it is doing). One game a
folder; when a folder has the game in several languages (Drascula's
international pack) the one in the board's language goes first, then
English. The refresh button names every folder again.

## The free games: the Store's packs

ScummVM's site gives away four games with their makers' permission. Each is
an optional pack of the Store, made by `tools/make_packs.py` from the zips
ScummVM publishes (never in git): a zip **without compression** whose files
are under the game's folder, with the engine's data file and the game's own
licence and readme inside, in parts of 8 MB as the Store wants. The app
unpacks each pack once into `/sdcard/scummvm/` and leaves the pack where the
Store put it (it recognises it by its size).

| Pack | MB | What | Its licence |
|---|---|---|---|
| `scummvm_sky_p4.pak` | 72.9 (10 parts) | Beneath a Steel Sky, CD 1.2 with voices, and `sky.cpt` | Revolution's freeware licence (`readme.txt` inside) |
| `scummvm_queen_p4.pak` | 52.3 (7) | Flight of the Amazon Queen, talkie 1.1 (MP3 voices), and `queen.tbl` | freeware (`readme.txt`) |
| `scummvm_lure_p4.pak` | 5.6 | Lure of the Temptress, English 1.1, and `lure.dat` | freeware (`README`, `LICENSE.txt`) |
| `scummvm_lure_es_p4.pak` | 3.5 | Lure of the Temptress in Spanish, and `lure.dat` | freeware (`LICENSE.txt`) |
| `scummvm_drascula_p4.pak` | 104.9 (14) | Drascula 1.0, its international pack (Spanish, German, French, Italian) and the music (Ogg), and `drascula.dat` | Alcachofa Soft's freeware licence (`readme.txt`) |
| `scummvm_datos_p4.pak` | 2.5 | the four engines' data files alone, into `scummvm/`, for copies the person brings | GPL, part of ScummVM |

The packs leave the manuals and copy-protection sheets out (ScummVM skips
the protection; the manuals are on ScummVM's site). Publishing them is the
release's job (`store/packs.json`, the main session's).

## Playing

The bar beside the picture: **Menu** (ScummVM's: save, load, options,
quit), **Keyboard** (shows and hides it), **Right** (the next tap is the
right button), **Skip** (Esc: a cutscene) and **Quit** (twice). The back
gesture opens ScummVM's menu too.

- **The finger on the picture:** a tap clicks where it lands; dragging moves
  the pointer without clicking, to read what is under it; holding still
  (550 ms) or a second finger is the right button. A click holds the button
  70 ms, so engines that poll the button's state see it.
- **As a trackpad** (Settings, "Like a trackpad", and always in the zone
  under the picture when upright): the finger moves the pointer by how much
  it moves, at the speed of the settings; a tap clicks where the pointer is.
- **A USB or Bluetooth mouse** (`aos_ui_hwmouse_handler`): over the picture
  its arrow is the game's pointer, its buttons and wheel the game's; over
  the bar it is a finger, as anywhere in the system. Nothing to choose.
- **A joystick** (`aos_pad.h`): the D-pad or the stick move the pointer
  (twice as fast after half a second), A and B are the left and right
  buttons (held as long as they are), START ScummVM's menu, L Esc, R the
  keyboard.
- **The on-screen keyboard** (`svm_kb.c`): letters, numbers and signs, and a
  page of Esc, Tab, the arrows and F1-F10 (F5 is the LucasArts games' own
  menu). Settings choose when it comes: when the game asks for text
  (ScummVM's `kFeatureVirtualKeyboard`, which its text fields and Sierra's
  parser raise) and no keyboard is plugged in, always, only without a
  keyboard plugged in, or never; the bar's button shows or hides it at any
  time. Upright it goes under the bar; lying down the picture shrinks above
  it.
- **A USB or Bluetooth keyboard** (`aos_ui_hwkbd_handler`) types into the
  game, with F1-F12 read from the keys held (`aos_hal_usb_kbd_held`).

**The picture:** fill (as big as fits) or whole (a whole multiple, even
pixels); 320x200 shown at 4:3 as the monitors of the time did (fill only);
smoothing doubles the frame on the CPU, each new pixel the mean of its
neighbours, and the PPA scales the rest of the way.

**Saving:** ScummVM's menu saves and loads in every engine, with its own
dialogs (the keyboard comes for the name). LucasArts and Sierra games also
have their own save screens, which work the same.

## How it is built

```
main/         the app, C and LVGL (scummvm.so, 48 KB)
port/         the backend: ScummVM's OSystem for P4OS, and the module's table
port/rt/      what the firmware does not lend a C++ module (board only)
port/include  config.h and the engines' tables, in place of configure's
scummvm/      ScummVM 2.9.1, the files this build reads, and no others
third/        Tremor and libogg (Ogg Vorbis), minimp3 (MP3)
tools/        make_packs.py
sources.cmake board.cmake sim.cmake CMakeLists.txt
```

**Modules.** A module resolves its symbols against the firmware's table
only, so the engines cannot share one copy of ScummVM's common code: each
module is the common code plus its engine (`board.cmake` builds the
libraries, `CMakeLists.txt` links one `.so` per engine and `detect.so` with
every engine's detection). One is open at a time; the app (`svm_mod.c`)
opens the engine's when a game starts and closes it when it ends. Each
exports `svm_module_api()`, the C table of `main/svm_api.h`. In the
simulator everything is one object linked into the app (`sim.cmake`).

**Threads.** ScummVM's main (`base/main.cpp`, with the target on its command
line) runs in a thread of the module's (256 KB of stack, PSRAM), its timers
in another every 10 ms, and its mixer in a third (64 KB) into a ring the
system's sound thread copies out of (`aos_hal_snd_open`, 22050 Hz mono): the
OPL synthesizers and the Vorbis and MP3 decoders need more stack than the
system's thread has. None touches LVGL. `updateScreen()` puts the game's
8-bit screen (or ScummVM's 16-bit menus) through the palette, with the
cursor, into one of three RGB565 frames; the app's timer takes the newest
and presents it as the Emulador does: the PPA into the panel's free buffer,
what LVGL redrew around it copied from the buffer on screen (an
`LV_EVENT_INVALIDATE_AREA` hook marks it), and a flip. The input goes the
other way through a queue. When something covers the app, ScummVM's thread,
its timers and its sound hold still.

**The C++ runtime** (`port/rt/`, board only): `operator new` and `malloc`,
`calloc`, `realloc` into PSRAM (the firmware's keep blocks under 1 KB in
internal RAM, and ScummVM makes thousands); the static destructors that
`__cxa_atexit` registers, run when the game ends so what they hold goes back
before the module does; the constructors' table run by hand (there are none
in ScummVM today, which builds with `-Wglobal-constructors`); RTTI, since
ScummVM uses `dynamic_cast`, from GCC 14.2's own libsupc++ sources built
position-independent (`port/rt/supc`: the toolchain's library is not, and
the loader cannot relocate it); `exit()` back to the start of the game's
thread, as `error()` already goes through `OSystem::fatalError()`; and the C
library the table lacks: ASCII `ctype`, `strtoll`, `strtok`, `bsearch`,
`clearerr`, and libm's double functions (`floor`, `ceil`, `round`, `fmod`,
`modf`, `sqrt` exact in double; `sin`, `cos`, `pow` and the rest through
their float versions, which is all the engines ask of them).

**ScummVM's sources.** `sources.cmake` lists what ScummVM's own build
compiles for these engines (`./configure --backend=null --disable-all-engines
--enable-engine=scumm,agi,sci,sky,queen,lure,drascula --disable-detection-full`
with every optional library off, then `make -n`), less the backends this
port replaces and the 135 files no module links. `scummvm/` keeps only the
files the board's and the simulator's builds read (their dependency lists),
1154 of them: ~21 MB of source, half of it SCI and SCUMM. Two changes, both
marked `P4OS`: `common/scummsys.h` takes `int32` as `int` on RISC-V (where
newlib's `int32_t` is `long`), and `base/main.cpp` never shows ScummVM's
launcher (the app's list is the launcher; "Return to launcher" comes back to
it). To move to another ScummVM, repeat the configure and the list, copy its
tree, carry the two changes and prune again.

## Measured

In the simulator (a Mac), the four free games play; the logs give the
frames:

| | |
|---|---|
| `scummvm.so` (the app) | 48 KB |
| `detect.so` | 2.4 MB |
| `scumm.so` / `sci.so` | 3.4 / 3.2 MB |
| `agi.so` / `queen.so` / `lure.so` / `drascula.so` / `sky.so` | 2.2 / 2.0 / 1.9 / 1.9 / 1.8 MB |
| `sky.so` inside | 1.15 MB of code, 0.4 MB of constants, 60 KB of data, 23 KB of bss |
| PSRAM while playing (simulator's count) | Beneath a Steel Sky, Queen, Lure ~4 MB; Drascula ~10 MB |
| frames made (simulator) | what the engine asks for: 35-80 a second |

Not measured yet, on the board: the time a module takes to load (the
loader reads the file whole and then lays it out, so ~2x its size at the
peak), the frames a second and the time of a frame, the sound's gaps (the
log line every 5 s says `sound dry N times`), and Drascula's memory, which
in the simulator is more than twice the others'.

## Licences

| What | Licence |
|---|---|
| ScummVM 2.9.1 (`scummvm/`, `port/` as a work based on it) | GPL-3.0-or-later (`scummvm/COPYING`, `scummvm/COPYRIGHT`, `scummvm/AUTHORS`) |
| The app (`main/`) | MIT, as P4OS: it links nothing of ScummVM's and talks to the modules through `svm_api.h` |
| Tremor and libogg (Xiph.Org, `third/tremor`, `third/ogg`) | BSD-3-Clause (`COPYING` in each) |
| minimp3 (lieff, `third/minimp3`) | CC0-1.0 |
| GCC 14.2 libsupc++'s RTTI files (`port/rt/supc`) | GPL-3.0-or-later with the GCC Runtime Library Exception 3.1 (`COPYING.RUNTIME`) |
| The engines' data files in the packs (`sky.cpt`, `queen.tbl`, `lure.dat`, `drascula.dat`) | part of ScummVM: GPL |
| The four games in the packs | their makers' freeware licences, inside each pack; not in git |

No game, no part of a game and no ROM is in the repository.
