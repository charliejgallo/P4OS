# Changelog

## 0.42.1 — 2026-12-25

- **Windows 95 on the board: PC 386** (`apps/pc386`), now in the Store: a PC
  with a 386 or a 486, with paging, VGA, hard disks, floppies and CDs from
  images, a Sound Blaster 16 and an AdLib. Windows 95 was installed on the
  board itself, from the user's own CD, in 1 h 50 min, with its sound; it is
  at its desktop in a little over a minute and is used with a finger, or a
  USB or Bluetooth mouse. **No part of Windows comes with P4OS**: a guide
  (`apps/pc386/WINDOWS95.md`, `WINDOWS95.es.md`) goes from your CD and your
  key to the desktop. Its pack brings what is free: FreeDOS, its editor, the
  tests of the picture and the sound, a CD with sounds, and a floppy for the
  CDs that do not boot.
- **An icon for PC 386** in the two icon packs, Juguete and Línea.
- **`<name>.local` opens at once** from a computer that also asks for an
  IPv6 address (`curl` on a Mac waited 5 seconds): the board now says that
  it has only an IPv4 one.
- **Linux: the keyboard works again on a disk from 0.41.** Whoever updated
  the app and kept their own disk had a console that took no keys: the new
  kernel has a console those disks do not use, and the keys went there.
- **Closing Linux no longer restarts the board.** It saves where it was on
  the way out, and past 3 seconds of that (about 7 MB on the card) the app
  freed the memory it was still writing.
- **Linux, SSH and VNC: Ctrl, Alt and Shift stay lit** on the screen's
  keyboard until the next key. They worked, but went dark at once, and
  touching them again to be sure turned them off.
- **DOS and Linux leave the rest of the system its turn** 20 times a second
  instead of once. With Linux busy, `p4os.local` took 3 seconds to answer,
  or did not; now it takes 0.2, for 2 % of the emulator's speed.
- **Files opens `.ics` and `.vcf` files in Agenda**, to add their events,
  tasks and birthdays (with Agenda installed; Oficina is in the file's menu).
- **A notification of the app in front opens what it is about**, as it does
  from any other app.
- **Notices no longer leave a black patch** in the top left corner of the
  apps that draw their own screen (the computers and the games).

## 0.42.0 — 2026-12-24

- **Agenda** (`apps/agenda`), a new app of the Store: events that repeat,
  tasks, birthdays and reminders that go off with the app closed and after
  a restart; `.ics` and `.vcf` files, the calendars of Google, iCloud and
  Outlook by their address (read only), and a page in the portal.
- **Ramas** (`apps/github`), a new app of the Store: GitHub's repositories
  on the board, without an account for what is public: READMEs with their
  pictures, code, commits and their diff, issues, pull requests, Actions
  and releases; with a token, the private ones, the logs of Actions and
  writing. It is not an official GitHub app.
- **Mila Kart** (`apps/karts`), a new game of the Store: kart races in 3D
  with P4OS's characters on four circuits; a cup, single races, a time
  trial and two players on a split screen. About 20 frames a second on the
  board.
- **Atari ST** (`apps/atarist`), a new app of the Store: a 520 or 1040 ST
  or an STE that boots EmuTOS (its pack brings it) to GEM, with floppies,
  a folder of the card as C:, a mouse and joysticks.
- **PC 386** (`apps/pc386`), a new app, not in the Store yet: a PC with a
  386 or a 486, with paging, VGA, hard disks, floppies and CDs from images,
  Sound Blaster 16 and AdLib. On the board **Windows 95** (your own copy)
  is at its desktop in a little over a minute, with a Bluetooth mouse.
- **Commodore 128: the 1571 drive.** With the fast drive the C128 reads and
  writes `.d71` disks on both sides, its own disk commands work, and it
  boots a disk's boot sector by itself.
- **Linux's console follows the screen**: the terminal's size reaches Linux
  when the board turns or the keyboard comes up, so `top` and `vi` redraw
  at once. It comes with a new `linux_p4.pak`; the app asks before it
  replaces your disk.
- **DOS**: Windows 3.x starts sooner, the card is read 32 KB at a time (by
  the folder disk and by hard disk images), **ELKS** (Linux for the 8086,
  your own image) boots, and closing the app gives all its memory back.
- **Amiga**: UAE's older extended ADF files (`UAE--ADF`) are read, and raw
  tracks kept over several turns no longer come out blank. The mouse
  buttons' names fit in French, Italian and Portuguese.
- **An app that fills a core no longer restarts the board**: the C6's
  link and the main loop were taken for dead when their tasks were only
  waiting for a turn.
- **A real mouse or keyboard reaches an app that asks for it as it opens**:
  the request was dropped, since the app was not in front yet. And while
  an app keeps the whole mouse, P4OS's arrow is not drawn over it, where
  it left black boxes.
- **ESP-IDF v5.5.7**, pinned, the same for the CI and for builds at home
  (`tools/idf-patches/pin.sh`, docs/BUILDING.md): the releases had been
  built with the CI's rolling v5.5 image, and the board's own builds with
  an older IDF. From v5.5.7 and the commits before it, for this board: the
  ESP32-P4's boot no longer trips on stale flash data in the L1 cache
  after the bootloader (`esp_mmu_map_init`), the DSI's clock on the rev
  1.3 chip, reads of the flash that could come back wrong while it is
  written with the code running from PSRAM, the PPA's and 2D-DMA's races,
  the P4's vector registers kept across task switches, `malloc()` no
  longer drains the internal RAM kept for DMA before going to PSRAM, every
  DMA stopped before a restart, the SD card's controller recovered after a
  failed transfer, and mbedtls' and the HTTP server's fixes. Measured at
  boot: 3.5 KB more internal RAM free than the IDF of the board's own
  builds, PSRAM the same within 64 KB.
- **mbedtls stays at 3.6.7**: v5.5.7's 3.6.8 makes Espressif's Zigbee
  library (a binary built on v5.5.6) fault in `crypto_secure_msg` as soon
  as the network runs; reported in espressif/esp-zigbee-sdk#957.
- **The SPI bus lock fix** (espressif/esp-idf#18527) is now in the
  releases too: only the builds at home had it.
- **The USB host's DMA buffers in PSRAM** (PSRAM first), which the older
  IDF did not allow (a CP2102 serial port read garbage): on v5.5.7 the same
  port reads clean and a pendrive reads at full speed, and about 12 KB more
  internal RAM stay free. P4OS's copy of the host library stays as it was:
  v5.5.7's changes to it brought that garbage back.
- **A board left alone rests**: standby and the lock screen went on
  redrawing what they covered 65 times a second, 38 % of a core for as long
  as the board was idle; now 1.2 %. The lock screen's hint breathes for 30
  seconds after it shows or is touched, and then stays still.
- **833 KB less firmware**, with nothing taken out: the fonts and the
  Programmer's flasher stubs are deflated in the flash, and each font is
  opened into PSRAM the first time it is used (1 to 15 ms). 24 % of the
  app's partition is free, up from 14.
- **2.2 MB more PSRAM free**, for every app: 12.9 MB with the board idle,
  up from 10.6, in one block of 12.3. The language keeps only its
  translations (163 KB, it held 932), the home screen's HD icons take three
  bytes a pixel, the tables of Photos, Zigbee, the portal's Programmer and
  others exist only while they are used, and the fonts close when a game or
  a big app opens.
- **Programmer**: a USB port with a long name ("usb0 Silicon Labs...") no
  longer pushes the Detect button off the screen.
- **Explorador, faster and sharper**: on the board a frame at the normal
  quality takes 9 to 13 % less, with the same picture, and the fine quality
  draws 640 x 360 (it was 512 x 288), 26 to 33 frames a second by the
  planet: the rover, the creatures, the instruments and the words have every
  pixel, the ground a column of every two.
- **Corsario and Planeo, with Explorador's engine work**: on the board a
  frame at the normal quality takes 34 ms in Corsario (it was 40) and 22 to
  28 in Planeo (29 to 37), with the same picture; Planeo draws only what a
  banked frame shows, and the smoke of Corsario's broadsides costs less.
  The fine quality of both is 640 x 360 (it was 512 x 288): 21-24 fps in
  Corsario, 22-27 in Planeo.
- **Bluetooth keyboards, mice and gamepads** for the board (Settings,
  Bluetooth, "Keyboards and mice"): up to three, Bluetooth LE, used
  everywhere a USB one is. They come back by themselves after sleeping and
  after a restart. docs/BLUETOOTH.md.
- **A crash at boot, gone**: esp_hosted wrote a task's handle in memory the
  task had already freed, and now and then the board restarted 3 s into the
  boot. Those tasks are created by P4OS now (docs/C6.md).
- **A quicker start.** The log's serial console held up whoever wrote to
  it, 87 us a character, at boot and in use: a thread of its own writes it
  now, and a crash or a restart still gets its last lines out. The apps
  scan opens Lua's and Python's modules once instead of twice, a crash dump
  is checked once instead of three times, and the bootloader's test of the
  PSRAM is gone.
- **PWM and CAN in the background**: a servo on a PCA9685 stopped when the
  PWM app was left; now every output and pattern goes on, evenly, with a
  glyph in the status bar, and can come back by itself when the board
  starts (off until asked for). A CAN recording goes on after a power cut
  or an update too, listening only, in a new file.
- **cJSON comes from Espressif's registry** (1.7.19, the same source), one
  step toward ESP-IDF 6; docs/IDF6.md has what that move would bring and cost.
- **Icons** for Mila Kart, Atari ST, Ramas and Agenda in both styles; the
  packs have 138 apps.
- **Python makes machine code**: `@micropython.native` and
  `@micropython.viper`, and native `.mpy` modules (rv32imc). A native loop
  still gives the core back and can be stopped. Needs this firmware.

## 0.41.0 — 2026-12-13

- **Linux** (`apps/linux`), a new app of the Store: a RISC-V computer
  emulated on the board (RV32IMA with Sv32 paging, after semu) that boots
  a real Linux 6.12 with an MMU to a root shell, with busybox, htop, `sl`
  and ascii-invaders. Its interpreter runs some 7.5 million instructions a
  second on the board; the prompt is up 7 s after power on, and closing
  the app keeps the whole machine on the card, back in 1.6 s. Linux has
  the board's network (DHCP, `ping`, `wget`; 10.0.2.2 is the board). The
  kernel and its 32 MB ext4 disk come as a pack of 7 MB; a newer pack's
  disk is offered in place of yours, which is kept as `rootfs.ext4.old`.
  In French, Italian and Portuguese too, and in both icon styles (the
  packs have 134 apps).
- **Fixed: closing a big app opened from a page other than the first
  could restart the board** (DOS or the Amiga, say): the home screen,
  let go for the app, was asked to scroll before it was made again.

## 0.40.1 — 2026-12-11

The DOS app, updated in the Store; the firmware is 0.40.0's.

- **Windows 3.0, 3.1 and 3.11 run in standard mode** (`WIN /S`): the 286
  has its protected mode now (descriptors, the four rings, gates, tasks,
  its exceptions, LOADALL), 1 to 4 MB of extended memory chosen in the menu,
  the A20 line, INT 15h's block moves and the AT's ways back to real mode
  that DOSX and HIMEM.SYS use. On the board Program Manager is up some 20 s
  after opening the app, and an idle Windows (which polls INT 2Fh 1689h
  instead of halting) leaves the core at 3 %. Windows is not in the app:
  you bring your own disks; `apps/dos/README.md` has how to install it.
- **The interpreter, four times faster on the board**: from 1.2 to about
  5 million instructions a second, a 286 at 40 MHz (one loop function,
  threaded dispatch, lazy flags for shifts and MUL, the rare paths out of
  the common one), measured on a busy loop with no waits.
- **Fixed: a file changed in place came back to the card as zeros** outside
  the bytes changed (the C: made from the card's folder emptied its copy
  before reading the rest from it). Windows' Setup hit it in USER.EXE; any
  program that rewrites part of a save file did too. In 0.40.0.

## 0.40.0 — 2026-12-10

Old computers and consoles, as apps of the Store, each tried on the board
(`docs/plan/RETRO.md`, `docs/plan/PRUEBAS-PLACA.md`). The ROMs that are
not free are in none of them: the person copies their own to the card.

- **Arduboy**: the little console's games (`.hex`) from the card, on a
  console drawn in the colours you choose, with palettes and screen
  effects for its 128x64 picture; at full speed on the board.
- **ZX Spectrum**: the 48K, the 128K, the +2 and the +2A/+3 (their ROMs
  come with it: Amstrad lets emulators give them away), tapes, snapshots
  and disks, its keyboard on the screen; 50 frames a second at half a core.
- **Commodore 64 and 128**: disks, tapes and cartridges, the 1541 exact or
  fast, the SID on the other core; the 128 with its 80 columns, the Z80
  and CP/M. The joystick on the screen can be hidden.
- **ScummVM**: LucasArts', Sierra's and Revolution's adventures, one
  engine loaded at a time; by finger, touchpad, mouse or joystick. The four
  games ScummVM may give away come as packs in the Store.
- **DOS**: a PC XT/AT (an 8088 or a 286, CGA/EGA/VGA, AdLib and Sound
  Blaster) booting FreeDOS, which it writes to the card. Its interpreter
  runs some 5 million instructions a second on the board, a 286 at 40 MHz.
- **TI-99/4A**: its cartridges and disks, with the person's ROMs.
- **Amiga**: an Amiga 500 with the person's Kickstart or the free AROS,
  floppies in DF0: and DF1:, the picture as a touchpad. "Frames drawn:
  automatic" draws every other picture while a heavy game would fall
  behind, so it always runs at its speed. A disk whose loader looks for a
  protected track the image lacks is said so.
- The seven in French, Italian and Portuguese (Amiga in German too), and
  in both icon styles: the packs have 133 apps each.

## 0.39.1 — 2026-12-09

- **CAS loads again.** 0.39.0's loader kept a place of the file's size for
  a big module's image, and CAS's image (5.55 MB, its .bss) is bigger than
  its file (5.4 MB): it was left out at boot. The place is now the image's
  size, read from the ELF's segments, and one size class above it, where
  the heap looks for it.
- **An app can say it is big** (`AOS_APP_FLAG_BIG`): the home screen and
  its HD icons are let go when it opens, without waiting for the system to
  see it take 3 MB. The Translator (an 11.3 MB model, which found 10.7 MB)
  and Vision say so; the Translator lets the wallpaper's photo go too.
- **The Translator reads out loud**: a speaker reads the translation in its
  language, and another what was typed (in the language detected, with
  "Detectar"); a second tap stops it. It uses the board's voices
  (`aos_hal_say`), parts of the system in the Store; with no voice for the
  translation's language its speaker does not show.

## 0.39.0 — 2026-12-09

- **Vision reads text on the board.** The detector exported here at
  512 x 384 (the same PP-OCRv6 model, 40 % faster than Espressif's 736 x
  736, and it reads as well), the frame read in place instead of copied,
  and the loader no longer cuts PSRAM's largest block in two when it opens
  a big module (the image's place is kept before the file is read). About
  1.2 s a frame with a webcam.
- **Monitor says what the memory holds.** Its Memory section has two new
  cards: the PSRAM by use (frame buffers, the system's code, fonts and
  variables, LVGL's drawing, the wallpaper's photos, the HD icons, the
  language, the card apps' code, the rest, free) and the internal RAM
  (IRAM code, variables, task stacks with the biggest named, the DMA
  reserve, small blocks, other blocks, free). `aos_hal_mem_book()`.
- **More PSRAM for the big apps.** Vision lets the wallpaper's photos go
  while it is in front (1.8 MB each, back on the way home), as Cameras in
  HD and Bastion did; any app can ask for it from the start
  (`aos_ui_wall_photo_spare`). Two frame buffers instead of three are an
  option (`fbs` = 2 in `/api/tune`): 1.8 MB more for everything, Doom the
  same at 35 fps, Monster Hop 20.8 -> 18.2. The default stays three.
- **A search in the Store**, on the board and on the portal's Store page:
  every word typed is looked for in each app's name and what it is, in
  every language the catalogue has ("ajedrez" finds Chess on a board in
  English), its file and its categories, without minding case or accents.
  With a chip on ("Updates") it searches among those.
- **The C6 no longer loses the radio at boot.** A board could boot with no
  Wi-Fi and restart itself at 38 s, most often on the first boot after an
  update (which opens every app) and now and then on plain restarts: the
  C6 left its first radio request unanswered while the P4 was busy
  booting. The Wi-Fi now starts once the boot is done (~2.5 s later than
  before); a build that made the failure happen on every boot was cured
  by it, and 7 boots in a row of the normal one were fine, the heaviest
  included (`docs/C6.md`). Also: the apps' cache goes with an update, and
  a lost interrupt of the C6's SDIO is found within 100 ms.
- **The board speaks** (`aos_hal_say()`, `docs/VOICE.md`): PicoTTS with
  its voices on the card (castellano, English, Deutsch, français, italiano;
  each one a part of the system in the Store),
  loaded when it first speaks and let go after 30 s. Charla reads answers
  out loud, and its microphone button sends what is said to a
  speech-to-text service (OpenAI, Groq, whisper on the LAN) and reads the
  answer. `/api/say` for trying it; `aos_hal_http_request_bin()` sends a
  binary body.
- **Vision reads text** (a sixth mode, Texto): PP-OCRv6 on the board finds
  the lines of a sign, a label or a page and reads them in reading order;
  each copies with a tap, and all of them are read out loud or sent to the
  Translator, which opens on them and translates from "Detectar". Its models
  are an extra pack, `vision_texto_p4.pak` (1.9 MB).
- **AI Chat** (Charla), a new app: a chat with language models over the
  network, Anthropic's and OpenAI's protocols, so also OpenRouter, Groq,
  Gemini, Mistral, DeepSeek and a model on a computer of the LAN (Ollama,
  LM Studio, llama.cpp). The answer is drawn as it is written and can be
  stopped; conversations stay on the card, keys in the board's preferences.
  Its portal page loads keys and services from a computer
  (`apps/charla/README.md`). Needs this firmware.
- **HTTP read while it arrives**: `aos_hal_http_request_stream()` and
  `aos_hal_http_read()` give an app the body of a long answer (server-sent
  events, dechunked) as it comes, with up to five minutes for the first
  byte; releasing it closes the connection. `tools/fake_llm.py` is a fake
  LLM service for both protocols.
- **AirPlay to receivers that ask for encryption** (`et=1`: an AirPort
  Express and receivers of its time): the board sends them its sound in
  AES with the key under RSA, as iTunes did. Those that ask only for
  FairPlay or MFi stay greyed out (`docs/NETWORK-AUDIO.md`).
- **USB hubs and both ports at once**: a keyboard on 21/23 and a hub with a
  pendrive and a webcam on 25/27, all plugged in at boot, could panic the
  USB host three different ways and roll a new firmware back. There is one
  enumerator; a hub's ports now wait their turn as the root ports did, and
  the three places it fell tolerate the case too (`components/usb/P4OS.md`).
- **The icon packs** (3D toy and Line) with AI Chat: 126 apps each. AI
  Chat, Monitor's memory cards and Vision's text mode in Portuguese,
  French and Italian too.
- `docs/USB.md`: why a transaction translator cannot be added to
  ESP-IDF's host (its descriptor DMA cannot do split transactions), and how
  to wire slow and fast devices meanwhile.

## 0.38.0 — 2026-12-07

Three apps for the workbench, a new game, the board's sound on network
speakers, a setup assistant, hubs on the USB host that say what they have,
a firmware 650 KB smaller and a clock widget in five faces.

- **ADB** (new, `apps/adb`): Android phones and tablets from the board,
  over USB or Wi-Fi, by ADB and fastboot: their details (model, Android,
  battery, storage, screen), a live logcat with filters, a shell, their
  files and apps, a screenshot saved to the card, and fastboot to flash
  bootloader images. The board's ADB key is made once and kept, so a device
  that allowed it is not asked again. Tried with an RK3566 tablet.
- **Analizador USB** (new, `apps/analizador_usb`, "USB analyser"): what is
  plugged into the board's USB host, hubs and all, its descriptors
  explained field by field, a HID device's reports live, control requests
  written by hand, and the bulk speed of a test device. A device the
  system holds (a keyboard, a pendrive) is seen without opening it, and a
  system keyboard's or mouse's reports live through the driver's copy;
  each device's serial number and what it draws from its hub; each hub
  with its ports, its supply and what it has; and a device the board
  refused behind a hub, with what to do. Tried with a keyboard, an iPhone,
  a gamepad and a powered 7-port hub.
- **Central MQTT** (new, `apps/mqttx`, "MQTT hub"): an MQTT explorer with a
  broker of the board's own; the devices at home connect to it, and a
  bridge carries their messages to and from Home Assistant's broker or
  another one. The topics as a tree, their values and history, publish by
  hand.
- **Explorador** (new, `apps/rover`, "Explorer"): an armed rover on five
  planets the board draws live in 3D (Rust, Frost, Spore, Ember, Prism):
  little martians in silver suits, robots, giant spiders and saucers; hunts,
  patrols, escorts, rescues, defences and a boss on each planet, 25
  missions and a free mode; a garage for its engine, armour, weapons and
  paint. Two sticks on the screen, or a gamepad. 26-30 fps on the board.
  No pack.
- **Corsario** (Piratas) faster on the board: 17-20 fps became 22-28; its
  triangles sorted by radix instead of insertion, no libm sines in a frame,
  the instruments drawn by both cores, and samples that cannot show skipped.
- **The icon packs** (3D toy and Line) have the four new apps: 125 in all.
- **All four new apps** in English, German, French, Italian and Portuguese,
  with their Store cards in the five too.
- **More connections for the apps**: 16 TCP and UDP handles instead of 10
  (`aos_hal_tcp_*`, `aos_hal_udp_*`), for a network speaker, the MQTT
  broker's clients and the rest at once.
- **A setup assistant** for a new board: the language (the six, a pack the
  card lacks fetched from the Store once there is network), a test of the
  touch on five targets that works out a correction when touches land off,
  and two fingers at once, the Wi-Fi, the time zone and the board's name, a
  short guide to the gestures and the portal, and the apps by theme from
  the Store (icons, a dozen games, the workshop, the house and the network,
  everyday things, making things), installed in the background. A board
  that is updated never sees it; Settings, About, "Asistente de inicio"
  opens it again.
- **The Control Centre**: a long title no longer runs into the artist on
  the now-playing tile, and "Grabar" there says Record, not Write, in
  English (the Programador's keeps its own).

- **Hubs on the USB host**: plugging one in no longer restarts the board
  (a hub that dropped off while being set up hit an assert in ESP-IDF's
  hub driver), and one failed transfer no longer gives a hub up until it is
  unplugged (tried again, up to three in a row). The hubs show in Settings,
  USB, and in `/api/usb`, with their ports and their supply. A keyboard,
  mouse or pad behind a USB 2.0 hub on 25/27 cannot work, as it needs a
  transaction translator ESP-IDF's host does not have (on 21/23 it does
  work): Settings, the USB analyser and `/api/usb` now say so, where it
  used to be simply missing (`docs/USB.md`; doing the translator ourselves
  is `docs/plan/USB-TT.md`).
- For the apps, USB: a device's descriptors as the host read them
  (`aos_hal_usb_descriptors`), its serial number and its hub's
  (`aos_hal_usb_device_detail`), a copy of the HID driver's reports
  (`aos_hal_usb_hid_watch`), and the devices refused behind a hub
  (`aos_hal_usb_refused`).

- **The Store's names in the board's language**: 28 apps (Explorer,
  Corsair, Billiards, Table Football, Flights, Translator...) showed their
  Spanish name in the Store in every language, while the home screen had
  them translated; the catalogue now takes the same names.
- **The Store installs several times faster**: each file of a package was
  checked against every other package's receipt, reading and parsing all of
  them (about a hundred) once per file: 5 s for Billar's 6 files, 12 s for
  the Serial Plotter's 12, on the board. They are read once per install
  now; and after an install of an app a catalogue lists, only its own state
  is read again, not the catalogue and every receipt (2.7 s more each).
  Each install leaves one line in the log with where its time went.
- **A crash says why, even when its dump cannot**: the panic's reason, the
  registers and the code addresses on the stack go to the log that a
  restart keeps (the panic handler printed them only to the serial port),
  and the next boot copies that log to the card, `/crash/`, next to the
  core dump. `tools/coredump.sh` names each address.

- **The board's sound on a network speaker**: AirPlay (the receivers that
  take it unencrypted), Google Cast and DLNA (Sonos, Denon, Yamaha, many
  TVs), found on their own and chosen from a picker on the Control Centre's
  now-playing tile, like the iPhone's. The whole mix goes, a second or two
  late, in stereo at 44.1 kHz: the music and the radio straight from the
  decoder, a 44.1 kHz file untouched. If the speaker drops it, the sound
  comes back to the board.
- **The firmware is 650 KB smaller**: built for size (`-Os`) but for the
  drawing, the HAL, PNG and the link to the radio chip, which stay at -O2.
  Nothing measured on the board got slower (boot, redraws, the card, TLS),
  and the flash has 16 % free instead of 9 %, with all of this release in.
- **The clock widget in five faces and as a strip**: digital, analogue,
  flip cards, with seconds, and a calendar's sheet, chosen in its sheet in
  the home screen's edit mode (or on the portal's Home page), in a new 4 x 1
  size as well as the others.

## 0.37.0 — 2026-11-30

Five new games, standby, apps' own notifications, voice messages and
stickers in Mensajes, and the games' sound no longer breaking.

- **Golfito** (new, `apps/golfito`): mini golf in six worlds, each with its
  own colours, walls, hazards and life around it: Coconut Bay, Candy
  Kingdom, Jade Temple, Orbit Nine, Midnight Fair and Deep Reef. 36 holes
  with windmills, turnstiles, pendulums, tunnels, bridges, magnets,
  portals, ramps, water, sand and ice, every par checked by a shot finder;
  pulled back like a slingshot, 1 to 4 players taking turns. A hole is
  painted on a thread of its own while a bar fills, and a frame redraws
  only what moves. No pack.
- **Puentes** (new, `apps/puentes`, "Bridges"): build a bridge of beams,
  steel, cables and road over a gap within a budget, and watch a truck,
  cars, a train or a ship (drawbridges) find out whether it holds; beams
  coloured by their stress, which bend and snap. 30 levels in five places,
  snow and wind; every one checked passable for three stars. XPBD physics
  on a thread of its own. No pack.
- **Ruedas** (new, from AmoledOS, remade): wheels of coloured beads that
  share a slot where they cross; 36 levels in seven layouts, each with the
  least moves found by a solver.
- **Cauce** (new, from AmoledOS, remade, "Runnel"): a sliding puzzle in a
  wooden box, a groove to lay from the entry to the hole for a steel ball;
  48 levels with their least moves.
- **Gecko** (new, from AmoledOS, remade): an endless runner over the
  jungle, a temple, the desert and a glacier, three lanes, logs, beams and
  corners. Its art is a pack the Store installs with it (3.7 MB); two
  worlds in memory at a time, about 35 fps on the board.
- **The icon packs** (3D toy and Line) have the six new apps: 121 in all.
- **The games' wins without stutter**: Ruedas', Cauce's and Parejas'
  results set a style to the same value every frame, which redrew the
  whole screen at 5 frames a second on the board; now 34-37.
- **All five new games** in English, German, French, Italian and
  Portuguese, with their Store cards in the five too.

- **Standby** (Settings, Display): left alone, instead of switching off,
  the screen becomes a big clock to see from across the room, lying down
  (the clock on the left, the widgets on the right) or standing (the clock
  above, the widgets under it): the clock alone, with the lock screen's
  widgets, or over its photo. From 22 to 7 it turns red and dim. It comes
  when the screen would go off, never over a game or a video; a touch ends
  it, and with a code the lock screen is under it. "Try it now" in
  Settings, and `standby` in the simulator's scripts. Its brightness is
  held for the while (`aos_hal_brightness_hold`), never saved over yours.
- **Games' sound pulled by the system** (`aos_hal_snd_open`): a thread of
  the system's keeps the speaker fed from the app's `fill()`, above LVGL and
  on the other core, so a slow frame no longer breaks the sound (Ruedas'
  and Cauce's fanfares came out in pieces over a results screen at 5 fps,
  fixed in the games themselves too). A module unloaded with its sound
  open loses it first. `tests/snd_host`; `docs/APPS-P4.md`.
- **Mensajes draws stickers**: static WebP stickers as pictures, with
  their transparency, bigger when touched; animated ones show their
  thumbnail. libwebp's decoder inside the app (+76 KB).
- **Mensajes plays voice messages** (Telegram's Ogg Opus): play and pause
  with its progress on the message, downloaded first when it is not yet;
  stopped on leaving the chat. libopus's decoder (BSD-3, fixed point) goes
  inside the app (+116 KB), nothing in the firmware.
- **Mensajes, Correo, Malla and Cielo** use the apps' own notifications:
  touching one opens the chat, the mail or the inbox, the channel, the
  satellite of the pass; one per chat or account, replaced by the next and
  withdrawn once read.
- **An app in two categories of the Store**: `"cat": ["programar",
  "juegos"]` in its `store.json`. The first stays its own (the App
  Library's, and all an older firmware reads); the Store shows it under
  both, on the board and in the portal. **Tortuga** is the first, in
  Programming and in Games.
- **For the apps that speak a protocol of their own**: `aos_tls_starttls`
  (TLS on a connection that spoke in the clear first: IMAP on 143, SMTP
  on 587; the same verification, and closed on failure, never on in the
  clear), the server's certificate after connecting (`aos_tls_peer_cert`,
  `aos_tls_peer_not_after`, for watching certificates expire, TLS 1.3
  too), and one ping (`aos_hal_ping`: ICMP, or a TCP connect where there
  is none). A test on the Mac against `tools/fake_mail.py`,
  `tests/tls_host`.
- **Card apps no longer stay in the background for nothing.** Leaving one,
  the automatic mode (Settings, Developer) closes it unless it has
  something under way: its code and its memory are pieces of PSRAM, and
  every app kept for nothing fragments it for the next one. The system's
  own small apps (Settings, Files) are still kept, and so are the apps with
  work to do: Datalog logging, Grabador watching, Mensajes and Correo
  waiting for messages, Estado watching the house. Five apps now ask for
  the background only while they need it: **Bolsa** with an alert armed,
  **Cartero** with a run or a request under way, **Impresoras 3D** while a
  machine prints, **Bluetooth LE** while it logs to CSV or publishes to
  MQTT, the **Serial Plotter** while it reads a port.
- **Apps have notifications of their own** (`aos_ui_notify`, `aos_ui.h`):
  under the app's name, through the same policy as the phone's (do not
  disturb, the categories, the sound), into the same banner, centre and
  lock screen, and **touching one opens the app on what it is about** (a
  chat, a mail), and takes it off the list. A key of the app's own makes a
  new one take the old one's place, or withdraws it. Mensajes, Malla,
  Correo and Cielo used the providers' internal door until now. The
  simulator's scripts have `notify <app> <arg> <title>`.
- **358 KB of the firmware's flash back** (it had 5% free, now 9%): the
  English the firmware carries for a board with no card goes compressed
  (230 KB of text, 87 KB in the flash), inflated into PSRAM with the
  decompressor in the P4's ROM; and **German comes only from the Store**,
  like Portuguese, French and Italian. A board left in German with no
  German on its card shows English until the pack is there, and keeps
  German as its choice. `tools/gen_lang.py embed en`;
  `docs/plan/FLASH.md` has what fills the flash and what else could go.
- **An app's texts in the board's language from behind too**: a toast or a
  notice an app made while another one was in front was looked up in the
  front app's catalogue, which does not have it, and came out in Spanish
  (Infrarrojo's GPIO error, the end of a run in Cartero, the messages
  Infrarrojo leaves for its portal page). `_()` now finds the catalogue of
  the app whose code asks: `aos_dynapp` knows where each module's code is
  (`aos_i18n_set_owner`). The firmware's own code keeps the front app's
  catalogue, then the system's. A test on the Mac, `tests/i18n_host`.

## 0.36.0 — 2026-11-28

Four new games, accessibility, and the Zigbee devices and the board itself
in Home Assistant.

- **Parejas** (new, `apps/memotest`, "Pairs"): the memory game. Cards
  that turn over in 3D with their shadow and sound, six boards from 4×3 to
  6×6 and five themes drawn by the game, each with its back; alone against
  the clock or counting tries (records and stars), two on the same screen,
  or against the board at four levels of memory, from Dreamy to Flawless.
- **Lumbre** (new, `apps/lumbre`): a turn-based roguelike in
  high-resolution pixel art. A well of twelve floors made from the run's
  seed (crypt, mushroom caves, flooded ruins, the forge), where you see what
  is lit and remember the rest in blue; four heroes with two skills each,
  fourteen monsters, four bosses, unidentified potions and scrolls, cinders
  that buy heroes and upgrades at the camp, and a daily run. Its art is a
  pack the Store installs with it (`lumbre_p4.pak`).
- **Billar** (new, `apps/billar`, "Billiards"): 8-ball, 9-ball and three
  cushions in 3D, upright. Rolling, sliding and spinning balls, spin chosen
  on the cue ball, the cue pulled back in a slot, a camera that turns round
  the table; the board at four levels working out its shots with the same
  physics, two on one screen, and practice with eleven set-up shots. No
  pack: the table, the room and the sounds are made by the app.
- **Corsario** (new, `apps/piratas`, "Corsair"): a pirate ship among
  islands drawn live in 3D on Planeo's engine, with a sea of moving waves.
  Five worlds with their weather (the Caribbean at noon, a volcano at dusk,
  fog and ghost ships by moonlight, a storm, the ice of the north), four
  missions in each (buoys, smuggling past the navy, races, an escorted
  convoy), sailing by the wind, broadsides, a shipyard and a free voyage
  with ports. Lying down; no pack.
- **The four games in five languages**, and English and German reviewed
  (two German sentences said the opposite).
- **Names and errors in the board's language that came in Spanish**:
  Luces' fixture types and channel words, the GPIO sensors' names (Flow,
  Rain, Pulses...) in Modules, Datalog and the portal, Ethernet's errors
  ("no W5500 answers on the port"), and the errors Cartero and Infrarrojo
  make in their worker threads. What is stored stays as it was. Pato
  goma's texts in German, French, Italian and Portuguese too.
- **Accessibility** (Settings, Accessibility): **larger text** in two
  steps for the whole system and the apps (at the next restart), **more
  contrast** (lighter secondary text, the shell's glass nearly solid),
  **reduce motion** (no zoom opening an app, no wiggle in edit mode, no
  sliding panels), **flash alerts** (the screen flashes for a notification
  or an alarm) and a **floating button** over everything, dragged anywhere,
  with Home, Back, Control centre, Notifications, Screenshot and Lock.
  Bold text comes later, as a fonts pack on the card (the firmware has no
  room for it).
- **MQTT: a last will for Home Assistant.** With the Zigbee bridge or the
  board as a device on, the session carries a will on `p4os/<name>/status`
  ("offline", retained) and publishes "online" when it connects; every
  entity uses it, so Home Assistant marks them unavailable when the board
  goes. `tools/fake_mqtt.py` now delivers wills too.
- **The board itself in Home Assistant over MQTT**: CPU, chip temperature,
  memory, Wi-Fi, the card's free space, uptime, firmware and the last
  reset's reason as sensors, and a restart button, with the discovery. A
  switch in the MQTT app and on the portal's MQTT page (`docs/MQTT.md`).
- **Zigbee: the network's frame counter kept across restarts.** After a
  morning of restarts the board came back with its outgoing NWK frame
  counter below what the devices last took, and they dropped everything it
  sent as replays (a two-relay module ignored every command for seven
  minutes, "not delivered" each time, while the board heard it). It is now
  kept in the preferences every 1024 frames, and the board starts 16384
  above the last kept.
- **Zigbee devices in Home Assistant over MQTT**: the devices of the
  board's own network published on the MQTT broker at home the way
  Zigbee2MQTT does it, with Home Assistant's discovery, so they appear
  there by themselves: sensors (Tuya datapoints included, with their units
  and classes), outputs as switches and dimmers as lights, which Home
  Assistant drives back. A switch in the Zigbee app's My network and a
  card on the portal's Zigbee page; the broker is the MQTT app's
  (`docs/MQTT.md`). The MQTT service lets other code hear each message
  (`aos_mqtt_add_handler`).
- **Zigbee's link to the C6 no longer loses spinel frames quietly**, which
  is what could stop the whole board, and on an update's first boot undo
  the update. The stack talks to the C6's radio through a loopback socket
  and the C6 link: a full queue on either side dropped a piece of a frame
  without a word, and an answer the stack never got was, two seconds later,
  "the radio failed" and a reset of it; a reset whose answer was lost too
  ended in an abort (seen on the first boot after the update to 0.35.1,
  while the devices announced themselves again). Both ways now wait for
  room, what came late or was lost is counted and said in the log, and if
  the radio still does not come back from its reset, Zigbee stops with a
  notification saying so instead of the board restarting.

## 0.35.1 — 2026-11-27

The Store no longer runs out of downloads after an app's page.

- **The Store kept its downloads taken after an app's page**: leaving a
  page while its pictures came held both download slots for good, and
  every install or replacement after it failed with "could not start the
  download (-2)", and another page's pictures never came. The pictures'
  slots that ended are now given back at once, and an install takes the
  slot of one still coming. A test in `tests/store_fw_host` for it, and the
  service builds there again (it had come to need LVGL's headers).

## 0.35.0 — 2026-11-27

Eight new apps, a Telegram bot of the board's own, the phone as a gamepad,
the App Library and widgets on the lock screen.

- **Marcador** (new, `apps/marcador`): a scorekeeper with seven ways of
  keeping the score, each drawn and sounding like the real thing: matches
  on green baize for truco (squares of five, "malas" and "buenas"), beans
  dragged across a wooden table, a mechanical tally counter with its
  rolling digits, a stadium scoreboard with lamps and a horn, a
  table-tennis flip card (padel and tennis too), an abacus and a
  chalkboard; players, undo, the game's history and a portal page. All of
  it drawn and synthesised by the app: no packs.
- **Botonera** (new, `apps/botonera`): a soundboard of big buttons for the
  card's WAV and MP3, several at once, looping or not, each with its own
  volume; pages, editing, recording a new sound with the microphone, and a
  portal page to upload sounds and play them from the phone.
- **Visión** (new, `apps/vision`): a USB webcam that sees, on the board
  itself with Espressif's esp-dl: faces, people, the 80 kinds of thing of
  COCO, hands and their gesture, and QR and EAN/UPC codes. Boxes with their
  names on the live picture, a sound and a note when something appears, a
  photo with the boxes, and its portal page. The models come in packs: the
  faces, people and codes (0.6 MB) with the app, COCO (3 MB) and the hands
  (1.5 MB) as extras. Measured on the board: faces at about 20 frames a
  second, people at 10.
- **Malla** (new, `apps/malla`, GPL-3.0): a Meshtastic client over USB,
  TCP or Bluetooth (with the node's PIN): the channels' chats and direct
  messages with their receipts, the nodes, the map, telemetry with graphs,
  traceroute, and the node's settings, channels and their QR code.
- **Mensajes** (new, `apps/mensajes`): Telegram with your own account, by
  MTProto 2.0 written in C, with no server in the middle: signing in with
  the number, the code and the two-step password, the chats, and sending
  and receiving. Its portal page.
- **Correo** (new, `apps/correo`): mail over IMAP and SMTP, several
  accounts set up by themselves (Gmail, Outlook, iCloud, Fastmail, Yahoo,
  or by hand) with a word on each one's app password, a unified inbox,
  threads and folders. Its portal page.
- **Cielo** (new, `apps/cielo`): tonight's sky from where the board is, as
  a dome or towards the horizon, dragged and pinched, turning with the
  Earth; each object's card (magnitude, distance, rising, culminating,
  setting) and a night mode.
- **Grabador** (new, `apps/grabador`): a USB webcam as a security camera.
  It records an H.264 MP4 when something moves, from a few seconds before,
  with zones, hours, sensitivity and a space limit; a note through the
  Telegram bot; an IP camera over RTSP for Frigate, VLC or Cámaras; its page
  in the portal with the camera live and the recordings to download. Armed,
  it starts with the board.
- **Video plays MP4 with H.264** (Grabador's recordings, and any
  Constrained Baseline MP4), and another app can open a file in it.
- **The phone as a pad** (`docs/GAMEPAD.md`): the portal's new Mando page
  is a stick and A, B, L, R and Start; the board reads it as one more pad,
  so a phone can be the second player of the two-player games with no
  change to them. Over a WebSocket, the portal's first.
- **H.264 for the apps** (`aos_hal_h264_enc_*`): the board's hardware
  encoder, for an app that records or streams (the security recorder, an
  RTSP camera). Libx264 in the simulator. The screen recording and an app
  take turns with it.
- **The status bar shows the Zigbee radio and the bot**, next to the apps'
  own glyphs (Datalog logging, a printer printing), through the same
  `aos_ui_status_icon_set`: Zigbee green with the board's network up,
  orange while it is open for devices to join, purple while emulating a
  device (paler while it looks for a network), grey starting, red if it
  could not start, cyan scanning or sniffing; the bot's robot blue online,
  grey connecting, orange with a problem. Up to six glyphs instead of four.
- **Infrarrojo finds the remote with several buttons and one kind**: up to
  four buttons of one remote searched together, televisions, air
  conditioners, fans or lights, each result tried or added with a tap, on
  the board and from the portal's page.
- **The board's Telegram bot** (`docs/BOT.md`): a bot of your own (made
  with Telegram's BotFather) through which the board answers in a chat —
  its state, a screenshot, the Zigbee devices with buttons, the IR codes kept with a
  Zigbee blaster, a notice on its screen — and rules that send a message or
  a screenshot, or switch a Zigbee device or send an IR code, when a device
  changes, at an hour, when the board starts or when a notification
  arrives. Only chats linked with a code the board shows can use it. The
  Bot app and the portal's Bot page set it up; apps can send through it
  (`aos_bot_send`). Nothing of it is in memory until it is switched on.
- **Bluetooth: the apps' GATT client pairs with a PIN** (`docs/BLUETOOTH.md`,
  "Pairing with a device"), for Meshtastic nodes and other devices that keep
  their characteristics behind encryption. Six bonds instead of three;
  Settings' "forget" leaves the devices' keys alone.
- **The App Library**, the home screen's last page: every app on the
  board, those taken off the home screen too, in the Store's categories
  (games, sound and picture, network, workshop, create, programming,
  utilities, system), a card each with its first three apps big and the
  rest as a cluster that opens the whole category; a search pill on top.
  Its icons are made only while the page is on screen.
- **Widgets on the lock screen**, under the date, up to three, chosen in
  Settings, Lock screen: the next alarm, the sensors (the first two
  quantities, as the home screen's card picks them) and the Zigbee network
  with its devices, in the status bar's colours. Each shows only when it
  has something to say; services register more with
  `aos_ui_register_lock_widget()`.
- **The portal shows the icon pack's icons**: the Inicio page draws the
  same pictures the screen does (`/api/apps/icon_hd`, the pack's QOI
  decoded in the browser), and the old drawings without a pack.
- **A boot mark**: a chip that pops in with its pins lighting up one by one
  and the name closing in, over the real progress bar.
- **Archivos opens .mp4 and .avi in Video**, as it opens pictures in
  Fotos; without Video on the card, it says it is in the Store.
- **The home screen's badges** (the Store's updates, unread messages) no
  longer lose their top: they started 6 px above the icon's cell, which
  clips them.
- **Both icon packs (3D toy and Line) have the new apps** (Grabador,
  Malla, Mensajes, Correo, Cielo, Bot, Marcador, Botonera), now 112 apps
  each.
- Tortuga repaints where the turtle was (bits of it stayed on the board).
- Tanques: a back button to the title on the story and the free battle.
- Cielo no longer hangs the board while it works out the passes.

## 0.34.2 — 2026-11-26

The icon packs with Vision, and a warning about the C6's firmware.

- **Both icon packs (3D toy and Line) have Vision's icon**, now 104 apps
  each; the Store offers them as an update of the System parts.
- **Installing the C6's firmware warns about other firmware on the board**
  (issue #2): P4OS's C6 firmware is esp_hosted 3.0.9, and a host older than
  esp_hosted 3 cannot talk to it, so bmorcelli's Launcher, Arduino sketches
  and demos built on 2.x find no Wi-Fi after it. Settings, Update says so
  next to "Install on the C6", and so does the Store's entry; `docs/C6.md`,
  "Other firmware on the board", has the table and the way back from P4OS
  (a 2.x image, which P4OS's 3.x host still talks to).

## 0.34.1 — 2026-11-25

Memory for the big apps, and Planeo's worlds.

- **Planeo made an empty world** ("making the world" for ever) when the
  board's PSRAM was in pieces: it took 7.3 MB at the start and only when
  making the world asked for 3.5 MB more, a 2 MB block among them, which
  did not fit with 15.8 MB free but the largest block 11.5 MB. The first
  world's buffers are now taken at the start, the biggest first, and let
  go once the world is made (the peak stays the same). On the board:
  three worlds in a row, 36 fps. **Free flight has every world from the
  start**; the missions still open them with stars.
- **The board learns what each big app takes** (the most PSRAM it took
  while in front, for those of 3 MB or more) and, opening one with less
  free than that, closes first the apps waiting in the background that are
  not busy (playing, recording, serving the portal, downloading), as it
  does for a game.
- **The Store's list draws an app's icon only near the screen**, and lets
  go of the rest: with an icon pack, "Everything" held 3.3 MB of PSRAM, and
  now 1.8 MB.
- The README tells about Zigbee, with pictures.

## 0.34.0 — 2026-11-25

The board becomes a Zigbee hub, a test bench and a fake device, and the home
screen gets drawn icons. **Zigbee needs a new firmware in the ESP32-C6**
(3.0.9-154.15): Store, System, The radio's firmware (C6); then Settings,
Update, Install on the C6 (about 15 s without Wi-Fi, the board restarts by
itself). The release notes have the steps in detail.

- **Zigbee, the board's own network** (the Zigbee app's tab My network).
  Espressif's Zigbee stack runs on the P4 with the C6 as its radio
  (OpenThread's RCP, its spinel over esp_hosted's peer_data), and forms a
  network on channel 26. Devices join with "Add devices", or with "Add
  Zigbee 3.0" for one that blinks and never finishes (the link key exchange
  required, the board alone open). Each one shows what it is (Basic, and
  for 1,400 Tuya devices a table from Zigbee2MQTT's definitions, a System
  part), what it measures, its datapoints by name, its events and every
  attribute it said; outputs switch with a tap, dimmers, covers and colour
  temperature have sliders, thermostats, locks and fans their controls. A
  device can have a name of your own; the list is kept, and one that is
  off shows as "no news". Tried on the board with door, water, motion and
  temperature sensors, a two-relay Tuya module, a dimmer and an IR blaster.
- **Tuya IR blasters** (TS1201, "Zosung"): learn a code from any remote,
  keep it with a name (on the card), send it with a tap, from the screen or
  the portal. The Infrarrojo app can send and learn through a blaster
  instead of the board's LED, so its remotes, air conditioners and SmartIR's
  library go out through it.
- **Emulate** (a new tab): the board joins someone else's Zigbee network
  (Home Assistant's, ZHA or Zigbee2MQTT) as a router posing as a light and a
  temperature, humidity and battery sensor, and logs in words every request
  of the coordinator. Its network is kept apart from the board's own (the
  stack's NVS namespace "zbemu"); a restart goes back to it by itself, and
  "Back to My network" brings the board's own back. Tried against
  Zigbee2MQTT with a Sonoff ZBDongle-E.
- **The portal's Zigbee page** has My network and Emulate, to drive the
  devices from a phone; `/api/154` and its `zb*` and `zbemu` requests.
- **The C6's firmware 3.0.9-154.15** (`c6.bin`, a System part): the
  802.15.4 radio able to carry a Zigbee network (the energy scan in short
  measures, Wi-Fi coexistence, the loop woken on each request). It fits the
  factory's slots.
- **Drawn icons**: two packs as System parts, 3D toy and Line, 103 apps
  each, for the home screen, the dock, the folders, the Store and the
  portal; Settings, Wallpaper, Icons, where "The usual ones" go back. While
  a full-screen game runs the home screen lets go of its icons and the apps
  waiting in the background close: Planeo opens with 15.8 MB of PSRAM free
  with the toy pack, against 16.1 MB without.
- **The boot hang after an OTA** ("no card, no Wi-Fi"): the microSD and the
  C6 share the P4's one SDMMC controller, and a restart in the middle of a
  card write left the card stuck. The card is unmounted before any restart
  and runs at 20 MHz, and it is mounted before the C6's link starts.
- **Store:** "Update all" under Updates, on the board and in the portal; a
  part of the system may write `zigbee/*.txt`.
- A row of the portal with a long value wraps on a phone instead of
  overlapping its label.

## 0.33.0 — 2026-11-24

Nine new apps, three new languages, and a Terminal that reads multimeters.

- **Nine new apps in the Store**, from the card:
  - **Planeo** (Glide): a light plane over worlds the board draws live in
    3D, made afresh each time (islands, canyons, snow, a volcano, a city),
    with rings against the clock, races, deliveries and free flight. About
    30 fps on the board at 426×240, scaled to the screen by the PPA.
  - **DJ**: two decks that play MP3, WAV and FLAC from the card, platters
    to scratch with the fingers, pitch, cues, loops, tempo and beat
    detection with SYNC, a three-band EQ, filter and effects per deck, and
    the mix recorded to WAV. On the board two decks with effects take a
    quarter of a core.
  - **Vitral**: pieces of coloured glass of three and five squares fall in a
    lead window twelve wide; a row of one colour is a stained glass worth
    triple. Marathon, against the clock, thirty puzzle windows and two
    players on one screen.
  - **Fusión** (Fusion): numbered tiles that slide and fuse, on boards of
    3×3 to 6×6, with classic goals, against the clock, fixed blocks and two
    players passing the board; four themes and achievements.
  - **Deriva**: rocks in space in neon vectors: a ship with inertia, rocks
    that split, enemies, bosses and powers; a campaign of twelve sectors with
    a workshop between them, an endless arcade, alone or for two.
  - **Tanques** (Tanks): turn-based battles of toy tanks in 3D: drive from
    above, aim from the turret, fire. Six tanks to upgrade and paint, twenty
    weapons, a story and free battles on generated maps, against the board
    or two people. Two optional packs, Misión a la Luna and Día de playa,
    each with its tank, weapon, modes and missions.
  - **Tortuga** (Turtle): learn to program by guiding a turtle with blocks,
    a Logo of its own or Lua, through nine worlds of 47 levels.
  - **Monitor serie** (Serial Plotter): plots live what comes in on a serial
    port, on the Terminal's channels; profiles for meters.
  - **Mi casa** (Home Status): the services at home, up or down,
    with latency, availability and notices.
- **Brazilian Portuguese, French and Italian**, the whole system, the portal
  and every app, as System parts in the Store. **They were translated with
  no native speaker reviewing them and may have mistakes: if you find a bad
  translation, please report it as an issue so we can fix it.** Since every
  app's package carries its languages, almost every app shows an update in
  the Store this time (about 20 MB, once). A language the Store installs
  gets its own name in Settings without its meta.txt. The monospaced font
  (Terminal, Notes, code) gains Latin Extended-A and the typographic quotes,
  and the big sizes the French oe; Tortuga plays with the English keywords
  in every language but Spanish (German and the three new ones).
- **The Terminal talks to multimeters.** Its speed is a button that opens
  the connection's sheet: 300 to 2000000 baud in the list and any other
  typed in (50 to 5000000), 5 to 8 data bits, parity and stop bits (7E1,
  8O2...), and on a USB adapter whether DTR and RTS are up - the optical
  cables of many multimeters are powered by DTR with RTS off. The same in
  the portal's Terminal and in `POST /api/serial/start` (`frame`, `dtr`,
  `rts`). Before, it started at 9600 and was always 8N1. For apps:
  `aos_io_uart_set_frame` and `aos_hal_usb_serial_set_frame` take the data
  bits too, and a change of speed on a USB port no longer puts its frame
  back to 8N1. Tried on the board with a WH5000 multimeter on its USB
  cable (a CP2102) at 2400 8N1.

## 0.32.1 — 2026-11-22

One fix to the firmware; no app changed.

- **"Get" tapped while an app's pictures were still coming failed.** The
  Store's page downloads an app's four pictures as it opens, and they took
  every download there is: the install could not start and said so, and
  worked at the second tap. Seen on the board with Air Hockey and Office,
  updating to 0.32.0. The Store now waits for a download to be free
  (up to twenty seconds). `tests/store_fw_host` has the case: it fails
  without the wait, as the board did, and passes with it.

## 0.32.0 — 2026-11-22

Four new apps: an office suite, a translator with no network, a studio to
play live and air hockey. A board on 0.31.0 takes the firmware first
(Settings → Update), then the apps (Store → Updates): Estudio and Vuelos
with adsb.lol need this firmware.

- **Four new apps in the Store**, from the card (Studio needs this
  firmware; the other three, none):
  - **Hockey de mesa** (Air Hockey): air hockey in 3D, upright, against the
    board at four levels or two at once, a finger each in their half; the
    puck's path is swept, so a fast mallet never lets it through. The bar
    table comes with it; neon and ice are optional packs. 62 fps on the
    board through a whole match.
  - **Traductor** (Translator): translates text **with no network**, on the
    board, with optional language packs (Spanish, Portuguese, Italian,
    French and German, each paired with English, ~45-60 MB each): small
    neural models from Firefox Translations run by the app's own engine,
    and a dictionary for single words. Online, MyMemory or a
    LibreTranslate of your own. On the board: a second for a short
    sentence, 4.3 s for one of thirty words, 1.5 s more the first time;
    all its memory back when it closes.
  - **Oficina** (Office): documents, spreadsheets, presentations and
    texts on the board.
    - **Edits** docx and odt (headings, formatting, lists, tables,
      pictures, footnotes), xlsx, ods and csv (over sixty formulas,
      sorting, filters), and texts, code and logs of any size. Saving
      rewrites only what was touched: what the app does not understand
      stays byte for byte.
    - **Reads** PDF (as text set to the screen, or its pages drawn as they
      print, with RC4 and AES encryption), pptx and odp with a full-screen
      presenting mode, the Office 97-2003 binaries (doc, xls, ppt), RTF,
      HTML, EPUB, FB2, mail, Markdown, vCard, iCalendar, and the text of
      Pages, Numbers and Keynote; walks ZIP, CBZ, TAR and GZ as folders.
    - **Writes PDF** from a document, a sheet or a text.
    - On the board: its 55 sample files open, a PDF page is drawn in 66 to
      515 ms, and 9.5 to 14 MB of PSRAM stay free with a document open;
      tried by hand by the user after that, and found right.

  - **Estudio** (Studio): a synthesizer of three parts (two oscillators and
    a filter, or two-operator FM), a drum machine of eight tracks and a
    sequencer with a piano roll, played with several fingers; patterns
    chained into a song, MIDI in and out, WAV and MIDI export. Played by
    the user on the board, on the output for playing live (below): it
    feels right.
- **A stream for playing live** ([docs/APPS-P4.md](docs/APPS-P4.md)): an
  app's sound went through 40 ms of buffers after its own queue, fine for
  music and too much for an instrument. `aos_hal_spk_open_low()` makes the
  board's output again with a short buffer while the stream is open: 10 ms.
  The board's audio channel is made by the firmware now and not by the
  BSP, which is what lets its buffer change. With `aos_hal_spk_dry()` to
  count the gaps, and `GET /api/spk` to try it. In the simulator, what an
  app plays is heard.
- **The Store replaces every app copied by hand in one go.** "Let the
  Store manage them" only takes the apps whose file is byte for byte the
  catalogue's; a card filled from a build made at home was left with most
  of its apps as "copied by hand", to be reinstalled one by one. Beside it
  now, **Replace them with the Store's** (two taps; in the portal too)
  installs the catalogue's over each one, in one job. What the apps saved
  stays, their packs are not downloaded again, and the extras a person had
  copied are kept as the app's when they are the catalogue's. On the
  board: 39 apps in four and a half minutes, with no pack downloaded.
- **Any MIDI message to the computer** (`aos_hal_usb_midi_send`): the
  board as a MIDI device could send notes, controllers and bends on
  channel 1 and nothing else. Now any channel message and the clock,
  Start and Stop. Estudio sends the computer what it sends a device on
  the host: its parts on channels 1 to 3, the drums on 10 and the clock;
  one track on channel 1 is still there to choose.
- **Files opens documents in Office.** With Office on the card, a tap on
  a docx, odt, xlsx, ods, pptx, odp, doc, xls, ppt, pdf, rtf, epub and the
  rest of what it reads opens it there, and so does a ZIP, a TAR or a GZ;
  a text, a table or a data file keeps Files' own quick view on a tap and
  gets "Open in Office" in its menu, to edit it. Without Office those
  files are what they were, bytes, with a word on where the app is.
- **A game played from the portal.** The portal's touches (the Screen
  page, `POST /api/touch`) reached buttons and lists, and not the apps
  that read the panel's fingers themselves: Air Hockey's mallet, Table
  Football's rods, Studio's keys stayed still. With no finger on the
  panel, the one the portal holds down is now theirs too, one at a time.
- **A game no longer "keeps" the wallpaper's memory.** When a full-screen
  app closed, the log said 1.9 MB of PSRAM had not come back: it compared
  with a reading taken after the wallpaper's photos were let go for the
  app, once they were back. What the photos lend is taken off now, so the
  line means what it says.
- **"New" in the Store.** A chip beside the kinds of app, on the board
  and in the portal's page, with the apps of the newest release that
  brought any; in the whole list they say "New" until installed. The
  catalogue says in which release each app was first listed
  ([docs/STORE.md](docs/STORE.md)); a firmware from before reads it as it
  always did.
- **Vuelos found no aircraft on the board.** It named 1.5 MB for each
  reading's answer and 1.1 MB for each map tile, the firmware set that
  aside in one piece before asking, and with the app's own buffers the
  board never had such a piece: no request started, and the app went on
  saying "Looking for aircraft" whichever source was chosen. It had only
  been tried in the simulator. Two fixes:
  - **The app** (from the Store, on 0.31.0 too) names a ceiling by the
    radius, asks with less when the memory is not there, and says why
    there are no aircraft: out of memory, no answer, or access refused by
    that source.
  - **The firmware's HTTP client** grows an answer's buffer with what
    arrives (16 KB, doubling) instead of taking the whole ceiling first,
    for every app ([docs/APPS-P4.md](docs/APPS-P4.md)). The simulator can
    now be told how little memory there is (`P4_SIM_HTTP_ROOM`) and to
    let no request out of the computer (`P4_SIM_HTTP_LOCAL`).
  - **The HTTP client asks in HTTP/1.1.** With the memory fixed the
    board's first request to adsb.lol came back 426, Upgrade Required: it
    refuses HTTP/1.0, which is what the client had always spoken so that a
    body ended where the connection closed. It sends "Connection: close"
    now, takes chunked bodies apart as before, and knows an answer is whole
    by its Content-Length or its last chunk, without waiting for a server
    that does not close.
  - **The Store's downloader and the radio ask in HTTP/1.1 too.** Both
    already took chunked answers apart; a source of the Store or a station
    that refuses HTTP/1.0 no longer fails. `tools/fake_radio.py` is a
    station for the simulator that can refuse 1.0 and answer in chunks.
  - **airplanes.live refusing is not the end.** It answers 403 to some
    networks whatever is asked; Vuelos then asks adsb.lol in its place, at
    adsb.lol's pace, and the bar names the source in use.
- **An app updated from the Store, for the first time.** With developer
  mode on and a test catalogue served from a computer (the published one
  with Vuelos' line changed), the board offered one update, fetched the
  package in 0.6 s and had it installed and loaded in 6 s; the file on the
  card is the built one byte for byte.

## 0.31.0 — 2026-11-22

The first release a board fetches for itself: Store → Updates for the
apps, Settings → Update for the firmware. Six new apps, backups, and files
by SFTP.

- **Six new apps in the Store**, from the card (no firmware needed):
  - **Metegol** (Table Football): table football in 3D, lying down, one
    against the board or two on one screen, half the screen each; sixteen
    national teams and twelve Argentine clubs in their colours, with no
    crests; ten stadiums, eight of them optional packs; by time or to N
    goals, with the goal's replay. 60 fps on the board, and the board's
    levels tuned against a person after the user played it.
  - **Juegos de mesa** (Board games): chess (eight levels, PGN, a clock),
    draughts (ours and the international game), reversi, four in a row,
    ludo and backgammon, in 3D, against the board or face to face; the
    marble, glass and metal sets are optional packs.
  - **Sudoku**: levels set by the techniques a board needs, notes, hints
    that explain, 6×6, Killer, Diagonal and the daily challenge; coins buy
    fifteen themes.
  - **Solitario** (Solitaire): Klondike, Spider, FreeCell, Pyramid,
    TriPeaks, Golf, Yukon and one with the Spanish deck, solvable deals,
    Vegas scoring, felts and backs won with achievements, and three ways
    to celebrate a win.
  - **Bolsa** (Stocks): shares, indices, the dollar, currencies and
    crypto, with line, area and candle charts, lists and price alerts.
  - **Vuelos** (Flights): the aircraft around a place, live on the map,
    from a free ADS-B service or a receiver of your own, with the area's
    airports.
- **Backups** ([docs/BACKUP.md](docs/BACKUP.md)). Settings → Backup, and a
  Backup page in the portal: the preferences of the system and of the
  apps, the list of the apps the Store installed with their extras, and
  the card's `menu.txt` and `modules.txt`, in one file on the card.
  - **Plain, or sealed.** Without a passphrase it leaves out what looks
    like a credential; with one everything goes in, under AES-256-GCM with
    a key from PBKDF2. The board asks for the passphrase twice.
  - **A secret an app keeps** is left out of a plain backup by its
    preference's name: one with `pass`, `token`, `secret`, `key` or `priv`,
    or that starts with `sec_` ([docs/APPS-P4.md](docs/APPS-P4.md)).
  - **A restore can be undone:** what there was is kept first in a backup
    of its own. A wrong passphrase, or a backup of a newer P4OS, is
    refused before anything is touched.
  - **The apps come back from the Store:** after a restore the screen
    offers to ask it for the ones the card lacks, with their extras.
  - The portal downloads a backup to the computer and brings one back.
  - **Copies it makes by itself:** one a day when a preference changed,
    and one before a firmware is installed; the card keeps the last five.
    Plain until a passphrase is chosen for them at the board, sealed from
    then on.
  - **A new board with a backup on its card says so,** once, before
    anything is set up by hand.
  - **To a server of your own, by SFTP:** the sealed backups go once a
    week to an SSH server you name (a NAS, a Raspberry), with the board's
    key and no password; the server's key is accepted at the board, and
    another one is refused. **Make a new key** puts another in the place
    of the board's SSH key, which is the SSH app's too.
  - **To a pendrive and back:** the backups and chosen folders of the
    card, file by file, to a drive on the USB host; and onto a new card.
  - `tools/backup.sh` keeps a backup, and chosen folders of the card, on a
    computer.
  - On the board: a plain backup in half a second and a sealed one in
    four, with 427 preferences; a sealed one made and restored at the
    screen; the day's copy made by itself; and three sealed backups sent
    to a NAS running OpenSSH, byte for byte.
- **SFTP and `scp` into the board** ([docs/SSH.md](docs/SSH.md)): the SSH
  server gives the card's files to `sftp`, `scp` and a file manager, by
  the console's rules and keys. `/` is the card and nothing above it.
- **A preference longer than 127 characters was read as empty** when all of
  them were listed (`aos_hal_pref_foreach`): a certificate, a list of the
  Store's sources. Nothing used that list until the backups.
- **The CI builds the apps in six shares at once and none again from the
  same sources** ([docs/BUILDING.md](docs/BUILDING.md), "The CI"): a whole
  run takes 21 minutes, where it took 108.

## 0.30.0 — 2026-11-21

**The Store.** The biggest change since the first release: the board gets
its apps by itself, and its own next firmware. Copying `apps.zip` to the
card is no longer the way to install anything ([docs/INSTALL.md](docs/INSTALL.md),
[docs/STORE.md](docs/STORE.md)).

- **The Store (Tienda), a built-in app.** It reads a catalogue published
  with each release (`p4os-store.ndjson`) and lists every app of the card:
  58 today, by kind. An app's page has a description of a few paragraphs,
  three or four pictures, tags worked out from its code (3D, art packs,
  joystick, sound, the network, Bluetooth, a page in the portal, the
  languages it speaks, what it needs on the header or the USB), and its
  extras.
  - **Get, Update, Remove, with no restart.** A package is downloaded to a
    folder of its own, checked, and only then put in place and loaded; an
    update takes the old code out and the new one in while the board runs
    (0.2 s). What an app saved on the card stays through both.
  - **Art in packs.** What a game cannot start without comes with it; the
    rest are extras chosen one by one: the worlds of Bastión, the tables
    of the pinball. A pack already on the card is recognised by its
    SHA-256 and not downloaded again.
  - **A number on its icon** when installed apps have a newer package.
  - **The portal has it too:** a Store page with a search box, the
    pictures, install, remove, and a `.p4app` handed in from the computer.
- **What a package is** (`<app>.p4app`): a zip without compression whose
  paths are the card's (the `.so`, the modules it loads itself, its page
  in the portal, its translations), made the same from the same files,
  byte for byte, so its SHA-256 is its identity. One that did not change
  keeps its version and its address from release to release.
- **Checked before it lands:** the size and the SHA-256 of the catalogue;
  only the paths a package may write, and none that another package
  owns; the app interface's number and the firmware it asks for; and
  every function the `.so` calls against the firmware's table, without
  loading it (10 ms). A refused package leaves the card as it was.
- **Quarantine.** An app that makes the board fall twice in a row while it
  loads is set aside (`<app>.so.off`): the board starts without it and the
  Store says so. Tested with a `.so` broken on purpose.
- **What was already on the card.** Apps copied by hand are listed as
  such, and "Let the Store manage them" gives a receipt to each one that
  is byte for byte the catalogue's, without touching it. A `.so` nobody
  lists and a package handed in as a file are in the list too, and a
  second row of chips filters by origin.
- **Other people's sources.** Up to five catalogues beside the official
  one: `user/repository` on GitHub or any `https://` address. Added at the
  board only, after looking at who the source says it is and a warning
  that an app runs with every permission of the system; the portal can
  only propose one, for the board to accept. A source cannot replace what
  another lists, so the official apps are nobody else's to change.
  Removing a source keeps or removes its apps. And a single `.p4app`
  installs from Files or from the portal.
- **Developer mode** (a switch in Store → Sources): `http://` sources on a
  trusted network, and another catalogue in the place of the official one
  from the portal, for a test server.
- **The firmware from GitHub, in Settings → Update.** The official
  catalogue says which firmware its release brings, an image for each
  board profile. The board downloads it to the card, checks it whole
  against the size and the SHA-256 of the catalogue before the flash is
  touched, writes it to the other slot and waits for a tap to restart,
  on trial like any update. About a minute. The portal's Firmware page
  has the same. Never by itself; only from the official source; not
  signed, as before ([docs/SECURITY.md](docs/SECURITY.md)).
- **Failures said in the board's language,** each with the line for the
  log under it: no network, not on the server, no time yet, the card is
  full, not the package that was published, it needs a newer P4OS.
- **A downloader for files** (`aos_fetch`): one GET that follows
  redirects from host to host, writes to the card, picks up after a cut
  with a `Range` request (also after a restart: the file is synced every
  megabyte), and checks size and SHA-256 at the end. 0.38 MB/s from
  GitHub.
- **For app writers:** `apps/<app>/store.json` says what the code does
  not (kind, a short and a long description in Spanish and English, the
  pictures, which packs are needed), and `tools/gen_store.py` makes the
  packages and the catalogue from the tree; the CI attaches them to every
  release ([docs/APPS-P4.md](docs/APPS-P4.md), "In the store").
  `tools/store_sample.py` and `tools/fake_github.py` make and serve a
  made-up source to test with, and `tools/store_cli.py` is the same store
  in Python.
- **Pictures for every app:** the 58 published apps have three or four
  captures in `docs/img`, and a long description each.
- **The parts of the system, in the Store too** (its System chip): the
  web portal's translations and the system's, English and German; the
  colour emoji; and the C6's firmware, which Settings then installs. Each
  is a list of files of a release, checked and moved to where the system
  reads it (`store/system.json`); only the official source can offer
  them. A file already on the card with the catalogue's bytes is taken
  over without a download, and a newer emoji pack waits beside the one in
  use until the next start. With them a new board needs no file copied by
  hand. `apps.zip`, `web.zip` and `lang.zip` go on being attached to each
  release for whoever fills a card by hand.

Tests: `tests/fetch_host` (20 cases), `tests/store_host` (26) and
`tests/store_fw_host` (70), the firmware's own service built for the Mac
against a server that behaves like GitHub's downloads.

## 0.29.0 — 2026-11-20

Bastión, a tower defense in 3D. The firmware is 0.28.0's: what is new is on
the card.

- **Bastión, on the card** (`apps/bastion/README.md`). A fort in space,
  waves of aliens on a road and towers on the pads beside it, upright. Ten
  worlds of three sectors each, the third with a boss; fourteen towers of
  three tiers, upgraded and sold between waves; twelve aliens and three
  bosses, each asking for another answer (armour, fliers, dividers,
  shields that come back, the cloaked, the ones that silence towers).
  - **Everything is modelled by code in Blender and rendered ahead**
    (`apps/bastion/tools/blender`): a picture with the depth of its pixels
    a world, sheets of sprites for what stands on it, so an alien walks
    behind a rock. The board draws again only the 16-pixel tiles whose
    content changed, straight into the panel's free buffer, half on each
    core, and flips; sprites are kept as runs, so the transparent half of
    a cell costs neither memory nor time.
  - **What stays:** a battle pays cores, and the laboratory turns them
    into new towers, each tower's mastery, eight technologies and three
    powers (an orbital strike, a cryo bomb, a repair). Experience makes
    the rank.
  - **Three modes:** the campaign; Supervivencia, waves without end with
    twice the fort's life, a goal with its prize every twenty, a record a
    world, and leaving when it suits; Libre, any sector with everything
    unlocked. The difficulty is the purse: more credits, or fewer.
  - **A gallery** of cards unlocked as the player meets each alien, tower
    and world: its portrait (the aliens walk), its numbers, a line about
    it.
  - **Its difficulty is measured, not guessed:** a bot plays the whole
    campaign (`apps/bastion/tools/harness.sh`) and sets how tough each of
    the thirty sectors is.
  - A USB gamepad plays it all; English and German; the sound is
    synthesised. Its art is in packs that are not in the repository:
    `bastion_p4.pak` in three parts and one `bastion_<world>_p4.pak` a
    world, 39 MB in all, in `/apps` beside `bastion.so`.
- **Lógica's firmware on an ESP32-C6** (`apps/logica/README.md`), flashed
  from the board's Programador and wired as the C3 was: 5 MHz too, and
  401408 samples against the C3's 155648. The self test's PWM read
  998.38 Hz, and three UART lines at 115200 decoded from the first
  character.
- **The auxiliary board: GPIO48 by a jumper** (`hw/aux-board`), to the
  strip as before or to the SPI header as a second chip select, for a
  second chip on the port the Ethernet module shares. Still a draft.

Tried on the board: Bastión installed and played by the user, the first
four worlds of the campaign with their bosses and 49 waves without end.
62 frames a second with up to some forty aliens on the road (3-8 ms of
work a frame), 27 with 121 of them and 810 things in the frame's list;
9-10 MB of PSRAM in a battle; a save from the first build read and kept
by the last. Not played there yet: the goals every twenty waves and
leaving from the pause, the free mode, the easy and hard purses, the
gamepad, and the worlds after the fourth.

## 0.28.0 — 2026-11-15

A logic analyser, and a Programador that keeps track of what it wrote.

- **Lógica, a logic analyser, on the card** (`apps/logica/README.md`).
  Eight channels, captures of millions of samples in PSRAM, a trigger on
  levels and edges with the samples before it kept, and ten decoders:
  UART, I2C, SPI, 1-Wire (the DS18B20's temperature and CRC), CAN (CRC
  and stuffing checked), WS2812, NEC infrared, DMX512, Modbus RTU and a
  parallel bus. A table of the packets, a channel measured between two
  cursors, and sigrok sessions on the card, saved and opened (PulseView's
  too). It keeps waiting for a trigger with another app in front. Its
  portal page has the big view, edits the decoders and exports `.sr`,
  VCD and CSV.
  - **The "Logic Analyzer 24MHz 8CH" boxes** (a Cypress FX2 sold as a
    Saleae Logic clone) and the other FX2 boards sigrok lists, on the USB
    host through the raw API: the app loads them sigrok's fx2lafw (GPL,
    not shipped: it goes on the card, and the portal's page unpacks the
    `.tar.gz` as it comes) and streams up to 24 MHz into PSRAM.
  - **Its own firmware for an ESP32-C3, S3 or C6** (`apps/logica/firmware`,
    ESP-IDF): a SUMP device on the chip's USB, eight GPIOs read in one
    instruction by a loop with the interrupts off. At boot it measures its
    own capture loop and offers that rate less 10 %: 5 MHz on a C3, with
    155648 samples. Firmware 0.3: up to 0.2 it timed a lighter copy of the
    loop and claimed 8.33 MHz, and the start after a trigger came out of
    time. A command of its own (0xF0) adds edge triggers to SUMP's levels.
    PulseView and sigrok-cli use it as an Openbench Logic Sniffer.
  - Any other SUMP device on USB serial or a header UART, and a demo with
    three scenes of made-up signals, every decoder set.
- **The Programador's list of firmware on the card holds 160**, not 24
  (cut before it was sorted, a new folder could miss the list). It sorts
  by name, by the last added to the card or by the last flashed (the app
  remembers it; the portal's page too, in the browser), and searches by
  name, app, version or chip. Each line says when it was flashed, or
  copied.
- **"Versión nueva"**: every flash that ends well notes a CRC-32 of what
  was written (`firmware/.grabados.txt`), and a firmware on the card that
  is not that, under the same name, says so in orange in the app and
  with a tag on the portal's page. By content, so the same build copied
  again warns of nothing.
- **`/api/flash`** keeps its scan of the card for 5 s (`?scan=1` reads it
  again), with each source's `mtime`, `flashed`, `flashed_rank` and
  `changed`.
- **The auxiliary board's trial router** routes every net as if alone and
  then negotiates the crossings: through-hole 67 vias and 2.9 m of track
  where there were 136 and 3.6 m, and no clearance error in KiCad's
  check. Still a draft.

Tried on the board, with the user's FX2 clone and an ESP32-C3 Super Mini:
the FX2 at 1, 4, 8, 12, 16 and 24 MHz, six captures in a row with no
sample lost; triggers on a level and on an edge; the header's self test
on GPIO34 measured and decoded (its PWM at 998.1 Hz, an infrared carrier
at 37.995 kHz, four CAN frames exactly); and a real UART line at 115200
from the board's `uart.b`, all 107 characters decoded from the first, on
the FX2 at 4 MHz and on the C3 at 5 MHz (its PWM at 998.41 Hz too). The
C3 firmware flashed from the Programador on `usb0`, and the Programador's
"versión nueva" seen after flashing it again. What the board's USB host
needed for the box (a cleared endpoint after the claim, a fresh device on
a halted pipe, the host started again once it came back) is in the app's
README. Not tried yet: the other decoders on real buses, and the firmware
on an S3 or a C6.

## 0.27.0 — 2026-11-13

The tools for a wired network, in the Red app, and Ethernet looked after.

- **Red gains three tabs**, seven in all. `docs/MODULES.md`, "Ethernet",
  has each tool, and `docs/plan/ETHERNET.md` what was measured.
  - **Cable**, a tester for the network port the board is plugged into:
    speed and duplex, the address, the DHCP server and its lease; a test
    of the way out (the gateway, a name, the internet); what a managed
    switch says of itself (LLDP or CDP: its name, the port, the VLAN); the
    board's interfaces.
  - **Equipo**, for a device of unknown address plugged straight into the
    board: it lists whoever talks on the wire with what they said as they
    started (ARP, DHCP, mDNS, NetBIOS, SSDP, WS-Discovery), and a sweep by
    ARP of the networks devices come set to finds the silent one. A tap
    opens a device: everything it said, its maker by the MAC (with the
    IEEE's `oui.txt` in the card's `/redes`), a ping, a scan of its ports,
    and "Ponerme en su red", which gives the wire an address next to its
    own.
  - **Vigía**, a list of the bench's devices kept on the card: which are
    on (a ping or a TCP port, every ten seconds while the tab is open) and
    Wake-on-LAN for the ones whose MAC is known. Over the Wi-Fi too.
- **The wire as a bench network** (Equipo): "Repartir direcciones" makes
  the board a DHCP server for whatever is plugged in; "Prender los
  servicios" starts TFTP (the card's `banco` folder, read only), NTP (the
  board's time) and syslog (the device's log on the screen), on the wire's
  address only; "Compartir el Wi-Fi" also gives the device a way out
  through the board's Wi-Fi (NAT). A restart undoes them.
- **The board's own Wi-Fi network can share the board's way out**:
  Settings, Redes, Wi-Fi, "Compartir la salida". Whoever joins the access
  point goes out by the wire, or by the house's Wi-Fi. Off until it is
  turned on at the board, not in the portal, kept across restarts. With it
  on, the access point's password is what stands between a stranger and
  the networks the board is on (`docs/SECURITY.md`).
- **The board forwards nothing between its networks unless one of those
  two switches is on.** The firmware is now built able to forward and
  translate addresses, and a hook in the network stack refuses every
  packet that is not part of a sharing someone switched on.
- **Looking at the traffic** (Cable): "Capturar a la tarjeta" keeps every
  frame that reaches the port in a pcap file in `/redes`, for Wireshark,
  and warns of two DHCP servers, an address claimed by two stations, or a
  broadcast storm.
- **The wire against the Wi-Fi** (Cable): "Comparar" pings the gateway ten
  times by each; "Medir velocidad" counts what `iperf -c` (iperf 2) sends
  from a computer, by the interface it came in by.
- **Ethernet is watched.** Once, on the bench, the interface stayed up
  with no traffic and let its address lapse until a restart. A watch now
  reads the chip every few seconds and starts the driver again when the
  chip has lost its settings, the address is gone with the link up, or
  nothing has arrived in five minutes. It has not had to act since: a
  night of eleven hours with the link up and no restart of the driver.
- **The bench network is judged by the wire's trust switch**, whatever
  address it has (`docs/SECURITY.md`).
- **An empty 1-Wire bus no longer fills the log** with a warning a minute.
- **The auxiliary board** (`hw/aux-board/`): the Ethernet module's place
  checked on a printed plate, the three small headers moved out of the
  crowded band, and a trial of the routing. Still a draft.
- **In the simulator**: `P4_SIM_ETH=cdp` or `quiet` for the switch,
  `device` for a camera on the wire, `storm` for a network gone wrong.

Tried on the board: the Cable tab and its test of the way out; the list
of devices, one opened and pinged; a capture of 8 min 53 s, 4540 frames
and none lost, read back as a valid pcap; the wire against the Wi-Fi
(10.2 ms to the gateway against 26.2); the lookout. Internal RAM free did
not move in a day (193 KB at 13 h and at 24 h).

Not tried on the board yet, for want of a computer on a cable: the bench
network giving addresses out, its three services, both sharings carrying
traffic, a device's maker and port scan, and the wire's own speed (the
numbers so far were taken from a computer on Wi-Fi, so they are a floor).
No managed switch was at hand for LLDP and CDP: they run against made-up
frames in the simulator, and their readers are fuzzed.

## 0.26.0 — 2026-11-12

Ethernet, for a board that has the module.

- **Ethernet over a W5500 module on the header's SPI port** (`spi.a`, chip
  select on GPIO49), wired as in `docs/img/bench-w5500.svg`. It is off
  until it is switched on in Settings, Redes, Ethernet, or in the portal's
  "Wi-Fi y Ethernet" page: a board without the module loses nothing, and
  one with Ethernet on and no module says so and goes on. The driver is
  ESP-IDF's, over P4OS's own SPI service and polling, so it takes no pin
  of its own. `docs/MODULES.md` has the wiring and `docs/plan/ETHERNET.md`
  what was measured.
- **The wire is a network like the Wi-Fi.** With both up the board goes
  out by the wire and the portal answers on either; pulling the cable
  hands the way out back to the Wi-Fi at once. The board boots and works
  with the Wi-Fi off, and no longer restarts for lack of Wi-Fi while the
  wire is up. The status bar shows a cable when the way out is the wire.
- **Settings, "Redes"** takes the place of "Wi-Fi": where the board goes
  out and each connection with its state, and the Wi-Fi's page inside it
  as before.
- **Ethernet never keeps the SPI port from a tool.** Sensors on the port
  share it. An app that opens it (Bus, EEPROM, a radio) pauses Ethernet,
  says so on the screen, and Ethernet comes back by itself eight seconds
  after the app lets go. Bus and EEPROM warn before.
- **A wired network is trusted by a switch on the board**, off until
  someone turns it on (`docs/SECURITY.md`). Each connection to the portal,
  SSH and the Flasher's bridge is now judged by the interface it came in
  by: a trusted Wi-Fi no longer vouches for the wire, nor the other way.
- **In the simulator**, a fake Ethernet: `P4_SIM_ETH=1`, or `nolink` for
  the module with no cable.

Measured on the board: link at 100 Mbit/s full duplex and an address in
about a second; a download from the portal at 0.5 MB/s with the SPI clock
at 8 MHz and 0.89 MB/s at 40 MHz (0.25 MB/s over the same board's Wi-Fi
that day); 12.7 KB of internal RAM while it is on; thirteen hours with the
link never dropping.

Not tried on the board yet: a sensor sharing the port with Ethernet, the
Wi-Fi switched on but unable to connect while the wire is up, and the
landscape layout of the new Settings pages.

## 0.25.2 — 2026-11-11

A fix every board with many apps wants, and the start of two pieces of
hardware.

- **Preferences were not being kept on a board with many apps, in silence.**
  The 24 KB NVS partition holds 630 entries, and the apps' settings and
  scores filled them (422 keys on the board it was found on): every change
  of every preference failed, the system's own among them, and so did new
  Bluetooth bonds, which share it. The preferences now have 256 KB of their
  own (8064 entries) at the start of a partition nothing used, reached with
  the partition table every board already has: it arrives over the air. The
  first boot moves every key (422 in 0.35 s) and a later one trims the old
  store. A preference that cannot be kept says so in the log, and the
  backup of the preferences no longer stops at 256 keys. `docs/BUILDING.md`
  has the layout and what going back to an older firmware keeps.
- **An auxiliary board for the header** (`hw/aux-board/`, plan in
  `docs/plan/PCB.md`): a first schematic in two variants, through-hole and
  SMD, written as a list of parts and nets that KiCad checks, and a first
  placement on the P4's outline with every pin named on the silkscreen.
  Drafts: nothing is routed and nothing was built.
- **Ethernet, the plan and the first test** (`docs/plan/ETHERNET.md`): an
  optional W5500 module on `spi.a`. Wired to the header as in
  `docs/img/bench-w5500.svg`, the chip answers from Bus. The driver is not
  in this version.

## 0.25.1 — 2026-11-10

The 40-pin header gets one pin map, and everything follows it.

- **The pinout** (`docs/img/pinout.svg`, drawn by `tools/pinout_diagram.py`)
  is the reference for the header, in the README's hardware section and in
  `docs/MODULES.md`: the default ports, the pins each app starts with and
  the ones suggested for what has no default.
- **GPIO46, 47 and 48 are plain 3.3 V pins.** They hang from the VO4 LDO and
  the system asked to measure them before use: 3.25 V measured on the
  board, so the warnings are gone from Bus, Modules, Settings, LED Strips
  and the portal.
- **CAN starts on GPIO46 and GPIO47** (it was GPIO28 and 29: the infrared
  receiver's pin and the RS485 port's DE). A board that already chose its
  pins keeps them.
- **1-Wire in Bus starts on GPIO34** (it was GPIO28), and LED Strips
  suggests GPIO48. The examples in the documents say `port gpio.ow pin=34`.
- **The bench drawings** of PWM, infrared, the LED strip and CAN are on the
  pins of the map; each says on which pins it was tried on the board.
- **The case** (`case/`): the printed enclosure of the photos, a remix of a
  public-domain one, with the two USB host sockets on its back.
- The plan of an auxiliary board for the header is in `docs/plan/PCB.md`
  (Spanish).

- **Luces:** "Pares" selected fixtures 1, 3, 5... (the odd ones: it counted
  from 0); now Pares is 2, 4, 6... and Impares 1, 3, 5..., on the board and
  on the portal page. The app's own title and its fades (0.5 s) translate.
- The README has captures of Modbus, DMX and Luces, and the Riden panel's
  capture is Equipos'.

## 0.25.0 — 2026-11-09

RS485 on the header, tried on a bench with an ESP32 and two automatic
"RS485 to TTL" modules on a twisted pair (`tools/rs485_test`,
`docs/img/bench-rs485.svg`).

- **Modbus, a tester on the card** (`apps/modbus`, in place of the
  firmware's old Modbus app):
  - a **master**: any function, once or live, values in seven formats, a
    tap writes; "Buscar unidades" asks units 1-247 and "Buscar velocidad"
    tries eight speeds and four formats, and finds the format too, by the
    line's parity and framing errors;
  - a **slave** with tables the user edits, values that move by
    themselves and faults on demand (silent, slow, broken CRC, busy,
    failure); it also serves **Modbus TCP**;
  - a **monitor** that only listens, a row per unit with its answers,
    silences, exceptions and delays, and the bytes with line errors;
  - a **TCP → RTU gateway** in the master, for a PC program or a SCADA;
  - **device profiles**: a CSV per device (unit, speed, format, named
    points with type, scale, unit and access); the master reads it and
    shows each value by name, the slave plays the device. Six examples
    (the bench's ESP32 drive, a multisensor, an energy meter, a temperature
    and humidity sensor, a solar inverter, a battery BMS);
  - every frame in hex and in words, the wiring drawn with the port's
    pins, and a **portal page** that drives the app and edits, uploads and
    downloads profiles, and imports Home Assistant and ESPHome YAML maps.
- **Equipos.** The Riden supply and the DOMCOM gateway left the Modbus app
  for an app of their own (`apps/equipos`); the Banco keeps its Fuente.
- **DMX512** (`aos_io_dmx_*`): sending with the BREAK made by inverting
  TX, receiving with an interrupt of its own that times the BREAK and MAB
  on the pin, and **RDM** requests between DMX packets
  (`aos_io_dmx_rdm`). The **DMX** app (`apps/dmx`):
  - a test console (512 faders, a chase to find channels, a ramp, a
    rainbow, the packet's shape);
  - a fixture the board plays, drawn live;
  - an analyzer: rate, slots, start code, BREAK and MAB as measured, bad
    packets, a map of the 512 channels;
  - **Red**: the board as an **Art-Net or sACN node**, one universe from
    the network out on RS485, ArtPoll answered;
  - **RDM**: the fixtures on the line found by discovery, what they are,
    their address and label set, identify;
  - the XLR wiring.
- **Luces, a lighting console** (`apps/luces`): fixtures by name, twelve
  built-in types and more as CSV, a patch in four universes, a programmer
  for the selected fixtures (intensity, colour, strobe, a pan/tilt pad),
  groups, effects, three test modes (one fixture at a time, red-green-
  blue-white, a slow breath), scenes with their own fade and sample ones,
  a chase with tap tempo, master and Blackout. Universe 1 goes out on
  RS485 and every universe as **Art-Net**. Its portal page is a second
  console for a phone.
- **The bench's ESP32** (`tools/rs485_test/esp32`) plays a Modbus slave (a
  made-up drive) or master with faults of its own, a DMX console, and a
  DMX light on a strip of 8 WS2812B pixels that also answers RDM.
- **For apps:** `aos_io_uart_errors` (a UART's parity and framing errors,
  BREAKs and lost bytes), a TCP server (`aos_hal_tcp_listen`/`accept`) and
  UDP with multicast (`aos_hal_udp_open`/`recv`/`send`). An RS485 port
  hands its bytes over 3 character times after the line goes quiet
  instead of 10.
- **Translations:** every catalog checked again in English and German; the
  portal pages of Modbus and Luces now translate the names in their
  tables, and Cotiz the names of its rates.
- It was not the portal: taps sent from the Mac seemed lost after reading
  the serial channel, but they were requests with a 5 s limit waiting on
  `p4os.local`'s IPv6 lookup, which the board does not answer (`curl -4`
  answers in tens of ms).

## 0.24.0 — 2026-11-08

- **SSH: a console on the board.** `ssh p4os.local` opens a shell with
  the card's files (`ls`, `cd`, `cat`, `head`, `tail`, `cp`, `mv`, `rm`,
  `mkdir`, `df`), the log (`log -f`, `log -p` for the previous boot), the
  tasks (`top`, `ps`), the memory (`free`), the network (`ip`) and the apps
  (`apps`, `open`, `home`); `ssh p4os.local log -n 50` runs one command.
  Line editing, history and Tab like a terminal expects. It is P4OS's own
  server (curve25519-sha256, an Ed25519 host key, AES-GCM on the P4's AES
  engine, strict KEX), switched on in Settings, Portal web, and it follows
  the portal's rules: open where the portal is, the portal's password or a
  key where it asks for one, closed where it is closed. A new key asks on
  the board's screen, with its fingerprint. `docs/SSH.md`. Asked for by
  Pocho ([Pocho Labs](https://www.pocholabs.com.ar)) at Home Assistant's
  Community Day in Buenos Aires.
- **SSH the other way: the SSH app.** A terminal on the board into a Mac,
  a Raspberry Pi or any SSH server: saved computers, known_hosts with the
  fingerprint shown the first time and a red warning when it changes, the
  board's own Ed25519 key and a padlock that installs it in the computer's
  authorized_keys, password or keyboard-interactive otherwise (never
  kept). An xterm with 256 colours, the alternate screen and 1000 lines of
  scrollback; a keyboard with Esc, Tab, Ctrl, Alt, arrows and F1-F12, or a
  USB one. `apps/ssh/README.md`. The server learnt
  chacha20-poly1305@openssh.com for it, and the firmware now lends the apps
  Monocypher and the SSH wire helpers.
- **You can see where you are typing.** The cursor of every text field
  was drawn in LVGL's light-theme text colour, almost black on the dark
  fields, and could not be seen. A theme of P4OS's own on top of LVGL's
  now gives every field a blinking cursor in the accent colour, a ring in
  the accent colour around the field being edited, and dimmer example text
  (placeholders) so it does not read as typed. The field of an open
  keyboard keeps the ring while the form behind it is touched or
  scrolled, and loses it when the keyboard closes. It reaches the apps on
  the card too, with no new build of them (`components/aos_ui/aos_textfield.c`).
- **Search.** A swipe down from the middle of the home screen, as on a
  phone, opens the system's search: the apps by name, the pages of
  Settings by name and a few words each, a sum typed in (copied with a
  tap), the notes by title and text, and the card's files by name. A tap
  opens the app, Settings on that page, Notes on that note or Files in that
  folder; ✓ opens the first. Notes and files are a walk of the card on a
  thread with caps, nothing indexed beforehand; accents and case do not
  matter. Notes needs its new build to open on a note
  (`components/aos_ui/aos_search.c`).
- **An eye in password fields, and backspace by words.** A password field
  being edited shows an eye at its right end: a tap shows what was typed,
  another hides it, and closing the keyboard hides it again (and it is
  still not copied). Backspace held deletes eight letters and then whole
  words.
- **Copy and paste.** Hold a text field for a bubble: Seleccionar, Todo,
  Pegar, and with something selected Cortar and Copiar (not in a password
  field). A double tap selects a word; with something selected, the space
  bar's trackpad moves its end, a key typed replaces it and backspace
  deletes it. A USB keyboard does Ctrl or Cmd + C, X, V, A and Shift +
  arrows. The clipboard is the system's, for the apps too
  (`aos_ui_clip_set/get`), and the portal's Pantalla page has a box to send
  text into the field open on the board, or bring the board's clipboard to
  the computer (`/api/clip`; `components/aos_ui/aos_textsel.c`).
- **The keyboard writes Spanish and moves the cursor.** Every on-screen
  keyboard of the system and of the card's apps (no new build of them):
  an ñ key beside the l; hold a key for its variants in a bubble (á à ä â,
  é, í, ó, ú ü, ñ, ç, ¿, ¡, —, …, €), slide onto one and let go. Shift as
  on a phone: one tap for one capital, two quick taps lock it (the key
  reads ABC). The space bar is a trackpad: drag along it, or hold it and
  drag, and the cursor moves by letters, and by lines in a text of several
  lines. Keys type when the finger lifts, so sliding off one cancels it,
  and letters no longer repeat while held (`components/aos_ui/aos_keyboard.c`).
- **CAS no longer goes missing after an update.** After a firmware update
  the board opens every app on the card once to describe it, and CAS
  (5.3 MB of code, about 11 MB of PSRAM at once) could land on a moment
  without a block that big and was left off the home screen: 14 MB were
  free, but the largest block was 9.4 MB, split by the wallpaper photos
  (1.8 MB each). An app that runs out of memory there is tried again at the
  end with the photos let go (they are decoded again on the way home and
  when the screen locks), and if it still does not fit, the description
  the previous firmware saved puts it on the home screen anyway; its code
  loads when it is opened. The log now says the PSRAM free and its largest
  block for every app opened.
- **The free PSRAM in one piece.** The wallpaper photos (1.8 MB each) lay
  wherever the decoder had put them, at boot in the middle of the PSRAM,
  and the 14 MB free were two pieces of 6.4 and 7.5 MB. Each photo now has
  a slot of its own taken as the shell starts, right after the screen's
  frame buffers, and is copied into it; and they are decoded once the
  boot's scan of the card's apps is over, so the decoder's own buffers do
  not leave holes among what the boot keeps. The lock screen's photo stays
  decoded behind an app (it used to be let go and decoded again on
  locking); an app that needs every megabyte still has them let go. The
  lock screen's photo is kept at half size (460 KB) and stretched, and when
  it is the same photo as the home screen's it takes nothing of its own:
  the photos went from 3.6 MB to 2.3 MB, or 1.8 MB with the same photo.
  `free -m` in the SSH console shows the PSRAM's big blocks by address.
- **Two apps in the background, not three.** Beside the one in front, two
  apps stay hidden; one more closes the least recently used (never one with
  something running). And a card app that does not fit when opened closes
  the hidden idle apps, lets the wallpaper photos go and tries again,
  instead of failing.
- **The games' memory.** Monster Hop loads its menu's map with about 4 MB
  instead of 9.7 (it was left without it on the board): the map is
  unpacked a stretch at a time straight into the picture. Turbo opens with
  1.5 MB less at its peak (the stage's backdrop unpacked straight into
  colour and alpha, the player's car coloured a view at a time), and Golf
  holds 0.9 MB less outside its 3D view (that view's two small buffers only
  while it draws). Nothing changes on screen. And a game in front (full
  screen, the screen kept on: the games, Video, Cameras) gets the
  wallpaper photos' 2.3 MB while it runs; they come back when it closes,
  into the same place. A Monster Hop level had left 11 KB free with them.
- **CAN: a library of .dbc files and an OBD-II scanner.** The Signals tab
  reads any `.dbc` in the card's `can/dbc` (chosen on the board or on the
  portal page), whole and without a line limit, with value names and plain
  and extended multiplexing. A new OBD tab asks mode 01 of SAE J1979 and
  shows the PIDs the car knows. Tried on a real bus: the P4 and an ESP32
  playing a car (`tools/can_test`), each with an SN65HVD230, at
  500 kbit/s ([apps/can/README.md](apps/can/README.md)).

## 0.23.2 — 2026-11-06

- **Ten TCP connections for the apps, not six.** `aos_tcp` (the cameras'
  RTSP, MQTT, Modbus TCP, the scope) had ten slots, but only the first six
  started free: the other four never counted, so the mosaic and the rest
  shared six. Tried on the Mac: ten connect, the eleventh is refused.
- **The Programador knows every Arduino whose USB is its own chip's.** The
  Arduino family took a Leonardo, Micro, Esplora or SparkFun Pro Micro to
  its bootloader with the 1200-baud touch, but not a Yún, Yún Mini,
  Leonardo ETH, Industrial 101, Linino One, the newer Micro or Adafruit's
  Circuit Playground: their USB IDs, from the Arduino IDE's own list, are
  in now. Tried with a Yún on the USB host: detected, read and written.
- **The U-Boot family reads old U-Boots too: no sf, no crc32, big-endian.**
  An Arduino Yún's Atheros AR9331 has a U-Boot 1.1.4 from 2013 with little
  more than md. The family now:
  - finds the NOR where the SoC maps it (bootcmd's address rounded down
    to the flash's size: 0x9f000000 on the Yún) and reads it with md;
  - tells a big-endian CPU's words (a MIPS) by md.b against md.l;
  - without crc32, takes each line of md when two prints of it agree,
    and prints again only the lines that do not;
  - types the word a countdown asks for ("stop with 'lin'");
  - waits for a restart when the prompt it found is the device's Linux,
    instead of failing;
  - keeps the console's speed through an Arduino's USB bridge.

  Through the Yún's 32U4 bridge, its first 256 KB came out with the same
  MD5 its own Linux gives for that partition, and then the whole 16 MB in
  95 minutes, on its own: the kernel inside passes both CRCs of its
  header. `tools/fake_uboot.py --atheros` plays that U-Boot for the
  simulator.

## 0.23.1 — 2026-11-05

- **The U-Boot family stops consoles whose "any key" is not any.** The
  user's camera says "Hit any key" but let Ctrl+C and Enter by; it stops
  on a mix of Ctrl+C, Enter, space, q, x and Esc, which the family now
  sends while the device powers on. With it, OpenIPC was installed on that
  camera from P4OS's console.
- **The Programador says what is wrong when a wire is.** Two mistakes made
  on the bench, each of which got only a vague error:
  - An ESP32 whose flash does not answer (a GND wire on its CMD pin): the
    chip and its ROM answer, the flash's ID reads ff ffff and the write
    then fails with a bare timeout. Detect now warns at once that the
    flash gave no ID and which pins to look at.
  - An Arduino on the header whose RESET is not wired: its program keeps
    talking while the Programador knocks at its bootloader. It now says
    the reset is not reaching the board (or that it has no bootloader)
    instead of "check TX/RX, GND and RESET".

  `tools/fake_esp_rom.py --mute-flash` and `tools/fake_avr_boot.py
  --no-reset` imitate both for the simulator.
- **Tried on the board, with no change to the code:** a Blue Pill (a CKS32
  clone) by SWD and by ST's serial bootloader; an ESP32 DevKit and an
  Arduino Nano on the header, with the EN and BOOT lines, at up to 921600
  baud; a Mega 2560 and a Pro Micro (Caterina, the 1200-baud touch) on the
  USB host; the Terminal at 460800; and the bridge from the Mac with
  stm32loader, esptool and avrdude. Wiring diagrams in
  `docs/img/bench-esp32.svg` and `docs/img/bench-nano.svg`.

## 0.23.0 — 2026-11-04

- **The Programador reads anything with U-Boot on a serial console** (an
  IP camera, a router, a set-top box): a new family, "U-Boot", that only
  reads. It stops the boot with Ctrl+C, finds the prompt, asks U-Boot
  what flash and partitions it has, and reads the whole flash through
  U-Boot's own commands, each 64 KB checked by U-Boot's crc32 (only the
  4 KB parts that came wrong are read again), with the console moved to
  921600 meanwhile and back at the end. The boot log goes to a .txt
  beside the dump. Made for the user's HiSilicon camera (a Hi3518EV200):
  its 16 MB read twice through its console, the same SHA-256 both times.
- **The Arduino Due by SWD.** The Programador knows the SAM3X/A: detect,
  read, write and erase, both banks of its flash, its lock regions
  cleared first and its boot bit set after a write (so it boots the
  program, not the ROM's SAM-BA; an erase of it all goes back to the
  SAM-BA, as the board's ERASE button). A chip with its security bit
  answers nothing, and the Programador says the ERASE button frees it.
  In the simulator; the user's Due is next.
- **The Terminal and USB serial devices that come and go.** A USB serial
  device plugged in after the Terminal opened now shows up in its list,
  and a capture on it opens it again when it comes back (a board
  restarting takes its USB with it), so its boot is caught. Found with the
  Ekoparty badge, whose Meshtastic log now reads in the Terminal.
- **Fixed: turning the USB host off with a USB serial port open restarted
  the board.** The host freed the port's buffer while its reader waited on
  it; an open port now stays, closed, until whoever has it closes it.
- **The newer nRF52s by SWD.** Those made since about 2021 close their
  debug port at every reset unless their UICR and their firmware open it.
  After erasing one whole, the Programador leaves what Nordic's own tool
  leaves: the UICR set to keep it open and, on the empty flash, a 24-byte
  start that opens it, so the next reset finds it open. An erase-all also
  puts back the chip's own pin voltage (REGOUT0), and warns when a
  protected one, powered through VDDH, is left with its pins at 1.8 V.
  Detect shows its bootloader's address and its pin voltage. In the
  simulator, for the newer nRF52840 open and protected.
- **Reading a chip's flash by SWD.** "Leer la flash" works for SWD too:
  all of it or a range, to `firmware/volcados` on the card, each piece
  read twice, while the target runs, and written back like any dump. An
  RP2040's or RP2350's flash size is found where the XIP window repeats
  it. A protected chip is not read, and nothing tries to. In the
  simulator for every emulated chip (nRF52840, STM32F411/G071, SAMD21/51,
  RP2040, RP2350), byte for byte. On an RP each piece is read once and
  checked against a sum its own DMA makes of the same flash, instead of
  twice; on the board, a Pico's 2 MB came out the same, and the log says
  how the time went (the wire, the card, the chip's waits). With the Pico
  running as a pico-sdk program does (quad flash at 125 MHz), its 2 MB
  take 9.5 s; `tools/swd_test/blink_pico` has such a blink, `rapido.uf2`.
- **SWD four to nine times faster.** The wire runs on the P4's dedicated
  GPIO: the same two pins, moved by CPU instructions and timed in cycles,
  instead of register writes over the bus. The Programador starts at
  4 MHz (it was 1) and falls back to 1 MHz by itself when nothing
  answers; the probe goes as fast as the debugger asks, up to ~9 MHz.
  Measured with a Pico: a DP read every 14 µs at 4 MHz, every 8 at the
  top (50 before). An SWD Detectar from the portal takes `"baud"` as its
  clock in kHz, to try a wire at another speed.
- **SAMD21 and SAMD51 by SWD:** Arduino Zero, MKR and Nano 33 IoT,
  Adafruit's M0 and M4 boards, the Seeed XIAO SAMD21 (and their kin: D1x,
  D20, L2x, C2x, E5x). The bootloader BOOTPROT protects is kept: never
  written or erased, an image over it refused with where a program for the
  board starts, and "Borrar" removes the program only. A chip with its
  security bit set is cleared by its own chip erase, bootloader included,
  and says so. In the simulator against an emulated D21 and D51.
- **More STM32s by SWD:** the F2/F4 (the Black Pill's F401 and F411, the
  F405/407, F446...) through their sector-based flash controller, and the
  G0, G4 and L4 through the one they share (2 KB pages, double words, a
  second bank where they have one). And "Borrar" now takes an STM32's read
  protection off by the chip's own means, which erases all of its flash,
  as it already did for an nRF52. In the simulator, against an emulated
  F411, G071 and L476 (and the F103 again), comparing the whole flash after
  each write; no STM32 on the bench yet.
- **The board as the computer's debug probe.** "Sonda para la computadora"
  (Programador, SWD) turns the OTG connector into a CMSIS-DAP v2 probe on
  the port's SWD pins until it is closed: OpenOCD, pyOCD and probe-rs use
  it with no driver (Windows too, through Microsoft's OS 2.0 descriptors)
  for breakpoints, stepping and their own flash algorithms. The probe's
  firmware is P4OS's own, on the same SWD wire as the Programador
  (`aos_flasher_dap.c`), and the USB has a fourth mode for it, also in
  Settings → USB, that gives the port back when it closes. A pendrive host
  on the OTG connector lends it for as long as the probe lasts, and its
  setting stays as it was. In the simulator, pyOCD drives it over TCP
  (`tools/swd_test/dap_tcp.py`) against the emulated nRF52840, STM32F103
  and RP2040 (multidrop included): halt, registers, RAM, flash, a step.
  On the board, pyOCD on a Mac debugged a Pico through it: multidrop,
  halt, registers, a step, RAM, and its flash read at 35.7 KB/s.
- **A bridge for the computer's tools.** "Puente para la Mac" lends the
  Programador's port over TCP until it is closed: RFC 2217 on 4000 for
  esptool and pyserial (`--port rfc2217://p4os.local:4000`, with its
  speed and its reset through EN/BOOT), the bytes alone on 4001 for
  avrdude (`-c arduino -P net:p4os.local:4001`, an Arduino reset at each
  connection). One client at a time, and only from where the portal opens
  without a password. In the simulator, esptool wrote with its MD5 checked
  and avrdude wrote and verified through it.
- **The Programmer writes STM32s through their serial bootloader** (ST's
  AN3155), a fourth kind of board: BOOT0 on the port's BOOT line, NRST on
  EN, 8E1. It finds the chip by its PID and the flash by its family's
  size register, erases only the pages (or an F2/F4's sectors) the image
  touches, writes and reads back to compare; it reads the flash to the
  card and erases it. Read protection is said and kept; "Borrar" removes
  it by the bootloader's own READOUT UNPROTECT, which erases everything.
  In the simulator against `tools/fake_stm32_boot.py` (F103, F411, G071);
  no STM32 on the bench yet.
- **The Programmer speaks SWD.** A third kind of board: an Arm Cortex-M
  through its debug port, on the pins of a header UART port (TX is SWCLK,
  RX is SWDIO, EN is NRST), bit-banged by a new `aos_io_swd_*`. It finds
  the chip (an RP2040 behind its multidrop DP, with the dormant wake-up
  and TARGETSEL), writes a `.hex`, `.elf`, `.uf2` or `.bin` and reads it
  back to compare: nRF52 through its NVMC, STM32F0/F1 through their flash
  controller, RP2040 and RP2350 through their boot ROM's functions (the
  RP2350's debug port is ADIv6; tried only in the simulator). Read protection is
  said and kept; an nRF52's can only go with an erase of the whole chip
  through its CTRL-AP. And the **RTT console**: what a running firmware
  writes through SEGGER RTT, read from its RAM into the log, with a line
  typed in the portal going down to it. Reading a chip's whole flash by
  SWD is left out on purpose (`docs/plan/PROGRAMADOR.md`). In the
  simulator, against an emulated target (`sim/swd_sim.c`,
  `P4_SIM_SWD=nrf52840|stm32f103|rp2040`). On the board, with a Pico on
  `uart.b`: found, and a blink written and verified in 0.4 s, after two
  fixes the board showed (its DPs, left awake, answering all at once; the
  ROM's table of functions not starting on a word). The clock calibrates
  itself when the port opens, and Detectar measures it: 1005 kHz for the
  1000 asked (the first guess gave 390), about 1.14 MHz at most this way. A test firmware for
  it, built with the Mac's own clang, is in `tools/swd_test/blink_pico`.
- **The Programmer writes Arduinos.** A new kind of board, "Arduino", next
  to "ESP32": an AVR through the bootloader it already has, as the Arduino
  IDE does with avrdude. STK500 v1 (optiboot on an Uno, a Nano or a Pro
  Mini, and the old ATmegaBOOT at 57600), STK500 v2 (the Mega 2560) and
  AVR109 (Caterina: a Leonardo or a Micro on the USB host, sent to its
  bootloader by the 1200-baud touch and found again when it comes back as
  another device). The board is reset by DTR on USB, or by the port's EN
  line wired to RESET on the header, and the protocol is found by trying,
  in the order the USB ID makes likely. The chip comes from its signature.
  It writes the `.hex` the IDE exports, every page read back and compared;
  it refuses the "with_bootloader" one, which only an ISP can write. It
  reads the flash to the card (each page twice) and writes a dump back
  without touching the bootloader; it erases the program and keeps the
  bootloader. The list shows `.hex`, `.elf` and `.uf2` files for the
  families that take them; the portal page has the same choice
  (`"family":"avr"` in its API). The wiring card says that a 5 V board's
  TX needs a divider or a level shifter to reach the P4. In the simulator,
  against `tools/fake_avr_boot.py` (optiboot, ATmegaBOOT, the Mega's and
  Caterina on a pty, speaking only at their own speed): write, verify,
  read, erase and a dump written back, byte for byte, with the four.
- **The Programmer reads and erases.** "Leer la flash" copies a board's
  whole flash (or a range, from the portal) to the card, in
  `firmware/volcados/`, named after the chip, the board's MAC and the date,
  with a `.json` beside it (chip, revision, range, SHA-256); with the stub
  every 16 KB piece is checked by the MD5 the target computes. A dump comes
  back in the list as firmware, so writing it puts a board back as it was,
  or clones it onto another. "Borrar la flash" erases all of it, after
  asking. On the board, an AmoledOS watch (ESP32-S3, 16 MB) on its own USB:
  read whole in 121 s, written back in 98.5 s with its MD5 checked, and
  it came back with all its settings. In the simulator, against
  `tools/fake_esp_rom.py`, which now speaks the stub's read: dump, erase,
  write back and read again gave the same flash, byte for byte.
- **A USB serial port no longer goes deaf after its device restarts.** A
  port at rest whose input transfer had failed (an ESP32-S3 restarting into
  its program at the end of a job did it) never received another byte:
  the CDC-ACM driver does not submit a failed transfer again. Such a port
  is now opened anew, and the Programmer retries once over USB; before, it
  took pulling the cable. "Could not record" was the English for the
  Programmer's "No se pudo grabar": it is "Couldn't flash" now.
- The first steps of a universal programmer (`docs/plan/PROGRAMADOR.md`):
  the service is split into a core and families (ESP32 is the first), and
  it reads `.hex`, `.elf` and `.uf2` into regions for the families to come
  (SWD, Arduino, STM32), with a test on the Mac (`tests/flasher_img`).
- `aos_hal_sha256_begin/update/end`: SHA-256 over data that comes in
  pieces.

## 0.22.2 — 2026-10-26

- **Cartero**, a new app on the card: an API client in the manner of
  Postman, on the board and in the portal. Requests by hand (GET, POST,
  PUT, PATCH, DELETE, HEAD, OPTIONS) with params, headers, a body (JSON
  with a validity mark and Formatear, text, XML, form, GraphQL) and auth
  (Bearer, Basic, API key, inherited); the response with its status, the
  four times as a bar, headers, and the body as a JSON tree whose values go
  into variables with a tap. Tests in JavaScript with Postman's `pm` (and
  the old globals), run by the app's own interpreter on the board and by
  the browser in the portal; collections with folders that run in sequence
  (iterations, a pause, `setNextRequest`, stop at the first failure);
  environments and globals whose `{{variables}}` change the server without
  rewriting a request. The files are Postman's own (Collection v2.1,
  environments), so collections go both ways. A portal page, `#cartero`,
  with the same editor, runner and environments, that sends straight from
  the browser or through the board (no CORS, the board's network).
  `apps/cartero/tools/fake_api.py` is an API to try it against. Tried on
  the board against an HTTPS test server.
- Cartero tells a certificate it cannot verify ("El certificado del
  servidor no se pudo verificar") from a TLS handshake that did not finish
  ("No se pudo establecer la conexión segura"); they were one message, and
  it sent the first test on the board looking at the wrong thing.
- **A big TLS session ticket no longer locks a server out.** A server that
  handed out a 5.5 KB ticket broke the next connection on the board (its
  ClientHello did not fit the 4 KB output buffer, -0x6a00), and every one
  after it until a restart. Tickets that would not fit are not kept (up to
  3 KB are), and a handshake that fails while resuming a stored session
  forgets it and tries once more without it. Any app over HTTPS or wss://
  had it; it was seen with Cartero. `tools/fake_tls_tickets.c` reproduces it.
- Cartero's name in the language packs, and the app in the simulator.

## 0.22.1 — 2026-10-25

- **Impresoras 3D**, a new app on the card: every 3D printer in the house.
  A list with each one's state, heaters, progress, time left and the hour
  it ends; a printer's status (progress ring, the job's picture, pause and
  cancel, heaters, preheat by material, a temperature chart, a Bambu's AMS),
  controls (jog, home, extrude, fan, speed, flow, light, motors off,
  emergency stop), files, camera and G-code console. Notices when a print
  ends, fails or pauses, from the background. Eight protocols: OctoPrint,
  PrusaLink, Bambu Lab (LAN mode), Klipper/Moonraker, Duet RRF, Elegoo
  SDCP, FlashForge and Creality. A portal page, `#impresoras`, with the
  printers live and the list to edit. Tried on the board with three MK3S
  on OctoPrint; the others against `apps/impresoras/tools/fake_printers.py`.
- **TLS against a device's own authority**: `aos_tls_open_trust()` verifies
  the certificate against a PEM and a name the app gives (a Bambu Lab
  printer: its CA and its serial number) instead of the bundle and the
  address, still refusing anything else. For Impresoras 3D.
- Impresoras 3D's name in English and German, and the app in the simulator.

## 0.22.0 — 2026-10-25

- **Widgets chosen on the board.** The home screen's edit mode has
  "+ Widget" (clock, sensors, Home Assistant, Monitor, Claude), and a tap
  on a widget opens its sheet: its size (2×2, 4×2, 4×4), what it shows,
  and a way to take it off. Until now widgets came only from the portal.
  Settings, Edit home screen, says where. A widget long pressed starts the
  edit mode, as an icon does, and in it a widget held a moment drags to
  another place or page. Apps describe their widget with
  `aos_ui_describe_widget()`.
- **A sensor widget** (`widget sensors`): up to six of the sensor service's
  values, CO₂ and particles coloured by their level; on its own it picks
  CO₂, temperature, humidity, pressure and the like, or the ones chosen.
- **The Home Assistant widget shows chosen entities**, up to eight in a
  4×4, instead of the favourites.
- A widget's data in `menu.txt` grows from 63 to 255 bytes.
- **A folder of photos behind the lock screen**: another of them, at
  random, every time the board locks. Photos' palette, "Lock screen: the
  whole folder, rotating"; Settings, Wallpaper, keeps the current one or
  takes it off. Picked on a thread of its own, nothing written at each lock
  (`aos_ui_lock_album_set()`).
- **The home screen's photo stays in memory** with an app in front: going
  home showed the gradient for a second and a half while it was decoded
  again. Cameras lets it go while it shows HD (`aos_ui_wall_photo_spare()`).

## 0.21.6 — 2026-10-23

- **Accent colour of one's own** (Settings, Wallpaper): nine of iOS's
  system colours. `AOS_C_ACCENT` is a call now (`aos_theme_accent()`), so
  apps built against the new header follow it.
- **A wallpaper that follows the time of day**: night, dawn, day, dusk and
  evening, a little different every minute, on the home and lock screens.
- **The lock screen's clock**: large or medium, at the top or in the
  middle, white, the accent, or the lock photo's own colour.
- **System sounds**: locking, unlocking, notifications, calls,
  screenshots, recordings and an optional keyboard click
  (`aos_ui_sound()`). Off with the control centre's bell, which takes the
  place of its second orientation button, or in Settings, Sound.

## 0.21.5 — 2026-10-22

- **Screen recording.** The control centre's Grabar button records the
  screen to an MP4 in the card's `/videos`, games and cameras included,
  with a red dot in the status bar. The PPA turns each frame into YUV and
  the P4's hardware H.264 encoder compresses it, 70 ms a frame between
  them: 15 fps on a quiet screen, 7-9 while apps move. `/api/screenrec`.
  (The control centre's Apagar, which did what Bloquear does, made room.)
- **Photo wallpapers.** A photo behind the home screen and another behind
  the lock screen, chosen from Photos' viewer (the palette at the top
  right), darkened as much as each photo's brightness asks so the names
  read on it. Kept in PSRAM, and let go while an app is in front.
- **Cameras.** The viewer converts each picture straight into the panel's
  framebuffer, with no copy through LVGL; it opens the camera's SD stream
  and a button switches to HD; the turn button turns the picture, not the
  whole system; and the colour conversion is a little quicker. A 704x576
  doorbell runs at 7-9 fps without dropping frames.
- **Lock screen** no longer draws the home screen hidden under it: with a
  photo, 143 -> 108 ms a full redraw.
- **Folders** turn a whole page with each swipe.
- In English and German, Settings says On and Off instead of "Sí"; sensor
  states say Active and Inactive.
- Measured and left off by default: a draw unit that hands fills and photos
  to the PPA or the AXI-GDMA (`draw_hw`), and the PPA converting camera
  frames (`video_hw`): on this board both lose to the CPU, because the work
  is bound by PSRAM. Documented in docs/CAMERAS.md.

## 0.21.0 — 2026-10-22

- **Caños, a pipes game** (`apps/canos`, from the card). Join the tank to
  the drain before the liquid runs: turn the pipes (Turn) or lay the
  missing ones from a tray (Complete), in Easy (the valve by hand), Normal
  and Hard (it opens when the countdown ends). Six plants with their own
  liquid, ten generated levels each: water, fuel, acid, crude oil, lava and
  liquid nitrogen, each running and looking its own way, drawn per pixel,
  with leaks that spread into puddles. Gamepad, its own sound, English and
  German. Played on the board: 23-30 fps while the liquid runs. No firmware
  change: the app and its language files are new in `apps.zip` and
  `lang.zip`.

## 0.20.3 — 2026-10-22

- **An SCD4x that stops measuring is set up again.** A moment without
  power leaves an SCD41 idle, and its last result was shown as new, "ok",
  for as long as it stayed so. With nothing new for four periods it starts
  again; the SCD30 likewise. SCD41 tried on the board.

## 0.20.2 — 2026-10-21

- **A smaller firmware: 7.52 MB down to 6.09 MB,** its slot from 5 % to
  23 % free. The fonts from 24 px up and the 44 and 72 px icons are
  compressed (1 MB less). LVGL decompresses with one shared state and the
  board draws on two cores, so compressed glyphs are taken one at a time:
  without that, big text came out as noise. The clock's digits stay
  uncompressed. Redrawing a whole screen costs 6-9 % more, measured on the
  board.
- **The apps' translations live only on the card.** The firmware carried
  every app's English and German as well as `lang.zip` did (438 KB): now
  it carries the system's only. An app copied without its language files
  shows in Spanish.
- **MPU-9250 tried on the board,** and two fixes for the MPU family: a chip
  that reset on a loose wire came back awake at its factory ranges with
  the compass shut off (3.3 g at rest, a frozen compass), and is set up
  again now; and the first reading after setting it up gave about 4 g.
- Módulos says "1 sensor", not "1 sensors".

## 0.20.1 — 2026-10-20

- **Buttons with garbage after coming back to an app.** Leaving an app that
  stays alive freed its language catalogue, and coming back loaded it
  again elsewhere; LVGL's button matrices keep pointers to their labels,
  so in English or German PWM's mode and knob rows came back blank or
  showing pieces of other strings. Any app with such buttons could show
  it. A catalogue now lives as long as its app.
- **Five servos on a PCA9685 tried on the board** from the PWM app, one by
  one and then in a wave: the video and photos are in the README.

## 0.20.0 — 2026-10-19

- **PCA9685 in the PWM app.** A "16 servos" module declared in
  `modules.txt` (`module servos i2c.ext chip=pca9685 addr=0x40`) adds its
  sixteen outputs to the PWM app's pin sheet and to its portal page: PWM,
  servo and LED channels with the knob and the patterns, 12 bits, one
  frequency a chip (24-1526 Hz, held at 50 Hz while a servo is on it). An
  `aos_io_pca_*` API for any app; the sensor service recognises the chip and
  never takes it for an INA219; I2C ports are shared by every user at once
  (docs/MODULES.md).
- **Datalog keeps logging through a change of language,** and language
  packs up to 1 MB are read (the system's had passed 256 KB and was dropped).
- **AHT10 told from AHT20, "Es otro chip" in Módulos, Bus names every
  address from the catalogue, each I2C chip at its own speed** (the PCF8591
  at 400 kHz read anything), **a candidate lists what else it may be**, and
  the light sensors' range changes no longer give one absurd reading.

- **112 sensors, read by themselves.** The sensor service went from twelve
  chips to 112, from what Adafruit, SparkFun, Seeed, Waveshare, Pimoroni,
  DFRobot, M5Stack and the GY-xxx boards sell: temperature and humidity
  (SHT2x/HTU21D/Si7021, SHTC3, HDC1080/2080/302x, AM2320, MCP9808, TMP117,
  MLX90614...), pressure (BME680/688 with its gas heater, BMP180/388/581,
  DPS310, LPS22, MS5611, QMP6988), air quality (SCD30/40/41, SGP30, SGP40/41
  with Sensirion's VOC and NOx indices, CCS811, ENS160, SEN5x, SPS30,
  PMSA003I), light (VEML7700/6075, TSL2561/2591, TCS34725, APDS-9960,
  LTR390, OPT3001, Si1145, MAX44009), motion and compass (the MPU family
  with the MPU-9250's AK8963, ICM-20948/42688, LSM6DS, BMI160, QMI8658,
  BNO055, ADXL345, LIS3DH and six magnetometers), power (INA260/3221/228,
  MAX17048, ADS1015, PCF8591, MCP342x, NAU7802, MCP9600), distance (VL53L0X/
  L1X, VL6180X, URM09, TF-Luna, RCWL-9620) and more (MAX3010x with the
  pulse, MPR121, Seesaw, AS5600, DS3231, PCF8574). On SPI the MAX31855/
  31856/31865 and MCP3008/3208; on plain GPIOs the DHT11/22, HC-SR04, HX711,
  flow meters, rain gauges, anemometers, Geiger tubes, PIRs and contacts;
  on a serial port the MH-Z19, Senseair S8, PMS5003, SDS011, PZEM-004T and
  the LD2410/LD2450 radars. Autodetect only reads and never probes where a
  write could change a chip (a mux, a DAC, an expander); 29 emulated chips
  of every family read at once in the simulator without one taken for
  another. The catalogue, the module arguments and the wiring:
  [docs/SENSORS.md](docs/SENSORS.md).
- **Up to 12 values a sensor and 32 sensors**, each value with its key and
  its quantity; `aos_sensor_values()` gives them all, and
  `aos_sensor_text.h` says them as Módulos does (names, units, glyphs,
  errors).
- **Módulos' "Agregar módulo"** picks what it measures first, then the chip;
  GPIO sensors get their pins (and a second one), serial ones their port.
  The portal's form groups the chips the same way.
- **Datalog** reads every value of a sensor, not only the first four, with
  the unit the service says, and two new kinds: sensors on pins and serial
  sensors.
- **Pulses and counts in the HAL** (`aos_io.h`): edges timed by an
  interrupt, a pulse out, bits clocked in, and edges counted by the PCNT,
  for the DHT, HC-SR04, HX711 and pulse sensors and for apps.
- **The OTA slots fit in the first 16 MB.** The flash is mapped with 24-bit
  addresses, so an image past 16 MB fails its verification; the old
  `ota_1` reached 128 KB beyond that line. Both slots are now 7.94 MB, the
  most that fits. An update over Wi-Fi still works on the old table while
  the image is small; the new table needs one full flash by serial
  (`p4os-rev1_3-full.zip`, docs/BUILDING.md).

## 0.19.0 — 2026-10-19

- **Datalog** (`apps/datalog`): a data logger for the header's sensors.
  Each reading is a value written to its own CSV in `/datalog` with the
  date and time, every N seconds, minutes or hours or at set times of day:
  an I2C, SPI or 1-Wire sensor of the sensor service (a BME280, the
  MAX6675, a DS18B20...), a GPIO read with its pull-up or pull-down, an
  ADS1115 input (its range, in volts, counts or scaled through two points
  into a unit of one's own) or the board's own Wi-Fi signal and memory.
  Low and high alarms with hysteresis tell with a sound and a message over
  any app, or only with a note in the CSV, and can drive a GPIO (a relay)
  while they last. A chart per reading from an hour to the whole file, a
  portal page (`#datalog`) with the live values, the charts and the files;
  it goes on in the background and starts with the board while it logs.
  Tried on the board with a MAX6675 and a DS18B20
  ([apps/datalog/README.md](apps/datalog/README.md)).

- **MAX6675 thermocouples, in Módulos and in Bus.** The sensor service reads
  SPI chips too, declared in `modules.txt` (`module horno spi.a
  chip=max6675`, with `cs=` for a second one on the same wires): each round
  opens the port with the chip's own CS, reads it and closes it. Módulos
  adds one from its form (chip, SPI port and CS) and shows it as
  "spi.a CS49"; an open thermocouple and a chip that does not answer are
  said in words. Bus has a "MAX6675: temperatura" example, and the
  simulator emulates one (`P4_SIM_SPI_A="48=max6675"`). Tried on the board
  with a type K probe: 156 reads without an error, 26 to 63 °C in 15 s
  with a lighter at the tip (docs/MODULES.md).

- **DS18B20 thermometers in the sensor service.** A GPIO port with a
  module line becomes a 1-Wire bus (`port gpio.ow pin=28`, `module ds18b20
  gpio.ow`): every DS18B20, DS18S20, DS1822 or MAX31850 a search finds there
  is read each second, named after its serial (`ds18b20_A1B2C3`, the same
  at every boot), and `rom=28-...` gives one a name of its own. One
  conversion for the whole bus starts at the beginning of a round and is
  read at its end, while the I2C and SPI chips are read. A GPIO port with
  no such line is never driven. Módulos' form picks a GPIO port or a free
  pin and writes both lines.
- **Apps that start with the board.** An app with
  `AOS_APP_FLAG_BACKGROUND` can ask to start hidden at every boot
  (`aos_ui_boot_start_set()`): a data logger that goes on after a power
  cut or an update. Settings, Developer lists them and takes one off; the
  portal has `GET/POST /api/apps/boot` (docs/APPS-P4.md, "Starting with
  the board").

- **An app working in the background is never closed by the limit of
  apps alive**, and can show a glyph of its own in the status bar
  (`aos_ui_status_icon_set()`). Opening four more apps closed Datalog and
  its logging stopped until it was opened again; now the limit only takes
  apps with nothing running. Datalog shows a red dot while it logs.
  And the sensor service's pins count for no app: with a 1-Wire bus held
  750 ms a second, the app in front was taken for one driving pins and was
  never closed.

## 0.18.0 — 2026-10-17

- **Pinball 3D** (`apps/pinball`): a 3D pinball after Space Cadet, upright,
  with six tables chosen in a carousel: Noche de Zombis, Robots en Órbita,
  El Templo de la Jungla, El Gran Circo, Casino Real and La Isla Pirata.
  Each has its own layout and ramp (a loop to the right, the same to the
  left, a rope bridge, the big top's two ramps, a straight one up to a slot
  machine, a spiral into a whirlpool), toys after the machines of the
  eighties and nineties (a zombie to beat, a robot that swallows the ball,
  a rolling boulder, a human cannonball, a merry-go-round, a roulette, a
  ghost ship, the Kraken), a video mode on the DMD, and its own launch and
  pause buttons, sounds and music. Missions, locks and multiball, skill
  shot, kickback, ball save and tilt; touch or a USB gamepad. Each table is
  a Python module rendered in Blender through the game's camera, with its
  depth, so the ball passes behind ramps and toys; a new table is a module
  and a pack, with no new code. Measured on the board: 68-70 fps (3-6 ms a
  frame); Casino Real dipped to 38-45 in its video mode until the DMD
  redrew only the dots that change; now 63-70.
  PSRAM only; a table takes 10-11.6 MB of pictures
  ([apps/pinball/README.md](apps/pinball/README.md)). Its six art packs
  (`pinball_<table>_p4.pak`, 19 MB) are rendered on the author's machine:
  attached by hand to the first release that has it, carried over after.
- **Home screen: edit mode without leaving it.** A swipe turns the page in
  edit mode too, and an icon held still for a moment (150 ms) is the one
  that drags; before, the pages did not scroll while editing, and taking a
  second app back to the page it came from meant "Listo", a swipe and edit
  mode again. A drop on another page now stays there: the item kept its old
  page and the saved menu put it back where it came from (a folder or an
  app alike).
- **Home screen: the dock is edited too.** Its icons drag like the pages':
  along the dock, out onto a page, and an app of a page goes in; in a full
  dock it changes places with the one it was dropped on.
- **Folders show twelve apps a page upright**, three across and four down,
  instead of nine.
- **No more `flash_mmap` errors at boot with a core dump in flash.** IDF's
  summary of the dump maps its partition, which sits at 28 MB, beyond what
  quad flash maps (16 MB); it was tried first every time and failed. The
  dump is read with flash reads alone, as it already was after that.

## 0.17.0 — 2026-10-17

- **Emulador** (`apps/emulador`): fourteen consoles as an app from the
  card. The NES, Game Boy and Color, Game Boy Advance, Super Nintendo, Mega
  Drive, Master System, Game Gear, ColecoVision, PC Engine, Neo Geo and the
  Atari 2600, 7800 and Lynx, in eleven modules (`/apps/emulador/<core>.so`)
  that load only while one of their games plays; the app finds them in
  515 ms the first time and 31 ms after. A library that opens on the last
  game and the picture it was left on, upright and lying down, each
  console's own pad on the screen, USB gamepads and a second player on the
  keyboard, four save states and an automatic one with pictures, `.sav`
  battery saves, fast forward, and zipped games inflated once to the card.
  A page in the portal takes games, BIOS files and saves, and opens a game
  on the board. Measured there: the Game Boy Advance at 59.7 fps (5-7 ms a
  frame) with gpSP's RISC-V recompiler, once the instructions that rev 1.3
  lacks were left out, and Metal Slug at 59 fps (13-17 ms) with a sprite
  cache in PSRAM that keeps what the frame on screen uses. Each core keeps
  its own licence in its module; Snes9x and the Mega Drive's Z80 are
  non-commercial ([apps/emulador/README.md](apps/emulador/README.md)).
- **Touch: five fingers, and a finger resting beside another.** The GT911
  reports five points and the HAL read two; now `aos_touch_points_n()` and
  `aos_hal_touch_frames_n()` give up to `AOS_TOUCH_MAX` (5), and the
  two-finger functions are as they were. A finger that lands while another
  rests counts after 30 ms instead of waiting for the chip's next report,
  which never came for fingers that do not move: the emulator's d-pad with
  a button held did not work before it. The simulator's scripts take
  `fingers <ms> x1 y1 [x2 y2 ...]` (docs/APPS-P4.md, "Five fingers").
- **Duke Nukem 3D: a new game from the menu no longer hangs.** After
  choosing the skill, the game waited for its voice in an empty loop that
  on DOS the sound card's interrupt ended; here the game's own task mixes
  the sound, so it spun forever and starved core 0. The wait mixes the
  sound now, and the startup's 0.75 s pause is gone
  ([apps/duke3d/README.md](apps/duke3d/README.md)).
- **For emulators, four things in the firmware's table** (asked by
  `apps/emulador`; docs/APPS-P4.md, "Emulators"): `aos_hal_code_sync()`,
  code written at run time made visible to the instruction fetch (a
  recompiler's output in the PSRAM heap); `aos_hal_module_open/sym/close()`,
  .so modules of an app's own from the card's `apps/<app>/` (one core per
  console), which `build_apps.sh` checks, `install_apps.sh` installs and the
  CI packs; `aos_hal_usb_kbd_held()`, the USB keyboards' keys held right
  now; and `aos_hal_display_refresh_request()`, a refresh rate while the
  app is in front, the closest that keeps the panel's blanking wide enough.
- **The panel at 60 Hz.** Its pixel clock is 80 MHz instead of 60, which
  gives room for 60 Hz with ~3.9 ms of blanking for the refresh's restart,
  twice 0.16.0's margin: measured with Duke Nukem 3D at 640x400 filling
  core 0, no frame lost (`POST /api/panel/qos?mhz=60` goes back).
- **USB: the OTG port after the host.** Stopping the USB host now clears
  the session overrides it had set on the High-Speed controller, which the
  OTG modes inherited. And docs/USB.md, "When the computer sees nothing",
  lists what kept a Mac from the board on 2026-10-16: a bad cable, macOS's
  accessory prompt, and something plugged into header pins 25/27, the OTG
  connector's own data lines, which spoiled every High-Speed transfer
  until it was unplugged.

## 0.16.0 — 2026-10-16

- **No more blue flashes when a game uses all of core 0.** Duke Nukem 3D at
  640x400 flashed the screen a few times a minute, more the longer the
  board was on: the task watchdog found core 0's idle task starved every
  5 s, printed its register dump from its interrupt, and the panel's
  refresh, restarted by an interrupt every frame, missed a restart. Core 0
  is the apps' workers' and its idle task is not watched any more; core
  1's is. Measured on the board: 3 flashes in two minutes, each 30-37 ms
  after a watchdog trigger, then none. It was not PSRAM bandwidth. The
  panel's vertical blanking is wider too (120 lines of front porch instead
  of 24: the refresh at 51 Hz instead of 55), for the smaller delays that
  were left: none at 640x400 nor at 640x480 after that.
- **The panel's refresh, measured** (`/api/sysmon`, `system.panel`): frames
  that ran dry, restarts that came late and when, and the watchdog's
  triggers; `POST /api/panel/qos` tries the interconnect's priorities and
  the vertical blanking (docs/MEMORY.md). The panel comes up from core 1,
  and its interrupts run with the cache suspended (1.3 KB of internal RAM).
- **Duke Nukem 3D** (`apps/duke3d`): Chocolate Duke3D, the Build engine and
  3D Realms' game, as an app from the card, no firmware changed. 30 fps at
  320x200 and 480x300 (the game's own rate; 59 and 34 uncapped), with the
  effects and the Sound Blaster's FM music synthesised on the board (OPL3 on
  DBOPL, through Apogee's own AdLib driver), the touch pad of Doom with Duke's
  buttons (jump, crouch, items), a USB gamepad, saves, and the shareware or
  the full game's `DUKE3D.GRP` in the card's `duke3d/` (none is included).
  640x400 and 640x480 too, at 15-21 and 15-18 fps, clean with the panel's
  fixes above (they use all of core 0, which flashed the screen before them).
  GPL v2, and the Build licence for its engine; the details and the traps
  (int32_t as long, 1996 C under gcc 14, a pixel budget that ran out) in its
  README.

## 0.15.1 — 2026-10-15

- **The web portal speaks the board's language.** The portal, the pages the
  apps bring (23) and the API's messages followed nothing but Spanish: now
  English and German too, about 1,900 texts, following Settings, Language
  (the login screen as well). The portal asks the board its language
  (`/api/auth`) and the catalogs come from the card at `/lang/<code>/`:
  `_portal.lang` and one `web.<page>.lang` per page, in the packs' format,
  read by the browser and never by the board. A page marks its texts
  `P.tr('...')` (docs/PORTAL-PAGES.md, "Languages"), and
  `tools/gen_lang.py` finds them as it finds `_()`. Numbers and dates take
  the language's form (a decimal point in English). Nothing in the portal
  tells a missing file by an error's text any more, only by its 404.
- **The Programmer speaks the interface's language.** Its messages are
  formatted in the flashing service, which the translation tool did not
  read: with the board in English they came out in Spanish. So did the C6
  update's errors and the pendrive's, which the HAL writes; it now keeps the
  reason as a key that Settings translates. English and German added.
- **The Programmer talks to WCH's newer USB-serial chips.** A CH343 or
  CH9102 (vendor `1a86`, pid `55d2` and up: the ESP32-P4-Nano's, for one)
  is a standard CDC-ACM device under the CH340's vendor id; it went to the
  CH34x driver, whose own requests reset the target but left the data
  stuck (`TX transfer timeout`, "No response"). The USB host now takes a
  CDC-ACM interface first, whoever made the chip, and the vendor drivers
  only when there is none.
- **The Programmer reads an ESP32-P4 image and checks its revision.** A
  merged P4 image has its bootloader at 0x2000, and the chip went
  unrecognised. The chip revisions an image accepts (from its header) are
  read too, and an image for other revisions is refused before anything is
  written: an ESP32-P4 v3.1 with a build for v0.0-v1.99 would have been
  flashed and never started. The wiring help says GPIO35 for the P4's BOOT.
- **The Programmer flashes an ESP32-P4 v3.1 or v3.2.** Those revisions come
  out of reset with their flash unpowered, and esptool powers it right after
  connecting; esp-serial-flasher does not yet (its issue 184), so the first
  erase hung. The Programmer runs esptool 5.3.1's sequence before the stub
  goes up. Tried with an ESP32-P4-Nano (v3.1, a CH343 on USB): ESPHome's
  2.7 MB image written and MD5-checked in 254 s at 115200 baud, and the
  board started it.
- **Two more of esp-serial-flasher's guesses, corrected.** Flash encryption
  is read from FLASH_CRYPT_CNT, as esptool does (the library counted the key
  purposes' bits, and the Nano came out "encrypted"), and an erase gets 30 s
  per MB, esptool's margin, instead of 10.

## 0.15.0 — 2026-10-13

- **Python** (`python.so`, from the card): MicroPython 1.29 with double
  floats, big integers and complex numbers. **A console** on the board with
  a keyboard made for Python (a bar of the words typed most, history,
  auto-indent), or a USB or Bluetooth keyboard; `input()` and `help()` in
  the interface's language. **The card** is its filesystem: `open()`, `os`
  and `import` as on any MicroPython board, `.mpy` too. **The network:**
  `socket` and `tls` over the firmware's connection (https:// with the
  system's certificates), and micropython-lib's `requests` and `mip`
  inside: `mip.install()` fetches libraries into `/python/lib` with their
  dependencies. **Apps:** every `.py` in `/python/apps` is an app of its own
  in the launcher, drawing with the `aos` module (Lua's names, plus a loop
  of its own around `aos.frame()`, MicroPython's `framebuf` over the canvas,
  RGB565 images); seven samples, written there the first time. The heap
  grows from 2 MB to 12 MB as a program asks and goes back when it ends.
  On the board: `fib(24)` in 481 ms, a megabyte downloaded and written to
  the card in 2 s, a sample app at 50 fps.
  [apps/python/README.md](apps/python/README.md).
- **Python's page in the portal** (`#python`): the board's console from
  the browser, the card's programs, apps and libraries with an editor; a
  program runs in the console, an app opens on the board with its output
  and its errors under the editor; `mip` by name.
- `tools/fake_mip.py`: a fake micropython-lib index and web server (HTTP or
  HTTPS) to test the network without outside servers.
- **Two apps of one module no longer pull the code from under each other.**
  The loader's `dlopen()` hands back the module already loaded, with no
  count, and `dlclose()` unloaded it outright: the apps of `lua.so` and
  `python.so` share one copy, and closing one took the code from the next
  (going from one Python app to another without passing through the home
  screen: an illegal instruction, and a restart). A module is unloaded now
  only when none of its apps is alive, and the same goes for the scan and
  for an app that fails to start. Tried on the board: five Python apps and
  three Lua scripts one after the other, with no restart.
- **`fsync` and `ftruncate` for the apps.** Python's `f.flush()` reaches the
  card now (the size shows before the file is closed).
## 0.14.0 — 2026-10-12

- **CAS, a computer algebra system** (`cas.so`, from the card): Giac, the
  engine of Xcas, built as an app (exact arithmetic, algebra, calculus,
  equations, matrices) behind six views. **Calculate:** results drawn as a
  book prints them, a two-dimensional editor and a maths keypad (or a USB
  or Bluetooth keyboard). **Graph:** six functions, pan, pinch, trace.
  **Geometry:** constructions with points that drag and everything built on
  them following, and exact measurements (4√2, 25/4, 16π). **Statistics:**
  four lists, charts, six regressions, seven distributions, tests.
  **Finance:** TVM, loans with their table, rates (TNA, TEA, TEM), NPV and
  IRR. **Sciences:** the periodic table, molar mass, equations balanced
  exactly, gases, solutions and pH; 41 physics formulas that solve for any
  variable, a projectile, the CODATA constants; Punnett, Hardy-Weinberg,
  DNA, growth. Portrait and landscape, Spanish, English and German. On the
  board: the engine opens in ~0.5 s and the bench's 23 lines take 1-92 ms
  each. [apps/cas/README.md](apps/cas/README.md).
- **CAS's page in the portal** (`#cas`): the calculator from the
  computer's keyboard, the grapher's functions, the statistics lists in and
  out as CSV, and the plot on the board's screen saved as a PNG.
- `cas.so` is GPL-3.0-or-later (Giac); the firmware stays MIT
  ([THIRD-PARTY.md](THIRD-PARTY.md)). The CI builds its engine
  (`apps/cas/engine/build_engine.sh`) and keeps it in its cache.
- **The card's apps keep going when the screen turns.** The loader never
  passed an app's `resize()` on: every `.so` app was destroyed and created
  again when the screen turned, though twenty of them (ARKANOS, Claude
  Jump, Doom, Maps, Mila, CAS...) know how to lay themselves out again.
  Created again within the same tick, the module was not reloaded either,
  and CAS, whose engine starts once per load, came back without it and
  closed. The UI also stood still ~5 s while CAS stopped its engine, which
  is why `/api/screen.bmp` failed right after turning. The simulator links
  the apps without the loader, so it never showed.
- **Booting does not open every app any more.** What each app says about
  itself (id, name, colours, order, flags, its AIC icon) is kept in
  `/data/apps.cache`, checked by the file's name, size and date and by the
  firmware's ELF hash; only a new or changed `.so` is opened to be
  described. On the board with 44 modules: the scan went from 2.6 s to
  0.5 s, and `cas.so` (5 MB) no longer costs ~0.6 s at every boot.
- **Each release carries its firmware's ELF** (`p4os-<rev>.elf.xz`), so a
  crash dump from a released firmware can be read: `tools/coredump.sh`
  takes the version from the dump, downloads that release's ELF and keeps
  it only if its hash matches the dump's.

## 0.13.5 — 2026-10-11

- **BLE activates Xiaomi sensors from the board.** A Xiaomi with its auth
  service (0xFE95 with 0x0010 and 0x0019; the LYWSD03MMC and its kin) gets
  "Activar (Xiaomi)" in the GATT explorer, on the board and on the portal's
  page. After a warning (the sensor forgets its previous key), the app runs
  the register pvvx's TelinkMiFlasher does: the sensor's id, a P-256 key
  exchange, HKDF-SHA256 of the secret into the new bind key, and the id
  sent back encrypted. When the sensor accepts, the key is kept in
  `ble/claves.txt`, the sensor reads at once, and the key is shown to copy
  into Home Assistant. Tried with a stock LYWSD03MMC: accepted in ~5 s.
- **Crypto for the apps** (`aos_hal.h`, "Crypto"): random bytes from the
  chip, SHA-256, HMAC, HKDF and P-256 key pairs and ECDH, on the mbedTLS
  the firmware already had for HTTPS (`components/aos_hal/aos_crypto.c`,
  shared with the simulator). The BLE app needs this firmware or later.
- The simulator's stock Xiaomi takes a connection and an activation, and
  then encrypts its readings with the new key; `apps/ble/test` runs the
  whole exchange on the Mac.
- **The released firmware says its version.** Every firmware built by the
  CI said "1" in the portal: in the IDF's container git refused the
  checkout and had no tags, so `git describe` failed. Fixed from this
  release on.

## 0.13.4 — 2026-10-10

- **BLE's GATT client connects at 15-30 ms.** At NimBLE's default
  30-50 ms a stock Xiaomi thermometer let the service discovery hang until
  the ATT timeout: on the board 4 tries out of 6 failed after 35-43 s and
  the other 2 took 16-17 s. The connection now asks for 12-24 × 1.25 ms,
  latency 0 and a 2 s supervision timeout: 10 out of 10 went through in
  7-15 s. A peripheral that wants slower asks afterwards and is given it as
  asked; the request and the update are logged.
- **The GATT explorer in the portal's page too.** Connect, read all, and
  per characteristic read, write and listen, from the computer, on the
  board's connection; it goes on with the board's screen elsewhere or
  locked.
- **Hi-Link presence radars read in words** (LD2410 and kin). Their frames
  are told by their content wherever they show: a report reads as who is
  there and at what distance (engineering mode with its gates, light and
  OUT pin), a command and its answer by name and outcome. On a module
  named `HLK-`, the UART bridge's 0xFFF2 gets a button that sends the
  documented permission command with the factory password, without which
  it reports nothing over Bluetooth. Tried with an LD2410: "someone still
  at 4.67 m", ~11 frames a second.
- Asking again for the device already connected no longer cuts the
  connection (NimBLE answered `BLE_HS_EDONE` while the old link was torn
  down), and that code reads as what it is.

## 0.13.3 — 2026-10-10

- **BLE keeps up to 2048 devices, not 256.** At a fair the screen said
  256: the table had a fixed top, and phones change their private address
  every few minutes, each a new device. It now starts at 256 and doubles up
  to 2048 (~0.8 KB each in PSRAM; the sensors' two hours kept apart, for 64
  of them), a device is found by a hash of its address, and "seen since
  launch" counts them all, forgotten ones too. Airwaves and the portal say
  when the top is reached and how many were forgotten, and the page says
  how many fit in its live answer. In the simulator, `P4_SIM_BLE_CROWD=N`
  adds that many phones changing address every minute.
- **A Wi-Fi scan no longer cuts a first connection.** 0.13.2's scan
  borrowed the radio from any station not connected yet, also one that was
  connecting to a network in reach (right after boot, say): the attempt was
  let go. It now borrows it from a station that has failed at least once
  (away from home), or after 2.4 s of a first attempt; and two scans at
  once (the portal's and the board's) give it back only when both are done.

## 0.13.2 — 2026-10-09

- **Scanning for Wi-Fi works away from home.** With a saved network out of
  reach the station retries for ever, and the IDF refuses to scan while it
  is connecting: the Network app and the portal's Wi-Fi page found nothing
  (seen at a convention). The scan now borrows the radio, as AmoledOS did:
  the retries stop, the attempt is let go, the scan runs, and the station
  looks for its network again. Connected, it scans as before.
- **Away from home the board no longer restarts every minute.** The
  network check restarts a board with no network after a minute (for a C6
  that came up without it), at most twice, but its count was left in the
  cache and lost at each restart: it said "try 1 of 2" for ever. The count
  is written to PSRAM now (and the hang and C6-link checks' too, which had
  the same flaw), and no restart happens when the station says why it has
  no network: the network is not around, or the password is wrong. Tried on
  the board with a saved network that does not exist: scanned, and stayed
  up.
- Drawing tried on the board by finger and with a USB mouse: it works.
- `tools/console_log.py` records the serial console to a file, for what
  the portal cannot show (no network at all, a boot loop). Opening the port
  restarts the board.

## 0.13.1 — 2026-10-08

- **A crash's core dump says which firmware made it.** The board reads the
  dump's own notes (IDF's summary fails here: it maps the whole partition)
  and gives the firmware's ELF sha, whether that is the firmware running now
  or the other OTA slot's, and its version, plus the crashed task, pc, ra and
  cause. The sha is 16 characters now (it was cut at 9).
  `tools/coredump.sh` decodes only against `build/elf/<sha>.elf` and refuses
  when that ELF is not there, instead of trying others: an old dump read
  against today's code pointed at the wrong lines.
- A new dump is noted at boot as unread, with the time it was first seen:
  the log and the screen say so once, and the portal's Registro and Firmware
  pages until it is downloaded, marked read or erased.
- `POST /api/coredump/test`: a panic on purpose, to try all of it.
- **Apps in the background** (Settings, Developer): an app kept on leaving
  is closed instead if it holds 1 MB of PSRAM or more and has nothing
  running (header pins, sound, the microphone, a recording, the worker, or
  the app saying so with `aos_ui_set_busy()`); below 8 MB of free PSRAM the
  hidden ones go too. "Close on leaving" and "Keep open" are the other
  modes. The page lists what is open and what each one holds; the log says
  each decision and whether a closed app gave its PSRAM back. Measured on
  the board: Photos, Pixel Art and Drawing (2.1, 2.0 and 1.7 MB) now close;
  the games already did, and give all their memory back.
- VNC stays open while it has a session, so going home does not drop it.
- Settings' restart button says "Restart the board" in English (it said
  "Reset", the stopwatch's word).

## 0.13.0 — 2026-10-08

**RF reads the Meshtastic message, not just measures the packet.** Only the
RF app changed; no firmware update needed over 0.12.

- **Tap a LoRa packet to read its Meshtastic frame** (apps/rf/README.md):
  the decoder demodulates the packet (sync, dechirp, Hamming, CRC) and reads
  the Meshtastic header that travels in the clear - who to whom, hops. With
  the channel key it decrypts the payload (AES-CTR, Meshtastic's open
  scheme) and shows a text message. The key is the user's to give - the
  public default, or one typed on the board or pasted in the portal
  (`rf/mesh_key.txt` on the card); none are built in or kept in the sources.
  Direct messages encrypted to another node's public key are not read (that
  needs the node's private key). Closed the loop on the board between two of
  the user's own nodes.
- **Decode on the board fixed:** the same decoder worked on the Mac but
  always failed on the board. Two 32-bit/embedded traps: a sample count
  times the bandwidth overflowed a 32-bit `long` (it is 64-bit on the Mac),
  truncating the signal so sync never caught the preamble; and `cosf`/`sinf`
  were called with large arguments, where the board's single-precision libm
  loses accuracy and smeared the reference chirp. Fixed with 64-bit maths and
  by keeping those angles small.

## 0.12.0 — 2026-10-08

**BLE, a Bluetooth LE scanner on the card,** with the firmware it needs
(`aos_hal_ble_*`) and fonts that draw more than Latin-1; and RF measures
LoRa. Update the firmware first: BLE uses functions 0.11 does not have.

- **BLE, a Bluetooth LE scanner and analyser on the card**
  (apps/ble/README.md): who is near and what each one is, a radar by
  estimated distance with a finder that beeps, the readings thermometers
  broadcast (BTHome, pvvx/ATC, MiBeacon, Govee, Ruuvi, SwitchBot, Qingping,
  Inkbird, Eddystone TLM) with two hours of history, CSV and MQTT, the
  statistics of the air, a device's advertisement explained structure by
  structure, a GATT explorer, favourites and names, and its page in the
  portal. Encrypted sensors (stock Xiaomi MiBeacon v4/v5, BTHome v2) are
  read with their key, kept in `ble/claves.txt`. If a link drops while it
  scans, it says so. Needs this firmware.
- **Bluetooth LE for apps** (docs/BLUETOOTH.md): `aos_hal_ble_*`, a raw
  scanner into a PSRAM ring and one GATT connection of the app's own,
  next to the phone and the computer (NimBLE now allows 3 connections).
- **Fonts:** typographic punctuation, symbols (currencies, arrows, maths,
  check marks...), Latin Extended-A and Greek in the text sizes; a name
  with a typographic apostrophe, as a Mac's own, no longer shows a box.
  `aos_text_safe` asks the font what it can draw, and the phone's and the
  computer's names go through it.
- **RF measures LoRa** (apps/rf/README.md): each packet in the band - when,
  where, how long, how strong - with the spreading factor and bandwidth its
  preamble shows, named after a Meshtastic preset when it is one, and the
  channel's busy share over the last minute. Found on synthetic packets of
  five presets at three sample rates, a weak one too, and on the board with
  two Meshtastic nodes: every message and its acknowledgement as MediumFast,
  the band's hopping neighbours kept off the list. Bands has Meshtastic's
  default channel of a region and preset (ANZ and MediumFast: 926.125 MHz).
- **RF's controls are one bar:** mode, bands, settings, speaker and keeping
  things, each a sheet; the spectrum and waterfall got the room.

## 0.11.1 — 2026-10-07

RF, after trying it with real remotes on the board. Only the app changed:
`rf.so`, its page and its language packs.

- **Real remotes decode whole.** With a copier remote the codes came out
  cut anywhere (21, 23 or 28 bits of a 24-bit code). The detector's noise
  floor sat at the noise's low quantiles, so a real stick's noise opened
  trains by itself and kept them open, and a remote that came in the middle
  was cut. The floor is now the noise's mean, and a train that does not
  stand 4 dB over it is let go. Two remotes, three codes and eight buttons
  came out right on the board; weak signals are found better too (18 dB
  down: 6/6, 4/4 and 3/3 repeats, from 2/6, 3/4 and 3/3).
- A code valid as both **EV1527 and PT2262** is named by its data pins, and
  its details show the other reading.
- Two buttons of one remote pressed within 2 s are two lines, and the tail
  of the last repeat is no longer listed as something unknown.
- **Tapping the spectrum** tunes to the signal near the finger, and the
  scale's frequencies can be tapped.
- **Volume and mute** in the app (a speaker button) and on its page; the
  frequency keypad is dark, as the system's others.

## 0.11.0 — 2026-10-07

**RF, a software radio on the card** (apps/rf/README.md). Needs this
firmware: it uses the raw USB, live data and esp-dsp it brings.

- **RF, a new app: the spectrum and waterfall of an RTL-SDR** (an RTL2832U
  stick) on the USB host. Drag or tap to tune, type a frequency, bands,
  gain, sample rate and step. At 2.4 Msps on pins 25/27 it moves 4.8 MB/s
  without losing a sample, 25 frames a second. Its driver is librtlsdr,
  inside the app (GPL, as Doom's engine): `apps/rf/README.md`.
- **Raw USB devices for apps** (`aos_hal_usb_raw_*`): an app can drive a
  device none of the board's drivers takes - control and bulk transfers,
  and a stream into a PSRAM ring. In the simulator, the Mac's own device
  with `P4_SIM_USB=1` (`docs/USB.md`, "Raw devices").
- **RF listens:** broadcast FM, AM (the airband) and narrow FM (amateurs,
  PMR, marine), with a squelch, through the speaker or a USB sound card,
  and on with the screen locked or another app in front. 36-40 % of core 0
  at 240 ksps with the spectrum running.
- **RF reads 433 and 868 MHz:** the Data mode lists the remotes and
  sensors around (EV1527, PT2262, Nexus, Prologue by name; anything else by
  its modulation, widths and bits), keeps them in a CSV of the day and can
  publish them over MQTT.
- **RF keeps things:** a screenshot, the audio as WAV, the raw signal (I/Q)
  on the card, and plays a recording back as if it were the radio.
- **RF in the portal** (`#rf`): the spectrum and its waterfall in the
  browser, tuning by clicking, the modes and settings, Data mode's list, the
  recordings to play, download or delete.
- **Live data for the apps' pages** (`/api/live`, `aos_hal_live_*`): an app
  puts values and takes messages in memory, for what changes too often for
  a file on the card.
- **esp-dsp for the apps:** the firmware carries it and lends its 16-bit
  SIMD routines (dot products, decimating FIRs, FFTs) and biquads; on the
  P4 a float multiply-add costs ~5 cycles whatever the code
  (`docs/APPS-P4.md`, "DSP").
- Apps that draw straight to the panel (Video, Doom, Mapas...) no longer
  draw over the lock screen when they are open under it
  (`AOS_UI_OVER_LOCK`).

## 0.10.1 — 2026-10-06

- **A crash while booting, about one boot in 18, is gone.** It showed only
  after an OTA (the trial image was rolled back), but any restart could fall
  over during the card's app scan and start again by itself. The app loader
  synced the whole cache after each `.so` with the other core drawing the
  boot screen; it now syncs the module's own block by address range. 4 bad
  boots in 70 before, none in 107 after (docs/MEMORY.md).
- Network, Wi-Fi: the channel graphs and the live signal are drawn once into
  a picture when their data change, so the page scrolls smoothly over them.
- `tools/boot_loop.sh`: restarts the board over and over and keeps the log
  and the core dump of every boot that falls over.
- When the network does not come back after a restart, the log is saved to
  the card (`/logs/sin-red-N.txt`) before the board tries again: the cure
  that works, a power cycle, wipes the log kept in PSRAM.

## 0.10.0 — 2026-10-06

**The workshop on the card** (docs/MODULES.md): four apps that use the
drivers of 0.9.2, each with its wiring drawing on the board and its page in
the portal.
- **EEPROM:** reads, writes and edits serial memories: 24xx (I2C), 25xx
  and 25Qxx flash (SPI), 93xx (Microwire). Finds the chip and measures its
  size by writing, a hex editor with find and undo, versions with CRC32 and
  MD5, a compare, and the protection pins explained per family.
- **PWM:** seven channels on any free pins, 1 Hz to 20 MHz, a knob,
  patterns (ramp, breathing, strobe, sine), servo pulses in microseconds and
  an analog level through an RC filter.
- **Infrarrojo (Infrared):** a learning remote: NEC, Samsung, Sony, JVC,
  Panasonic, RC5, RC6 or raw, remotes drawn from their buttons, and
  SmartIR's library of TVs, air conditioners, fans and lights in a pack
  (`infrarrojo_p4.pak`, MIT).
- **CAN:** a bus analyser on the TWAI controller: frames, by id, sending,
  signals decoded from a DBC, recording to the card. Opens in listen only.
- Tried on the bench on 2026-10-05, with drawings and photos in
  docs/MODULES.md: PWM at 998 Hz, 5 kHz and 50 Hz at once, a servo end to
  end, the analog level at 1.34 V asked and 1.313 V measured; a 12-LED
  WS2812B strip on 3.3 V data; a monitor's remote learned (Samsung 0x0707)
  and sent back, and SmartIR's "volume up"; a 24LC256 found, sized, read,
  edited, written and restored, its CRC32s matching on a computer; CAN in
  its self test (the real bus waits for the transceivers).

**Two more apps from the card**
- **Dibujo (Drawing):** up to eight layers, brushes, shapes, text, fill,
  selections, a grid with a magnet, rulers, symmetry, deep undo; by finger,
  USB mouse or joystick; PNG out, pictures in to trace over.
- **VNC:** a computer's screen on the board. RFB 3.3 to 3.8 (and Apple's
  3.889), VNC passwords, Tight with JPEG on the P4's engine, ZRLE, Hextile,
  CopyRect. Touch, trackpad, or a USB mouse and keyboard; a keyboard bubble
  that floats over the remote screen and is dragged anywhere; one monitor of
  several, from the server's list (ExtendedDesktopSize) or marked with a
  finger, which then costs only its own pixels. Tried against a MacBook Air
  with two monitors.

**The system**
- Settings: **Restart** at the bottom of the list.
- A hang now ends in a panic instead of a plain restart, so it leaves a
  core dump to read.
- `aos_ui_hwmouse_handler()`: an app takes the USB mouse's own reports
  (its buttons and wheel), as VNC, Dibujo and PWM's knob do.
- A header pin let go rests at its off level through its pull; a servo
  switched off no longer moves on a line left weakly high.
- The new apps' names in the system's packs (Drawing, Infrared), and their
  strings in the catalogs built into the firmware.

## 0.9.2 — 2026-10-05

**The Programmer over the USB host** (docs/USB.md)
- The host's USB serial ports (`usb0`...) are in the Programmer's list,
  in the app and the portal, and an ESP32 dev board goes into its
  bootloader by itself through RTS and DTR, as esptool does. A C3, C6, S3
  or H2 on its own USB (USB-Serial-JTAG) gets the sequence its USB logic
  decodes. Tried with an ESP32 on a CP2102 (6.6 s) and an ESP32-C3 (1.5 s).
- The Programmer waits up to 3 s for a USB port that is away (a chip that
  restarts comes back as a new device).
- Espressif's USB-Serial-JTAG no longer shows a "?" after its name.
- docs/SECURITY.md: reaching the portal from outside home through a
  Tailscale subnet router (Home Assistant's add-on), with nothing on the
  board.

**The workshop's drivers** (docs/MODULES.md), for the apps of 0.10
- `aos_io_pwm_*`: PWM on any header pin by the LEDC, seven channels, servo
  pulses, hardware fades.
- `aos_io_dac_*`: an analog level through an RC filter, by the
  sigma-delta modulator (the P4 has no DAC).
- `aos_io_ir_*`: raw infrared in (a demodulating receiver) and out (an IR
  LED and a transistor, the carrier settable), by the RMT.
- `aos_io_can_*`: CAN by the TWAI controllers, normal, listen only and a
  self test that needs no transceiver.
- `POST /api/expansion/selftest` tries them all on a free pin.
- The simulator emulates serial EEPROMs (24xx, 25xx, 93xx), loops IR back
  with a remote in the room, and has a car on its CAN bus.

## 0.9.1 — 2026-10-05

**A gamepad in every game** (docs/GAMEPAD.md)
- A USB gamepad or joystick on the host plays every game from its title to
  its last panel: 2043, ARKANOS, Atasco, Blackjack, Buscaminas, Burbujas,
  Chatarra, Claude Jump, Claudito, Dados, Doom, Flappy, Gemas, Golf, Mila,
  Monster Hop, Neon Snakes, Simon, Topos, Truco, Turbo, and Atrapa in Lua.
  The same roles everywhere: A (buttons 1/2), B (3/4), L/R (5-8), START
  (9/10), the D-pad or the stick. On the panels the D-pad moves an outline
  and A presses; it appears only once the pad is used, so touch looks the
  same as before.
- The retro canvas presses its own buttons from the pad and lights them
  (docs/RETRO.md); it was written for 0.9.0 and went in after its tag.
- `aos_pad.h` and `aos_pad_menu.h` (header only, no new firmware) for the
  apps; `aos.pad()` for the Lua scripts.
- The simulator fakes a pad: `P4_SIM_PAD=1` (the keyboard) and the scripts'
  `pad` command.
- A d-pad that the pad reports as the X/Y axes (many cheap ones) is read
  as directions, not as a stick pushed to the end: Turbo turned at full
  lock at a touch.

**Retro canvas**
- The CPU scales it by default: the PPA left the first row of each small
  block wrong, and Atrapa left a trail behind every falling star.
  `retro_hw` in `/api/settings` turns the PPA back on; `/api/sysmon` shows
  the canvas's rate and its scaling cost.

## 0.9.0 — 2026-10-05

**The portal's security** (docs/SECURITY.md)
- Requests from other sites and DNS rebinding are refused: the API answers
  only the portal's own pages, and only to the board's IP or name.
- Trusted networks: on any other Wi-Fi the portal is closed (or asks for
  the password) and the board does not announce itself on mDNS. The USB
  cable always gets in; the board's own network counts as home. The network
  the board is on when this firmware first boots becomes trusted.
- A password for the portal, set only on the board (Settings, Portal web):
  PBKDF2, a growing wait after wrong ones, sessions as `HttpOnly`
  `SameSite=Strict` cookies, a login page and "Cerrar sesión". A token for
  the scripts in `tools/` (`P4OS_TOKEN`).
- `/api/auth`, `/api/login`, `/api/logout`.
- HTTPS on port 443, switched on in Settings, Portal web: the board makes
  its own authority (limited by `nameConstraints` to `.local` names and
  private addresses) and the portal's certificate signed by it, renewed by
  itself. Trusting the authority once on a Mac or an iPhone
  (`/api/tls/ca`, Settings, Security in the portal) takes the browser's
  warning away. TLS 1.2 with AES-GCM first. On untrusted networks plain
  HTTP redirects there; the session cookie is `Secure` over HTTPS.

**USB host**
- Settings, USB, USB host: a switch of its own, beside the OTG connector's
  mode and remembered across restarts. Devices go on the 40-pin header
  (5 V from pin 1), on pins 21/23 (the P4's second, Full-Speed controller,
  moved off GPIO26, the backlight, onto GPIO24/25: it works while the OTG
  connector is a keyboard or a disk), on 25/27 (the OTG connector's
  High-Speed lines: 7.4 MB/s from a pendrive with wires under 15 cm; with
  70 cm the port reset failed), or on both at once: P4OS carries its own
  copy of ESP-IDF's host library (`components/usb`) that drives the two
  controllers as two root ports. Hubs work too, though wiring the devices
  directly is recommended (a hub without its own supply can drop off for a
  moment when something is plugged into it).
- Every device is listed in Settings and `/api/usb`, with what the board
  does with it, also the ones nothing takes.
- Pendrives (FAT32) at `/usb`, `/usb2`, `/usb3`: Files and the portal.
- Keyboards (any, by their HID report descriptor; Latin American or US
  layout, dead-key accents, Caps Lock's LED) type into the open text
  field, and Notas; media keys work anywhere; mice move a pointer (the
  wheel scrolls, right is back); gamepads and joysticks for games
  (`aos_hal_hid_gamepad_get`).
- MIDI keyboards and controllers (`aos_hal_midi_read`/`_send`, and MIDI
  thru to the computer).
- USB serial: Arduinos and CH34x, CP210x, FTDI adapters as ports `usb0`,
  `usb1` of the Terminal.
- Webcams (MJPEG) as cameras of the Cameras app while plugged in.
- USB sound cards and headsets: the board's sound goes there instead of
  its speaker, at the board's volume, and their microphone records in place
  of the board's (Settings, USB, USB audio).
- A Raspberry Pi Pico in BOOTSEL mode is a drive at `/usb`: copying its
  `.uf2` there programs it.
- A device whose enumeration fails is tried again while it stays plugged
  in; serial devices stay open between uses of the port (an FTDI lost the
  first packet after every reopen).
- The host's DMA buffers stay in internal RAM: in PSRAM a serial port read
  garbage.

**Bluetooth**
- The board asks for encryption only when the phone or the computer has not
  started it: the "encryption failed (13)" at every boot is gone.
- `strncasecmp`, `strcspn` and `fprintf` for the apps.

**More apps with their own page**
- **Recorder:** the recordings on the card, to listen to, download or
  delete; the app sees what the page deletes (it looks at its folder every
  two seconds).
- **Weather:** the place chosen with a real keyboard, from Open-Meteo's
  search, and the week's forecast. The app keeps its place in
  `/data/clima_lugar.txt` too, and takes it from there.
- **Quotes:** which rates the board shows, with today's values beside them.
  The app reads its list from `/data/cotiz.txt`; until now there was no way
  to choose it on P4OS.
- The portal serves byte ranges (`Range`, 206): Safari plays audio and video
  from the card, a player seeks without downloading the whole file, and a
  page can read only a file's header.

## 0.8.0 — 2026-10-04

**Notes, a new app**
- Notes with styles (sizes, bold, italic, colours, highlighters, headings,
  quotes, eight kinds of bullets, numbering, checkboxes) and task lists
  (priorities, subtasks, drag to reorder), in an editor and a Spanish
  keyboard of its own. One Markdown file per note in `/sdcard/notas`; a QR
  or the computer's keyboard to share one. Its fonts travel in
  `notas_p4.pak`. apps/notas/README.md.

**The phone: music and actions**
- The control centre and the lock screen show and drive the iPhone's music
  (AMS) when the board plays nothing itself; Settings, Bluetooth, "Música del
  iPhone" turns it on.
- The notification centre has the phone's own actions: answer and reject a
  call, clear a message on the phone. Only the ones the phone declared.
- An incoming call takes the whole screen, over the lock screen too, with
  Reject and Answer, until the phone withdraws it.
- `/api/bt` gains `music`, `media` and what the phone plays.

**Red**
- Every LAN sweep is saved to the card's `/redes` as one NDJSON file, with
  the Wi-Fi networks around scanned at its end (the newest 40 are kept).
- The sweep keeps every host's MAC: lwIP's ARP table holds 10, so it is
  read after every batch of pings and during the port probes. A host that
  answers ARP and ignores everything else (phones, Windows) now counts, as
  "ARP only". `aos_hal_net_arp_table()`, `aos_hal_net_mac()`.
- A Red page in the portal: start a sweep and follow it (`GET`/`POST
  /api/net`), the saved ones as tables with each MAC's maker, what changed
  since the one before (hosts new, gone or moved to another address, ports
  opened and closed, networks), a graph of the channels with the least busy
  of 1, 6 and 11, CSV and the raw file. IEEE's register dropped in
  `/redes/oui.txt` names every maker.

**The apps' own pages in the portal**
- An app on the card can bring its page to the web portal: a JavaScript
  module in its `web/` folder, which `tools/install_apps.sh` puts in the
  card's `/web` and the portal loads at startup. No firmware, no restart; a
  broken one does not break the portal. docs/PORTAL-PAGES.md.
- Notes, Pixel Art, Lua, Maps and the 3D viewer moved their pages out of the
  firmware this way (`app.js` from 5300 lines to 2565).
- New pages: **Radio** (the nine keys by drag and drop, the list, a search
  of radio-browser.info, what plays on the board; `GET`/`POST /api/radio`)
  and **Cameras** (`/cameras.txt` edited by fields, with a preview).

**Settings, Developer**
- Show touches (a ring under every finger the GT911 reports) and fps
  (LVGL's renders plus the apps' flips), over everything; they stay on
  after a restart.
- The log's level: errors, warnings, or everything this build has.
- The drawing preferences of `/api/tune`, by name and with their measures:
  where LVGL draws and how many rows, the panel's buffers, the PPA's copies,
  the games' bands; and back to the factory values.
- Restart, and restart into safe mode without holding BOOT (one boot only).
- Settings keeps a page scrolled where it was when it rebuilds it.

**The release carries more of itself**
- The CI builds the C6's firmware (`c6.bin`, for the card's `/firmware`),
  the colour emoji pack (`emoji.pak`, from Noto's tag
  `v2026-09-24-unicode18_0`) and the Notes app's fonts (`notas_p4.pak`),
  the two packs the same files byte for byte as the ones built by hand, and a tag's
  release takes them along with the firmware, the apps, their portal pages
  (`web.zip`) and the languages. Only the games' art is still attached by
  hand.

## 0.7.0 — 2026-10-04

**Bluetooth and colour emoji**
- Bluetooth with the phone: NimBLE on the P4, the C6's controller through
  esp_hosted. From AmoledOS: pairing by numeric comparison, the iPhone's
  notifications (ANCS), its music (AMS), battery and time. The board shows
  up in the iPhone's Settings > Bluetooth (it advertises the HID service,
  which is what iOS lists there) and the pairing code comes up over
  everything. `GET`/`POST /api/bt`.
- Colour emoji in any text, from Noto's 4012 (sequences, skin tones, flags
  and keycaps included): the card's `/fonts/emoji.pak`, built by
  `tools/gen_emoji.py` and put there by `tools/install_emoji.sh`. Banners
  and the notification centre now go through the same text filter as the
  lock screen. docs/EMOJI.md.
- **Bluetooth keyboard mode:** the board as a computer's keyboard, mouse and
  media keys (HID over GATT), with the phone connected at the same time. The
  Macro pad, the portal and the apps send keys over Bluetooth when there is
  no USB cable, and the Macro pad says BLE. Settings has a Bluetooth page:
  the phone, its battery, forgetting it, the keyboard mode and the computer.
  docs/BLUETOOTH.md.

**The ESP32-C6, updated from the P4**
- esp_hosted 3.0.9 on the P4 (it was 1.4.7), with esp_wifi_remote 1.6.5.
  It still talks to the C6's factory firmware, and its own options put the
  SDIO buffers and its task stacks in PSRAM.
- `c6/` is the C6's firmware, esp_hosted 3.0.9 with Wi-Fi and BLE, built by
  `tools/build_c6.sh`. The P4 installs it from the card: Settings, Update,
  or `tools/install_c6.sh`. No cable, no programmer.
- The way back too: `tools/c6_app_from_flash.py` takes the factory app out
  of a backup of the C6's flash, and the P4 sends it the same way.
- docs/C6.md: versions, the update, the measured throughput, and the
  serial recovery through J7.
- The C6's Wi-Fi buffers are the P4's `CONFIG_WIFI_RMT_*`: 32 TX buffers,
  or downloads fall to 0.4 MB/s with a new C6.
- `POST /api/wifi/ap` switches the access point, `GET /api/fs/bench` times
  a read from the card, `GET`/`POST /api/c6` show and start a C6 update.

## 0.6.0 — 2026-10-03

**The lock screen**
- The time, the date, the messages and the music. A free swipe up unlocks.
- When it locks: at boot, and after the screen has been off for the time
  chosen (as soon as it goes off, or 1 to 60 minutes later).
- An optional code of 4 or 6 digits, kept as a salted SHA-256. Wrong codes
  make the pad wait longer each time.
- A forgotten code is removed from the BOOT button's safe mode.
- Settings, Lock screen: when it locks, the code, and what it shows.

**The workshop**
- **LED Strips**, a new app: an addressable strip on any free pin
  (WS2812B, WS2811, SK6812, SK6812 RGBW), with 13 effects and WLED's power
  limiter. It runs as a service, with the app closed and after a restart.
- **1-Wire in Bus:** it searches the bus and reads every DS18B20 live, and
  sets its resolution.
- An RC522 example in Bus's SPI tab, and SPI tested on the board at 1, 10
  and 40 MHz.
- A real BME280 read on the board.

**System**
- **Languages:** English and German now also live in the firmware. The card's
  pack and the firmware's are joined string by string, so the languages work
  with no card and a card older than the firmware is still complete.
- **The link to the C6 is watched.** Twice, during an OTA, the Wi-Fi died with
  the rest of the board alive, until RESET. Now three Wi-Fi calls to the C6
  in a row with no answer (or one out for over 20 s) log every task and
  restart the board, which comes back with network in under 30 s. Tested by
  freezing the task that takes the C6's replies (`POST /api/wifi/linktest`).
- Diagnostics shows the C6's firmware version, when the C6 reports it.
- Folder miniatures fit glyph and text icons, and the folder-rename
  keyboard is dark like the others.
- The install scripts use IPv4 straight away: the language packs go up in
  seconds, not minutes.
- The CI checks each app with readelf, and a new push cancels the run still
  going.


## 0.5.0 — 2026-10-01

The first public version. Before this, P4OS was built in private from the
day the board arrived (2026-09-28). It starts at 0.5 because much of the base
is already done.

**System**
- Shell with icon pages, folders, a dock, the control centre and
  notifications, in portrait or landscape.
- Apps loaded from the microSD as `.so` files, with their code in PSRAM.
- The panel has three frame buffers that the apps can draw into and flip,
  with the work split across both cores.
- Internal RAM audit: about 290 KB free with everything running.
- OTA through two slots, with rollback and an on-trial boot. The previous
  boot's log and crash dumps can be read from the portal.
- The hang watchdog and the network watchdog.
- The BOOT button: home, a screenshot, and safe mode.

**Connectivity**
- Wi-Fi through the ESP32-C6 (esp_hosted 1.4), mDNS (`p4os.local`), and the
  web portal.
- The board's own access point, with a QR to join it and another for the
  portal.
- USB OTG at high speed: keyboard, media keys, mouse, gamepad, MIDI and a
  network over the cable; disk mode with the microSD.

**Settings**
- Wi-Fi, Bluetooth switch, USB, Display, Sound, Wallpaper, the expansion
  header, Language, Date and time.
- Storage: the card by kind of file, and eject.
- Update: both slots, and going back to the other one.
- Diagnostics: temperature, CPU, reset reason, safe mode, the crash dump.
- About: the portal's addresses, with a QR.

**Apps**
- Built in: Files, Photos, Music, Clock, Calendar, Calculator, Converter,
  Home Assistant, MQTT, Claude, Bus (I2C/SPI/GPIO), Modules, Terminal,
  Programmer, Modbus, Bench, Electronics, Monitor, Network tools and Macro
  pad.
- From the card: twenty-one games, Doom among them, and ten tools: Maps,
  Radio, Cameras, Video, Visor 3D, Pixel Art, Recorder, Tuner, Weather and
  Quotes, plus Lua.

**Languages**
- Spanish, English and German.

**Not yet**
- Bluetooth.
- Real I2C and SPI chips, and the programmer against another ESP32, are
  still to be tried on the bench.
- A rare hang after a software restart.
