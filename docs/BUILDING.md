# Building P4OS

Three things build from this repository, independently:

| What | Where | Command |
|---|---|---|
| Firmware | repo root | `tools/build_fw.sh rev1_3` (the board here is rev 1.3), or `rev3_x` |
| Apps (`.so`) | `apps/` | `tools/build_apps.sh [name…]` (see `docs/APPS-P4.md`) |
| Simulator | `sim/` | `cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j8` |
| Hardware bench | `bench/p4bench/` | `./build.sh rev3_x lvB` (see `bench/README.md`) |

## Requirements

- ESP-IDF **v5.5.7** (the commit in `tools/idf-patches/IDF_COMMIT`) in
  `~/esp/esp-idf`, with `components/mbedtls` as it was at the commit in
  `tools/idf-patches/MBEDTLS_FROM` (release/v5.5 a45de8cc, mbedtls 3.6.7)
  and the patches of `tools/idf-patches/` applied:
  `tools/idf-patches/pin.sh` does all three (then `./install.sh
  esp32p4,esp32c6` in `~/esp/esp-idf` if the toolchain changed). IDF 6 is
  not supported yet: the ESP32-C6 link runs esp_hosted 3.x on 5.5
  (docs/C6.md). **The CI builds with the same IDF**: the
  `espressif/idf:v5.5.7` image, which the same script patches. Until
  2026-12-16 the CI took the rolling `release-v5.5` image and the Mac an
  older checkout, so the releases and the board's own builds came from
  different IDFs (the firmware's app descriptor says which). **Why the
  older mbedtls**: v5.5.7's mbedtls 3.6.8 breaks esp-zigbee-lib 2.1.x, a
  binary built on v5.5.6 (a fault in `crypto_secure_msg` as soon as the
  board's Zigbee network runs; the firmware rolled back on the board); with
  3.6.7 and the rest v5.5.7, Zigbee runs. Espressif confirmed it (an ABI
  change in mbedtls's GCM) and gave a workaround, `MBEDTLS_HARDWARE_AES`
  off: tried on the board, Zigbee runs with 3.6.8 that way, but HTTPS
  downloads went from 0.33-0.40 MB/s to 0.25-0.27 (software AES), so the
  pin stays. Drop `MBEDTLS_FROM` when
  esp-zigbee-lib ships a build for the newer IDF, and check that Zigbee
  forms its network.
- Simulator: `brew install sdl2 cmake mbedtls ffmpeg`, and LVGL **9.5.0** in
  `sim/lvgl` - either a link to AmoledOS's checkout or
  `git clone --depth 1 -b v9.5.0 https://github.com/lvgl/lvgl sim/lvgl`.

## Chip revision

The ESP32-P4 comes in rev1.x and rev3.x silicon, and a binary for one does
not boot on the other. `esptool.py --chip esp32p4 chip_id` says which one you
have. Each profile builds in its own directory (`build/rev3_x`,
`build/rev1_3`) so their `sdkconfig`s never mix.

An `sdkconfig` already in a build directory wins over a new line in
`sdkconfig.defaults`. Since 0.20.2 the fonts from 24 px up are compressed and
need `CONFIG_LV_USE_FONT_COMPRESSED=y`: a build directory from before that
draws big text as noise. Delete the directory's `sdkconfig` (or set the line
by hand) once.

## Flashing

    tools/build_fw.sh rev1_3 -p /dev/cu.wchusbserial<id> -b 460800 app-flash

`app-flash` writes the app partition only; the board restarts by itself. The
card's apps and the preferences stay. Opening the CH340 port in any other way
(a serial monitor) also resets the board.

`app-flash` always writes `ota_0`, so `build_fw.sh` erases the otadata after
it: otherwise a board that last updated over Wi-Fi goes on booting `ota_1`,
the old image. A full `flash` (bootloader and partition table too) is only
needed when those change; the rollback below needed one, once, and so did
the app slots' fix (2026-10-19):

    tools/build_fw.sh rev1_3 -p /dev/cu.wchusbserial<id> -b 460800 flash

The partition table (`partitions.csv`) never changes over Wi-Fi: an OTA
writes an app slot and nothing else. The table is:

| Partition | Offset | Size | |
|---|---|---|---|
| nvs, otadata, phy_init | 0x9000 | 32 KB | the Bluetooth bonds, which slot boots |
| ota_0, ota_1 | 0x20000, 0x810000 | 7.94 MB each | the firmware, twice |
| prefs | 0x1000000 | 256 KB | the preferences, the system's and the apps' |
| storage | 0x1040000 | 11.75 MB | a FAT nobody mounts yet |
| coredump | 0x1C00000 | 1 MB | the last crash, for the portal |

**The preferences are in `prefs`, not in `nvs`.** The 24 KB of `nvs` hold
630 entries, and the apps' settings and scores filled them: on 2026-11-11 a
board had all 630 in use and no preference was being kept, in silence. Since
then they live in 256 KB of their own (8064 entries), the first of what was
`storage`. A board updated over the air still has the table without `prefs`,
and the firmware reaches the same bytes by address, so nothing has to be
flashed by serial. The first boot copies every key over (422 keys in 0.35 s
on that board) and, once the image is confirmed, trims the old store to what
an older firmware needs to get on the network and stay locked (Wi-Fi, the
lock, the portal's access, SSH, Bluetooth): going back by hand to a firmware
from before this keeps those and loses the rest. A preference that cannot be
kept now says so in the log (`pref: ... not kept`).

**Both app slots must lie whole in the first 16 MB.** The cache maps the
flash with 24-bit addresses: an image that reaches past 0x1000000 fails its
verification after the upload (`flash_mmap: Address ... is out of range for
24bit flash mapping`, then `ESP_ERR_OTA_VALIDATE_FAILED`). That is why the
slots are 7.94 MB and not more; until 2026-10-19 they were 8 MB, with
`ota_1`'s last 128 KB past the line, harmless while the firmware was small.
A slot of 9.44 MB tried that day failed exactly so. Room beyond 7.94 MB
needs `CONFIG_BOOTLOADER_CACHE_32BIT_ADDR_QUAD_FLASH` (experimental in this
IDF) or a smaller firmware; `storage` sits above 16 MB and gives nothing.

## Updating over Wi-Fi

    tools/ota.sh p4os.local           build rev1_3, upload, restart, check
    NOBUILD=1 tools/ota.sh p4os.local   upload what is already built

Or from the portal: **Firmware**, "Elegir el .bin…" with
`build/rev1_3/p4os.bin`, then "Reiniciar". The upload takes ~25 s for 5.7 MB.

- The flash has two 7.94 MB app slots (`ota_0`, `ota_1`), both in the
  first 16 MB (see Flashing). The image is written
  into the idle one while it arrives (`PUT /api/ota`), so a cut upload leaves
  the running firmware untouched.
- The new image boots **on trial** (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`).
  `main.c` confirms it once the system has been up for 30 s. A crash, a
  watchdog or a restart before that, and the bootloader brings the previous
  image back by itself and marks the new one "aborted". Tested with an image
  that panicked on purpose.
- `ota.sh` waits for the confirmation and says so when the board came back
  on the old slot. The portal's page shows both slots, and "Volver a la otra
  ranura" boots the idle one at the next restart.
- `ota.sh` (and `build_fw.sh` after a `flash` or `app-flash`) keeps the ELF in
  `build/elf/<sha>.elf`, the last ten. `<sha>` is the first 16 hex of the
  ELF's sha256, the same one the portal shows as "ELF" for each slot: the key
  for decoding a core dump from any image still around.
- The "Compilado" date is the app descriptor's, which only changes when that
  file recompiles. The ELF sha is what tells two builds apart.

## When the board crashes

Two things survive a restart, and both are readable with no serial cable
(the USB port may be busy being a keyboard):

- **The previous boot's log.** The log ring (256 KB) lives in PSRAM the
  restart does not clear (`EXT_RAM_NOINIT_ATTR`, `aos_logring.c`). At boot
  its last 64 KB are kept: portal **Registro** → "Ver el arranque anterior",
  or `GET /api/log?prev=1`. It is lost by a power cut, and by a boot of a
  *different* build (the ring's address moves with each link).
- **The core dump.** A panic writes it to the `coredump` partition (1 MB).
  Portal **Firmware** → "Último cuelgue" downloads or erases it. On the Mac:

      tools/coredump.sh p4os.local           # ERASE=1 to erase it afterwards

  It tries every ELF in `build/elf/` until one matches. The full decode needs
  `riscv32-esp-elf-gdb` (`python ~/esp/esp-idf/tools/idf_tools.py install
  riscv32-esp-elf-gdb`). Without it, `tools/coredump_min.py` gives each
  task's PC and RA as functions and lines, with `addr2line`.
- **The panic's own lines.** The panic handler prints its reason and the
  registers to the UART only, so `aos_panic_p4.c` wraps it and writes them
  to the log ring first: `E (panic) panic: <reason>, core N, task <name>`,
  the frame's `mepc`, `ra`, `sp`, `mcause` and `mtval`, and the words above
  `sp` that are addresses of the firmware's code. They matter most when the
  dump has none: a crashed task whose stack pointer espcoredump does not
  trust gets a fake stack and fake registers (`pc 0x20000000`), as the
  "stats" task's crash of 2026-12-02 did. When a boot finds a new dump, it
  copies the previous boot's log to the card, `/crash/<sha>-<size>.log`
  (`GET /api/coredump` says it as `"log"`), so a second restart does not
  lose it; `tools/coredump.sh` prints its last lines and names each address
  in the panic's lines.

And two things that restart the board on purpose:

- **The network watchdog:** if the Wi-Fi is on, a network is saved, and it
  has not connected 60 s after boot, `main.c` logs it and restarts, at most
  twice in a row (a counter in noinit PSRAM). Three times in a day the
  network did not come back after a software restart; this is the
  workaround until the cause is found.
- **The hang watchdog** (`aos_hal_p4.c`): once, after an OTA's software
  restart, the board came up with neither network nor USB and stayed so
  until RESET, which loses the previous boot's log. Now the boot marks its
  stages (`boot stage: ...` in the log), the main loop beats every 200 ms,
  and an esp_timer of its own restarts the board by software when the boot
  has not finished 60 s in or the beat stops for 30 s, after logging the
  stage and every task's state. Twice in a row at most. The next boot's
  `GET /api/log?prev=1` says where it hung.
  Since 2026-12-23 an app that fills core 0 is not taken for a hang: the
  beat comes from a task of priority 1 there, and PC 386 at 100 % silenced
  it for 30 s. If that task could run, has run for less than a second since
  its last beat and LVGL (core 1) was through its handler in the last 10 s,
  the log says `the main loop has had no turn` once and the board goes on.
  Blocked, spinning in itself, or with the screen dead too, it restarts.
  On 2026-09-30 it hung again after an OTA, and the watchdog did not fire:
  no network or USB for over 5 minutes, until RESET. Either the whole chip
  stopped, esp_timer included, or the boot did finish and the main loop
  kept beating with only the network and USB dead, which this watchdog
  does not cover. Next time: does the screen still answer the touch before
  RESET? In the run before it, the BOOT button gave no edge at all, also
  after an OTA's software restart; after the RESET it worked at once. That
  was seen once.
  On 2026-10-03 it happened on the replacement board as well, right after an
  OTA: so it is not that board. The next OTA ran with the serial port
  recording (open it first, then OTA, and keep reading): that time the
  restart was clean, and the log is the baseline to compare with. It shows
  the P4 resetting the C6 through GPIO54 on every boot, so a C6 left in a
  bad state by the previous run is ruled out.
  The same day it happened in the middle of an OTA upload (the data slowed
  to a trickle, then stopped), and this time the screen was looked at: the
  menu and the touch worked. So the chip was not stopped; the network was
  gone. That is what the next watchdog is for.
- **The C6 link watchdog** (`aos_tasks_p4.c`): every Wi-Fi call is an RPC to
  the C6 over SDIO, and the stats task makes one every 5 s anyway (the AP's
  record, or the mode when there is no AP). Three in a row that time out
  (esp_hosted gives up on each after 5 s), or one still out after 20 s, and
  it logs every task and restarts; the boot resets the C6 through its reset
  line. Three times in a row at most, cleared after 10 minutes of a healthy
  link. A C6 that stops altogether is not this one's: esp_hosted's driver
  sees its SDIO writes fail and restarts the board by itself, in
  milliseconds (tested holding the C6's EN low). The case left is a link
  whose bus still answers while nothing comes back, and that is the test:

      curl -X POST http://p4os.local/api/wifi/linktest

  freezes `sdio_process_rx`, the task that takes what the C6 sends. On the
  board: three timeouts 18 s later, the restart, and the network back 28 s
  after the freeze. `esp_wifi_stop` is dropped from the shutdown handlers
  before restarting, or it waits 5 s more for an RPC of its own.

When a HAL function is added or removed, the apps' symbol table must follow:

    tools/build_fw.sh rev1_3
    python3 tools/gen_symbols.py --build build/rev1_3
    tools/build_fw.sh rev1_3

## The CI

`.github/workflows/build.yml` runs on every push to `main`, on every tag
`v*` and on every pull request. A new push to the same branch cancels the
run still going.

| Job | What it does | Time |
|---|---|---|
| `firmware` (rev1_3, rev3_x) | the firmware of each profile, its ELF and the full-flash bundle | 5-6 min each |
| `apps` (six shares) | the apps of the card, dealt out to six jobs at once | up to 20 min when everything is built |
| `reuse` (six) | checks that the cache works (below) | 1-2 min each |
| `store` | `apps.zip`, `web.zip`, `lang.zip`, and what the Store reads: the catalogue, a package an app, the pictures | under a minute |
| `c6` | the ESP32-C6's firmware | 3 min |
| `packs` | the emoji and Notes packs, and `tools/gen_store.py check` | under a minute |
| `release` (tags only) | writes the firmware into the catalogue and makes a **draft** release with everything | under a minute |

**The apps are not built twice from the same sources.** They used to be
built one after another, sixty ESP-IDF projects that each compile LVGL and
the IDF's components again: 101 minutes of a run's 108 (2026-11-21).
`tools/ci_apps.sh` deals them out to six jobs and keeps what each built
under a hash of what an app is made from: its own files, every header of
`components/`, the symbol table, the build's configuration, the IDF and
the compiler. With the same hash the `.so` is copied back and not built.
A whole run with everything to build takes 21 minutes, and its `.so` files
are byte for byte the ones a serial build makes.

- **What builds everything again:** a change in any header of
  `components/`, in `aos_symbols.c`, in `sdkconfig.defaults*`, in
  `apps/common.cmake` or in `tools/build_apps.sh`; a new IDF or compiler.
  It is on the generous side on purpose: better twenty minutes lost than a
  stale `.so` in a release.
- **What builds one app:** a change under `apps/<app>/`.
- **The cache is per branch.** A branch reads its own and `main`'s; a tag
  reads `main`'s and keeps none; a pull request keeps its own.
- **The `reuse` jobs** take a fresh checkout and the cache the run has just
  kept, and ask `tools/ci_apps.sh --check` whether anything would be built
  again. A hash that does not come out the same twice fails there, in the
  run that broke it. (The first version hashed after building, when the
  build had already touched the tree: every later run built everything,
  and passed.) CAS is left out of the question: its engine is not in git.

The same script runs on a Mac, with a folder for the cache:

    tools/ci_apps.sh --list 0 6            # which apps are in the first share
    tools/ci_apps.sh 0 6 /tmp/appcache     # build that share, or copy it back

**A release.** A tag `vX.Y.Z` on `main` makes a draft with every file.
Look at it, write the notes, publish. The board reads the catalogue of the
latest **published** release, so a draft or a pre-release reaches nobody;
a test tag (`v0.30.0-tienda.4`) can be published as a pre-release and read
by a board in developer mode. An art pack has to be in a published release
before the tag whose catalogue names it (`tools/gen_store.py packs`).

## Simulator

    cd sim && ./build/p4os_sim

A 720x1280 window scaled by `P4_SIM_ZOOM` (default 0.6). The fake SD card is
`sim/sim_fs`; `sim_fs/menu.txt` is the demo home screen.

| Key | Does |
|---|---|
| r | portrait / landscape |
| h, b | home, back |
| x | a notification arrives |
| e | edit the home screen |
| s | screenshot to `sim_shot.png` |

Environment:

- `P4_SIM_UART_A=/dev/cu.usbserial-110` (and `_B`): the header port
  `uart.a` / `uart.b` is a real USB-serial adapter on the Mac. Without it the
  port is a simulated ESP32 printing a boot log.
- `P4_SIM_I2C_EXT=0x76,0x44`: the addresses that answer on `i2c.ext`.
- `P4_SIM_SPI_A="49=w25q128,48=max31855,47=mcp3008"`: which simulated chip
  answers on `spi.a` for each CS (that is the default); a bare chip name for
  every CS, `loop` for a jumper from MOSI to MISO, `none` for nothing
  (`docs/MODULES.md`, "SPI").
- `P4_SIM_SWD=nrf52840` (or `stm32f103`, `rp2040`, `rp2350`, `none`;
  `:protected` after the first two, `:locked` after `rp2350`): the chip the Programador finds by SWD on a header
  port (`sim/swd_sim.c`); `P4_SIM_SWD_DUMP=<file>` writes its flash out.
  For the AVR family, `tools/fake_avr_boot.py` on `P4_SIM_UART_B`; for an
  STM32's serial bootloader, `tools/fake_stm32_boot.py`.
- `P4_SIM_BATTERY=1`: pretend a battery is connected.
- `P4_SIM_SCRIPT="wait 800; tap 360 700; shot a.png; quit"`: scripted input
  and screenshots (`wait`, `tap x y [ms]`, `drag x1 y1 x2 y2 [ms] [rest]`,
  `key k`, `open <app>`, `rotate`, `shot <file.png>`, `quit`). Delete
  `sim_fs/prefs.txt` first: it remembers the orientation. Or point
  `P4_SIM_PREFS` at a file of your own: agents running sims side by side
  each use their own, and a build directory of their own (`sim/build-<x>`).

`tools/montage.py out.png a.png b.png ...` lays screenshots side by side.

## HAL stubs

`components/aos_hal/aos_hal_stubs.c` is generated: `tools/gen_hal_stubs.py`
writes a weak "not available" version of every function in `aos_hal.h`, so
the board's HAL can be written a block at a time. Run it again after
changing the header.

## Translations

The interface is written in Rioplatense Spanish, and the Spanish text is the
key: `_("Ajustes")` in C, `tr('Ajustes')` in the portal's scripts.
`tools/gen_lang.py` collects them into one plain-text catalogue per piece,
`lang/<code>/<file>.lang` (one line per string: the Spanish, a TAB, the
translation):

| Catalogue | Holds | Travels |
|---|---|---|
| `_sistema.lang` | the system's screens and every app's name on the home screen | in the firmware (English only, zlib-compressed: `gen_lang.py embed en`) and on the card |
| `_portal.lang` | the web portal | on the card; the browser reads it |
| `<app id>.lang`, `web.<page>.lang` | one app, one app's portal page | in the app's package |

Five languages besides Spanish: English (`en`) and German (`de`), which are
also embedded in the firmware, and Brazilian Portuguese (`pt`), French (`fr`)
and Italian (`it`), which are read only from the card (the Store's System
parts bring the first two catalogues). `lang/GLOSSARY-<code>.md` fixes the
terms, the tone and the app names of each of the last three.
Those three have not been reviewed by native speakers and may have
mistakes: whoever finds one does us a favour reporting it as an issue on
GitHub.

```
cp -R lang <scratch>/lang
python3 tools/gen_lang.py --out <scratch>/lang template en   # rewrites EVERY catalogue
python3 tools/gen_lang.py check pt      # missing, left over, %s/%d that differ
python3 tools/gen_lang.py stats         # how far each language is
tools/install_lang.sh sim pt            # the simulator reads sim/sim_fs/lang
```

**Who translates what.** Whoever writes or changes a text translates it into
English and German in the same commit: those two are always complete.
Portuguese, French and Italian are completed by a translation pass before
each release; until then a new text shows in Spanish in those three, which
is what the catalogue does with a string it does not have. `stats` lists, per
language, the percentage done and the catalogues that are behind: that list
is the pass's work.

Rules that break things when ignored: the `%s`, `%d`, `%.1f`... stay the
same and in the same order (`check` compares them); `\n` stays escaped; a
translation never starts with `#` (the line becomes a comment); the
no-break space is the literal character. Demo 2043, ARKANOS, Claudito and
Chatarra draw with their own ASCII-only font: no accents in their
catalogues (`check` warns).
