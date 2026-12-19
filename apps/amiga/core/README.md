# The Amiga's core

The machine the app runs: Robert Lucencic's
[esp32ami](https://github.com/rlucencic/esp32ami) (an Amiga 500, 2000, 600
and 1200 for the M5Stack Tab5, an ESP32-P4) with the
[Musashi](https://github.com/kstenerud/Musashi) 68000 of Karl Stenerud as
esp32ami's sibling [esp32emu](https://github.com/rlucencic/esp32emu)
carries it, plus the patches Anne Jan Brouwer wrote for
[tanmatsu-amiga](https://github.com/annejan/tanmatsu-amiga) (the same core
on the Tanmatsu badge, another ESP32-P4). All of it is under the MIT
licence (`LICENSE.esp32ami`, `LICENSE.esp32emu`, `musashi/readme.txt`).

## Where it comes from

| Part | From | Commit |
|---|---|---|
| `amiga/` | esp32ami, `components/amiga` | `84056d4bee6350aba4d17ed7e526543bbf0d2886` (2026-12-02) |
| `musashi/`, `emudbg/emudbg.h` | esp32emu, `components/musashi`, `components/emudbg/include` | `5a234eda06f8d27d32dfd4c9fd1410a171d30fa7` |
| the patches below | tanmatsu-amiga, `patches/` | `adf6d72` (0.3.2) |

Applied in this order, as tanmatsu-amiga's `tools/get-core.sh` does (MIT,
the terms of the files they change):

| Patch | What |
|---|---|
| `10-port-esp32ami-component-build` | the 68000 fixed at compile time (`AMI_68000_ONLY`), `cpu_unit.c` |
| `11-port-esp32emu-musashi-build` | no FPU or MMU (`M68K_NO_FPU`), no SoftFloat |
| `20-tune-all-identical-output` | the speed series, frame for frame the same output: Musashi and the memory in one unit (`cpu_unit.c`), faster bus counting, blitter loops and drawing, the lores picture path; FPU and MMU opcodes as line-F exceptions |
| `30-hang-fix-1-copjmp-read-strobe`, `31-hang-fix-2-blit-free-slots` | two hangs (COPJMP read as a strobe; the blitter's free slots) |
| `40-display-bplcon1-mid-line` | BPLCON1 written while a line is shown |
| `41-save-states` | `state.c`: `amiga_state_save()`, `amiga_state_load()` |
| `42-display-crt-gamma` | a PAL monitor's colours (`amiga_set_crt_colours()`) |
| `43-display-sprite-write-before-dma-slot` | sprite registers written before the sprite's DMA slot |

## What P4OS changed

Each change is marked `(P4OS)` in the source.

- `amiga_internal.h`: an `AMI_P4OS` branch before the ESP-IDF one: memory
  from `am_core_alloc()` (the app's PSRAM), the log to the app's, and no
  `IRAM_ATTR` or `.sdata` placement (an app is a shared object: its code
  runs from PSRAM and `gp` is the firmware's).
- `musashi/m68kconf.h`: the same two placements left out with `AMI_P4OS`.
- `am_core_port.h` (new): forced into every file; `malloc`, `calloc` and
  `realloc` to the app's own (the firmware's malloc keeps small blocks in
  the internal RAM).
- `amiga/am_rp9_none.c` (new) in place of `rp9.c`: no Amiga Forever
  packages, so no zlib or miniz inside the core.
- `amiga.c`, `blitter.c`, `amiga_internal.h`: `amiga_profile()`, where
  the frames' time goes (the cycle counter, `mcycle`, read between the
  parts of each line; the blits' own time counted apart);
- `musashi/m68kcpu.c`: the packed dispatch table (`M68K_PACKED_TABLE`) in
  2-byte units (RISC-V's functions are 2-aligned) and used by the quick
  loop; `amiga.c` packs it again after rounding the cycles;
  `amiga_release()` gives back what the core allocated for
  itself (the app closes and may be unloaded); the opcode tables' pointer
  is taken from each `amiga_init()`'s config; the debugger's 68000
  description is not referred to when the debugger is off.
- `floppy.c`: UAE's older extended ADF ("UAE--ADF") read, laid out again
  as a UAE-1ADF (`ext0_convert()`); a UAE-1ADF track's type is its
  entry's 4th byte (the 3rd is the revolutions - 1: a raw track kept over
  several turns came out blank), and a raw track no longer than its bytes.
- `floppy.c`: its buffers at file scope for `floppy_release()`;
  `amiga_floppy_turbo()` (the menu's "floppy drive: fast or like the real
  one").
- `audio.c`, `hdboard.c`: `audio_release()`, `hdboard_release()`.
- `display.c`: `amiga_screen_laced()` (the picture's interlace, for the
  scanlines); a line's record sized for OCS and ECS in the 68000-only
  build (32 colours, 196 bitplane words, one word a sprite, in place of
  AGA's 256, 896 and 4): the picture's six frames of records take 3.1 MB
  instead of 7.1, the same pictures frame for frame (`tools/amihost`'s
  `HASH=1` over the test disks and Kickstarts 1.2 to 2.05 and AROS).
  `AMIGA_STATE_VERSION` 3 for it (an older state is refused, not misread).
- `display.c`: `amiga_render_line_rgb565_direct()`, a line drawn straight
  into the caller's buffer (no copy through the core's own line).
  `amiga_render_profile()`: the direct lines' time and the sprites' part.
- `display.c`: `draw_sprites()` on a lores line (the narrow path) works in
  lores pixels, not super-hires units, skips a sprite's empty words, visits only the sprites' own
  cells after (clearing them as it goes) and reads the playfields' priority (a table of it a line, by the planes'
  value) with the planes' pointers worked out once
  (`pf_prio()`, shared with `pf_code()`): the same pixels.
- `am_core_port.h`: every system header first, then the core's symbols
  hidden (`#pragma GCC visibility push(hidden)`): no GOT inside the
  shared object. `hot.ld`: the -r link puts the functions a frame uses
  first in the text.
- `hdf.c`: stdio's calls in place of `fileno()`, `lseek()`, `read()` and
  `write()` (the firmware does not lend `fileno` to the apps). The app
  offers no hard disks; the file is linked all the same.
- `include/amiga.h`: the new functions' declarations.

Left out of esp32ami: the 68EC020's translator (`jit.c`, `jit_rv.c`,
`rv.h`; `jit.h` stays for its types), `rp9.c`, the host build and its
tests. Left out of Musashi: the FPU and the MMU (`m68kfpu.c`, `m68kmmu.h`, not
included with `M68K_NO_FPU`), SoftFloat, the opcode generator and its tests.
`musashi/generated/m68kops.c` is m68kmake's output as esp32emu has it.

## How it is built

`sources.cmake` lists the files, definitions and options for both builds:
`../CMakeLists.txt` makes a static library (`-O2 -fPIC`, `ESP_PLATFORM`
for the board's paths) linked into `amiga.so` with only the `amiga_*`
functions left global; `../sim.cmake` links the simulator's copy with
`-r` into one object the same way (Musashi is also in the Emulador's
Mega Drive, and the simulator links every app into one program).
`../tools/amihost.sh` builds the same files on the Mac for `amihost.c`.
