# ESP-IDF 6 for P4OS: what we would gain, what we would lose

A study of moving P4OS from ESP-IDF v5.5.x to v6.x, written on 2026-12-19.
Nothing was changed or built for it: it reads Espressif's release notes,
migration guides, Kconfig files and issues, the ESP Component Registry, and
our own code. Facts carry their source (the list is at the end); what is an
inference, or could not be confirmed, says so.

## In short

- **Our chip still works on 6.x, but only by opting in.** Since v6.0 the
  default ESP32-P4 target is the v3.x silicon. P4OS's board has a **rev 1.3**
  chip, which 6.x still builds for with `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y`
  (we already set it). Nothing announces its removal, but Espressif is
  phasing that silicon out (an EOL notice in May 2026, and in December 2026 a
  prebuilt library it will not build twice "as pre-v3.0 hardware is phased
  out").
- **On rev 1.3, 6.x brings little we can feel.** Most of what is new for the
  P4 in 6.x is for v3 silicon: 400 MHz, PSRAM at 250 MHz, the B extension,
  SDR104 cards, more 2D-DMA channels, the contiguous internal RAM. The
  robustness fixes that matter to us were backported to v5.5.7, which P4OS
  runs today.
- **It would cost a lot, and one piece is not in our hands.**
  - **Zigbee blocks it.** Espressif's Zigbee library is a prebuilt binary,
    built on v5.5.6; it already broke on v5.5.7 (our issue,
    espressif/esp-zigbee-sdk#957, "We will fix it in the next release"), and
    6.x moves to mbedtls 4 / PSA, a much bigger change.
  - **mbedtls 4 removes the legacy crypto API.** About 250 call sites in 17
    of our files (SSH, the HTTPS portal and its certificates, the TLS client,
    AirPlay, backups) move to PSA.
  - **The USB host library left IDF** for the registry, where it clashes with
    our own copy (`components/usb`).
  - **The libc changes to picolibc** by default; staying on newlib keeps the
    107 apps' ABI, switching means rebuilding and republishing all of them.
  - Estimate: **15 to 27 person-days** without Zigbee, most of it the crypto
    port and the board tests.
- **v5.5 is supported until 2028-01-21** (maintenance, security fixes only,
  since 2026-07-21). There is time.

**Recommendation:** stay on v5.5.x for the releases. Do now, on 5.5, the
changes that are worth having anyway and make the move smaller (the crypto
through PSA, which mbedtls 3.6 already has; cJSON and the USB host as
registry components if they build on 5.5; the libc chosen explicitly; the
apps' C standard fixed). Start a 6.x branch when Espressif ships an
esp-zigbee-lib built for 6.x, on v6.1.2 or v6.2 (which carry fixes we need),
and move when it measures at least as well on the board. If P4OS moves to a
v3 board, 6.x becomes worth it, because there the hardware gains are real.

## 1. Where P4OS is today

| | |
|---|---|
| IDF | v5.5.7, pinned (`tools/idf-patches/pin.sh`), the same for the CI and builds at home |
| mbedtls | 3.6.7 (from release/v5.5 a45de8cc), because 3.6.8 breaks esp-zigbee-lib (#957) |
| IDF patch | the SPI bus lock race (espressif/esp-idf#18527) |
| Chip | ESP32-P4 rev 1.3, `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y`, `REV_MIN_100` |
| CPU / PSRAM | 360 MHz, PSRAM at 200 MHz (32 MB) |
| libc | newlib (`CONFIG_LIBC_NEWLIB=y`) |
| Internal RAM | about 147 KB free after boot, with the USB host's DMA buffers in PSRAM |
| Apps | 107 ELF `.so` apps, linked `-nostdlib` against 3869 symbols the firmware exports (`aos_symbols.c`), libc included; `AOS_ABI_VERSION` must match exactly |
| Our copies | `components/usb` (IDF's USB host, release/v5.5 c94f345e, with the two root ports and hub changes), `components/elf_loader` |
| C6 | esp_hosted 3.0.x slave for Wi-Fi over SDIO, and the 802.15.4 radio for Zigbee (esp-zigbee-lib 2.1.0 on the P4) |

## 2. The 6.x line and the support periods

| Line | Releases | End of service | End of life |
|---|---|---|---|
| v5.5 | v5.5.4 (2026-03-27) … v5.5.7 (2026-12-16) | 2026-07-21 (now in maintenance) | **2028-01-21** |
| v6.0 | v6.0 (2026-03-20), 6.0.1, 6.0.2, **6.0.3 (2026-09-02)** | 2027-03-20 | 2028-09-20 |
| v6.1 | v6.1 (2026-08-27), **6.1.1 (2026-11-16, latest stable)** | 2027-08-25 | 2029-02-25 |
| v6.2 | beta1 (2026-12-08) | — | — |

Each release gets 30 months: 12 of service, then 18 of maintenance with
high-severity and security fixes only. The roadmap put "v6.2 in the end of
2026"; its final date is not out.

## 3. Our chip on 6.x

- **Still supported, opt-in.** The v6.0 release notes: "Default revision of
  ESP32-P4 is changed to v3.0. Applications for < 3.0 chips whose sdkconfig
  has no `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` will build a incompatible
  binary." The option is in release/v6.0, v6.1, v6.2 and master; rev < 3 and
  rev ≥ 3 are mutually exclusive in one binary. The code still has rev < 3
  paths (linker scripts, heap layout, PSRAM, sleep, PPA) and CI configs for
  rev 1. `COMPATIBILITY.md` lists v1.0 and v1.3 as supported since v5.3, with
  no end date.
- **No removal date** anywhere in IDF's docs, Kconfig or release notes.
- **But the direction is clear.**
  - Espressif's notice PCN202600801 (2026-05-20) puts the v1.3 chips into the
    EOL process and recommends v3.2. v3.2 is not pin-compatible with v1.3,
    and needs IDF v5.5.3+ or v6.0+.
  - espressif/esp-idf#19676 (2026-12-15): on 6.0, 6.1 and 6.2 the prebuilt
    OpenThread border router library for the P4 is built with the v3
    instructions (`zba`/`zbb`/`zbs`) and crashes on rev 1.3 even with the
    option set. Espressif gave a one-off build and wrote: "As pre-v3.0
    hardware is phased out, we don't plan to maintain two ESP32-P4 BR
    library variants in parallel."
- **What that means for P4OS.** IDF builds our C for rev 1.3 correctly
  (`-march=rv32imafc_zicsr_zifencei_zaamo_zalrsc`, no B, no Zc*). The risk is
  every **prebuilt** library: on 6.x some ship one P4 build for v3 only. Ours
  today: esp-zigbee-lib (one P4 library, works on rev 1.3 on 5.5),
  esp_h264 (ships a separate `esp32p4_less_v3` build since 1.4.0),
  esp_new_jpeg (one build, no revision check), esp_audio_codec (2.6 and later
  refuse rev < 3, on any IDF). Other projects met the same: the M5Stack Tab5
  port needed a new `esp_ipa` with a `_p4_less_v3` library to stop an illegal
  instruction on 6.x.

### What only v3 silicon gets

| | rev 1.3 | v3.x |
|---|---|---|
| CPU | 360 MHz (400 "unavailable on rev1", Espressif in #18666) | 400 MHz |
| PSRAM | 200 MHz | 250 MHz (`SPIRAM_SPEED_250M` depends on not rev < 3) |
| Instructions | RV32IMAFC | + B (Zba/Zbb/Zbs), Zc* |
| Internal RAM | split by a fixed 79 KB ROM data region | contiguous (v3.2) |
| SD card | up to SDR50 | SDR104 (200 MHz) |
| 2D-DMA / PPA | fewer channels, smaller blocks | 4 TX / 3 RX, blocks up to 32×32 |
| DSI | RGB | + YUV420, grayscale, APLL as clock, underrun interrupt |
| JPEG / ISP / H.264 | base | more formats, BLC/DPC/crop |
| Errata | MSPI-750: unaligned PSRAM DMA reads may return old data | fixed |

Every one of these is hardware: **IDF 6 cannot give them to a rev 1.3 board.**

## 4. What we would gain on our board

| Change in 6.x | What it is worth to P4OS |
|---|---|
| FreeRTOS and ring buffer in flash by default | Nothing: we already put them in flash (`FREERTOS_PLACE_FUNCTIONS_INTO_FLASH`, `RINGBUF_PLACE_FUNCTIONS_INTO_FLASH`) |
| picolibc (smaller; Espressif measured on a C3 binary −19.8 %, stdio stack −54 %, heap −77 %, CPU +0.6 %) | Some flash and RAM in the firmware, not measured on the P4; but it changes the apps' ABI (section 5.4). Worth it only with a store-wide rebuild |
| Faster misaligned `memcpy`/`memcmp`/`str*` | Small; costs 0.8–1 KB of IRAM, which is what we have least of |
| GCC 15, C23 by default | Better diagnostics; more warnings to clean (warnings are errors by default) |
| Display: frame callbacks (`on_vsync`, `on_frame_buf_complete`), a hook to process the draw buffer with the PPA, `esp_async_color_convert`, DMA2D bitmaps | Useful for the display path (`aos_hal_p4.c`, `aos_draw_accel_p4.c`), not needed for anything we do today |
| 2D-DMA and PPA fixes (#18999 `dma2d_connect` hang under load; #19096 PPA rotation stall) | The PPA one was also fixed in v5.5.6; for the 2D-DMA one, which release carries all the fixes is unconfirmed |
| USB host as a registry component, `espressif/usb` 1.7.0 (dual host on the P4, PSRAM DMA, hub stability) | We have both already in our own copy; moving to it would let us drop the copy (section 5.3) |
| SD host driver and the `esp_blockdev` layer | Nicer API; usb_host_msc on 6.x mounts through it |
| HTTP server: Content-Length truncation fixed (request smuggling), a limit on body size | Relevant to the portal; whether 5.5 gets it is unconfirmed |
| `MALLOC_CAP_SPIRAM_NO_ENC`, I2S DMA buffers in PSRAM (6.2) | PSRAM first, but not where our pressure is |
| Support until 2029 (v6.1) instead of 2028 (v5.5) | One more year of security fixes |
| The ecosystem | New versions of components increasingly assume 6.x (section 6), and fixes in IDF itself land in 6.x first |

**What we would not gain:** speed or memory from the hardware (section 3),
and the robustness fixes v5.5.7 already brought (the L1 cache after the
bootloader, the DSI clock on rev 1.3, the PPA and 2D-DMA races, `malloc()`
leaving the DMA reserve alone, DMA stopped before a restart, the SD card
controller's recovery).

## 5. What it would cost us

### 5.1 Zigbee (blocker, not in our hands)

esp-zigbee-lib is a prebuilt library. Every release up to 2.1.1
(2026-12-09) says it "is based on esp-idf v5.5.6". It imports PSA
functions and legacy `mbedtls_ecp_*` / `mbedtls_mpi_*` functions, so an
mbedtls ABI change breaks it: that is what happened with v5.5.7's 3.6.8
(#957, the GCM context layout). We tried Espressif's workaround (software
AES): Zigbee ran, but HTTPS downloads went 25–35 % slower, so P4OS pins
mbedtls 3.6.7 instead. On 6.x, mbedtls 4.x makes those ECP functions
private and changes the structures: a break is very likely. The SDK's CI
building on 6.0.3/6.1.1 only shows that it links. **Until Espressif ships a
release built on 6.x, a 6.x firmware has no Zigbee.** Espressif is not
moving Zigbee to another stack: 2.x is their own stack and the recommended
one.

### 5.2 mbedtls 4 and PSA

6.0 moves to mbedtls 4.0 with TF-PSA-Crypto (6.0.3 and 6.1.1 carry 4.1.1):
"most legacy cryptography APIs have been removed". Removed for us: the AES,
GCM, SHA, MD5, ECP, bignum, RSA, ECDSA, CTR-DRBG, entropy and PKCS5
headers; HMAC in `md.h`; `pk_setup`, `pk_ec`, `pk_info_from_type`; the
`f_rng` arguments and `mbedtls_ssl_conf_rng`. X.509 parsing, base64 and the
SSL layer stay.

| Where | Calls | What |
|---|---|---|
| `aos_hal/aos_crypto.c` | 42 | ECP, bignum, HMAC, SHA-256 |
| `aos_hal/aos_tls.c` | 40 | CTR-DRBG, entropy, `ssl_conf_rng`, X.509, a private field of the ticket |
| `aos_ui/aos_access.c` | 51 | the portal's own certificate (x509write, pk, ECP) |
| `aos_ssh/aos_ssh_crypto.c`, `aos_sshc.c`, `aos_ssh.c` | ~45 | ECDSA, ECDH, AES-GCM, RSA, SHA-512 |
| `aos_portal/aos_httpd.c` | 28 | the HTTPS server, keys, SHA-1 |
| `aos_backup/aos_backup.c` | 14 | AES-GCM and PBKDF2 of encrypted backups |
| `aos_hal/aos_netout_raop.c` | 12 | AirPlay: AES-CBC, RSA-OAEP, RSA verify |
| others (`aos_lock`, `aos_access_ssh`, `aos_link`, `aos_tcp`, …) | ~20 | digests, base64 |

About 250 call sites in 17 files. Our TLS suites are ECDHE only, so the
removal of RSA and DHE key exchange does not touch us. Every piece needs
interop tests: OpenSSH both ways, browsers on the portal, **old encrypted
backups still decrypting**, AirPlay against `tools/fake_netaudio.py`. The
simulator and the host tests share this code and would move to a host
mbedtls 4 (Homebrew has 4.3.0; its library becomes `libtfpsacrypto`).
Espressif measured mbedtls 4 at +27 KB of flash for an HTTPS server, +41 KB
for the HTTP server example, and about 800 bytes more stack per HTTPS
connection. Hardware AES, GCM (GHASH still in software), SHA, MPI and ECC
stay accelerated through PSA drivers; no P4 numbers were found.

### 5.3 The USB host library left IDF

6.x has no `components/usb`: it is `espressif/usb` in the registry, and on
6.x usb_host_msc, cdc_acm, uvc, uac and the Waveshare BSP all pull it in.
Our own copy is a component called `usb` too. Either we rebase our changes
(two root ports, hubs, enumeration) onto `espressif/usb` 1.7.0, which has
the P4's dual host since 1.3.0 and PSRAM DMA, and drop the copy; or we keep
the copy and make the component manager use it instead (untested; the
duplicate symbols must not reach the link). Either way the hal headers
moved to `esp_hal_usb`, and everything needs the board again: both ports,
a hub, the CP2102 case in `components/usb/P4OS.md`, pendrives, cameras,
sound cards.

### 5.4 The libc and the apps' ABI

6.x defaults to **picolibc** (the component is now `esp_libc`); newlib is
still there with `CONFIG_LIBC_NEWLIB=y`. Our apps resolve libc from the
firmware, and they reach newlib's internals: `__errno` in 14 apps,
`_ctype_` in 12, `__getreent` in 5 (cas, doom, duke3d, lua, tortuga),
`setjmp`/`longjmp` in 8, `struct stat` in 53, `readdir` in 35.
`tools/gen_symbols.py` names three of them. elf_loader's picolibc shim maps
`__getreent` to NULL, so those 5 apps would crash on stdio.

- **Stay on newlib:** set `CONFIG_LIBC_NEWLIB=y` in `sdkconfig.defaults`,
  and the apps' ABI does not move. Cheap.
- **Go to picolibc:** bump `AOS_ABI_VERSION` (today the libc is not part of
  it), rebuild all 107 apps, check `jmp_buf` and `struct stat`, republish
  the whole Store. Prebuilt libraries built against newlib headers need
  checking too.

### 5.5 Everything else (small, from the migration guides)

| Change | In P4OS | Effort |
|---|---|---|
| `json` left IDF, now `espressif/cjson` | 26 includes; `json` in 5 components' REQUIRES; the simulator and 3 host tests take it from `$IDF_PATH` | trivial |
| W5500 driver left IDF, now `espressif/w5500` | `aos_io/aos_eth_p4.c` (3 calls), `CONFIG_ETH_SPI_ETHERNET_W5500` gone | small, bench test |
| HAL split into `esp_hal_*` | `hal/*_ll.h` in `aos_panel_p4.c` (DSI), `aos_usb_p4.c`, `aos_io_*_p4.c` | small; LL is not a stable API |
| DSI `use_dma2d` becomes `esp_lcd_dpi_panel_enable_dma2d()` | 1 line in `aos_hal_p4.c` | trivial |
| `MALLOC_CAP_EXEC` undefined with memory protection on | 13 uses (`aos_dynapp.c`, `aos_stats.c`, `aos_tasks_p4.c`) | small |
| Legacy drivers removed | none used | none |
| `esp_driver_dma` split | `esp_async_memcpy` in 2 files | trivial |
| FreeRTOS debug header moved; IRAM options renamed | 1 include, 2 sdkconfig lines | trivial |
| `WIFI_AUTH_WPA3_EXT_PSK` removed | 2 cases in `aos_nettools_p4.c` | trivial |
| GCC 15 / C23 default; warnings are errors; orphan sections are errors | the firmware (28 warnings today, 25 in LVGL); the apps' flags have no `-std=` (C23 breaks `bool` redefinitions in emulador and duke3d, and K&R code) | small; `-std=gnu17` for the apps |
| CMake ≥ 3.22, Python ≥ 3.10 (3.11 on 6.2) | `cmake_minimum_required(3.16)` | trivial |
| Our pins and patches | `idf: ">=5.5,<6.0"`; `MBEDTLS_FROM` (must go); the SPI bus lock patch (fixed in release/v6.0, v6.1, v6.2-beta1, but **not in the tags v6.0.3 and v6.1.1**: drop it from 6.0.4, 6.1.2 or 6.2) | trivial |
| Known rev 1.x problems seen on 6.x | DSI init abort on rev 1.0 (#18521, fixed by letting the driver pick the clock); MCPWM fault (#18666, fixed); a `.sdata` link error only with rev < 3 plus esp-hosted plus an LVGL demo (#18488, open, likely internal RAM exhaustion under the rev < 3 layout: **exactly our mix**) | to watch |

## 6. Our dependencies on 6.x

Almost all build on 6.x already, or have a version that does.

| Component | Ours | On 6.x |
|---|---|---|
| **esp-zigbee-lib** | 2.1.0 | **no 6.x build; blocker** (5.1) |
| **esp_audio_codec** | 2.5.0 | 2.5.0 builds on 6.0, but 2.6+ refuses rev < 3 on any IDF: we stay at 2.5.0 for good, without 2.6.2's AAC out-of-bounds write fix or 2.7.0's decoder fixes. Same on 5.5 |
| **usb_host_* (cdc_acm, msc, uvc, uac)** | 2.4.1 / 1.3.0 / 2.6.0 / 1.5.0 | yes, pulling `espressif/usb` (5.3); msc mounts through `esp_vfs_fat_bdl_mount()` on 6.x |
| esp_hosted / esp_wifi_remote | 3.0.10 / 1.6.5 | yes (3.0.x fixes for 6.x; 3.1.0 renames a few things); P4 and C6 move together. Others on 6.x set `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y` "to avoid ESP-Hosted SDIO buffers exhausting internal RAM on ESP-IDF 6" |
| esp_h264 | 1.4.1 | 1.4.1 does not compile on exactly 6.0.0: 1.5.0 or later; has a rev < 3 library |
| esp_lvgl_adapter | 0.6.4 | yes; 90°/270° PPA rotation needs its IDF patch on 6.0–6.1, fixed in 6.1.1 |
| Waveshare BSP / hx8394 | 1.0.4 / 2.1.0 | BSP 1.1.0 has 6.x paths, asks esp_lvgl_adapter ≥ 0.8.0 and hx8394 ^2.2.0, and still LVGL 9.5.0 (our pin holds) |
| esp_tinyusb | 2.3.0 | 2.3.0 works on 6.x; 3.0 changes callbacks and drops options |
| esp_new_jpeg, esp-dsp, button, knob, i2c_bus, onewire_bus, mdns, eppp_link, libpng, zlib, freetype, qoi, esp_lcd_touch(_gt911), esp_lv_*, esp_mmap_assets, esp-serial-flasher, tinyusb | — | yes, or no IDF limit declared |
| elf_loader (our copy) | 1.3.3 | 2.1.0 checks ELF files more strictly and flushes the P4 cache differently for PSRAM code; optional |

## 7. Effort

| Part | Person-days | What |
|---|---|---|
| Firmware | 13–22 | build plumbing, sdkconfig, cJSON, W5500, HAL, small APIs, pins and patches (2–3); the PSA port (5–8); the USB host (2–4); the board (3–5: display, PPA/JPEG, audio, Ethernet, the C6 link, Bluetooth, OTA and rollback, USB) |
| Apps | 1–2 on newlib; +4–6 with picolibc | `-std=gnu17`, rebuild, stragglers; with picolibc, the ABI bump and the whole Store |
| Simulator and host tests | 1–2 | mbedtls 4 from Homebrew, cJSON from the registry |
| CI | 0.5–1 | the image, `pin.sh`, `IDF_COMMIT`, `apply.sh` |
| **Total** | **15–27**, Zigbee aside | |

## 8. Now and later

**Today, on this board:** 6.x gives P4OS no speed or memory it can feel, a
year more of support, and newer APIs; it takes Zigbee away until Espressif
fixes its library, and costs three to five weeks of work, most of it the
crypto port and re-testing on the board. v5.5.7 already carries the fixes
we needed. **Not worth it yet.**

**Later:**

- **The ecosystem moves to 6.x.** Component updates, Espressif's fixes and
  examples land on 6.x first; a 5.5 project slowly falls behind on new
  component versions. v5.5 receives security fixes until 2028-01-21.
- **Rev 1.3 is on its way out**, and on 6.x it is a corner: opt-in, and
  each prebuilt library may or may not keep a rev < 3 build. Staying on 5.5
  is the safer place for rev 1.3 while 5.5 lives. The exposure grows with
  every prebuilt library we add.
- **A v3 board changes the answer.** v3.2 needs IDF v5.5.3+ or v6.0+, so 5.5
  would boot it, but the hardware's gains (400 MHz, PSRAM 250 MHz, B
  extension, contiguous internal RAM, SDR104, the errata fixed) are 6.x
  territory. A v3 P4OS would want 6.x, and the same firmware cannot run on
  both revisions (one binary is either rev < 3 or rev ≥ 3): two builds, as
  the CI already does for `rev1_3` and `rev3_x`.

## 9. What to do

**Now, on 5.5 (useful on their own, and they shrink the move):**

1. Write `CONFIG_LIBC_NEWLIB=y` in `sdkconfig.defaults`, so the libc is a
   decision and not a default that changes under us. **Done (2026-12-19).**
2. Add `-std=gnu17` to the apps' flags (`elf_loader.cmake`). **Done
   (2026-12-19): c64, linux and amiga came out byte for byte the same.**
3. Move our crypto to the PSA API, which mbedtls 3.6 already has, one
   service at a time behind `aos_crypto`/`aos_tls`, with the interop tests
   (OpenSSH, browsers, old backups, AirPlay). Measure first that PSA on 5.5
   keeps the hardware acceleration (HTTPS throughput, the SSH handshake).
4. Try `espressif/cjson` and `espressif/usb` 1.7.0 on 5.5 if their
   constraints allow it (cJSON **done, 2026-12-19**: the same 1.7.19 source,
   the firmware the same size, for the firmware, the simulator and the host
   tests); for USB, carry our changes onto it and re-run the
   USB tests, so the copy can go.
5. Guard the `MALLOC_CAP_EXEC` uses. **Done (2026-12-19).**

**The move itself, when:**

- Espressif ships an esp-zigbee-lib built on 6.x (or #957's fix and its
  successor say so), and
- v6.1.2 or v6.2 is out (the SPI bus lock fix, the PPA rotation fix).

Then a branch: build, then measure on the board against 5.5.7 with the
numbers P4OS already keeps (internal RAM and PSRAM free at boot, firmware
size, HTTPS throughput, display fps, DOS/Amiga/Linux speed, USB, Zigbee,
the C6 link), and move only if nothing gets worse.

**If a v3 board comes:** that is the moment for 6.x, as a second profile.

## Sources

Espressif, IDF:

- Releases: https://github.com/espressif/esp-idf/releases (v6.0, v6.0.3,
  v6.1, v6.1.1, v6.2-beta1, v5.5.7)
- Support policy: https://github.com/espressif/esp-idf/blob/master/SUPPORT_POLICY.md,
  dates in https://dl.espressif.com/dl/esp-idf/idf_versions.js
- Roadmap: https://github.com/espressif/esp-idf/blob/master/ROADMAP.md
- v6.0 announcement: https://developer.espressif.com/blog/2026/03/idf-v6-0-release/
- Migration guides: https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/migration-guides/release-6.x/
  (6.0: build-system, toolchain, peripherals, system, security,
  networking, protocols, storage, tools; 6.1 and 6.2: peripherals, system,
  security, tools)
- Rev < 3 Kconfig: https://github.com/espressif/esp-idf/blob/release/v6.1/components/esp_hw_support/port/esp32p4/Kconfig.hw_support
- PSRAM speeds: https://github.com/espressif/esp-idf/blob/v6.1.1/components/esp_psram/esp32p4/Kconfig.spiram
- CPU: https://github.com/espressif/esp-idf/blob/v6.1.1/components/esp_system/port/soc/esp32p4/Kconfig.cpu
- `-march` per revision: https://github.com/espressif/esp-idf/blob/v6.1.1/components/soc/project_include.cmake
- libc: https://github.com/espressif/esp-idf/blob/v6.1.1/components/esp_libc/Kconfig
- mbedtls: https://github.com/espressif/esp-idf/blob/v6.1.1/components/mbedtls/Kconfig
- Compatibility: https://github.com/espressif/esp-idf/blob/master/COMPATIBILITY.md
- Chip revisions: https://docs.espressif.com/projects/esp-idf/en/v6.0/esp32p4/api-reference/system/chip_revision.html

Espressif, silicon:

- PCN202600801 (v1.3 EOL, v3.2): https://documentation.espressif.com/en/PCN202600801_ESP32-P4_Chip_Revision_v3.2_Upgrade_Chip_Revision_v1.3_Demand_Collection_and_EOL_Plan_Description.html
- v3.x user guide: https://documentation.espressif.com/esp32-p4-chip-revision-v3.x_user_guide_en.pdf

Issues:

- espressif/esp-zigbee-sdk#957 (ours): https://github.com/espressif/esp-zigbee-sdk/issues/957
- Zigbee SDK release notes: https://github.com/espressif/esp-zigbee-sdk/blob/main/RELEASE_NOTES.md
- #19676 (prebuilt library, rev < 3): https://github.com/espressif/esp-idf/issues/19676
- #18425 (rev 1.3 flashing with the default): https://github.com/espressif/esp-idf/issues/18425
- #18666 (400 MHz, MCPWM on rev 1): https://github.com/espressif/esp-idf/issues/18666
- #18521 (DSI on rev 1.0): https://github.com/espressif/esp-idf/issues/18521
- #18999 (2D-DMA on rev 1.3): https://github.com/espressif/esp-idf/issues/18999
- #19096 (PPA rotation): https://github.com/espressif/esp-idf/issues/19096
- #18488 (`.sdata` with rev < 3, esp-hosted and LVGL): https://github.com/espressif/esp-idf/issues/18488
- #18527 (SPI bus lock): https://github.com/espressif/esp-idf/issues/18527

Components and other projects:

- ESP Component Registry: https://components.espressif.com/ (each
  component's versions and changelog; `espressif/usb`,
  `espressif/esp_audio_codec`, `espressif/esp_hosted`,
  `espressif/esp_h264`, `espressif/esp_lvgl_adapter`, …)
- M5Stack Tab5 on IDF 6: https://github.com/78/xiaozhi-esp32/blob/main/main/boards/m5stack/tab5/README.md
