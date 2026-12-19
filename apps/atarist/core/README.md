# The Atari ST's core

The machine the app runs: Robert Lucencic's
[esp32ste](https://github.com/rlucencic/esp32ste) (an Atari ST, STE and
Mega STE for the M5Stack Tab5, an ESP32-P4, and the MaTouch ESP32-S3), with
the FAT reader of its runtime [esp32emu](https://github.com/rlucencic/esp32emu)
and the [Musashi](https://github.com/kstenerud/Musashi) 68000 of Karl
Stenerud as the Amiga app carries it (`apps/amiga/core/musashi`, esp32emu's
copy with the Amiga's P4OS changes). All of it is under the MIT licence
(`LICENSE.esp32ste`, `LICENSE.esp32emu`, `musashi/readme.txt`). esp32ste is
esp32ami's sibling, by the same author on the same runtime: the Amiga app's
lessons apply to it as they are.

## Where it comes from

| Part | From | Commit |
|---|---|---|
| `st/` | esp32ste, `components/atari_st` | `eead6d6c018cadeba38d9fdfe9834ed79c725758` (2026-12-19) |
| `diskspace/` (`fat.c`, `diskspace.h`) | esp32emu, `components/diskspace` | `fa02dc6d0bdfd4b6fc7a8137f28e5dbe1be46755` |
| `musashi/`, `emudbg/emudbg.h` | the Amiga app's `core/musashi` and `core/emudbg` (esp32emu `5a234eda` with its P4OS changes) | as in `apps/amiga/core/README.md` |

Taken from `st/`: the ST, the STE and the Mega STE (the core without
`ST_TT`). Left out: the TT030 and the Falcon030 (`tt*.c`, `falcon*.c`,
which need a 68030, the DSP56001 and SCSI), the host build and its tests.
From `diskspace/`, the FAT reader alone (the ST's floppies and hard disks).

## What P4OS changed

Each change is marked `(P4OS)` in the source.

- `st_core_port.h` (new): forced into every file. Every system header
  first, then the core's symbols hidden (`#pragma GCC visibility push(hidden)`):
  no GOT inside the shared object, as the Amiga's `am_core_port.h`.
  `malloc`, `calloc` and `realloc` to the app's own (PSRAM). The C library
  calls the firmware does not lend an app made of others: `toupper` and
  `tolower`, `strdup`, `rmdir` (`remove`), `fileno` (a flush: its only use
  is `fsync(fileno(f))`), `fgetc` (`fread`), `fseeko`/`ftello` (`fseek`/`ftell`:
  ACSI images past 2 GB, which the app does not offer), `chmod` (GEMDOS's
  Fattrib leaves the card's files as they are), `clock_gettime` (the app's
  microsecond clock), `st_host_disk_free` (the app's, under a name that is
  not one of the core's `st_*` exports).
- `st/st_internal.h`: an `ST_P4OS` branch before the ESP-IDF one: no
  `IRAM_ATTR`, the PSRAM's allocations the app's, the log to the app's.
  The core is built without `ESP_PLATFORM` (its board paths are esp32emu's
  runtime's: FreeRTOS's spinlock in `acia.c`, the AHDI flash partition in
  `ahdi.c`); the app hands the core its input from the worker alone, so
  the IKBD needs no lock.
- `st/audio.c`: the emulated sound time read and written plainly under
  `ST_P4OS` (the app renders the sound in the emulation's own task; the
  firmware lends no 64-bit atomics, `__atomic_load_8`).
- `st/gemdos.c`, `st/floppy.c`: no `utime()` (a file on drive C: keeps the
  time it was written at; an MSA's unpacked copy is made newer by a byte
  written back in place), `stat()` in place of `fstat(fileno())`.
- `st/st.c`, `fdc.c`, `audio.c`, `video.c`: `st_release()` and the
  `*_release()` it calls: the disks out (an .msa packed again), drive C:'s
  files closed, the core's buffers freed. The app closes and may be
  unloaded; `st_init()` takes them again.
- `st/st.c`: the debugger's 68000 description referred to only with the
  debugger on (`EMUDBG_ENABLED`).
- `musashi/m68kconf.h`: the IRAM and `.sdata` placements left out with
  `ST_P4OS` too (an app is a shared object: its code runs from PSRAM and
  `gp` is the firmware's).
- `hot.ld`: the -r link puts the functions a frame uses first in the text
  (from macOS's `sample` of `tools/sthost`).

## How it is built

`sources.cmake` lists the files, definitions and options for every build:
`../CMakeLists.txt` makes a static library (`-O2 -fPIC`) linked into
`atarist.so` with only the `st_*` functions left global; `../sim.cmake`
links the simulator's copy with `-r` into one object the same way (Musashi
is also in the Amiga and the Emulador's Mega Drive, and the simulator links
every app into one program). `../tools/sthost.sh` builds the same files on
the Mac for `sthost.c`.

The 68000 as esp32ste sets it (`M68K_PREFETCH`, `M68K_BUS_SLOTS`,
`M68K_FAULT_ADDRESS`, `M68K_DIVIDE_TIMING`: whole 4-cycle bus slots, two
words of prefetch for self-modifying protections, the divisions' real
time, bus errors on), plus the Amiga's packed dispatch table
(`M68K_PACKED_TABLE`: a handler and its cycles in one word, the tables in
PSRAM).
