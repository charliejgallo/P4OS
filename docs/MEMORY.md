# Memory on the P4: internal RAM and PSRAM

The board has 32 MB of PSRAM at 200 MHz and about 440 KB of internal RAM.
Internal RAM is what runs out. It is also the only RAM that some things
accept. So the rule is **everything goes to PSRAM, except what cannot.** This
file lists what cannot, and why, so that new code follows it.

## What must stay in internal RAM

- **The stack of any task that touches the internal flash, were the
  firmware run from flash.** Corrected on 2026-12-08: with the firmware's
  code and constants in PSRAM (`CONFIG_SPIRAM_XIP_FROM_PSRAM`, which sets
  `SPIRAM_FETCH_INSTRUCTIONS` and `SPIRAM_RODATA`), ESP-IDF does **not**
  suspend the cache around a flash operation: a mutex is enough
  (`SPI_FLASH_CACHE_NO_DISABLE`, `spi_flash/spi_flash_os_func_app.c`), so
  PSRAM stays readable and a task with its stack in PSRAM may read and write
  the flash. Without XIP every flash operation (NVS reads too) stops both
  cores' caches and the driver asserts on a PSRAM stack
  (`esp_task_stack_is_sane_cache_disabled`, `spi_flash/cache_utils.c`): the
  AmoledOS watch met it (2026-09-12), and P4OS without XIP did at once, in
  NimBLE writing its bonds at boot. This text said otherwise until then.
  - The preferences are safe from any task. `aos_hal_pref_*` hand the NVS
    call to a helper task with an internal stack when the caller's stack is
    in PSRAM (`aos_flash_call`, `components/aos_hal/aos_flashop_p4.c`).
  - Anything else that reaches the flash has to go through `aos_flash_call`
    too: `esp_partition_*`, `esp_ota_*`, `esp_image_*`, `esp_flash_*`,
    `esp_core_dump_*`. Reading a slot's state (`esp_ota_get_state_partition`)
    or its description reads the flash as well: the first OTA build looped at
    boot for that (`aos_ota_p4.c`, `aos_coredump_p4.c`). The flash task's stack
    is 8 KB.
- **The display path.** LVGL's draw buffers and the rotation buffer are DMA2D
  sources. From PSRAM they compete with the panel's own refresh.
- **Real-time audio and the display tasks:** `aos_aout`, the player, `lvgl`,
  `swdraw`. Their stacks are hot, and a slow cache miss there costs frames or
  audio.
- **Whatever an interrupt touches**, and whatever runs while the cache is
  off.
- **The USB host's DMA buffers** (since 2026-10-04, the 0.9 host). ESP-IDF
  can put them in PSRAM (`CONFIG_USB_HOST_DWC_DMA_CAP_MEMORY_IN_PSRAM`,
  marked with an open issue on the buffers' alignment, IDF-11368), and with
  it a pendrive read 15 % slower, which would have been fine; but a CP2102
  serial port read 400 KB/s of repeated garbage, more than its cable
  carries, and closing it then aborted in the CDC-ACM driver. So they stay
  in internal RAM: each device's control buffer (4 KB, for a webcam's
  configuration descriptor), the pendrives' transfers, the webcams' and
  sound cards' isochronous ones. The class drivers' own rings and frame
  buffers (the webcam's MJPEG frames, the serial ports' 16 KB, the sound
  card's) are in PSRAM where they ask for it. `docs/USB.md`.
- **Ethernet, while it is switched on** (0.26.0): 12.7 KB, measured
  (211 503 to 198 779 bytes free). The receive task's 4 KB stack, which
  ESP-IDF's driver allocates itself, and the SPI port's two DMA buffers
  are part of it; the frame buffers of the driver's SPI layer are in
  PSRAM. What the rest is, and whether it can move, is not looked at yet.
  Off, it costs nothing.

## Where the 32 MB of PSRAM go (2026-12-08)

Measured on the board (`v0.38.0-34`, the firmware's ELF and the PSRAM left
at each boot stage, which `aos_hal_boot_stage()` logs since this day), with
the user's hub, webcam and pendrive plugged in:

| | MB | What |
|---|---|---|
| The firmware's code | 3.87 | `.flash.text`, copied to PSRAM at boot and run from there (`CONFIG_SPIRAM_XIP_FROM_PSRAM`) |
| The firmware's constants | 2.84 | `.flash.rodata`, copied too: 1.6 MB of it are fonts (`glyph_bitmap`); then esp-serial-flasher's stubs (113 KB), the portal's files (109 KB), the built-in English (91 KB), esp_hosted (70 KB), the apps' symbol table (30 KB) |
| Statics in PSRAM | 1.60 | `.ext_ram.bss` (1.39: the menu 170 KB, Photos 168, the portal 159, the home screen 89, Zigbee ~130 in pieces, USB device mode 57...) and `.ext_ram_noinit` (0.26, what survives a restart) |
| **The heap** | **24.2** | `/api/sysmon`, `memory.spiram.total` |

What the boot takes from the heap, stage by stage:

| Stage | Free after (KB) | Taken |
|---|---|---|
| (start) | 24146 | |
| panel | 18635 | **5.4 MB**: the panel's three frame buffers (below) |
| lvgl | 18267 | 0.37 MB: LVGL's two draw buffers (2 x 180 KB) |
| touch, network, audio | 18246 | ~20 KB |
| apps | 13698 | **4.5 MB**, split on 2026-12-08 (`aos_hal_mem_mark`): the wallpaper photo's slot **1824 KB** (one photo; two with a different lock screen photo), the language catalogue **932 KB** (English, 8067 strings), the home screen **926 KB** (its objects and the first page's HD icons), the built-in apps registered 592 KB (MQTT's tables 365 KB among them), the theme 249 KB (fonts, the emoji pack's index), the boot screen 23 KB |
| portal | 13680 | small |
| card's apps | 11707 | **1.9 MB**: the HD icons decoded for the home screen (1.8 MB "new") and the apps' scan |
| usb, up | 11681 | small |

So an app that opens with the board idle has ~11 MB, and the largest block
is ~10.5 MB. The levers, largest first:

1. **The firmware from flash, not PSRAM** (`CONFIG_SPIRAM_XIP_FROM_PSRAM`
   off): 6.7 MB more. Looked for on 2026-12-08: it came in with the very
   first firmware skeleton (`f67af5e9`, "the shell on the P4 board"), as
   Espressif's P4 examples have it, with no reason written and nothing
   measured against running from flash; since then it was only mentioned
   in passing (`0541e481`, which assumed the cache was suspended either way;
   the PSRAM copy checked byte for byte against the flash, `951abe7c`).
   **Tried the same evening** (profile `rev1_3_noxip`,
   `sdkconfig.defaults.rev1_3_noxip`, its own build directory): it boots
   and leaves **18.6 MB free at "up"** (11.7 with XIP; the heap is 31 MB),
   but the C6's link failed on every boot (`docs/C6.md`, which this led to
   curing), and with the Wi-Fi up it **panicked at boot**: NimBLE writing
   its bonds to NVS from a task with its stack in PSRAM, which only XIP
   makes legal (the first point of this file). Every task that touches the
   flash (NimBLE, Zigbee's storage, the core dump, OTA's checks...) would
   need its stack in internal RAM, which the board does not have to spare,
   and every preference read would stop both cores. **So XIP from PSRAM
   stays: it is what lets P4OS keep its stacks in PSRAM and the flash
   usable at any time.** The profile is kept as the way to reproduce the
   C6's failure.
2. **Two frame buffers instead of three** (pref `fbs` = 2, 2026-12-08): 1.8
   MB more for everyone. Only for the apps that need the third is not
   possible: esp_lcd builds a DMA link list per buffer when the panel is
   made, and 24 apps flip (most games, Video, Maps, Cameras). With two,
   `back()` waits until the refresh took the last flip. Measured on the
   board: Doom (capped at 35) the same, 35.0 fps, with 7.8 MB free instead
   of 6.3; **Monster Hop, uncapped, 20.8 -> 18.2 fps** (47 -> 54 ms a frame,
   the wait included). The default stays 3: a choice for the user.
3. **The wallpaper's photos for the apps that ask** (2026-12-08):
   `aos_ui_wall_photo_spare(true)` works from the app's `create()` on and
   lets the lock screen's own photo go too; Vision asks for it (its models
   want PSRAM in big pieces), Cameras in HD and Bastion's battles did
   already. 1.8 MB a photo, back on the way home. Not enough for Vision's
   text detector: it wants 12.4 MB in one piece, and with the photo gone
   the largest piece under Vision's engine and models is 8 MB.
3. **The HD icons let go while an app is in front**: done on 2026-12-08 for
   the apps known to take 3 MB or more (`need_learn`, the "app_need"
   preference), as it was for games: the home screen's objects and the icon
   pack's pictures go when one opens and come back when it leaves
   (`s_home_let_go`, `aos_ui.c`). Games went from ~10 to ~14 MB free with
   this and the background apps closed.
4. The 4.5 MB of the apps stage, once split.

Vision's text detector (PP-OCRv6 det at 736 x 736) wants 12.4 MB in one
block for its activations: it fits only with the first lever, or a detector
exported for a smaller picture. **Done on 2026-12-08:** the pack carries
the detector exported at 640 x 480 (`apps/vision/tools/export_ocr_det.py`).
What was weighed: the camera gives 640 x 480: at 736 x 736
the frame is enlarged 1.15 times and a quarter of the input is padding
(the letterbox). Exported at 640 x 480 it would lose nothing the camera
has and want about 7 MB (the activations go with the pixels: 57 %), and
run in about 1.2 s instead of Espressif's 2.0; at 512 x 384, about 4.5 MB,
with letters 20 % smaller than the camera's (small text far away goes
first). Espressif publishes the .espdl, not how it was exported: we would
quantize it ourselves (PaddleOCR to ONNX, esp-ppq with our own pictures)
and compare it with theirs in the simulator (`ve_check.sh`).

**Since 2026-12-21** the fonts' bitmaps are deflated among the constants
(0.75 MB less there) and each font takes its own size from the heap once
something is written with it (`aos_font_z.c`): the heap starts at 25.6 MB,
and the first screens open about a dozen of the 19 fonts, 1.0 MB. They are
opened in the interface's thread, when text is measured: in the draw threads
the decompressor left 920 bytes of their 4 KB stacks.

**A second round the same day**, asked by the user: which apps take the
most, whether the open fonts bother them, and what else there was. On the
board, idle, 50 s after boot:

| | Before | After |
|---|---|---|
| Free | 10 330 KB | **12 565 KB** |
| Largest block | 9 728 KB | **12 032 KB** |
| Least free since boot | 6 714 KB | 8 949 KB |

| What | Was | Is |
|---|---|---|
| The language catalogue (`aos_i18n.c`) | 932 KB: the files whole, comments, Spanish keys, and the firmware's copy of each line the card has | 163 KB: the translations and a sorted index; a second hash stands for the key |
| The HD icons (`aos_icon_pack.c`) | 2 091 KB new at boot, ARGB8888 | 1 570: RGB565A8 for those shown at their own size; the scaled ones stay ARGB8888 (from 16 bits they came out up to 7 steps of 31 away) |
| Statics in PSRAM | 1 386 KB | 615: Photos (170), the portal's list for the Programmer (160), the home screen's scratch (90), the picture queue (58) and Zigbee's copies (130) are on the heap while used; the menu's lines, as many as the file has (47 KB of 173) |
| The fonts | open for good, ~1 MB | closed by `aos_ui_open` when a game or a big app starts (`aos_font_z_let_go`); it opens again the few it uses |

The fonts open in a task of their own, its stack in PSRAM: what was laid out
before they closed is drawn without measuring, from a draw thread.

What each app took at the most, learnt by the board (`app_need`, logged at
boot since then), in MB: Monster Hop 16.8, Rover 14.0, Tanques 13.5, Amiga
13.4, Traductor 13.1, Piratas 13.0, Planeo 12.8, Vuelos 12.6, Linux 12.0
(it takes what there is), Doom 11.8, Vision 11.4, Billar 10.2, Golfito 10.1,
DOS 10.0, Duke Nukem 9.0, Gecko 7.7, Lumbre 7.3, Visor 3D 7.2. The list held
24 apps and was full, the smallest pushed out; it holds 48 now.

What is left, not done: the compressed constants (fonts, English, the
portal's files, ~1 MB) are copied to PSRAM at boot with the rest of the
constants, to be read once or never; a segment of the image the bootloader
does not load, read from the flash when needed, would save it.

## The panel's three frame buffers (2026-09-29)

The DPI has three frame buffers of 1.8 MB each in PSRAM, 5.5 MB in all:
the one shown, one waiting for the next refresh, and one free for an app
(`aos_hal_display_back` / `aos_hal_display_flip`). Pref `fbs` = 1 goes back
to one. LVGL's draw buffers are 56 rows (2 x 80 KB internal). A cap of 40 rows was
tried: it freed 46 KB and let the rotation buffer exist lying down, but the
retro canvas is scaled once per chunk LVGL refreshes and 2043 lost 15 % of
its fps, so it went back (2026-09-30).

Measured with Monster Hop: upright, the bands copied straight into the free
buffer and flipped, 20 -> 22 fps with no tearing (the flip is 0.4 ms).
Lying down it stays at ~15.5 fps: the PPA turning the whole frame into the
free buffer takes 42 ms alone and 62 ms while both cores draw beside it,
because both fight for PSRAM. Turning bands of internal RAM instead (32 ms
for a frame, measured) needs two blocks of 20 KB of internal RAM an app does
not get today; bands of 4 rows hung the PPA, 8 work.

## PSRAM bandwidth: bursts flash the screen

The panel's refresh (DPI) reads its framebuffer from PSRAM, about 100 MB/s
without a pause. A burst of other PSRAM traffic can starve it: the screen
flashes white or blue, and the log says `can't fetch data from external
memory fast enough`. The first such flash came from reading every task's
whole stack for the Monitor (2026-09-29).

So long sequential passes over PSRAM (scanning, big `memcpy`) should be split
or spaced out. The Monitor now reads the high-water mark of **one** PSRAM
stack per refresh, taking turns (`aos_tasks_p4.c`).

**Not every blue flash is bandwidth** (2026-10-16). Duke Nukem 3D at 640x400
flashed the screen blue a few times a minute, and more the longer the board
was on. It was not the PSRAM: the bridge's raw underrun bit never latched,
and raising the panel DMA's priority on the AXI interconnect changed
nothing. The refresh is not a free-running DMA: the DW-GDMA's end-of-frame
interrupt restarts it every frame, inside a vertical blanking of 38 lines
(~0.5 ms at 58 MHz), and a restart that comes late leaves one frame blue.
Each late restart came 30-37 ms after a task-watchdog trigger: the game's
worker used all of core 0, the watchdog found IDLE0 starved every 5 s and
printed its register dump from its interrupt. Core 0's idle task is not
watched any more (`sdkconfig.defaults`); core 1, the interface's, still is.
With that alone, one late restart was still left in a few minutes at
640x400 and no watchdog behind it: a smaller delay of that interrupt, past
the half millisecond. The vertical front porch went from the module's 24
lines to 120 (a ~1.9 ms window, 51 Hz instead of 55): then none at 640x400
nor at 640x480, a couple of minutes of play each.

A pixel clock of 80 MHz instead of 60 (PLL_F240M divided by 3, preference
`pnl_mhz`) makes room for 60 Hz with a wider window still: 100,200 lines a
second, so 60 Hz with 376 lines of front porch leaves ~3.9 ms. Measured on
2026-10-16: the panel looks right, and Duke at 640x400 with the panel at
60 Hz for minutes, no late restart, no underrun, the game's frame rate
unchanged. It is the default since then: the system at 60 Hz. An app asks
for a rate with `aos_hal_display_refresh_request()` (docs/APPS-P4.md).

What stays, to see it next time (`aos_panel_p4.c`, `/api/sysmon` →
`system.panel`): `underruns` (frames that ran dry, from the bridge's raw bit:
IDF's own message only goes to the UART), `late` and `max_gap_ms` (each
restart timed from its interrupt), and `late_at_ms` / `wdt_at_ms`, the
uptimes of the last of each, to line them up. `POST /api/panel/qos` sets
the interconnect's priorities live (`dma`, `cache`, 0-15) and the vertical
front porch for the next boot (`vfp`, more lines = a wider window and a
lower refresh rate). The panel comes up from core 1 and its interrupts are
cache-safe (`CONFIG_LCD_DSI_ISR_CACHE_SAFE`): a flash operation suspends the
cache on the P4, NVS reads included.

## What already lives in PSRAM

| What | How |
|---|---|
| The apps' threads (`aos_hal_thread_start`): portal, HA, MQTT, Claude, bench, files, network tools... | `xTaskCreatePinnedToCoreWithCaps(MALLOC_CAP_SPIRAM)`; falls back to internal RAM |
| The shell's 5 Hz tick | a thread of its own; `app_main` returns and frees the main task's 16 KB |
| `aos_http`, `aos_radio`, `net-up`, `stats` | `xTaskCreateWithCaps(MALLOC_CAP_SPIRAM)` |
| esp_hosted's six tasks (SDIO and RPC to the C6) | its thread table, patched from a constructor (`aos_hosted_mem_p4.c`) |
| esp_hosted's SDIO buffers: mempool, streaming buffers, allocator | `heap_caps_aligned_alloc` renamed to `aos_hosted_aligned_alloc` inside its library only (`objcopy --redefine-sym`, project `CMakeLists.txt`) |
| mDNS: its task and its memory | `CONFIG_MDNS_TASK_CREATE_FROM_SPIRAM`, `CONFIG_MDNS_MEMORY_ALLOC_SPIRAM` |
| LVGL's objects, styles and layers | `--wrap=lv_malloc_core` (`aos_lvmem.c`) |
| Every `malloc` of 1 KB or more | `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=1024` |
| lwIP's and mbedTLS's buffers | `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`, `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC` |
| The statics (`.bss`) of `aos_apps`, `aos_ui`, `aos_io`, `aos_portal`, `aos_flasher`, of `aos_tasks_p4`, `aos_radio`, `aos_tls` and `aos_audio_p4`, of lwIP and of mDNS (but its task's) | `components/aos_hal/psram.lf` |
| Other big statics | `AOS_BSS_PSRAM` |
| cJSON's trees (portal, HA, MQTT, Claude) | `cJSON_InitHooks` in `aos_hal_init`: each node is small enough to land in internal RAM otherwise, and a listing of 3000 files drained it |
| The SD driver's bounce buffer (32 KB) | `host.dma_aligned_buffer` at mount, instead of a new 8 KB of internal DMA RAM for every unaligned read and write |
| Copy, upload and download buffers | `aos_hal_io_alloc()`: PSRAM on a 128-byte line, which the SDMMC DMA takes directly |

Initialised statics (`.data`) cannot move to PSRAM: `.ext_ram.bss` starts
zeroed. A big struct with a few non-zero fields is left uninitialised and
set up from a constructor instead (see `aos_scope.c`, `T_defaults`).

## For new code

- A thread: use `aos_hal_thread_start`. Its stack goes to PSRAM. Reach the
  flash only through the preferences or `aos_flash_call`.
- A big buffer: `malloc`. From 1 KB up it lands in PSRAM on its own. Use
  `heap_caps_malloc(..., MALLOC_CAP_INTERNAL)` only for what cannot live in
  PSRAM.
- Many small allocations at once (a tree, a list of thousands): under 1 KB
  each they go to internal RAM, and thousands of them drain it. Take them
  from PSRAM explicitly (`heap_caps_malloc(n, MALLOC_CAP_SPIRAM)`), as cJSON
  now does.
- A buffer the card reads into or writes from: `aos_hal_io_alloc()`. Read
  big files with `read()` on the descriptor, not an unbuffered `fread()`,
  which newlib does a byte at a time.
- An RPC to the C6 (`esp_wifi_*`) never under LVGL's lock: it can take
  seconds when the link is busy. Keep the value somewhere and read that.
- A big static in `aos_hal`: `AOS_BSS_PSRAM`, or add the object to
  `psram.lf`. In the other components it is automatic, as long as it is
  zero-initialised.
- A fast internal buffer (a band to draw in): ask for
  `MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA`. Without
  `MALLOC_CAP_DMA` the heap may hand out the LP SRAM
  (`CONFIG_ESP_SYSTEM_ALLOW_RTC_FAST_MEM_AS_HEAP`), which counts as internal
  but is slow from the HP cores. Monster Hop's second 24 KB band landed
  there: every job that drew into it ran 8-15 times slower, a `memcpy` out
  of it 119 ms against 8 (2026-09-29). With the flag the block of 24 KB
  was not there at all, and two of 12 KB were.
- Cache maintenance on PSRAM: always by address range, with
  `esp_cache_msync()`, on blocks that start and end on the 128-byte L2
  line, and never the ROM's whole-cache calls (`Cache_WriteBack_All`,
  `Cache_Invalidate_All`) while the other core runs. The app loader did
  that after every `.so` it opened, with LVGL drawing the boot screen on
  the other core, and about one boot in 18 fell over during the card's
  app scan: a module's symbol table read back broken right after
  `dlopen`, or the PSRAM heap's free lists broken under LVGL. Measured
  with `tools/boot_loop.sh`: 4 bad boots in 70 with the whole-cache
  calls, none in 80 (and none in 27 more on the release build) with the
  ranged ones (`esp_elf_arch_flush_code()` in `components/elf_loader`,
  2026-10-06). Espressif went the other way on the ESP32-S31 (loader
  v1.3.3), but there the ranges were not aligned to the line.
- Something kept across a restart in PSRAM (`EXT_RAM_NOINIT_ATTR`: a
  count of tries, a log): write it back with `esp_cache_msync(...,
  ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED)` right
  after changing it. A restart drops what is only in the cache: the network
  check's count read "try 1 of 2" at every boot and the board restarted
  every minute away from home (2026-10-09). The log ring
  (`aos_logring.c`) always did it.
- Two cores for one frame: `aos_hal_worker_split()` (`aos_hal.h`). Each
  half needs its own scratch, and what they share must only be read. A
  pass bound by PSRAM gains little: measured, the 3D viewer's vertex pass
  did not speed up at all, and its triangle pass got 1.75x faster.

## Measured

On the board, home screen, Wi-Fi up, one minute after boot:

| | Before (7195942) | After |
|---|---|---|
| Static internal RAM (.data + .bss + IRAM) | 226 KB | 149 KB |
| Internal free | 46,5 KB | 125,6 KB |
| Largest internal block | 8 KB | 45 KB |
| Internal DMA, least free since boot | 2,4 KB | 47 KB |
| Task stacks in internal RAM | 128 KB (23 tasks) | 49,5 KB (13 tasks) |
| Task stacks in PSRAM | 0 | 63 KB (11 tasks) |

300 portal requests in a row, each on a thread of its own created and deleted
with its stack in PSRAM, left internal RAM and PSRAM exactly where they were
after the first hundred (the first ones fill lwIP's caches).

Stack sizes trimmed from what the board measured: `lvgl` 16 → 12 KB (7,9 KB
used), `swdraw` 8 → 4 KB each (1,2 KB used), `sys_evt` up from 2,3 to 3,5 KB
(328 bytes were left).

## Internal RAM audit (2026-09-30)

Asked by the user as a standing priority, with Bluetooth and more still to
come: everything that can go to PSRAM goes, and what stays internal is
justified. Static internal RAM had grown from 149 KB to 202 KB since the
first audit (TinyUSB's buffers, the H.264 decoder in IRAM, OTA, core dump).

**What moved** (`sdkconfig.defaults`, `components/aos_hal/psram.lf`):

| What | How | Saved |
|---|---|---|
| The H.264 decoder's hot loops (camera app only) | `CONFIG_ESP_H264_DECODER_IRAM=n` | 21 KB IRAM |
| The heap's functions | `CONFIG_HEAP_PLACE_FUNCTION_INTO_FLASH`: no IRAM interrupt, ours or IDF's, allocates | 8 KB IRAM |
| FreeRTOS's and the ring buffer's non-ISR functions | `CONFIG_FREERTOS_PLACE_FUNCTIONS_INTO_FLASH`, `CONFIG_RINGBUF_PLACE_FUNCTIONS_INTO_FLASH` | ~11 KB IRAM |
| The audio's statics (paths, metadata: no interrupt reads them) | `aos_audio_p4` in `psram.lf` | 3.6 KB |
| lwIP's statics (sockets, DNS table, IPv6 neighbours) | `liblwip.a` in `psram.lf` | 5 KB |
| mDNS's statics but its task's | four objects of `libespressif__mdns.a` in `psram.lf` | 3 KB |

| | Before | After |
|---|---|---|
| Static internal RAM | 202 KB | **148 KB** |
| Internal free, home screen | 112 KB | **146 KB** |
| Internal free, least since boot | 61 KB | **93 KB** |
| Internal DMA free / largest block | 73 / 30 KB | **106 / 47 KB** |

**The trap found on the way:** a task's control block (`StaticTask_t`) and
the lists of a static queue, semaphore or event group must be in internal
RAM: `xPortCheckValidTCBMem` / `xPortCheckValidListMem` assert. The first try
moved all of mDNS, whose task's `StaticTask_t` is a static in
`mdns_service.c`: the board panicked at mDNS's start and went back to the
previous image by itself (the OTA trial). Before mapping a library's `.bss`
to PSRAM, grep it for `Static`.

**On the board, any time:** Monitor, Memory (since 2026-12-08). The PSRAM
by use, from the linker's sections (XIP code, rodata, `.ext_ram.bss` and
noinit), the HAL (frame buffers, LVGL's draw buffers, the card apps' `.so`
segments, counted by the loader) and the UI (`aos_ui_mem_wallpaper`,
`_icons`, `_lang`); what the open apps and the services hold is the rest
of the heap's used part. The internal RAM from its sections and a walk of
its heap: task stacks (the block holding `pxStackBase`), the DMA reserve,
blocks under 1 KB, other blocks. `aos_hal_mem_book()`, every other second.
On the board, 2026-12-08, Monitor open, nothing else, webcam plugged in:
PSRAM frame buffers 5.3 MB, code 3.9, constants 2.8, variables 1.6, LVGL's
drawing 0.36, wallpaper photo 1.8, HD icons 2.5, language 0.9, the rest
2.2, free 10.7. Internal: IRAM code 88 KB, variables 85, **task stacks 110**
(46 tasks; lvgl 12, flashop 8, zigbee 8, aos_aout 6, USB-UVC 6,
nimble_host 5), the DMA reserve 32, blocks under 1 KB 90, other blocks 16,
free 118. The stacks were ~58 KB in the audit above: Zigbee, NimBLE and
the USB camera's tasks came since.

**Who holds the internal RAM now** (`GET /api/heap`, home screen):

| | Bytes | Why it stays |
|---|---|---|
| LVGL's two draw buffers, 56 rows | 2 x 80 KB | DMA2D sources, and PSRAM bandwidth (see below) |
| Task stacks in internal RAM | ~58 KB | lvgl, swdraw x2, aout (display and audio: hot); esp_timer, sys_evt, ipc, idle, Tmr Svc, tiT, TinyUSB (IDF's own tasks); flashop (touches the flash). Idle, most keep 1.5-6 KB free: trimming them gains 2-3 KB with risk |
| The DMA reserve | 32 KB | `CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL`: not lost, a pool of its own that DMA drivers draw from; it shows as one used block in the walk |
| FreeRTOS queues and semaphores | 6 KB | must be internal |
| Small allocations (< 1 KB) | ~40 KB in ~370 blocks | `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=1024`; NVS, interrupts, drivers |

Static, what is left: the interrupt stack (4 KB), the core dump's stack
(2 KB), `esp_system`/`esp_hw_support` data, `esp_new_jpeg`'s tables (3.7 KB,
a precompiled library), and TinyUSB's buffers (21 KB, below).

**Second round, the same day: LVGL's draw buffers and TinyUSB's to PSRAM.**

| | Static internal | Internal free (home) | Least since boot | Largest DMA block |
|---|---|---|---|---|
| Morning | 202 KB | 112 KB | 61 KB | 30 KB |
| After the first round | 148 KB | 146 KB | 93 KB | 47 KB |
| **After the second** | **126 KB** | **304 KB** | **251 KB** | **139 KB** |

- **LVGL's draw buffers** are two in PSRAM, 128 rows each (pref `lvbuf`,
  `lvrows`; `aos_hal_p4.c` has the measures). Against the guess, taller
  buffers in PSRAM are as fast or faster: the whole screen redrawn upright
  in 67.0 ms with two internal x 56 rows, 66.7 with two PSRAM x 128, 60.3
  x 320; lying down 90.5 / 83.3 / 77.8. The per-chunk cost (setting up the
  copy, waiting for the DMA) is paid fewer times. Played on the board: no
  flashing, the games fine. 320 rows is the default-to-be: Monster Hop's
  map lying down once went missing, and it was not LVGL but PSRAM: the map
  (720 x thousands of pixels) was built at 3 bytes a pixel, ~12 MB at its
  peak in two blocks of one piece, and anything else growing in PSRAM left
  it without a block. Built at 2 bytes now (`mh_ui.c`, `uimg_sheet_opaque`),
  4 MB, and it logs when it fails. But Monster Hop, with 320-row buffers,
  has 320 KB of PSRAM left at its worst (880 KB with 128): 128 stays until
  the apps need less.
- **TinyUSB's buffers**: `components/aos_hal/tusb/aos_tusb_config.h`, taken
  through `CFG_TUSB_CONFIG_FILE` by TinyUSB, esp_tinyusb and aos_hal: the
  buffers in `.ext_ram.bss`, aligned and padded to 128 (PSRAM's L2 line),
  and the rounding of the DWC2 port's cache operations made 128 too. The
  disk's buffer grew from 8 to 32 KB (writes 3.3 -> 4.8 MB/s from a Mac;
  reads ~8.5, the card's own ceiling is ~10.8) and NCM got four buffers
  each way (6.75 MB/s over the cable; it was 7.4 with two internal).
- **The games' bands stay internal, measured.** Mila and Monster Hop blend
  their sprites in bands of internal RAM (44 KB, only while they are open)
  and the PPA turns each band into the panel's free buffer lying down. Pref
  `bands_psram` = 1 takes them from PSRAM, to measure: Monster Hop lying
  down fell to 9 fps (108 ms a frame), against ~20 fps (49 ms) with them
  internal; Mila's level frames took 22-27 ms against 8-12. Internal RAM
  bought twice the speed, and only while the game is open: that is what it
  is for. With the RAM this audit freed, Monster Hop lying down gets its
  bands for the first time: ~20 fps, up from ~15.5 without them.
- **A safe boot**, because these preferences are read at boot and a wrong
  one could keep the board from coming up: each boot counts itself in the
  pref `boot_bad`, `main.c` clears it after 30 s up, and the third boot of a
  run that never got there erases the tuning preferences. In NVS, so a
  hang that only ends with the power counts too. Seen working the same day.
- **`GET/POST /api/tune`**: those preferences (`lvbuf`, `lvrows`, `fbs`,
  `blit_hw`), a closed list; `GET /api/display/bench?frames=`: the whole
  screen redrawn, ms a frame.

**The levers left, largest first:**

1. ~~LVGL's draw buffers~~ and ~~TinyUSB's buffers~~: done, above. Left
   there: Monster Hop's appetite for PSRAM, which keeps the draw buffers at
   128 rows and not 320 (~10 % faster); and the network over the cable lost
   9 % with its buffers in PSRAM (bigger NTBs, which PSRAM can afford, to
   try).
3. ~~`CONFIG_SPI_FLASH_AUTO_SUSPEND`~~: **not on this board.** It would
   stop flash writes from disabling the cache (tens of KB of IRAM, and no
   more PSRAM-stack assert), and the P4 supports it, but IDF enables it only
   for the flash chips it lists, and this one is not there: the board's
   flash answers `0xC84019` (GD25Q256, 32 MB; `GET /api/ota`, `flash_id`),
   and `spi_flash_chip_gd.c` lists `0xC84016/17/18` and `0xC84319`. With
   the option on and the chip refused, the firmware would be built
   counting on a suspend that never happens: code out of IRAM running with
   the cache off at the first flash write. Patching the list means trusting
   an untested suspend with 4-byte addresses: not worth the flash.
4. **Bluetooth, when it comes:** the host stack runs on the P4 (the C6 is
   the controller, through esp_hosted). NimBLE can take its memory from
   PSRAM (`CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL`): that from the start.

**Tools:**

- `GET /api/heap`: the internal heap block by block, the big ones named
  after the task whose stack they are, the rest as a histogram by size.
- `GET /api/heap?trace=1` and `tools/heap_owners.py p4os.local`: who made each
  live internal allocation, with function names. Only on a diagnostic
  build: in `build/rev1_3/sdkconfig` (not the defaults) set
  `CONFIG_HEAP_TRACING_STANDALONE=y`, `CONFIG_ESP_SYSTEM_USE_FRAME_POINTER=y`
  and `CONFIG_HEAP_TRACING_STACK_DEPTH` (3 is too shallow for the stacks'
  owners; 6), build, OTA, read, and put the sdkconfig back. `main.c`
  starts the trace at the top of `app_main`; what is allocated before is
  not in it.
- `python -m esp_idf_size --archives build/rev1_3/p4os.map`: the static
  side, by library; `riscv32-esp-elf-nm -S --size-sort` on the ELF, the
  symbols in `0x4ff00000`-`0x4ffc0000`.

## Wi-Fi throughput (2026-09-29)

| | Before | After |
|---|---|---|
| Ping, idle | 206 ms | 15 ms |
| Upload to the card (portal, one 0,9 MB file) | 171 KB/s | 1,1 MB/s |
| Download from the card | 163 KB/s | 1,8 MB/s |
| 376 files, 41 MB, one request each | 9 failed, one panic | 71 s, none failed |

- Modem sleep off while the board runs on USB (`wifi_ps=1` in the
  preferences brings it back for a battery).
- lwIP's send buffer 64 KB, receive window 16 segments (23 KB). At 64 KB the
  receive side fell to 76 KB/s: the bursts outran esp_hosted's 20-slot queue.
- esp_hosted's buffers in PSRAM, as above. Its mempool keeps every block it
  ever took, and from internal RAM that walked it down until an 18 KB
  streaming buffer could not be had (`sdio_drv.c:670`). Internal RAM now
  stays put through the whole transfer.
- The receive side must stay in streaming mode: the C6's factory firmware
  sends streams, and with the host in packet mode the link died at the first
  upload.

## The card (2026-09-29)

Copying a 25 MB file inside the card, in Archivos:

| | Total | Reading | Writing |
|---|---|---|---|
| malloc'd 32 KB buffer | ~1,2 MB/s | | |
| `aos_hal_io_alloc` | 2,1 MB/s | 3,5 MB/s | 5,5 MB/s |
| + the driver's fixed bounce buffer | 2,5 MB/s | 4,3 MB/s | 6,0 MB/s |
| + `read()` instead of stdio | 2,8 MB/s | 5,3 MB/s | 6,2 MB/s |

The card itself did ~9 MB/s writing and 7-9 reading from internal RAM in
p4bench. Listing a folder of 3000 files through the portal: 0,7 s (it did
not answer in a minute with a `stat()` per file).
