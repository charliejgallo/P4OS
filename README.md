# P4OS

An iPhone-style operating system for the
[**Waveshare ESP32-P4-WIFI6-Touch-LCD-5**](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-5.htm)
([wiki](https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-5)). It is a 5"
720×1280 touch board with an ESP32-P4 (two RISC-V cores at 400 MHz and
32 MB of PSRAM) and an ESP32-C6 that does the Wi-Fi, the Bluetooth and,
since 0.34, the Zigbee radio.

**[The project page](https://charliejgallo.github.io/P4OS/)** has the
pictures, every app in the Store, and an installer that flashes the board
from Chrome or Edge over USB, with no tools to install.

It has a home screen with pages, folders and a dock, a control centre and
notifications, and a lock screen with an optional code, and it runs in
portrait or landscape. There are twenty-five built-in apps and, since
0.30, a **Store** that installs more than a hundred others on the microSD,
loaded as shared objects:

- **A store of its own:** the board lists, installs and updates its apps
  from a catalogue published with each release, and fetches its own next
  firmware. Other people's repositories can be added beside the official
  one.

- **Games:** forty-six, among them Mila (a Sokoban with a black cat in
  Blender 3D), Monster Hop, a racing game, golf, a robot RPG, a 3D pinball
  with six tables, pool, a pirate ship and an armed rover on five planets
  in 3D, kart races for one or two, a roguelike in pixel art,
  mini golf in six worlds, a bridge builder with physics, a tower defense over ten worlds, a pipes game with six
  liquids, Doom at 35 fps and Duke Nukem 3D; and an emulator of
  fourteen consoles, the Game Boy Advance and the Neo Geo at full speed.
- **Old computers, since 0.40:** an Amiga 500, a Commodore 64 and 128 (with
  CP/M), a ZX Spectrum, a TI-99/4A, a PC XT/AT booting FreeDOS, ScummVM's
  adventures and the Arduboy, each its own app and each tried on the board
  at the real machine's speed; since 0.42, an Atari ST too, and since 0.42.1
  a PC with a 486 that runs **Windows 95**, installed on the board from your
  own CD ([the guide](apps/pc386/WINDOWS95.md)).
  [More below](#old-computers).
- **Linux, since 0.41:** a RISC-V computer emulated on the board that
  boots Linux 6.12 with an MMU to a shell in about 7 s, with the board's
  network. [More below](#linux).
- **Tools:** notes with task lists, a street map with offline zones,
  internet radio, IP cameras, video, a 3D viewer, a tuner, a drawing app,
  a VNC viewer for a computer's screen, every 3D printer in the house
  (OctoPrint, PrusaLink, Bambu Lab, Klipper, Duet, Elegoo, FlashForge,
  Creality) with its camera, a computer algebra system with
  graphs, geometry and statistics, a data logger for the header's sensors,
  Lua, and Python (MicroPython).
- **An agenda, since 0.42:** events that repeat, tasks, birthdays and
  reminders, with Google's, iCloud's and Outlook's calendars by their
  address; and **Ramas**, a client for GitHub's repositories.
- **A web portal** for files, updates, the log and the network sweeps, and a
  page for every app that wants one, which the app brings from the card;
  since 0.35 a phone on the portal is also a gamepad.
- **Messages, since 0.35:** Telegram with your own account (MTProto written
  in C), mail over IMAP and SMTP, a Meshtastic client, and **a Telegram bot
  of the board's own** that answers in a chat and sends what its rules say
  (a door opened, a screenshot at an hour). [docs/BOT.md](docs/BOT.md).
- **Cameras, since 0.35:** a USB webcam as a security camera that records
  H.264 when something moves and is an RTSP camera for Frigate, and as a
  camera that sees (faces, people, objects, hands, QR and barcodes) with
  Espressif's esp-dl on the board.
- **Network speakers, since 0.38:** the board's sound on an AirPlay, Google
  Cast or DLNA speaker (Sonos, Denon, Yamaha, many TVs), in stereo, chosen
  from the Control Centre as on an iPhone.
  [docs/NETWORK-AUDIO.md](docs/NETWORK-AUDIO.md).
- **Bluetooth with the phone:** the iPhone's notifications on the board, in
  colour emoji, its music, and its calls answered or rejected from the
  board; and the board as a computer's wireless keyboard and mouse.
- **Bluetooth keyboards, mice and gamepads for the board, since 0.42:** up
  to three, used everywhere a USB one is.
- **USB:** the port becomes a keyboard, mouse, gamepad, MIDI device, network
  or disk for a computer; and the board is a USB host on its 40-pin header,
  two ports at once: pendrives, keyboards, mice, gamepads, webcams, sound
  cards, MIDI and serial devices.
- **A Wi-Fi network of its own,** joined with a QR code.
- **Ethernet, for a board that has the module:** a W5500 on the header,
  and tools for a wired bench: a tester for a network port, finding a
  device of unknown address, a capture for Wireshark.
- **The workshop:** I2C, SPI, 1-Wire and GPIO on the 40-pin header, with
  112 kinds of sensor read by themselves (temperature, pressure, air
  quality, light, motion, current, distance...), addressable LED strips on
  any free pin (WLED's way), a serial terminal, an ESP32, Arduino and SWD programmer,
  RS485 with a Modbus tester (master, slave, monitor, a TCP gateway) and
  DMX512 (a test console, an analyzer, RDM, an Art-Net and sACN node, and a
  lighting console for a phone), a bench supply and scope, an EEPROM reader and writer, a PWM and
  servo generator with an analog level (and sixteen more servos on a
  PCA9685), a learning
  infrared remote with SmartIR's codes, a CAN bus analyser, and a logic
  analyser with ten protocol decoders for the 24 MHz USB boxes or an
  ESP32 with its own firmware. Each one was tried on the bench with real
  parts, wiring diagrams and photos included.
- **Zigbee, since 0.34:** the board is a **Zigbee hub** of its own, where
  almost any device can be joined and tried (sensors, relays, dimmers,
  Tuya devices, IR blasters), and it can **pose as a device** on Home
  Assistant's network (ZHA or Zigbee2MQTT) to test the coordinator; both
  from the board or from a phone through the portal. [More below](#zigbee-a-hub-a-test-bench-and-a-fake-device).
- **Drawn icons, since 0.34:** two packs, 3D toy and Line, as System parts
  in the Store; the usual circles stay a choice.
- **A software radio:** an RTL-SDR stick on the USB host gives a live
  spectrum and waterfall, broadcast FM in stereo, AM for the airband and
  narrow FM for hams and PMR, and the 433/868 MHz remotes and weather
  sensors decoded, with recordings of all of it and a page in the portal.

A desktop simulator runs the same UI code, so most of it can be built and
tried without the board.

It descends from [AmoledOS](https://github.com/charliejgallo/ESP32S3_AmoledOS),
a smartwatch firmware for a 1.8" board. The app model, the portal and many
of the apps came from there, redrawn for a screen five times larger.

<p align="center">
  <img src="docs/img/sim-home.png" width="230" alt="The home screen">
  <img src="docs/img/sim-mila.jpg" width="230" alt="Mila, a Sokoban with a black cat">
  <img src="docs/img/app-monsterhop.jpg" width="230" alt="Monster Hop">
</p>
<p align="center">
  <img src="docs/img/sim-home-landscape.png" width="700" alt="The home screen in landscape">
</p>

<p align="center"><em>The captures come from the simulator, which draws the
same pixels as the board.</em></p>

## Getting started

A new board needs a cable once, and nothing after that.

1. **Flash it.** `esptool.py --chip esp32p4 chip_id` says which silicon the
   board has; download `p4os-rev1_3-full.zip` (chip v1.x) or
   `p4os-rev3_x-full.zip` (v3.x) from the
   [latest release](https://github.com/charliejgallo/P4OS/releases/latest),
   unpack it and, from inside the folder,
   `esptool.py --chip esp32p4 -p <port> write_flash @flash_args`.
   Or, in Chrome or Edge, with the
   [project page's installer](https://charliejgallo.github.io/P4OS/#install),
   which also tells which chip the board has.
2. **Put a microSD in**, formatted as FAT32. An empty one is fine.
3. **Join the Wi-Fi** in Settings → Networks, and pick the language.
4. **Open the Store** and get the apps you want. They install and open
   with no restart; a game's art comes in packs, the extra ones chosen on
   its page.
5. **Later versions arrive by themselves:** the Store updates the apps,
   and Settings → Update fetches the next firmware from GitHub, checks it
   and installs it on a tap.

| The Store | An app's page | Its description and extras | Settings, Update |
|---|---|---|---|
| <img src="docs/img/app-store.png" width="170"> | <img src="docs/img/app-store-app.jpg" width="170"> | <img src="docs/img/app-store-extras.jpg" width="170"> | <img src="docs/img/app-update.png" width="170"> |

[docs/INSTALL.md](docs/INSTALL.md) is the whole of it, step by step: a new
board from nothing, a board coming from 0.2x, and adding apps.
[docs/STORE.md](docs/STORE.md) is the Store itself: what it checks, other
people's sources and what adding one means, and what a catalogue is made
of.

**Coming from 0.2x?** Update the firmware once more the old way (the
portal's Firmware page, with `p4os-<rev>.bin`). Nothing has to be copied to
the card: the apps that are there go on working, and Store → Installed
offers to take them over so they update from then on.

<p align="center">
  <img src="docs/img/photo-modules-bme280.jpg" width="300" alt="The board reading a BME280 on the rear header, in Modules">
  <img src="docs/img/photo-bus-bme280.jpg" width="300" alt="Bus finding the BME280 at 0x76">
  <img src="docs/img/board-spi-loop.png" width="225" alt="Bus's SPI loopback at 40 MHz, captured from the board">
</p>

<p align="center"><em>And on the board: a BME280 on the rear header, found by
itself in Modules and by the scan in Bus, and the SPI loopback at 40 MHz
(that one is a capture from the panel, over HTTP).</em></p>

<p align="center">
  <img src="docs/img/photo-bus-max6675.jpg" width="300" alt="Bus reading a MAX6675 thermocouple module: 03 89, 28.25 °C">
  <img src="docs/img/photo-modules-max6675.jpg" width="300" alt="Modules' Sensors page charting the thermocouple heated with a lighter, up to 63 °C and cooling">
</p>

<p align="center"><em>A MAX6675 with a type K thermocouple on the SPI port:
Bus's example reads it, and Modules logs it every second; the curve is the
tip heated with a lighter.</em></p>

<p align="center">
  <img src="docs/img/photo-bus-bme688.jpg" width="300" alt="Bus scanning i2c.ext: one address, 0x76, and the chips that may sit there">
  <img src="docs/img/photo-modules-bme688.jpg" width="300" alt="Modules reading a Pimoroni BME688: temperature, humidity, pressure and gas resistance, next to the MAX6675 and the DS18B20">
</p>

<p align="center"><em>A Pimoroni BME688 on i2c.ext: Bus lists what may live at
0x76, and Modules recognises it by itself as a BME688 (not a BME680), with
its gas resistance, which fell to half with alcohol near it and came back.</em></p>

<p align="center">
  <img src="docs/img/photo-modules-scd41.jpg" width="300" alt="Modules reading an SCD41 on i2c.ext: 635 ppm of CO2, 21.4 °C and 63 %, with the CO2 chart falling from 1413 ppm">
</p>

<p align="center"><em>An SCD41 found by itself at 0x62: the chart is the CO2
of a breath on it, from 3000 ppm back to the room's 600.</em></p>

<p align="center">
  <img src="docs/img/photo-flasher-read.jpg" width="300" alt="The Flasher reading the 16 MB flash of an ESP32-S3 watch over USB, 13 %, 144 KB/s">
  <img src="docs/img/photo-flasher-write.jpg" width="300" alt="The Flasher writing the same dump back to the watch, 72 %, 193 KB/s, the watch showing its face">
</p>

<p align="center"><em>The Programmer reading the whole flash of an AmoledOS
watch (an ESP32-S3 on its own USB) to the card, and writing it back: the
watch came back with every setting it had.</em></p>

<p align="center">
  <img src="docs/img/photo-flasher-swd-rp2040.jpg" width="300" alt="The Flasher in SWD mode with a Raspberry Pi Pico wired to the header: RP2040, Cortex-M0+, DPIDR 0BC12477, doble.uf2 chosen to write">
  <img src="docs/img/photo-flasher-swd-done.jpg" width="300" alt="The same Pico after the write: Flashing done, doble.uf2 on RP2040, verified, 8 of 8 KB at 25.9 KB/s">
</p>

<p align="center"><em>And by SWD, three wires to a Pico's debug header: the
RP2040 found behind its multidrop port and a new firmware written and
verified in under half a second.</em></p>

<p align="center">
  <img src="docs/img/photo-flasher-uboot-camera.jpg" width="300" alt="The Flasher reading a HiSilicon IP camera's 16 MB flash through its U-Boot console on uart.b: U-Boot 2010.06, mtdparts, working RAM 0x82000000 with crc32">
  <img src="docs/img/photo-terminal-camera.jpg" width="300" alt="The Terminal on uart.b at 115200 with the camera's console: its Linux and its app starting, the OV9732 sensor">
</p>

<p align="center"><em>A cheap Wi-Fi camera (a Hi3518EV200) opened up, its
console pads soldered to the header: U-Boot stopped with a mix of keys and its
16 MB read out through its own commands, twice, with the same SHA-256 -
the copy kept before giving it a new firmware.</em></p>

<p align="center">
  <img src="docs/img/photo-flasher-ekobadge-dump.jpg" width="300" alt="The Flasher with the Ekoparty 2026 badge by SWD: nRF52840, 1 MB read twice in 8 s at 133 KB/s">
  <img src="docs/img/photo-terminal-nano.jpg" width="300" alt="The Terminal on usb0 at 115200 with an Arduino Nano on the USB host, its program printing each blink">
</p>

<p align="center"><em>The Ekoparty 2026 badge (an nRF52840 running
Meshtastic) read whole by SWD in 8 seconds, and an Arduino Nano from a
drawer on the USB host: written by the Programmer, then talking in the
Terminal.</em></p>

<p align="center">
  <img src="docs/img/photo-flasher-bluepill.jpg" width="300" alt="The Flasher in SWD mode with a Blue Pill wired to the header: STM32F1 medium, 128 KB flash in 1 KB sectors, Cortex-M3, DPIDR 2BA01477">
</p>

<p align="center"><em>A Blue Pill by SWD: its chip a clone (DPIDR 2BA01477,
a CKS32) with 128 KB that really are there. Read whole in a second, written
and erased; and the same again through ST's serial bootloader on the same
two wires.</em></p>

<p align="center">
  <img src="docs/img/photo-flasher-esp32-header.jpg" width="300" alt="The Flasher after writing hola_esp32 to an ESP32 DevKit wired to the header: Flashing done, MD5 verified, 200 KB">
  <img src="docs/img/bench-esp32.svg" width="420" alt="Wiring diagram: an ESP32 DevKit of 38 pins on uart.b, with the EN line to EN and the BOOT line to IO0">
</p>

<p align="center"><em>An ESP32 DevKit on the header with six wires: the
board resets it into its ROM by itself and writes it at up to 921600 baud;
the Mac's esptool does the same through the board's bridge.</em></p>

<p align="center">
  <img src="docs/img/photo-terminal-nano-header.jpg" width="300" alt="The Terminal on uart.b at 115200 reading an Arduino Nano on a breadboard, wired to the header through a resistor divider">
  <img src="docs/img/bench-nano.svg" width="420" alt="Wiring diagram: an Arduino Nano on uart.b, its 5 V TX through a 1 k / 2 k divider, the EN line on its reset">
</p>

<p align="center"><em>The same Nano, now on the header: its 5 V TX through
a divider, the EN line on its reset. Written and read by the Flasher, and
by avrdude on the Mac through the bridge.</em></p>

<p align="center">
  <img src="docs/img/photo-flasher-mega.jpg" width="300" alt="The Flasher after writing a program to an Arduino Mega 2560 on the USB host: verified">
  <img src="docs/img/photo-flasher-promicro.jpg" width="300" alt="The Flasher with a Pro Micro on the USB host: the 1200-baud touch, an ATmega32U4 with Caterina, its flash saved">
</p>

<p align="center"><em>A Mega 2560 from an old 3D printer and a Pro Micro on
the USB host: the Mega's own bootloader, and the Pro Micro's, reached with
the 1200-baud touch.</em></p>

<p align="center">
  <img src="docs/img/photo-terminal-yun.jpg" width="300" alt="The Terminal on usb0 with an Arduino Yún's Linux through its 32U4: md5sum of its U-Boot partition, the same as the board's dump">
</p>

<p align="center"><em>An Arduino Yún: its Linux in the Terminal through the
32U4, and its old U-Boot (no sf, no crc32, a big-endian MIPS) read whole by
the Programador, the same MD5 its Linux gives.</em></p>

<p align="center">
  <img src="docs/img/photo-terminal-wh5000.jpg" width="300" alt="The Terminal on usb0 at 2400 8N1 reading a WH5000 multimeter through its USB cable, a CP2102: one line a reading, +0265 4 while the meter shows 026.5">
</p>

<p align="center"><em>A WH5000 multimeter through its own USB cable (a
CP2102 inside), at 2400 baud: one line a reading, the digits on its
display. Any speed from 50 baud and any frame, 7E1 included, since
0.33.0.</em></p>

<p align="center">
  <img src="docs/img/bench-w5500-cable.jpg" width="300" alt="The board with Network on its Cable tab: 100 Mbit/s full duplex, a lease of two hours, the gateway, a name and the internet answering in green, and the W5500 module wired to the header with a network cable in it. The network's addresses are blurred">
  <img src="docs/img/bench-w5500.svg" width="420" alt="Wiring diagram: a W5500 Lite module on the header's spi.a, SCK, MOSI, MISO and CS on GPIO52, 50, 51 and 49, with 3V3 and GND">
</p>

<p align="center"><em>Ethernet: a W5500 Lite on the header with six loose
wires, and Network's Cable tab telling what the port it is plugged into
gives (the network's addresses are blurred).</em></p>

---

## What it does

### The shell

The home screen has icon pages, folders, a dock and widgets.

- **Arranging it** is as on an iPhone. A long press starts edit mode, where
  a swipe still turns the page and an icon held still for a moment drags:
  - onto another page;
  - onto another app, to make a folder;
  - into a folder;
  - in or out of the dock, where the icons drag the same way.

  Folders show twelve apps a page, and a swipe turns one whole page. The
  portal's `#inicio` page does the same from a computer.

- **Widgets** (on the board since 0.22.0): edit mode's **+ Widget** adds
  the clock, the sensors, Home Assistant, the system monitor or Claude's
  usage; a tap on a widget opens its sheet, with its size (2×2, 4×2, 4×4,
  and 4×1 for the clock), what it shows (the clock's face: digital,
  analogue, flip cards, with seconds or a calendar's sheet) and a way to
  take it off, and one held still for a moment
  drags like an icon. The **sensors widget** shows up to six of the sensor
  service's values (on its own CO₂, temperature, humidity, pressure and the
  like; CO₂ and particles coloured by their level), the **Home Assistant**
  one up to eight entities, the favourites or the ones picked.

- **Swiping down** from the top opens the control centre (Wi-Fi, Bluetooth,
  do not disturb, the system sounds, orientation, brightness, volume, the
  music playing on the board or on the iPhone and where its sound goes, the
  screen recording) and the
  notifications, with the phone's own actions.
- **System sounds:** a few notes of the speaker's bell when locking and
  unlocking, for notifications and calls, screenshots and recordings, and an
  optional keyboard click. The control centre's bell turns them all off.
- **Recording the screen** (since 0.21.5): the control centre's Grabar
  button records what the panel shows to an MP4 on the card (`/videos`),
  games and cameras included, with a red dot in the status bar while it
  runs. The P4's own engines do the work: the PPA turns each frame into
  the encoder's YUV, the hardware H.264 encoder compresses it (70 ms a
  frame between them, 15 fps on a quiet screen and 7-9 while apps move),
  and the CPU mostly waits. It plays on a Mac or a phone as it is.
- **Typing** (since 0.24.0): the field being edited shows a blinking cursor
  and a ring in the accent colour. The keyboard has an ñ, holding a key
  opens its accents (á, ü, ñ, ¿...), shift gives one capital or locks with
  two taps, and dragging along the space bar moves the cursor. Holding a
  field selects, cuts, copies and pastes; the clipboard is shared with the
  apps and with the portal, which can type a long password or an address
  straight into the field open on the board.
- **Search** (since 0.24.0): a swipe down from the middle of the home screen
  finds apps, the pages of Settings, notes by their text and the card's
  files, and works out a sum typed in.
- **Standby** (since 0.37, Settings, Display): left alone, instead of
  going off the screen becomes a big clock to see from across the room,
  lying down or standing, alone, with the lock screen's widgets or over its
  photo; red and dim at night.
- **Apps' own notifications** (since 0.37): Mensajes, Correo, Malla and
  Cielo's notices open the chat, the mail or the satellite they are about.
- **A setup assistant** (since 0.38) for a new board: the language, a test
  of the touch that works out a correction when touches land off, the
  Wi-Fi, the time zone and the board's name, a short guide to the gestures,
  and apps by theme from the Store. Settings, About, opens it again.
- **The App Library** (since 0.35): the home screen's last page has every
  app, those taken off the home screen too, in the Store's categories: a
  card each with three apps big and a cluster of the rest that opens the
  whole category. Its pictures are made only while it is on screen.
- **Accessibility** (since 0.35.2, Settings, Accessibility): larger text,
  more contrast, reduce motion, flash alerts for notifications and alarms,
  and a floating button with Home, Back, the control centre, notifications,
  a screenshot and Lock, for whoever cannot use the gestures.
- **The status bar** shows the Wi-Fi or the board's own network, the card
  and the USB, and the services working in the background: the Zigbee
  radio in a colour for each mode (its own network, open to join,
  emulating a device, scanning), the Telegram bot, Datalog logging, a 3D
  printer printing.
- **The orientation** is chosen in Settings or the control centre, because
  the board has no accelerometer. Apps that only make sense one way turn the
  screen while they are open.
- **The BOOT button** goes home with a tap and takes a screenshot with a long
  press; screenshots go to an album in Photos. Held during the boot screen,
  it starts in safe mode, without the card's apps.

| Settings in landscape | Macro pad | Photos |
|---|---|---|
| <img src="docs/img/sim-settings-landscape.png" width="300"> | <img src="docs/img/land-macropad.png" width="300"> | <img src="docs/img/land-photos.png" width="300"> |

<p align="center">
  <a href="docs/media/screenrec.mp4"><img src="docs/img/screenrec.gif" width="270" alt="A screen recording made on the board: the home screen over a photo of Mila, the Media folder, and Photos"></a>
</p>

<p align="center"><em>Recorded by the board itself with its control
centre's button: the home screen, a folder, Photos.</em></p>

New in 0.38: the setup assistant, the sound on a network speaker chosen
from the Control Centre, and the clock widget in five faces (flip cards,
analogue, a calendar's sheet, with seconds, digital), the 4 x 1 strip among
them.

| Setup: the language | Setup: the touch test | Setup: the gestures | Audio output | Clock faces |
|---|---|---|---|---|
| <img src="docs/img/sys-setup-language.png" width="150"> | <img src="docs/img/sys-setup-screen.png" width="150"> | <img src="docs/img/sys-setup-guide.png" width="150"> | <img src="docs/img/sys-audio-output.png" width="150"> | <img src="docs/img/sys-clock-faces.png" width="150"> |

### The lock screen

It shows the time and date large, the messages that came in, and the music
playing with its buttons, over the wallpaper. To unlock, swipe up from
anywhere: the screen follows the finger.

- **When it locks:** at boot, and when the screen has been off for the time
  chosen in Settings (as soon as it goes off, or 1, 5, 15 or 60 minutes
  later). It is checked while the screen is still dark, so waking never
  shows a frame of what was under it.
- **An optional code** of 4 or 6 digits. It is kept as a salted SHA-256,
  never as itself. After 5 wrong tries the pad waits 30 s, and twice as long
  every 3 more; the count survives a restart.
- **A forgotten code:** in the BOOT button's safe mode the lock screen
  does not ask for it, and Settings can remove it.
- **Messages:** the notifications, the apps', the iPhone's over Bluetooth
  and Home Assistant's, in one list. With a code, their text can stay
  hidden until unlocked.
- **Widgets** (since 0.35): up to three capsules under the date, chosen in
  Settings, Lock screen: the next alarm, the sensors, the Zigbee network
  and its devices. Each shows only when it has something to say.

| Locked | With widgets | The code | Settings, Wi-Fi: its own network |
|---|---|---|---|
| <img src="docs/img/app-lock.png" width="200"> | <img src="docs/img/sys-lock-widgets.jpg" width="200"> | <img src="docs/img/app-pad.png" width="200"> | <img src="docs/img/app-wifi-ap.png" width="200"> |

### Wallpapers

Eight gradients and a ninth that follows the time of day (night, dawn, day,
dusk, a little different every minute), and over them a photo from the card for the home screen
and another for the lock screen, chosen from Photos (the palette at the top
right of a photo). Each is cropped to the screen, kept in PSRAM (1.8 MB a
screen, nothing in internal RAM) and darkened as much as its own
brightness asks, once, while it is decoded, so the white names read on it
with no translucent layer to blend each frame. Turning the screen crops it
again; Settings, Wallpaper shows which photo each has and removes it.
The lock screen can take a whole folder instead (since 0.22.0): another of
its photos, at random, every time the board locks. The home screen's photo
stays in PSRAM with an app in front, so going home shows it at once; the
lock screen's is let go and decoded again as the screen goes dark.

| Home, over a photo | Locked, over another |
|---|---|
| <img src="docs/img/board-wallpaper-home.jpg" width="300"> | <img src="docs/img/board-wallpaper-lock.jpg" width="300"> |

<p align="center"><em>Both on the board, both of Mila.</em></p>

The same page picks the **accent colour** (switches, selections, the active
buttons), one of iOS's nine system colours. The lock screen's clock is
large or medium, at the top or in the middle, and white, the accent, or the
lock photo's own colour lightened (Settings, Lock screen).

The gesture is a free swipe up, as phones do it today, and not a control
dragged along a track: Apple's 2005 patent on the latter
([US 7,657,849](https://patents.google.com/patent/US7657849B2)) expired in
2025, but that is not the reason this one was chosen.

### Built-in apps

Every day:

| Files | Photos | Music | Clock | Calendar |
|---|---|---|---|---|
| <img src="docs/img/app-files.png" width="150"> | <img src="docs/img/app-photos.png" width="150"> | <img src="docs/img/app-music.png" width="150"> | <img src="docs/img/app-clock.png" width="150"> | <img src="docs/img/app-calendar.png" width="150"> |

| Calculator | Converter | Home Assistant | Claude | Monitor |
|---|---|---|---|---|
| <img src="docs/img/app-calc.png" width="150"> | <img src="docs/img/app-convert.png" width="150"> | <img src="docs/img/app-ha.png" width="150"> | <img src="docs/img/app-claude.png" width="150"> | <img src="docs/img/app-sysmon.png" width="150"> |

- **Files:** the card's explorer, with search, copy, move and folders;
  firmware opens straight in the Programmer, documents in Office and
  videos in Video.
- **Photos:** albums, the screenshots among them.
- **Music:** MP3, gapless, with the covers.
- **Clock:** world clock, alarms, stopwatch, timer and pomodoro.
- **Home Assistant:** favourites and the calendar, over its WebSocket API.
- **Claude:** the usage of your own Claude plan, the numbers Claude Code's
  `/usage` shows. It is unofficial; see [CLAUDE-APP.md](docs/CLAUDE-APP.md).
- **Monitor:** CPU per core, the tasks, memory, temperature and the network.
- **Bot** (since 0.35): the board's own Telegram bot, its token, the chats
  linked with a code, the commands it answers and the rules that make it
  write or act by itself ([docs/BOT.md](docs/BOT.md)).
- **Also built in:** MQTT, Conway's Life, and Network, which has its own
  section below.

### Network, the tools for a network

Red in Spanish. Seven tabs; the first four work over any network, the
next two are for the wire ([Ethernet](#connected)), and the last for both.

| Cable | The switch, the traffic | Device | One device | Lookout |
|---|---|---|---|---|
| <img src="docs/img/app-net-cable.png" width="150"> | <img src="docs/img/app-net-switch.png" width="150"> | <img src="docs/img/app-net-device.png" width="150"> | <img src="docs/img/app-net-detail.png" width="150"> | <img src="docs/img/app-net-lookout.png" width="150"> |

- **Ping, Hosts, WiFi, mDNS:** latency and loss charted; a sweep of the
  network with every MAC and its maker, and a port scan; the Wi-Fi
  channels; the services announced. Each sweep is saved, and the portal
  compares it with the one before.
- **Cable** (since 0.27): a tester for the network port the board is
  plugged into.
  - What the port gives: speed and duplex, the address, the DHCP server
    and its lease.
  - "Test the way out": the gateway, a name, the internet, one after the
    other.
  - The switch: a managed one says its name, the port and the VLAN this
    cable goes to (LLDP or CDP).
  - "Compare": ten pings to the gateway by the wire and ten by the Wi-Fi,
    side by side. "Measure the speed" counts what `iperf -c` sends from a
    computer.
  - "Capture to the card": every frame that reaches the port, in a pcap
    file for Wireshark, and a warning for what a network should not have:
    two DHCP servers, one address claimed twice, a broadcast storm.
- **Device** (Equipo, since 0.27): for a device plugged straight into the
  board, its address unknown.
  - It listens: a device gives itself away as it starts (ARP, DHCP, mDNS,
    NetBIOS, SSDP, WS-Discovery). A sweep by ARP of the networks devices
    come set to finds the one that says nothing.
  - A tap opens the device: everything it said, who made its network card
    (with the IEEE's register on the card), a ping, a scan of its ports,
    and "Get on its network", which gives the wire an address next to its
    own.
  - The bench network: the board gives addresses out by DHCP, serves
    files by TFTP, the time by NTP and takes the device's syslog, on the
    wire only. "Share the Wi-Fi" also gives the device a way out through
    the board's Wi-Fi.
- **Lookout** (Vigía, since 0.27): a list of the bench's devices, which
  are on (a ping or a TCP port, every ten seconds while the tab is open),
  and Wake-on-LAN for the ones that are off.

What ran on the board and what did not is under
[What was tested](#what-was-tested-and-what-not-yet);
[docs/MODULES.md](docs/MODULES.md), "Ethernet", has each tool.

### The workshop

The 40-pin rear header is described in `modules.txt`: which pins make each
port (`i2c.ext`, `spi.a`, `uart.*`, GPIO) and which modules hang from them.
While an app uses a port it owns it, and Settings, Expansion draws the
header with who holds each pin.

The whole header, pin by pin, is under [The hardware](#the-40-pin-header).

| Bus (I2C scan) | Modules | Terminal | Programmer | Equipos (Riden) | Electronics |
|---|---|---|---|---|---|
| <img src="docs/img/app-bus.png" width="125"> | <img src="docs/img/app-modules.png" width="125"> | <img src="docs/img/app-serial.png" width="125"> | <img src="docs/img/app-flasher.png" width="125"> | <img src="docs/img/app-equipos.png" width="125"> | <img src="docs/img/app-elec.png" width="125"> |

- **Bus:** scans I2C and names what answers, talks to SPI chips with presets
  (flash memories, the MAX31855 and MAX6675 thermocouples, the MCP3008, the
  RC522 RFID reader, a loopback), finds the DS18B20s on a 1-Wire bus and reads them live with
  their resolution, and reads and drives GPIO.
- **LED Strips:** an addressable strip (WS2812B, WS2811, SK6812, SK6812 RGBW)
  on any free pin of the header, with the colour order and the number of
  LEDs. It has 13 effects with speed, intensity and two colours. The power
  tab estimates what the strip draws, WLED's way, and dims the whole frame to
  stay within the supply's budget. The strip keeps running with the app
  closed and comes back after a restart.
- **Modules:** live readings from 112 kinds of sensor, every second with
  five minutes of history (since 0.20): temperature and humidity, pressure,
  air quality (CO2, VOC, particles), light and colour, motion and compass,
  voltage and current, distance and presence. The I2C ones that can tell
  who they are are found by themselves (BME280/680, SHT, AHT, SCD4x, SGP30,
  VEML7700, TSL2561, TCS34725, MPU-9250, BNO055, INA219/226/260, ADS1115,
  VL53L0X...); the rest are added from a form: thermocouples and PT100s on
  SPI, DS18B20s on 1-Wire, DHT22, HC-SR04, HX711 scales, flow meters and
  PIRs on plain pins, MH-Z19, PMS5003, PZEM-004T and LD2410 radars on a
  serial port. Every app reads them by name (`aos_sensors.h`); the
  catalogue is [docs/SENSORS.md](docs/SENSORS.md).
- **Terminal:** two serial ports, hex, filters and alerts; any speed from
  50 baud (300 to 2000000 in its list, any other typed in), any frame (8N1,
  7E1, 8O2...), and on a USB adapter DTR and RTS on or off, for the
  optical cables of multimeters.
- **Programmer:** flashes another ESP32 from firmware on the card
  (esp-serial-flasher), wired to the header or plugged into the USB host
  (a dev board goes into its bootloader by itself, through RTS and DTR);
  reads its flash to the card, to keep or to clone, and erases it. The
  same for an AVR Arduino through the bootloader it already has (Uno,
  Nano, Pro Mini, Mega, Leonardo, Micro), from the `.hex` the Arduino IDE
  exports. And by SWD, on the same pins: an nRF52, an RP2040, an RP2350,
  an STM32 (F0, F1, F2, F4 like the Black Pill, G0, G4, L4), a SAMD21 or
  SAMD51 (Arduino Zero and MKR, Adafruit M0 and M4, Seeed XIAO, their
  bootloader kept) or a SAM3X (an Arduino Due) written, verified and read
  to the card, its read protection taken off by erasing it, and the RTT
  console of the firmware running on it. Anything with U-Boot on a
  serial console - an IP camera, a router, a set-top box - has its
  whole flash read out through U-Boot's own commands, each piece checked
  by U-Boot's CRC, and nothing written. Or an STM32 through its own serial bootloader, with
  BOOT0 and NRST on the same lines an ESP32 uses. And it lends its port to
  the computer: esptool over `rfc2217://p4os.local:4000`, avrdude over
  `net:p4os.local:4001`; or becomes its CMSIS-DAP debug probe on the OTG
  connector, for OpenOCD, pyOCD and probe-rs. Its list of firmware on the
  card (since 0.28) takes 160, sorted by name, by the last added or by the
  last flashed, with a search, and says "versión nueva" when a folder or
  file is not what was last flashed under that name, by its content.
- **Modbus** (on the card since 0.25.0): a tester for Modbus RTU on RS485.
  A master (any function, once or live; find the units on a bus, and its
  speed and format, the format by the line's parity and framing errors),
  a slave with faults on demand (silent, slow, broken CRC, busy) that also
  serves Modbus TCP, and a monitor that only listens. Device profiles as
  CSV (six examples; Home Assistant and ESPHome YAML imported on the
  portal), so a master reads "Temperatura 23.4 °C" and a slave plays the
  device. A TCP → RTU gateway for a PC program or a SCADA, every frame in
  hex and in words, and the portal page drives it all.
- **Equipos:** the Riden RD60xx supply over RTU and a DOMCOM gateway, out
  of the old Modbus app.
- **DMX** (0.25.0): DMX512 on the same RS485 port. A test console (512
  faders, a chase to find channels, the packet's shape), a fixture the
  board plays, an analyzer with the BREAK and MAB measured on the pin, an
  Art-Net and sACN node (the network out as DMX, ArtPoll answered), and
  RDM: the fixtures on the line found by discovery, their address and name
  set, identify.
- **Luces** (0.25.0): a lighting console. Fixture types (twelve built in,
  more as CSV), a patch in four universes, a programmer for the selected
  fixtures (intensity, colour, strobe, a pan/tilt pad), groups, effects and
  three test modes, scenes with their own fade, a chase with tap tempo;
  universe 1 on RS485 and all of them as Art-Net. Its portal page is a
  second console for a phone.
- **Bench:** a Rigol scope over the LAN, the Riden, a UNI-T generator over
  USB, and a logger to CSV.
- **Electronics:** resistor colours, Ohm's law, dividers, LEDs, the 555 and
  SMD codes.

The simulator has fake chips and fake servers for all of it: every one of
the 112 sensors has an emulated twin that speaks its protocol
([docs/SENSORS.md](docs/SENSORS.md), [docs/MODULES.md](docs/MODULES.md)).

| LED Strips: effects | The strip | Power | Bus: 1-Wire |
|---|---|---|---|
| <img src="docs/img/app-leds-fx.png" width="170"> | <img src="docs/img/app-leds-strip.png" width="170"> | <img src="docs/img/app-leds-power.png" width="170"> | <img src="docs/img/app-onewire.png" width="170"> |

<p align="center"><img src="docs/img/land-bench.png" width="600" alt="Bench in landscape"></p>

**From the card, for the bench** (since 0.10). Each one owns the header
pins it uses, has a wiring drawing on the board and a page in the portal.

| EEPROM | PWM | Infrared | CAN |
|---|---|---|---|
| <img src="docs/img/app-eeprom.png" width="170"> | <img src="docs/img/app-pwm.png" width="170"> | <img src="docs/img/app-infrared.png" width="170"> | <img src="docs/img/app-can.png" width="170"> |

- **EEPROM:** reads, writes and edits serial memories: 24xx on I2C, 25xx
  and 25Qxx flash on SPI, 93xx Microwire. It finds the chip and measures
  its size, has a hex editor with find and undo, keeps versions with CRC32
  and MD5, compares them, and draws the wiring for the chosen chip.
- **PWM:** seven channels on any free pins, from 1 Hz to 20 MHz, with a
  knob, patterns (ramp, breathing, strobe, sine), servo pulses in
  microseconds, and an analog level through an RC filter (the P4 has no
  DAC). Since 0.20, sixteen more on each PCA9685 module over I2C, for
  servos and LEDs.
- **Infrared:** learns a remote's buttons (NEC, Samsung, Sony, JVC,
  Panasonic, RC5, RC6, or raw) and sends them back; air conditioners, TVs, fans and lights
  from [SmartIR](https://github.com/litinoveweedle/SmartIR)'s code library.
- **CAN:** a bus analyser on the P4's TWAI controller: frames live, by id,
  sending, decoding signals, and recording to the card. The signals come
  from any `.dbc` in a folder of the card (opendbc's and nberlette/canbus's
  open libraries read as they are), and an OBD-II scanner asks a car the
  PIDs of SAE J1979. It needs a 3.3 V transceiver (SN65HVD230); its self
  test needs none.

Tried on the bench on 2026-10-05: PWM at three frequencies at once with a
servo and the analog level checked with a meter (1.34 V asked, 1.313 V
measured), a WS2812B strip straight from 3.3 V, a monitor's remote learned
and sent back, and a 24LC256 read, edited, written and restored with its
checksums matching on a computer. The wiring drawings and the numbers are
in [docs/MODULES.md](docs/MODULES.md).

<p align="center">
  <img src="docs/img/photo-can-frames.jpg" width="300" alt="The CAN app on the board: the frames of an ESP32 playing a car, 162 a second at 500 kbit/s, no errors">
  <img src="docs/img/photo-can-signals.jpg" width="300" alt="The CAN app's Signals tab charting the engine speed through the gears, up to 3019 rpm, decoded from a .dbc">
</p>

<p align="center"><em>A CAN bus on the bench: an ESP32 with an SN65HVD230
playing a car, the P4 with another. Every frame, no errors, and the engine
speed decoded from a .dbc and charted through the gears.</em></p>

<p align="center">
  <img src="docs/img/bench-pwm-photo.jpg" width="230" alt="PWM on the bench: two LEDs, a servo, the RC filter and a meter reading 1.313 V">
  <img src="docs/img/bench-ws2812-photo.jpg" width="230" alt="A 12-LED WS2812B strip running Rainbow cycle from LED Strips">
  <img src="docs/img/bench-24lc-photo.jpg" width="230" alt="The EEPROM app's hex view, a 24LC256 on the breadboard">
</p>
<p align="center">
  <img src="docs/img/bench-pwm.svg" width="460" alt="Wiring: two LEDs, a servo and an analog level on the header">
</p>

Since 0.20 the PWM app also drives the outputs of a PCA9685 over I2C. On
the board, five servos on one module, fed from their own 5 V supply: each
one moved alone first, then all five in a sine wave, each a fifth of a
turn behind the last ([video](docs/media/pca9685-servos.mp4)).

<p align="center">
  <a href="docs/media/pca9685-servos.mp4"><img src="docs/img/pca9685-servos.gif" width="240" alt="Five servos on a PCA9685 moving in a wave, driven by the PWM app on the board"></a>
  <img src="docs/img/photo-pwm-pca9685-centre.jpg" width="240" alt="The PWM app with the servos at 90 degrees, the PCA9685 and five servos">
  <img src="docs/img/photo-pwm-pca9685-wave.jpg" width="240" alt="The servos mid-wave, the app showing a 4 s period">
</p>

### RS485: Modbus, DMX and Luces

Since 0.25, three apps on the card for the header's RS485 port (`uart.a`,
with a 3.3 V transceiver or an automatic "RS485 to TTL" module), each with
a page in the portal (the Modbus, DMX, Luces and Equipos bullets above say
what they do).

| Modbus: a slave playing a profile | Modbus: traffic | DMX: analyzer | DMX: RDM | Luces: stage | Luces: scenes |
|---|---|---|---|---|---|
| <img src="docs/img/app-modbus.png" width="125"> | <img src="docs/img/app-modbus-traffic.png" width="125"> | <img src="docs/img/app-dmx-analyzer.png" width="125"> | <img src="docs/img/app-dmx-rdm.png" width="125"> | <img src="docs/img/app-luces-stage.png" width="125"> | <img src="docs/img/app-luces-scenes.png" width="125"> |

The bench is the P4 and an ESP32 DevKit, each with an automatic module, on
a twisted pair (`tools/rs485_test`): the ESP32 plays a Modbus slave or
master, a DMX console, or a DMX light on a strip of 8 WS2812B pixels that
also answers RDM. On the board: Modbus both ways with thousands of requests
and only the errors played on purpose, the format of a slave found by the
line's errors, DMX at 40 packets a second both ways, RDM finding the ESP32
and moving its address, and Art-Net from a Mac coming out as DMX.

<p align="center">
  <img src="docs/img/bench-rs485-photo.jpg" width="230" alt="The P4 reading the ESP32 drive through two RS485 modules on a twisted pair">
  <img src="docs/img/bench-dmx-photo.jpg" width="230" alt="The DMX console on the P4 sending a rainbow; the ESP32 in the DMX light role shows it on its strip">
  <img src="docs/img/luces-strip.gif" width="230" alt="Luces on the P4 lighting the ESP32's strip">
</p>
<p align="center">
  <img src="docs/img/bench-rs485.svg" width="560" alt="Wiring: the P4 and an ESP32, each with an automatic RS485 module, on one twisted pair, and the strip on the ESP32">
</p>

### Lógica, a logic analyser

Since 0.28, on the card. Eight channels, captures of millions of samples
in PSRAM, a trigger on levels and edges, and ten decoders: UART, I2C,
SPI, 1-Wire (with the DS18B20's temperature), CAN, WS2812, NEC infrared,
DMX512, Modbus RTU and a parallel bus. A table of the packets, a
measurement of a channel between two cursors (frequency, duty, the high
and low times), and sigrok sessions (`.sr`) on the card that PulseView
opens, and the other way round. Its portal page has the big view, the
decoders and an export to `.sr`, VCD and CSV.

It samples with what is plugged into the board's USB host:

- **The "Logic Analyzer 24MHz 8CH" boxes** (a Cypress FX2, sold as Saleae
  Logic clones) and the other FX2 boards sigrok knows: up to 24 MHz,
  streamed into PSRAM. The app loads them sigrok's open firmware,
  fx2lafw, which goes on the card (the portal's page takes the
  `.tar.gz` as it comes).
- **An ESP32-C3, S3 or C6 with the app's own firmware** (`apps/logica/firmware`),
  flashed from the board's Programador, speaking SUMP over its USB:
  5 MHz on a C3 or a C6, measured by the firmware on its own capture loop;
  the C6 holds 401k samples, the C3 155k.
  PulseView and sigrok-cli use it too.
- Anything else that speaks **SUMP**, on USB serial or a header UART, and a
  **demo** with made-up signals for every decoder.

| UART on the board (FX2) | Packets | Demo | Decoders | Measure |
|---|---|---|---|---|
| <img src="docs/img/app-logica-uart.png" width="150"> | <img src="docs/img/app-logica-table.png" width="150"> | <img src="docs/img/app-logica-demo.png" width="150"> | <img src="docs/img/app-logica-decoders.png" width="150"> | <img src="docs/img/app-logica-measure.png" width="150"> |

<p align="center"><img src="docs/img/web-logica.jpg" width="600" alt="Lógica's page in the portal: the demo's eight channels and six decoders, 1-Wire bytes and a Modbus answer"></p>

On the board, with the user's FX2 clone and an ESP32-C3 Super Mini: every
FX2 rate up to 24 MHz with no sample lost; the header's self test on
GPIO34 measured (its PWM at 998.1 Hz, an infrared carrier at 37.995 kHz,
four CAN frames decoded exactly); and a real UART line at 115200 from the
board's own `uart.b`, all 107 characters decoded from the first, on the
FX2 at 4 MHz and on the C3 at 5 MHz. [apps/logica/README.md](apps/logica/README.md)
has what was measured and what the board's USB host needed.

<p align="center">
  <img src="docs/img/bench-logica-fx2.jpg" width="300" alt="The 24 MHz 8 channel analyser on the board's back cover, plugged into the USB host, its CH1 and ground on the 40-pin header">
  <img src="docs/img/bench-logica-c3.jpg" width="300" alt="An ESP32-C3 Super Mini with the app's firmware on the board's USB host, its GPIO0 wired to the header's GPIO34">
  <img src="docs/img/bench-logica-c6.jpg" width="300" alt="An ESP32-C6 board with the app's firmware on the USB host: 401.4k samples at 5 MHz, the self test's PWM on D0">
</p>

### Datalog

A data logger for the header's sensors (from the card, since 0.19). Each
line is a value written with its date and time to a CSV of its own in
`/datalog`, every N seconds, minutes or hours or at set times: any value
of a sensor of Modules (I2C, SPI, 1-Wire, on pins or serial), a GPIO with
its pull-up or pull-down, an
ADS1115 input in volts or scaled into a unit of your own, or the board's own
Wi-Fi and memory. Low and high alarms, with hysteresis, sound and show over
any app, or only leave a note in the CSV, and can drive a GPIO (a relay).

| The lines | One line's chart | A new line |
|---|---|---|
| <img src="docs/img/app-datalog.png" width="200"> | <img src="docs/img/app-datalog-chart.png" width="200"> | <img src="docs/img/app-datalog-form.png" width="200"> |

While it logs it works hidden, shows a red dot in the status bar, and
starts by itself with the board, so a power cut or an update does not stop
it; paused, it does not. Its page in the portal (`#datalog`) shows the live
values and the charts and downloads the files. On the board, a MAX6675 and
a DS18B20 logged every 10 s (the captures above);
[apps/datalog/README.md](apps/datalog/README.md) has the rest.

### RF, a software radio

An [RTL-SDR](https://www.rtl-sdr.com/about-rtl-sdr/) stick (an RTL2832U with
any of the tuners osmocom's library knows, the RTL-SDR Blog V4 included)
plugged into the USB host, with the driver inside the app: the firmware only lends
it raw USB access, so another receiver is another source file in the app
and no firmware ([apps/rf/README.md](apps/rf/README.md)). From the card,
since 0.11.

| FM, listening | 433 MHz, Data mode | A sensor's details |
|---|---|---|
| <img src="docs/img/app-rf-fm.png" width="200"> | <img src="docs/img/app-rf-data.png" width="200"> | <img src="docs/img/app-rf-detail.png" width="200"> |

- **Spectrum and waterfall,** up to 2.4 Msps with none lost, drawn
  straight to the panel. Drag to tune, tap a frequency to centre it, or
  type one; a row of bands (FM, airband, marine, 2 m, 433, 70 cm, PMR).
- **Listening:** broadcast FM (mono, with the stereo pilot shown), AM for the
  airband, narrow FM for hams and PMR, with squelch over the measured
  noise floor. The filters are 16-bit fixed point on the P4's SIMD
  (esp-dsp), at about a third of one core.
- **Data:** the on-off keyed signals of 433/868 MHz remotes and sensors
  found in the band, their pulses analysed (PWM, PPM, Manchester) and
  decoded: EV1527 and PT2262 remotes, Nexus and Prologue thermometers;
  anything else shows its timings and bits.
- **Keeping it:** a screenshot, the audio as WAV,
  the raw signal as I/Q (and played back later as if live), what was
  received as CSV, and over MQTT.
- **Its page in the portal:** the spectrum and waterfall live, tuning and
  every control, the received list, the spectrum as PNG, and the
  recordings to download.

On the board, 2026-10-07: two gate remotes, a copier and a factory one,
in Data mode with every button on its line; and the back of the board,
with the two USB host sockets on the header in a 3D-printed cover: "2.0"
is pins 25/27 (High Speed, the RTL-SDR's), "1.1" pins 21/23 (Full Speed).

<p align="center">
  <img src="docs/img/photo-rf-433.jpg" width="300" alt="RF on the board in Data mode, listing 433 MHz remotes">
  <img src="docs/img/photo-usb-host-sockets.jpg" width="300" alt="Two USB-A sockets wired to the 40-pin header in a 3D-printed back cover">
</p>

`librtlsdr` is GPL v2, so `rf.so` is too; the firmware stays MIT
([THIRD-PARTY.md](THIRD-PARTY.md)).

### BLE, a Bluetooth LE scanner

Everything the devices around advertise over Bluetooth LE, heard by the
C6's radio and explained ([apps/ble/README.md](apps/ble/README.md)). The
firmware lends the apps a raw scanner and a GATT client
(`aos_hal_ble_*`, [docs/BLUETOOTH.md](docs/BLUETOOTH.md)); what the bytes
mean is the app's. From the card, since 0.12.

| Nearby | Radar | Sensors | Airwaves |
|---|---|---|---|
| <img src="docs/img/app-ble-list.png" width="180"> | <img src="docs/img/app-ble-radar.png" width="180"> | <img src="docs/img/app-ble-sens.png" width="180"> | <img src="docs/img/app-ble-air.png" width="180"> |

- **Nearby:** each device with what it seems to be (phone, earbuds, watch,
  tracker, thermometer, mouse...), its company, the kind of address, the
  last 30 seconds of signal, and a sensor's readings; sorted and filtered.
- **Radar** by estimated distance, and a **finder** for one device: its
  signal in big numbers, whether it is getting closer, and a beep that
  comes faster as you walk towards it.
- **Sensors:** the readings thermometers and the like broadcast (BTHome,
  pvvx/ATC, Xiaomi's MiBeacon, Govee, Ruuvi, SwitchBot, Qingping, Inkbird,
  Eddystone TLM), with their last two hours, to CSV and MQTT. The ones
  that **encrypt** (a stock Xiaomi, BTHome with a key) are read with the
  device's key.
- **Airwaves:** packets a second, devices, companies, kinds of address and
  of advertisement, the spread of the signal.
- **A device's detail:** every AD structure of its advertisement and scan
  response explained (Apple's Continuity, Microsoft's Swift Pair, Google's
  Fast Pair, beacons, companies, UUIDs), with the raw bytes; and for the
  ones that connect, a **GATT explorer** to read, write and listen to
  their characteristics.
- **Its page in the portal:** the table live (search, sort, CSV and JSON),
  the sensors, a device's packets, and the keys.
- If the phone, the computer or the Wi-Fi goes down while scanning (the C6
  has one radio for all three), it says so under the scan's buttons.

On the board, 2026-10-07: a stock Xiaomi e-ink clock thermometer, its
readings encrypted (MiBeacon v5), read with the key made for it, next to
its own screen.

<p align="center">
  <img src="docs/img/photo-ble-xiaomi.jpg" width="300" alt="BLE on the board showing a Xiaomi thermometer's decrypted readings next to the thermometer showing the same 24.6 °C and 65 %">
</p>

### Zigbee: a hub, a test bench and a fake device

Since 0.34 the C6's 802.15.4 radio carries a whole Zigbee network:
Espressif's Zigbee stack runs on the P4 and the C6 is its radio, an
OpenThread RCP whose spinel travels over esp_hosted's peer_data. **It
needs the C6's firmware 3.0.9-154.15**, which the board installs by
itself: Store → System → *The radio's firmware (C6)*, then Settings →
Update → *Install on the C6* (about 15 s without Wi-Fi; the board
restarts by itself). The Zigbee app (a system app) has five tabs:
Channels, Listen and Equipment, the scanner and the sniffer of before,
and two new ones.

<p align="center">
  <img src="docs/img/photo-zigbee-hub.jpg" width="300" alt="The board's My network on its stand, listing an ORVIBO sensor, a Tuya two-relay module with both outputs on, a SONOFF temperature and humidity sensor reading 25.8 °C and 47.5 %, and a SONOFF water sensor reading dry; in front, the same sensors and the relay module">
  <img src="docs/img/app-zigbee-net.png" width="230" alt="My network in the simulator: a Tuya temperature sensor named from its datapoints, and an IR blaster named Living room IR with four saved codes">
  <img src="docs/img/app-zigbee-emu.png" width="230" alt="Emulate in the simulator: in a network on channel 15 with its own link key, the light on, sliders for temperature, humidity and battery, and the coordinator's requests below">
</p>

- **My network, the board as a hub.** The board forms its own network
  (channel 26, away from Wi-Fi's 1, 6 and 11) and devices join it with
  *Add devices*, or *Add Zigbee 3.0* for one that blinks and never
  finishes joining. Each device shows what it is, what it measures and
  what it reports: named where the board knows the cluster (temperature,
  humidity, battery, contact, water, motion, light, pressure, CO2, energy,
  power, covers, thermostats, locks, fans...) and raw where it does not,
  so **almost any device can be tried**. Outputs switch with a tap,
  dimmers, covers and colour temperature have sliders, Tuya devices show
  their datapoints by name (a table of 1,400 devices from Zigbee2MQTT's
  definitions, a System part). Devices can have names of your own, and
  the list is kept: one that is off shows as "no news" until it speaks.
  Tried with a SONOFF temperature sensor and water sensor, an ORVIBO
  door and motion sensor, a Tuya two-relay module, a dimmer and a Tuya
  IR blaster.
- **IR blasters** (Tuya's TS1201, "Zosung"): learn a code from any
  remote, keep it with a name, send it with a tap. The **Infrarrojo** app
  can send and learn through a blaster instead of the board's LED, so
  its remotes, air conditioners and SmartIR's code library go out
  through the blaster.
- **Emulate, the board as a device.** The board joins someone else's
  network (Home Assistant's, through ZHA or Zigbee2MQTT) as a router posing
  as a light and a temperature, humidity and battery sensor, and writes
  down in words **everything the coordinator asks**: the interview, the
  binds, the reporting it configures, the commands. It is a bench for the
  other side: whether a coordinator reads a device, drives it and keeps
  it. Its network is kept apart from the board's own; *Back to My network*
  brings that one back as it was. Tried against Zigbee2MQTT with a Sonoff
  ZBDongle-E:

<p align="center">
  <img src="docs/img/zigbee-emular.jpg" width="360" alt="The board emulating a device next to a laptop with Zigbee2MQTT: the same light on, 29 °C, 17 % and 35 % on both, the addresses blurred">
</p>

- **Home Assistant over MQTT** (since 0.35.2): the devices of My network
  published on the MQTT broker at home, the way Zigbee2MQTT does it, with
  Home Assistant's discovery, so they show up there by themselves: their
  sensors (Tuya datapoints included) and their outputs and dimmers, which
  Home Assistant drives back through the board. One switch in My network
  or on the portal's Zigbee page; the broker is the MQTT app's.
  [docs/MQTT.md](docs/MQTT.md), "Zigbee devices for Home Assistant".
- **The portal's Zigbee page** has My network and Emulate too, so the
  devices can be driven from a phone; and `/api/154` with its `zb*` and
  `zbemu` requests for scripts.

The plan, what was measured on the bench and the day-by-day of how it
came to work are in [docs/plan/ZIGBEE.md](docs/plan/ZIGBEE.md) and
[docs/plan/ZIGBEE-EMULAR.md](docs/plan/ZIGBEE-EMULAR.md) (in Spanish).

### ADB, a USB analyser and an MQTT hub

| ADB | ADB: logcat | USB analyser | Central MQTT |
|---|---|---|---|
| <img src="docs/img/app-adb.png" width="125"> | <img src="docs/img/app-adb-logcat.png" width="125"> | <img src="docs/img/app-analizador_usb.png" width="125"> | <img src="docs/img/app-mqttx.png" width="125"> |

New in 0.38, three tools for the bench:

- **ADB** ([apps/adb/README.md](apps/adb/README.md)): Android phones and
  tablets over USB or Wi-Fi, by ADB and fastboot: their details, a live
  logcat with filters, a shell, their files and apps, a screenshot, and
  fastboot to flash bootloader images.
- **USB analyser** (Analizador USB,
  [apps/analizador_usb/README.md](apps/analizador_usb/README.md)): what is
  plugged into the board's USB host, its descriptors explained field by
  field, a HID device's reports live, control requests by hand, and the
  bulk speed of a test device; also the devices the system holds, without
  opening them, and each hub with its ports, its supply and what it has.
- **Central MQTT** ([apps/mqttx/README.md](apps/mqttx/README.md)): an MQTT
  explorer with a broker of the board's own; the devices at home connect to
  it, and a bridge carries their messages to and from Home Assistant's
  broker or another one.

<p align="center">
  <img src="docs/img/photo-adb-tablet.jpg" width="300" alt="The board under an Android tablet joined to it by a USB cable: ADB's details of a Rockchip RK3566 with Android 11">
</p>

### CAS, a computer algebra system

[Giac](https://www-fourier.univ-grenoble-alpes.fr/~parisse/giac.html), the
engine of Xcas, as its author ported it to calculators (KhiCAS), built as
an app for the board: exact arithmetic, algebra, calculus, equations,
matrices, behind a touch interface of six views
([apps/cas/README.md](apps/cas/README.md)). From the card, since 0.14.

| Calculate | Graph | Geometry |
|---|---|---|
| <img src="docs/img/app-cas-calc.png" width="180"> | <img src="docs/img/app-cas-graph.png" width="180"> | <img src="docs/img/app-cas-geo.png" width="180"> |

| Statistics | Finance | Sciences |
|---|---|---|
| <img src="docs/img/app-cas-stats.png" width="180"> | <img src="docs/img/app-cas-fin.png" width="180"> | <img src="docs/img/app-cas-sci.png" width="180"> |

- **Calculate:** results drawn as a book prints them (fractions, roots,
  integrals, matrices), a two-dimensional editor with a keypad of
  templates, and a USB or Bluetooth keyboard typing too. Factor, expand,
  solve, differentiate, integrate, limits, series, Laplace, ODEs...
- **Graph:** six functions on the whole screen; one finger pans, two zoom,
  a long press traces. A regression from Statistics goes there with a tap.
- **Geometry:** points, lines, circles, polygons, intersections,
  perpendiculars, bisectors; drag a point and everything built on it
  follows, with lengths, angles, areas and equations exact when they can be
  (4√2, 25/4, 16π).
- **Statistics:** four lists, histogram, box plots, scatter, six
  regressions, seven distributions, t and z tests.
- **Finance:** TVM, French, German and bullet loans with their table,
  rates (TNA, TEA, TEM), NPV and IRR.
- **Sciences:** the periodic table, molar mass, equations balanced (ions
  too) with their stoichiometry, gases, solutions and pH; 41 physics
  formulas that solve for whichever variable is missing; Punnett squares,
  Hardy-Weinberg, a DNA sequence translated.
- **Its page in the portal:** type from the computer, edit the functions,
  bring lists in from a CSV, save the plot as a PNG.

`cas.so` is GPL-3.0-or-later (Giac); the firmware stays MIT
([THIRD-PARTY.md](THIRD-PARTY.md)).

### Python

MicroPython 1.29 as an app ([apps/python/README.md](apps/python/README.md)),
from the card: a console, the card as its filesystem, the network, libraries
with `mip`, and apps of its own in the launcher. From the card, since 0.15.

| The console | An app: Mila | A game | `framebuf`, lying down |
|---|---|---|---|
| <img src="docs/img/app-python-console.png" width="160"> | <img src="docs/img/app-python-hola.png" width="160"> | <img src="docs/img/app-python-atrapa.png" width="160"> | <img src="docs/img/land-python-marquesina.png" width="285"> |

- **The console:** a REPL with a keyboard made for Python (a bar of the
  words typed most, a page of signs, history, auto-indent), or a USB or
  Bluetooth keyboard. Double floats, integers of any size, complex numbers;
  `json`, `re`, `time` with the board's clock, `hashlib`, `deflate`...
- **Files:** the card is `/` and you start in `/python`; `open()`, `os` and
  `import` as on any MicroPython board, precompiled `.mpy` too.
- **Network:** `socket` and `tls` over the board's connection (https:// with
  the system's certificates), and micropython-lib's `requests` and `mip`
  inside: `mip.install("umqtt.simple")` brings a library and what it needs.
- **Apps:** every `.py` in `/python/apps` is an app of its own in the
  launcher. It draws with the `aos` module, Lua's names, written as
  functions the app calls or as a loop of its own around `aos.frame()`;
  MicroPython's `framebuf` works on the same canvas. An error is a message
  with its line, never a reboot; saving the file runs it again. Seven
  samples come with it.
- **Its page in the portal:** the board's console from the browser, an
  editor for the programs, apps and libraries, and `mip` by name.

The heap starts at 2 MB and grows to 12 MB as a program asks, and goes back
when it ends. On the board: `fib(24)` in 481 ms, a megabyte downloaded and
written to the card in 2 s, an app at 50 fps when only part of its canvas
changes.

### Emulador

Fourteen consoles from the card ([apps/emulador/README.md](apps/emulador/README.md)):
the NES, Game Boy and Game Boy Color, Game Boy Advance, Super Nintendo,
Mega Drive, Master System, Game Gear, ColecoVision, PC Engine, Neo Geo, and
the Atari 2600, 7800 and Lynx. Each console's core is a module of its own on
the card, loaded only while one of its games plays.

| The library | Super Nintendo | The menu | Game Boy Color | Mega Drive, lying down |
|---|---|---|---|---|
| <img src="docs/img/app-emulador-lib.png" width="125"> | <img src="docs/img/app-emulador-snes.png" width="125"> | <img src="docs/img/app-emulador-menu.png" width="125"> | <img src="docs/img/app-emulador-gbc.png" width="125"> | <img src="docs/img/land-emulador-md.png" width="222"> |

- **The games** go in the card's `emulador/<console>/`, zipped or not, by
  copying them, over USB disk mode or from the app's page in the portal,
  which also takes the BIOS files and moves battery saves to and from other
  emulators. None comes with it.
- **Playing:** upright or lying down, turned while the game runs; each
  console's own pad on the screen, up to five fingers at once; USB gamepads,
  and a second player on a USB keyboard.
- **The library** opens with the last game, on the picture it was left on.
  Four save states and an automatic one, each with its picture; battery
  saves as the usual `.sav`; fast forward; frame skip; the panel at the
  console's own rate (60 Hz with its 80 MHz clock).
- **On the board:** the Game Boy Advance at 59.7 fps with gpSP's recompiler
  for RISC-V, and the Neo Geo's Metal Slug at 59 fps with a sprite cache in
  PSRAM.

The cores are other people's (nofrendo, gnuboy, gpSP, Snes9x, SMS Plus,
pce-go, Gwenesis, gngeo, Stella, ProSystem, Handy), each with its licence in
its module; Snes9x's and the Mega Drive's Z80 forbid commercial use
([THIRD-PARTY.md](THIRD-PARTY.md)). The screenshots are of free homebrew
games in the simulator.

### Old computers

Seven apps of the Store, since 0.40, an Atari ST since 0.42 and a PC with a
386 or a 486 since 0.42.1, each a machine of its own written or
adapted for the board, tried on it at the real machine's speed
([docs/plan/RETRO.md](docs/plan/RETRO.md) has the plan and what each one
costs). The ROMs that are not free come with none of them: you copy your
own to the card, and each app says which it found and which it misses.

| Amiga 500 | Commodore 128 | ZX Spectrum | DOS | ScummVM | TI-99/4A | Arduboy | Atari ST | PC 386 |
|---|---|---|---|---|---|---|---|---|
| <img src="docs/img/app-amiga-lib.png" width="105"> | <img src="docs/img/app-c64-c128.png" width="105"> | <img src="docs/img/app-spectrum.png" width="105"> | <img src="docs/img/app-dos.jpg" width="105"> | <img src="docs/img/app-scummvm.jpg" width="105"> | <img src="docs/img/app-ti99.png" width="105"> | <img src="docs/img/app-arduboy.png" width="105"> | <img src="docs/img/app-atarist.png" width="105"> | <img src="docs/img/app-pc386.png" width="105"> |

- **Amiga** ([apps/amiga/README.md](apps/amiga/README.md)): an Amiga 500
  with your Kickstart or the free AROS, floppies (`.adf`, `.adz`, zip) in
  DF0: and DF1:, the picture as a touchpad, a USB mouse, the joystick in
  port 2, scanlines and a CRT mask. "Frames drawn: automatic" draws every
  other picture while a heavy game would fall behind, so the game and its
  sound always run at their speed.
- **Commodore 64 and 128** ([apps/c64/README.md](apps/c64/README.md)):
  disks, tapes, programs and cartridges, the 1541 exact (its own 6502) or
  fast, the SID on the other core; the 128 with its 80 columns, the Z80
  and CP/M 3.0. 50 frames a second at 40 % of a core.
- **ZX Spectrum** ([apps/spectrum/README.md](apps/spectrum/README.md)): the
  48K, 128K, +2 and +2A/+3, whose ROMs Amstrad lets emulators give away;
  tapes, snapshots and disks.
- **DOS** ([apps/dos/README.md](apps/dos/README.md)): a PC XT/AT, an 8088
  or a 286 with CGA, EGA, VGA or Hercules, AdLib and Sound Blaster, the
  card's `dos/c` as its C:, booting FreeDOS. Its interpreter runs about 5
  million instructions a second on the board: a 286 at 40 MHz. Since
  0.40.1 the 286 has its protected mode and up to 4 MB of extended memory,
  and **Windows 3.0, 3.1 and 3.11 run in standard mode** (your own disks;
  Program Manager in about 20 s, an idle Windows at 3 % of a core).
- **Atari ST** ([apps/atarist/README.md](apps/atarist/README.md)), new in
  0.42: a 520 or 1040 ST, or an STE, with EmuTOS (free, in its pack) or
  your own TOS, floppies in A: and B:, a folder of the card as drive C:, a
  mouse and joysticks. Its desktop runs at the ST's 50 frames a second at
  about a quarter of a core.
- **PC 386** ([apps/pc386/README.md](apps/pc386/README.md)), new in 0.42.1:
  a PC with a 386 or a 486, with paging, VGA, hard disks, floppies and CDs
  from images, a Sound Blaster 16 and an AdLib. It runs **Windows 95**, with
  its sound and a mouse, at its desktop in a little over a minute.
  **Windows does not come with it**: you install it on the board from your
  own CD and with your own key, and
  [the guide](apps/pc386/WINDOWS95.md) ([en castellano](apps/pc386/WINDOWS95.es.md))
  goes step by step from making the CD's image to the desktop. It took 1 h
  50 min on the board. FreeDOS and the disks to try the PC do come with it.

  <img src="docs/img/pc386-win95-board.jpg" width="260" alt="Windows 95 on the board, with P4OS written in Paint">

- **ScummVM** ([apps/scummvm/README.md](apps/scummvm/README.md)): 2.9.1
  with LucasArts' SCUMM, Sierra's AGI and SCI, and the engines of Beneath
  a Steel Sky, Flight of the Amazon Queen, Lure of the Temptress and
  Drascula, one engine loaded at a time. Those four games, which ScummVM
  may give away, are packs in the Store.
- **TI-99/4A** ([apps/ti99/README.md](apps/ti99/README.md)): its cartridges
  (banked too), TI BASIC, and disks through TI's disk controller (its ROM,
  like the console's, is yours to copy).
- **Arduboy** ([apps/arduboy/README.md](apps/arduboy/README.md)): the little
  console's `.hex` games on a console drawn in the colours you choose, with
  palettes and screen effects.

### Linux

A RISC-V computer emulated on the board that boots a real Linux, since
0.41 ([apps/linux/README.md](apps/linux/README.md)): one RV32IMA hart with
Sv32 paging, a PLIC, a 16550A, virtio disk and network (after semu), and
Linux 6.12 with busybox, htop, `sl` and ascii-invaders, built with
buildroot to boot in 8 MB. On the board the prompt is up in about 7 s,
the interpreter runs some 7.5 million instructions a second, Linux has
the board's network, and closing the app keeps the machine on the card,
back in 1.6 s.

| The console | htop | The list |
|---|---|---|
| <img src="docs/img/app-linux.png" width="200"> | <img src="docs/img/app-linux-htop.png" width="200"> | <img src="docs/img/app-linux-list.png" width="200"> |

### The Store

The apps of the card are not copied by hand any more (since 0.30). The
Store reads a catalogue published with each release, and from it the board
installs an app, its art packs, its page in the portal and its
translations, updates it while it runs, and removes it.

- **A page for each app:** what it is in a few paragraphs, three or four
  pictures, tags worked out from its code (3D, joystick, sound, the
  network, the languages it speaks, what it needs on the header or the
  USB), and its extras, pack by pack.
- **Checked before it lands:** every package against the size and the
  SHA-256 of the catalogue, where it may write, and whether this firmware
  can run it, function by function, without loading it. An app that makes
  the board fall while it loads is set aside at the next start.
- **What was on the card stays:** apps copied by hand are listed as such
  and taken over when they are the catalogue's; a build of your own is
  left alone.
- **Other sources:** somebody else's repository beside the official one,
  added at the board after a warning that an app runs with every
  permission of the system; and a single package, a `.p4app`, from Files
  or the portal.
- **The firmware too:** Settings → Update finds the next release, and
  installs it on a tap, on trial like any update.
- **And what the system reads from the card:** the languages, the colour
  emoji, the icon packs, Zigbee's tables and the C6's firmware are under the
  Store's System chip, one Get each.
- **From a computer:** the portal's Store page does the same.

[docs/STORE.md](docs/STORE.md) has the rest, and what was measured.

| By origin | An app from another source |
|---|---|
| <img src="docs/img/app-store-source.png" width="200"> | <img src="docs/img/app-store-third.jpg" width="200"> |

### Apps from the card

These are `.so` files that the Store puts in the card's `/apps` and the
firmware loads: at boot, or the moment one is installed. Their code runs
straight from PSRAM (on the P4, data and instructions share its addresses),
and their art comes in packs.

| Mila | Monster Hop | Turbo | Golf | Chatarra | Arkanos |
|---|---|---|---|---|---|
| <img src="docs/img/sim-mila.jpg" width="125"> | <img src="docs/img/app-monsterhop.jpg" width="125"> | <img src="docs/img/app-turbo.jpg" width="125"> | <img src="docs/img/app-golf.jpg" width="125"> | <img src="docs/img/app-chatarra.png" width="125"> | <img src="docs/img/app-arkanos.png" width="125"> |

| Bubbles | Gems | 2043 | Claude Jump | Neon Snakes | Whack-a-Mole |
|---|---|---|---|---|---|
| <img src="docs/img/app-burbujas.png" width="125"> | <img src="docs/img/app-gemas.png" width="125"> | <img src="docs/img/app-2043.png" width="125"> | <img src="docs/img/app-cjump.png" width="125"> | <img src="docs/img/app-neon.png" width="125"> | <img src="docs/img/app-topos.png" width="125"> |

| Truco | Blackjack | Minesweeper | Simon | Traffic Jam | Claudito |
|---|---|---|---|---|---|
| <img src="docs/img/app-truco.png" width="125"> | <img src="docs/img/app-blackjack.jpg" width="125"> | <img src="docs/img/app-mines.png" width="125"> | <img src="docs/img/app-simon.png" width="125"> | <img src="docs/img/app-atasco.png" width="125"> | <img src="docs/img/app-claudito.png" width="125"> |

| Flappy | Dice | Doom | Duke Nukem 3D |
|---|---|---|---|
| <img src="docs/img/app-flappy.png" width="125"> | <img src="docs/img/app-dice.png" width="125"> | <img src="docs/img/land-doom.jpg" width="250"> | <img src="docs/img/land-duke3d.jpg" width="250"> |

| Board games | Sudoku | Solitaire | Stocks | Flights |
|---|---|---|---|---|
| <img src="docs/img/app-mesa.jpg" width="125"> | <img src="docs/img/app-sudoku.jpg" width="125"> | <img src="docs/img/app-solitario-win.jpg" width="125"> | <img src="docs/img/app-bolsa-chart.png" width="125"> | <img src="docs/img/app-vuelos.jpg" width="125"> |

- **Board games** ([apps/mesa/README.md](apps/mesa/README.md)): chess with
  eight levels, PGN and a clock, draughts (ours on 8×8 with the flying
  king, and the international game), reversi, four in a row, ludo for two
  to four and backgammon, against the board or face to face with the board
  lying between two players. The sets are modelled in Blender; wood comes
  with the app, marble, glass and metal are optional packs, and a game can
  be added later as a module and a pack.
- **Sudoku** ([apps/sudoku/README.md](apps/sudoku/README.md)): each level
  is the hardest technique a board asks for, not how many numbers it
  gives; hints show the technique instead of the number. 6×6, Killer,
  Diagonal and a daily challenge; finishing pays coins that buy themes.
- **Solitaire** ([apps/solitario/README.md](apps/solitario/README.md)):
  Klondike, Spider, FreeCell, Pyramid, TriPeaks, Golf, Yukon and Klondike
  with the Spanish deck; a solver keeps every deal winnable if you want,
  standard and Vegas scoring, felts and backs won with achievements, and
  the cards bounce off the foundations at the end.
- **Stocks** ([apps/bolsa/README.md](apps/bolsa/README.md)): lists of
  shares, indices, currencies and crypto, and line, area or candle charts
  with volume, moving averages and RSI; the Argentine dollar and country
  risk without a key, shares with a free key typed in the portal. Delayed
  data, and no advice.
- **Flights** ([apps/vuelos/README.md](apps/vuelos/README.md)): the aircraft
  around a place on Mapas' map, each turned by its track and coloured by
  its altitude, from airplanes.live, adsb.lol, the OpenSky Network or an
  ADS-B receiver of your own; the airports come from OurAirports.

| Air Hockey | Translator | Office | Studio |
|---|---|---|---|
| <img src="docs/img/app-hockey-neon.jpg" width="125"> | <img src="docs/img/app-traductor.png" width="125"> | <img src="docs/img/app-oficina.png" width="125"> | <img src="docs/img/app-estudio.png" width="125"> |

- **Air Hockey** ([apps/hockey/README.md](apps/hockey/README.md)): upright,
  against the board at four levels or two at once, a finger each in their
  half; the bar table comes with it, neon and ice are optional packs.
- **Translator** ([apps/traductor/README.md](apps/traductor/README.md)):
  text translated **on the board, with no network**, by small neural
  models from Firefox Translations in optional language packs (Spanish,
  Portuguese, Italian, French and German, each with English), plus a
  dictionary for single words; online, MyMemory or a LibreTranslate of
  your own.
- **Office** ([apps/oficina/README.md](apps/oficina/README.md)): edits
  docx and odt documents, xlsx, ods and csv spreadsheets with formulas, and
  texts, code and logs of any size, saving without touching what it does
  not understand; reads PDF (as text set to the screen, or its pages drawn
  as they print), pptx and odp slides with a presenting mode, the Office
  97-2003 binaries, RTF, EPUB, mail and more, and walks ZIP and TAR as
  folders; writes PDF. The Files app opens documents in it.
- **Studio** ([apps/estudio/README.md](apps/estudio/README.md)): a
  synthesizer of three parts, a drum machine and a sequencer, played with
  several fingers on a keyboard, a grid locked to a scale or eight pads;
  patterns chained into a song, MIDI in and out, and WAV and MIDI export.
  It plays on the board's output for playing live: 14 to 18 ms from a key
  to the speaker.

| Tanks | Turtle | Serial Plotter | Home Status | Deriva | Fusion | Vitral | DJ | Glide |
|---|---|---|---|---|---|---|---|---|
| <img src="docs/img/land-tanques.jpg" width="250"> | <img src="docs/img/app-tortuga.jpg" width="125"> | <img src="docs/img/app-plotter.png" width="125"> | <img src="docs/img/app-estado.png" width="125"> | <img src="docs/img/app-asteroides.jpg" width="125"> | <img src="docs/img/app-sumar.png" width="125"> | <img src="docs/img/app-vitral.jpg" width="125"> | <img src="docs/img/land-dj.png" width="250"> | <img src="docs/img/app-vuelo.jpg" width="250"> |

- **Tanks** ([apps/tanques/README.md](apps/tanques/README.md)): turn-based
  battles of toy tanks in 3D. Each turn you drive from above as far as your
  action points reach, then aim from the turret in first person and fire;
  shells leave craters and break trees and walls. Six tanks to upgrade and
  paint in the hangar, twenty weapons, a story of twelve missions in five
  places and free battles on generated maps, against the board or two
  people passing it round. Two optional packs add a mission to the Moon and
  a day at the beach, each with its tank, weapon, modes and missions.
- **Turtle** ([apps/tortuga/README.md](apps/tortuga/README.md)): a game to
  learn programming. Guide a turtle to the goal with blocks, with a Logo of
  its own (in Spanish or English) or with Lua, across nine worlds that each
  teach one idea, from one order after another to loops, procedures,
  sensors, variables and parameters, ending in drawings as in LOGO.
- **Serial Plotter** ([apps/plotter/README.md](apps/plotter/README.md)):
  plots live the numbers that come in on a serial port, from a multimeter,
  a board with sensors or a scale, on the same channel the Terminal reads;
  numbers, `name:value` and CSV by themselves, profiles for the rest (a
  multimeter's `+0265 4` is 26.5), alerts, CSV on the card and the chart in
  the portal.
- **Home Status** ([apps/estado/README.md](apps/estado/README.md)): a board
  of the services at home, checked by HTTP(S) or a TCP port: up or down,
  latency, availability over a day and a week, the certificate's days
  left, and a notice when something goes down or comes back.
- **Deriva** ([apps/asteroides/README.md](apps/asteroides/README.md)):
  rocks in space drawn as neon vectors, a ship with inertia, rocks that
  split or explode or stick, enemies, three bosses and powers; a campaign
  of twelve sectors with a workshop, an endless arcade, alone or for two.
- **Fusion** ([apps/sumar/README.md](apps/sumar/README.md)): numbered tiles
  that slide and fuse into one of double value, on boards of 3×3 to 6×6;
  classic goals, against the clock, fixed blocks, and two players.
- **Vitral** ([apps/vitral/README.md](apps/vitral/README.md)): pieces of
  coloured glass of three and five squares fall in a lead window; a full
  row breaks, and a row of one colour is a stained glass worth triple.
  Marathon, against the clock, puzzles and two players.
- **DJ** ([apps/dj/README.md](apps/dj/README.md)): two decks and a mixer.
  The platters scratch under the fingers (all five at once), the decks
  find the tempo and the beats and SYNC lines them up, with EQ, filter,
  effects, loops and hot cues, and the mix is recorded to WAV.
- **Glide** ([apps/vuelo/README.md](apps/vuelo/README.md)): a light plane
  over worlds drawn live in 3D by both cores, a heightmap in tiles with
  forests, rivers, buildings and the light of the hour, scaled by the PPA;
  rings, races, deliveries and free flight, about 30 fps on the board.

| Surveillance | Vision | Malla | Mensajes | Correo | Cielo | Scorekeeper | Soundboard |
|---|---|---|---|---|---|---|---|
| <img src="docs/img/app-grabador.png" width="125"> | <img src="docs/img/app-vision.png" width="125"> | <img src="docs/img/app-malla.png" width="125"> | <img src="docs/img/app-mensajes.png" width="125"> | <img src="docs/img/app-correo.png" width="125"> | <img src="docs/img/app-cielo.png" width="125"> | <img src="docs/img/app-marcador.jpg" width="125"> | <img src="docs/img/app-botonera.png" width="125"> |

New in 0.35:

- **Surveillance** (Grabador, [apps/grabador/README.md](apps/grabador/README.md)):
  a USB webcam as a security camera. It records H.264 with the board's
  hardware encoder when something moves, from a few seconds before, with
  zones, hours, sensitivity and a space limit; tells the Telegram bot; and
  is an IP camera over RTSP for Frigate, VLC or Cámaras. Video plays the
  clips.
- **Vision** ([apps/vision/README.md](apps/vision/README.md)): a USB webcam
  that sees, with Espressif's esp-dl on the board: faces, people, the 80
  kinds of thing of COCO, hands and their gesture, QR and EAN/UPC codes,
  boxed and named on the live picture.
- **Malla** ([apps/malla/README.md](apps/malla/README.md), GPL-3.0): a
  client for Meshtastic nodes over USB, TCP or Bluetooth with the node's
  PIN: chats by channel and direct, nodes, the map, telemetry, traceroute
  and the node's settings.
- **Mensajes** ([apps/mensajes/README.md](apps/mensajes/README.md)): an
  unofficial client for Telegram with your own account, MTProto 2.0
  written in C for the P4, no server in the middle; chats, photos,
  reactions, and its page in the portal.
- **Correo** ([apps/correo/README.md](apps/correo/README.md)): mail over IMAP
  and SMTP, several accounts set up by themselves, one inbox, threads,
  folders, HTML read as text, attachments and its page in the portal.
- **Agenda** ([apps/agenda/README.md](apps/agenda/README.md)): events that
  repeat, tasks, birthdays and reminders that go off with the app closed
  and after a restart, kept on the card as iCalendar; the calendars of
  Google, iCloud and Outlook by their `.ics` address, and its page in the
  portal.
- **Ramas** ([apps/github/README.md](apps/github/README.md)): GitHub's
  repositories, without an account for what is public: the README with its
  pictures, coloured code, commits and their diff, issues, pull requests,
  Actions and releases. Not an official GitHub app.
- **Cielo** ([apps/cielo/README.md](apps/cielo/README.md)): tonight's sky
  from where the board is: nine thousand stars, the constellations, the
  planets, the Moon, the Messier objects and the passes of the satellites
  you follow.
- **Scorekeeper** (Marcador, [apps/marcador/README.md](apps/marcador/README.md)):
  seven ways of keeping the score, each drawn and sounding like the real
  thing: matches on green baize for truco, beans on a wooden table, a
  tally counter, a stadium board, a flip card, an abacus, a chalkboard.
- **Soundboard** (Botonera, [apps/botonera/README.md](apps/botonera/README.md)):
  big buttons for the card's WAV and MP3, several at once, looping, with
  their own volume, a sound recorded with the microphone, and a portal
  page to play them from the phone.
- **Video** plays H.264 MP4 too, and **Infrarrojo** finds which remote a
  device takes by trying several of its buttons at once.

| Pairs | Lumbre | Lumbre, lying down | Billiards | Corsair |
|---|---|---|---|---|
| <img src="docs/img/app-memotest.png" width="125"> | <img src="docs/img/app-lumbre.jpg" width="125"> | <img src="docs/img/land-lumbre.jpg" width="250"> | <img src="docs/img/app-billar.jpg" width="125"> | <img src="docs/img/app-piratas.jpg" width="250"> |

New in 0.36:

- **Pairs** (Parejas, [apps/memotest/README.md](apps/memotest/README.md)):
  the memory game, cards turning over in 3D, six boards from 4×3 to 6×6 and
  five themes drawn by the game; alone against the clock or counting tries,
  two on the same screen, or against the board at four levels of memory.
- **Lumbre** ([apps/lumbre/README.md](apps/lumbre/README.md)): a turn-based
  roguelike in high-resolution pixel art, down a well of twelve floors
  (crypt, mushroom caves, flooded ruins, a forge) where you see only what is
  lit; four heroes, fourteen monsters, four bosses and a daily run. Its art
  comes in a pack the Store installs with it.
- **Billiards** (Billar, [apps/billar/README.md](apps/billar/README.md)):
  8-ball, 9-ball and three cushions in 3D, with spin, a camera that turns
  round the table, the board at four levels, and practice with eleven
  set-up shots.
- **Corsair** (Corsario, [apps/piratas/README.md](apps/piratas/README.md)):
  a pirate ship in 3D on Glide's engine with a sea of moving waves, five
  worlds (the Caribbean, a volcano at dusk, a night of fog and ghost ships,
  a storm, the ice of the north), courses, smuggling, races and convoys,
  a shipyard and a free voyage.

| Golfito | Golfito, lying down | Bridges | Wheels | Runnel | Gecko |
|---|---|---|---|---|---|
| <img src="docs/img/app-golfito.jpg" width="125"> | <img src="docs/img/land-golfito.jpg" width="250"> | <img src="docs/img/app-puentes.jpg" width="125"> | <img src="docs/img/app-ruedas.jpg" width="125"> | <img src="docs/img/app-cauce.jpg" width="125"> | <img src="docs/img/app-gecko.jpg" width="125"> |

New in 0.37:

- **Golfito** ([apps/golfito/README.md](apps/golfito/README.md)): mini golf
  in six colourful worlds (a tropical bay, a candy kingdom, a jungle
  temple, a space station, a night fair, a reef), 36 holes with windmills,
  tunnels, magnets, portals and ice, every par checked; 1 to 4 players.
- **Bridges** (Puentes, [apps/puentes/README.md](apps/puentes/README.md)):
  build a bridge within a budget and watch a truck, a train or a ship find
  out whether it holds; beams coloured by their stress, which bend and
  snap. 30 levels in five places.
- **Wheels** (Ruedas) and **Runnel** (Cauce), two puzzles remade from
  AmoledOS for this screen: wheels of beads that share a slot where they
  cross (36 levels), and a wooden box of sliding grooves for a steel ball
  (48 levels), each with its least moves found by a solver.
- **Gecko** ([apps/gecko/README.md](apps/gecko/README.md)): an endless
  runner over the jungle, a temple, the desert and a glacier, from
  AmoledOS, remade.

| Explorer | Explorer: Spore | Explorer: the garage |
|---|---|---|
| <img src="docs/img/app-rover.jpg" width="250"> | <img src="docs/img/app-rover-espora.jpg" width="250"> | <img src="docs/img/app-rover-taller.jpg" width="250"> |

| Mila Kart | Mila Kart: Rust | Mila Kart: the Garden |
|---|---|---|
| <img src="docs/img/app-karts.jpg" width="250"> | <img src="docs/img/app-karts-oxido.jpg" width="250"> | <img src="docs/img/app-karts-jardin.jpg" width="250"> |

New in 0.42:

- **Mila Kart** ([apps/karts/README.md](apps/karts/README.md)): kart races
  with P4OS's own characters on four circuits set in its games' worlds,
  polygons with textures drawn live by the board: a cup, single races, a
  time trial against your best run, and two on a split screen. The fingers,
  a keyboard or gamepads; about 20 frames a second on the board.

New in 0.38:

- **Explorer** (Explorador, [apps/rover/README.md](apps/rover/README.md)):
  an armed rover on five planets drawn live in 3D on Corsair's engine;
  little martians in silver suits, robots, giant spiders and saucers; 25
  missions (hunts, patrols, escorts, rescues, defences, a boss on each
  planet) and a free mode, and a garage for its engine, armour, weapons and
  paint. Two sticks on the screen, or a gamepad; 26-30 fps on the board.

Doom is doomgeneric, with OPL2 music, and Duke Nukem 3D is Chocolate Duke3D,
with the Sound Blaster's FM music; both on the board, from the shareware
episodes. Doom needs a WAD of your own and Duke a GRP (the shareware one
works); neither is included.

### Pinball 3D

Six tables, chosen in a carousel ([apps/pinball/README.md](apps/pinball/README.md)):
Noche de Zombis, Robots en Órbita, El Templo de la Jungla, El Gran Circo,
Casino Real and La Isla Pirata. Upright, a touch on either half of the
screen moves that side's flippers, and the launch button comes up when a
ball waits.

| The carousel | Noche de Zombis | El Gran Circo | Casino Real | La Isla Pirata |
|---|---|---|---|---|
| <img src="docs/img/app-pinball-carousel.jpg" width="125"> | <img src="docs/img/app-pinball-zombis.jpg" width="125"> | <img src="docs/img/app-pinball-circo.jpg" width="125"> | <img src="docs/img/app-pinball-casino.jpg" width="125"> | <img src="docs/img/app-pinball-piratas.jpg" width="125"> |

- **Each table its own:** its layout and ramp (a loop, a rope bridge, the
  big top's two ramps, a straight one up to a slot machine, a spiral into a
  whirlpool), its toys after the machines of the eighties and nineties (a
  zombie to beat, a robot that swallows the ball, a rolling boulder, a
  human cannonball and a merry-go-round, a roulette and a slot machine, a
  ghost ship and the Kraken), a video mode on the DMD, and its own buttons,
  sounds and music.
- **The rules:** missions, locks and multiball, skill shot, kickback, ball
  save, bonus multiplier, tilt, extra balls; a USB gamepad plays it too.
- **How it is made:** each table is a Python module, rendered in Blender
  through the game's own camera (the picture, its depth, the lamps, the
  toys' frames), so the ball goes behind ramps and toys; a new table is a
  module and a pack, no new code. 60-70 fps on the board.

### Bastión

A tower defense, upright ([apps/bastion/README.md](apps/bastion/README.md)):
a fort in space, waves of aliens on a road, and towers on the pads beside
it. Ten worlds of three sectors each, the third with a boss.

| The campaign | Selene Crater, on the board | Magma Sea | Nebula Rings | The laboratory |
|---|---|---|---|---|
| <img src="docs/img/app-bastion-campaign.jpg" width="125"> | <img src="docs/img/app-bastion-luna.jpg" width="125"> | <img src="docs/img/app-bastion-magma.jpg" width="125"> | <img src="docs/img/app-bastion-nebula.jpg" width="125"> | <img src="docs/img/app-bastion-lab.jpg" width="125"> |

- **Fourteen towers of three tiers:** a rotary cannon, shells, a laser
  that grows on its target, homing missiles, chain lightning, cold, fire,
  a railgun through the whole line, a plasma mortar, a hangar of drones,
  an EMP, a gravity well that throws them back, an amplifier for the
  towers around it and a refinery that pays. Between waves nothing moves:
  build, upgrade and sell at leisure, then call the next one.
- **Twelve aliens and three bosses**, each asking for another answer:
  armour, fliers that cut the road's corners, dividers, shields that come
  back, healers, the cloaked, the ones that silence towers.
- **What stays:** a battle pays cores, and the laboratory turns them into
  new towers, each tower's mastery, eight technologies and three powers
  (an orbital strike, a cryo bomb, a repair). Experience makes the rank.
  A USB gamepad plays it all.
- **Three modes:** the campaign; waves without end with twice the life, to
  see how far one gets, a record a world; and a free mode with everything
  unlocked. The difficulty is the purse: more credits, or fewer.
- **A gallery** of cards, unlocked as the player meets each alien, tower
  and world: its portrait (the aliens walk), its numbers, a line about it.
- **How it is made:** everything is modelled by code in Blender and
  rendered ahead, a picture with the depth of its pixels a world and
  sheets of sprites for what stands on it, so an alien walks behind a
  rock. The board draws again only the 16-pixel tiles whose content
  changed, straight into the panel's free buffer, half on each core, and
  flips: 62 fps on the board with forty aliens on the road. A bot plays
  the whole campaign to set each sector's difficulty.

### Metegol

Table football in 3D, lying down ([apps/metegol/README.md](apps/metegol/README.md)):
one against the board, or two on the same screen, each the owner of the
half with their goal. A finger slides the rods, a tap kicks with the one
nearest the ball, holding raises the figures.

| A match in Buenos Aires | The goal | Choosing the teams | Tokyo |
|---|---|---|---|
| <img src="docs/img/app-metegol.jpg" width="250"> | <img src="docs/img/app-metegol-gol.jpg" width="250"> | <img src="docs/img/app-metegol-equipos.jpg" width="250"> | <img src="docs/img/app-metegol-tokio.jpg" width="250"> |

- **Teams:** sixteen national teams with their flags, and twelve clubs of
  Argentine football in their colours and shirt designs, with no crests;
  names and colours are changed in the portal.
- **Ten stadiums,** each known by its building and its city; two come with
  the game and eight are optional packs.
- **Matches** by time, two halves of one to ten minutes, or to the first to
  3, 5, 7 or 10 goals, and every goal has its replay. The board plays at
  four levels, tuned against a person playing it on the board itself.
- **How it is made:** the table, the figures and the stadiums are modelled
  by code in Blender; the figures are rendered once and coloured by the
  app for each team. The physics runs at 240 Hz; 60 fps on the board.

### Caños

Join the plant's tank to its drain before the liquid runs
([apps/canos/README.md](apps/canos/README.md)). **Turn** fills the board
with pipes turned any way, and a tap turns one; **Complete** leaves gaps,
and a tray offers the missing pieces as they come, with a few decoys. In
Easy you open the valve yourself; in Normal and Hard it opens when the
countdown ends, and you go on fixing ahead of the liquid. Six plants, ten
generated levels each: water, fuel, acid, crude oil, lava and liquid
nitrogen.

| The menu | Water | Acid, in glass | Lava leaking | A leak of water |
|---|---|---|---|---|
| <img src="docs/img/app-canos-menu.jpg" width="125"> | <img src="docs/img/app-canos-water.jpg" width="125"> | <img src="docs/img/app-canos-acid.jpg" width="125"> | <img src="docs/img/app-canos-lava.jpg" width="125"> | <img src="docs/img/app-canos-leak.jpg" width="125"> |

<p align="center"><img src="docs/img/land-canos.jpg" width="600" alt="Caños in landscape: fuel running through a refinery, the tray on the right"></p>

- **Each liquid its own:** how fast it runs and how round its front is
  (crude and lava slow and round, nitrogen quick and flat), and how it
  looks: water's caustics and foam, fuel's rainbow film, acid glowing and
  fizzing in glass tubes, lava's drifting crust, nitrogen boiling. Each
  plant has its own pipes (painted steel, hazard bands, glass, old iron,
  refractory, frosted chrome) and floor.
- **Drawn per pixel:** every pipe shape keeps a list of its channel's
  pixels, so the liquid is a few table reads and adds a pixel; the front is
  measured along the whole run and leads in the middle of a pipe, streaks
  of noise ride the flow, bubbles ride in slots along it. A leak throws
  drops into a height field that spreads as a puddle lit by its own slope,
  with fumes, sparks or mist.
- **On the board** 23-30 fps while the liquid runs. A full cell costs 4-8 ms
  to draw, so the full ones take turns (down to one frame in six) and the
  front, the turning pipes and the leak are drawn every frame. A gamepad
  plays it, and the liquid has its own sound.

### Impresoras 3D

Every 3D printer in the house, followed and driven from the board
(since 0.22.1, [apps/impresoras/README.md](apps/impresoras/README.md)).
The list shows each one's state, nozzle and bed, progress, time left and
the hour it ends; a printer opens into its status (the job's picture,
pause and cancel, heaters set with a tap, preheat by material, twenty
minutes of temperature, a Bambu's AMS), its controls (jog, home, extrude,
fan, speed, flow, light, emergency stop), its files, its camera and a
G-code console. It keeps watching in the background, and says when a
print ends, fails or pauses on its own.

| Three MK3S on OctoPrint | One printing | Its camera, 15 fps | Eight protocols (the simulator) |
|---|---|---|---|
| <img src="docs/img/app-impresoras-list.png" width="170"> | <img src="docs/img/app-impresoras-job.png" width="170"> | <img src="docs/img/app-impresoras-camera.jpg" width="170"> | <img src="docs/img/app-impresoras-brands.png" width="170"> |

- **Eight protocols, all on the LAN:** OctoPrint; PrusaLink (MK4, MK3.9,
  MINI, XL, CORE One: the printers of Prusa Connect, whose own API is not
  published); Bambu Lab in LAN mode (MQTT over TLS, verified against
  Bambu's own authority and the printer's serial number); Klipper through
  Moonraker; Duet (RepRapFirmware 3); Elegoo's SDCP; FlashForge (the
  Adventurer 5M's API and the older ones' G-code port); and Creality's
  WebSocket (K1, K2, Ender-3 V3).
- **Cameras:** MJPEG streams, snapshots and the P1/A1's own stream, decoded
  by the JPEG block. A MK3S's USB webcam at 640x480 runs at 15 fps; the
  tab says a camera's size and what it sends, and suggests 640x480 when a
  big picture over Wi-Fi keeps the rate down.
- **Its page in the portal** (`#impresoras`): every printer live, with
  pause, cancel, preheat, the light, G-code and the camera, and the list
  of printers edited by fields.
- One thread per printer, so one that does not answer only slows itself;
  `apps/impresoras/tools/fake_printers.py` serves a fake printer of each
  kind to try it without any.

### Cartero

An API client in the manner of Postman, on the board and in the portal
(since 0.22.2, [apps/cartero/README.md](apps/cartero/README.md)).
Requests by hand with params, headers, body and auth; the response
looked at in detail (status, the four times, headers, the body as a JSON
tree); tests written in JavaScript with Postman's `pm`; collections and
folders that run in sequence; environments whose `{{variables}}` move a
whole collection from development to staging to production. The files are
Postman's own, so a collection exported from Postman opens here and back.

| A request | Its response | A collection's run | Environments |
|---|---|---|---|
| <img src="docs/img/app-cartero-request.png" width="170"> | <img src="docs/img/app-cartero-response.png" width="170"> | <img src="docs/img/app-cartero-run.png" width="170"> | <img src="docs/img/app-cartero-env.png" width="170"> |

- **On the board:** its own HTTP/1.1 client (keep-alive, chunked,
  redirects, the times of each part) and its own small JavaScript
  interpreter for the scripts, in a thread with everything in PSRAM. The
  demo collection (18 requests, 36 tests) runs in under a second.
- **Its page in the portal** (`#cartero`): the same editor, runner and
  environments with a mouse and a keyboard, import of a Postman collection
  or a cURL command. It sends straight from the browser or through the
  board, which has no CORS and is on the board's network.
- HTTPS is always verified, and a refused connection says whether it was
  the certificate, the clock or the handshake.

| Maps | Radio | Video | 3D Viewer | Pixel Art | Tuner |
|---|---|---|---|---|---|
| <img src="docs/img/app-mapas.jpg" width="125"> | <img src="docs/img/app-radio.png" width="125"> | <img src="docs/img/app-video.png" width="125"> | <img src="docs/img/app-visor3d.png" width="125"> | <img src="docs/img/app-pixel.png" width="125"> | <img src="docs/img/app-tuner.png" width="125"> |

- **Maps:** OpenFreeMap vector tiles, drawn on the board, with offline zones
  made in the portal and place search.
- **Radio:** MP3, AAC and HLS stations, with a dial.
- **Video:** MJPEG + WAV from the card, up to 1280×720.
- **3D Viewer:** STL and the games' models, with up to 100 000 triangles.
- **Notes:** rich text (sizes, styles, colours, headings, bullets) and task
  lists with priorities and subtasks, one Markdown file per note.
- **Drawing:** layers, brushes, shapes, text, fill and selections, by
  finger or USB mouse, saved as PNG.
- **VNC:** a computer's screen on the board (a Mac's Screen Sharing with
  the VNC password, or any VNC server), driven by touch, as a trackpad, or
  with a USB mouse and keyboard; a keyboard bubble that floats over the
  remote screen, and one monitor of several marked with a finger.
- **Cameras:** RTSP H.264 and MJPEG, a mosaic and a full-screen viewer.
  The viewer opens a camera's second stream (SD) and a button switches to
  its main one (HD); another turns the picture a quarter, not the screen.
  H.264 is decoded in software (the P4 has a hardware encoder, not a
  decoder), and the viewer converts each picture straight into the panel's
  framebuffer, with no copy through LVGL: a 704x576 doorbell at 7-9 fps,
  its 1920x1080 stream at about one.
- **Also from the card:** Recorder, Weather, Quotes, Lua, where a script on
  the card is an app, and Python, where a `.py` is.

| Drawing | VNC, in landscape |
|---|---|
| <img src="docs/img/app-drawing.png" width="170"> | <img src="docs/img/land-vnc.png" width="540"> |

| Golf | Monster Hop | Maps | Turbo |
|---|---|---|---|
| <img src="docs/img/land-golf.jpg" width="230"> | <img src="docs/img/land-monsterhop.jpg" width="230"> | <img src="docs/img/land-mapas.jpg" width="230"> | <img src="docs/img/land-turbo.jpg" width="230"> |

Frame rates measured on the board:

| App | Portrait | Landscape |
|---|---|---|
| Doom | – | 35 fps |
| Video | 640×360 at 30 fps; 720×1280 at 24 fps | 1280×720 at 20 fps |
| Visor 3D | ~28 fps with ~16 000 triangles | same |
| Monster Hop | 22 fps | ~20 fps |
| Turbo | 18–19 fps | ~15.7 fps |
| Lua (24 cubes) | 34 fps | |

[docs/APPS-P4.md](docs/APPS-P4.md) has them all, and explains how to write
an app.

### SSH

Both ways. **The SSH app** is a terminal on the board into a Mac, a
Raspberry Pi or any SSH server ([apps/ssh/README.md](apps/ssh/README.md)):
saved computers, the fingerprint shown the first time, the board's own
Ed25519 key installed on the computer with the padlock, an xterm with 256
colours where `htop` and `vim` run, and a keyboard with Esc, Tab, Ctrl,
Alt, the arrows and F1-F12 (or a USB one). **The board's console:**
`ssh p4os.local` opens a shell with the card's files, the log, the tasks
and the memory (`free -m` maps the PSRAM's big blocks), under the portal's
own rules, and since 0.31 `sftp` and `scp` reach the card's files through
the same door ([docs/SSH.md](docs/SSH.md)).

<p align="center">
  <img src="docs/img/app-ssh-htop.png" width="230" alt="htop on a Raspberry Pi 4, over SSH from the board">
</p>

<p align="center"><em>htop on a Raspberry Pi, from the board.</em></p>

### Connected

| | |
|---|---|
| **Web portal** | at `p4os.local`: a file explorer, the firmware (updates, both slots, the last crash dump), the log (including the tail of the previous boot), and the network sweeps (each device with its MAC and maker, what changed since the last one, the Wi-Fi channels). The apps bring their own pages from the card, with no firmware: Notes, Radio, RF, Cameras, Recorder, Weather, Quotes, Maps, Lua, Python, CAS, Pixel Art, the 3D viewer and 3D Printers have one, and an app can stream live data to its page ([docs/PORTAL-PAGES.md](docs/PORTAL-PAGES.md)) |
| **Updates over the air** | two slots: an update is written into the idle one and boots on trial. If the board restarts in the first 30 s, the bootloader goes back by itself. Settings, Update can go back on purpose |
| **USB** | the OTG port is high speed (480 Mbit/s). **Keyboard and mouse:** keyboard, media keys, mouse, a gamepad, a MIDI keyboard, and a network over the cable (the portal at `192.168.7.1`, 6.7 MB/s). **Disk:** the microSD as a USB drive. The mode is kept across restarts. **Host:** devices on the 40-pin header (5 V from pin 1, data on pins 21/23, 25/27 or both at once, through P4OS's own copy of ESP-IDF's host library): pendrives at `/usb` (7.4 MB/s), keyboards that type into any text field, a mouse pointer, gamepads that play every game ([docs/GAMEPAD.md](docs/GAMEPAD.md)), webcams in Cameras, sound cards for all the board's sound and recording, USB serial ports in the Terminal (CH340, CP210x, FTDI, CDC-ACM), MIDI, and raw devices for apps that bring their own driver (an RTL-SDR in RF); a Raspberry Pi Pico is programmed by copying its `.uf2` ([docs/USB.md](docs/USB.md)) |
| **Ethernet** | optional, off until switched on: a W5500 module on the header's SPI port (four wires and power, [the drawing](docs/img/bench-w5500.svg)). The board then goes out by the wire, with the Wi-Fi on or off, and the portal, updates and SSH answer there. Switched on in Settings, Redes, or in the portal. An app that needs the SPI port pauses it and it comes back by itself, and a watch starts the driver again if the chip goes dead. A download ran at 0.5 to 0.9 MB/s. [Network](#network-the-tools-for-a-network) has the tools for the wire ([docs/MODULES.md](docs/MODULES.md), "Ethernet") |
| **Its own Wi-Fi** | an access point, `P4OS-XXXX`, next to the home network or alone. Two QR codes: one joins the phone, the other opens the portal at `192.168.4.1`. A phone downloaded from it at ~3 MB/s. Since 0.27, "Share the way out" lets whoever joins it go out by where the board does, the wire or the home Wi-Fi; off until switched on at the board ([docs/SECURITY.md](docs/SECURITY.md)) |
| **Bluetooth** | through the C6. **The phone:** pairs from the iPhone's own Settings, Bluetooth; its notifications, battery and time come to the board, its music shows and is driven from the control centre and the lock screen, and a call can be answered or rejected on the board. **Keyboard mode:** the board is a Mac's or PC's keyboard, mouse and media keys at the same time; the Macro pad's keys and trackpad go over Bluetooth when there is no cable. **Keyboards, mice and gamepads for the board** (Settings, Bluetooth), since 0.42: up to three, Bluetooth LE. [docs/BLUETOOTH.md](docs/BLUETOOTH.md) |
| **The C6's firmware** | updated from the P4, with no cable: Settings, Update, or `tools/install_c6.sh`. It runs esp_hosted 3.0.9, the same as the P4, and going back to the factory firmware works the same way. [docs/C6.md](docs/C6.md) |
| **Home** | Home Assistant over WebSocket, MQTT, Wi-Fi at 2.4 GHz through the C6 |

### Settings

The pages are Networks (the way out, Wi-Fi with the access point,
Ethernet), Bluetooth, USB (each mode
explained), Web portal (trusted networks, the password), Display, Lock screen, Sound, Wallpaper, Expansion, Storage,
Language, Date and time, Update, Backup, Diagnostics, About and Developer.

- **Networks** (Redes): where the board goes out, by wire or by Wi-Fi, and
  each connection with its state. Wi-Fi keeps the networks and the board's
  own access point, with "Share the way out" since 0.27. Ethernet has its
  switch, the link and the address, the SPI clock, and whether the wired
  network is trusted by the portal.
- **Lock screen:** when it locks, the code (none, 4 or 6 digits, changed or
  removed with the current one), what it shows, and the clock's size, place
  and colour.
- **Sound:** the volume, the system sounds and the keyboard click.
- **Wallpaper:** the gradients, the photos and the accent colour.
- **Storage:** what fills the card by kind of file, and eject.
- **Update:** the next version from GitHub, downloaded, checked and
  installed on a tap (since 0.30); both slots, and going back.
- **Backup:** the preferences, the list of apps and the home screen's
  order in one file on the card, plain or sealed with a passphrase, and
  back. A copy a day and one before each firmware by itself, the card's
  data folders to a pendrive, the sealed ones to a server of your own by
  SFTP once a week, and a new board that offers the backup on its card
  ([docs/BACKUP.md](docs/BACKUP.md)).
- **Diagnostics:** chip temperature, CPU, memory, the reset reason, safe mode,
  the hang watchdog's restarts, the C6's firmware, and the crash dump.
- **About:** the portal's addresses, with a QR code for the phone.
- **Web portal:** which networks are trusted, and a password for the
  others (or for all of them); HTTPS with the board's own certificate; the
  token for scripts ([docs/SECURITY.md](docs/SECURITY.md)).
- **Developer:** touches and frames per second over everything, the log's
  level, the drawing preferences with their factory values, and restarting
  into safe mode without the BOOT button.

| Update | Diagnostics | Networks | Its own network |
|---|---|---|---|
| <img src="docs/img/app-update.png" width="170"> | <img src="docs/img/app-diag.png" width="170"> | <img src="docs/img/app-settings-networks.png" width="170"> | <img src="docs/img/app-settings-share.png" width="170"> |

| Bluetooth | A notification with emoji |
|---|---|
| <img src="docs/img/sim-bluetooth.png" width="230"> | <img src="docs/img/sim-emoji-banner.png" width="360"> |

**Emoji.** Every emoji of Unicode, in colour, in any text the phone sends:
Google's Noto set, 4012 of them with skin tones, flags and ZWJ sequences,
from a pack on the card that the Store installs (System, Colour emoji;
[docs/EMOJI.md](docs/EMOJI.md)).

**Languages.** The interface is written in Spanish. English and German are
complete, and so are Brazilian Portuguese, French and Italian, which come
only from the card (the Store's System parts); new texts reach those three
in a translation pass before each release. **Those three were translated
with no native speaker reviewing them, and may have mistakes: if you find a
bad translation, please report it as an issue, and we will fix it.** The
system's texts in English travel twice: inside the firmware (compressed),
so they work with no card, and as a pack on the card. German, like the
other three, comes only from the card since 0.37 (it was 234 KB of the
firmware's flash): a board left in German with no German on its card shows
the firmware's English until the pack is there. The two are joined string by
string with the card's first, so a fix copied to the card wins, and a card
older than the firmware still gets the new screens translated. An app's
texts travel only with the app (since 0.20.2: carrying them in the firmware
too cost 438 KB): in its package when the Store installs it, and in
`lang.zip` for a card filled by hand. A pseudo-locale is used to
test layouts. The web portal and the apps' pages follow the same language
(since 0.15.1): their catalogs live only on the card and only the browser
reads them. The portal's own is one Get in the Store (System, and the
language); an app's page brings its own with the app.

## What was tested, and what not yet

**On the board, working:**

- Boot in ~4 s with the card's apps.
- Wi-Fi as a station, and as an access point with a phone on it.
- The portal, and OTA with rollback, tested with an image that panicked on
  purpose.
- The crash dump.
- USB against a Mac: keyboard, mouse, media keys, the gamepad, MIDI, the
  network over the cable, and disk mode. Reads at 8.2 MB/s and writes at
  4.8 MB/s.
- USB host, on both ports at once: a pendrive, a keyboard, a mouse, a
  gamepad, a hub, a webcam (Logitech C270), a sound card (output and
  microphone), CH340, CP2102, FTDI and an Arduino Leonardo and a Pico as
  serial ports.
- A generic USB gamepad in every game: the 22 games and Atrapa (Lua)
  played with it on the board.
- The emulator's consoles, with games of the user's own: the GBA at
  59.7 fps (5-7 ms a frame) and Metal Slug at 59 fps (13-17 ms), and its
  pad with the d-pad and two buttons held at once, which needed the touch
  to read more than two fingers.
- The microSD, music and the speaker.
- The old computers (0.40), each with free programs and the user's own:
  the Amiga at 50 frames a second in Speedball 2, Altered Beast or F29
  Retaliator, the C64 at 40 % of a core, the Spectrum at half a core, the
  TI-99/4A and ScummVM's Beneath a Steel Sky at their speed, the Arduboy at
  full speed, and DOS at 5 million instructions a second, with Windows 3.11
  in standard mode (0.40.1).
- The games and most of the tools, in both orientations.
- The BOOT button and safe mode.
- Two IP cameras on the network: a doorbell's H.264 (its 704x576 stream
  straight to the panel at 7-9 fps, its 1920x1080 one at about a frame a
  second) and an MJPEG one.
- The screen recording, played back on a Mac.
- Zigbee: the board's own network with seven devices (sensors, a two-relay
  module, a dimmer and an IR blaster) joined, read and driven, back by
  itself after every restart; a TV's IR code learned through the blaster
  and sent from the board and from Infrarrojo; and the board emulating a
  device on Zigbee2MQTT (a Sonoff ZBDongle-E): interviewed, the light
  driven both ways, the values reported, and back to its own network.
- I2C with a real BME280 on the header: found by itself, read once a second
  without errors. SPI with MOSI looped to MISO at 1, 10 and 40 MHz, the port's top speed.
- Sensors (0.20), each found by itself or declared from the form and read
  every second in Modules: an AHT10, SGP30, INA219, TSL2561, TCS34725,
  ADS1115, BME688, MPU-9250 (with its compass) and SCD41 on I2C, a
  PCF8574A and a PCF8591 declared, a MAX6675
  thermocouple on SPI and a DS18B20 on 1-Wire. The last two logged by
  Datalog in the background through restarts, updates and a change of
  language, with five more apps opened over it.
- A PCA9685 with five servos on its own 5 V, driven from the PWM app: one
  by one, then all five in a wave, while the sensor service went on reading
  the same I2C port.
- Settings' Storage page and the QR codes.
- The lock screen with its code, and the languages with no card.
- The C6 updated from the P4 to esp_hosted 3.0.9, and back to its factory
  firmware, with no cable; its flash backed up first through J7.
- Bluetooth with an iPhone 15 Pro Max: listed in its Settings, paired, its
  notifications (with emoji) on the banner and the lock screen, its battery
  and time. At the same time, the keyboard mode with a MacBook Air: text,
  media keys and the Macro pad's trackpad. Its music driven from the
  board, a call answered and one rejected, and a message cleared on the
  phone from the notification centre.
- The network sweep with every host's MAC and maker, saved and compared in
  the portal.
- Settings, Developer: touches and fps over the games, and the safe mode
  asked for from there.
- Scanning for Wi-Fi with the saved network out of reach (as away from
  home), and staying up without a network instead of restarting.
- The Programmer flashing an ESP32 on a CP2102 (6.6 s), an ESP32-C3 on
  its own USB (1.5 s) and an ESP32-P4-Nano v3.1 with ESPHome, plugged into
  the USB host.
- The panel's refresh under a game that uses all of core 0: Duke Nukem 3D
  at 640x400 and 640x480 for minutes, no frame lost (`/api/sysmon`,
  `system.panel`).
- The workshop on the bench: PWM at three frequencies at once, a servo and
  the analog level; a WS2812B strip; infrared learned and sent; a 24LC256
  read, written and restored; CAN's self test with no transceiver.
- Drawing on the board, by finger and with a USB mouse.
- VNC against a MacBook Air with two monitors: the login typed with the
  on-screen keyboard, then the mouse and keyboard.
- RF with an RTL-SDR (R820T tuner) on the USB host: 2.4 Msps with no
  samples lost, unplugged and plugged back while running, and broadcast FM
  heard on the speaker (the stereo pilot 36 to 43 dB over its neighbours).
  Two real 433 MHz gate remotes (EV1527), every button decoded.
- BLE scanning at 100 % for five minutes with the iPhone and the MacBook
  connected and a download going: no link dropped, none of 3300 packets
  lost. A stock Xiaomi thermometer's encrypted readings decrypted with its
  key, the same as its screen. The GATT explorer with that thermometer
  (10 connections out of 10, its 86 attributes listed) and with an
  HLK-LD2410 presence radar, whose UART bridge reported once given the
  permission command, also from the portal. That thermometer activated
  from the board (a new bind key in ~5 s, its readings decrypted with it
  right after).
- SSH both ways (0.24.0): `ssh p4os.local` from a Mac (`ls`, `top`, `log`,
  `free`), and the SSH app into a Raspberry Pi 4 running `htop`.
- CAN on a real bus at 500 kbit/s: the P4 and an ESP32 playing a car, each
  with an SN65HVD230; frames, by id and signals decoded from a `.dbc`.
- Typing (0.24.0): the Spanish keyboard, the cursor moved with the space
  bar, copy and paste on the board and from the portal's clipboard box,
  and the search (a page of Settings, an app and an MP3 found and opened).
- RS485 (0.25.0), the P4 and an ESP32 with two automatic modules on a
  twisted pair: Modbus both ways and the monitor, the format found by the
  line's errors (19200 8E1 told from 8N1), the TCP gateway asked from a
  Mac; DMX at 40 packets a second both ways with no bad packet, a pixel
  strip lit by the console and by Luces, RDM discovery, identify and a new
  address on the ESP32, and Art-Net from a Mac through the board to the
  strip.

- Ethernet with a W5500 module on loose wires: the link at 100 Mbit/s and
  an address by DHCP in about a second, the portal over the wire with the
  Wi-Fi off, the cable pulled and put back, Bus pausing it and it coming
  back, and nights of 11 and 13 hours with the link never dropping.
- Network's tools for the wire: the Cable tab's readings and its test of
  the way out, the list of devices heard, one opened and pinged, a capture
  of nine minutes (4540 frames, none lost) opened as a valid pcap, the
  wire against the Wi-Fi (10 ms to the gateway against 26), and the
  lookout.
- Lógica (0.28) with a "24MHz 8CH" FX2 clone on the USB host: 1 to 24 MHz
  with no sample lost, triggers on a level and on an edge, the header's
  self test measured and decoded (PWM, infrared, CAN), and a real UART
  line at 115200, every character from the first. The same line on an
  ESP32-C3 with the app's firmware, flashed from the Programador.
- The Programador's list (0.28): sorted three ways, searched, and a
  "versión nueva" for a firmware rebuilt after its last flash.

- The Store (0.30), against a test release on GitHub and against a test
  server on the local network: the catalogue of 58 apps read in a few
  seconds, apps installed, updated and removed with no restart, a
  download picked up after the board was restarted in the middle of it, a
  `.so` broken on purpose set aside after two falls, a second source
  added at the board and its apps beside the official ones (and the one
  named like an official app left out), a loose package from Files, and
  the pictures and descriptions of an app's page.
- The firmware from the Store's catalogue (0.30): found in Settings,
  downloaded and checked (16 s for 7 MB), written to the other slot
  (41 s), restarted into on trial and confirmed, twice in a row, from a
  test server; and from a pre-release on GitHub, over HTTPS: the catalogue
  in 4 s, an app in 5 s, and the firmware downloaded, checked and written
  in 64 s.
- The parts of the system from the Store (0.30), on a card that already
  had them copied by hand: the two languages downloaded and replaced in
  3 s each, the 16 MB emoji pack recognised by its bytes with nothing
  downloaded, and the C6's firmware, which was another build, replaced
  by the release's.

- The board's Telegram bot (0.35), against Telegram itself: the token
  from the portal, a chat linked with its code, its state, a screenshot,
  the Zigbee devices with buttons (both outputs of a two-relay module
  switched from the phone), and a rule that wrote to the phone when a door
  sensor opened. The status bar's glyphs for the bot and Zigbee, a
  computer paired again after the Bluetooth I/O change, Marcador,
  Botonera, Tanques' way back to its title and the App Library.

**Waiting for hardware on the bench:**

- Ethernet with a computer on a cable (a USB adapter is on its way): the
  bench network giving addresses out, TFTP, NTP and syslog asked by a
  real device, "Share the Wi-Fi" and the own network's "Share the way
  out" carrying traffic, a device's maker and port scan, and the wire's
  real speed (so far measured from a computer on Wi-Fi). A managed switch,
  for LLDP and CDP. A sensor sharing the SPI port with Ethernet.

- More I2C and SPI chips: the RC522 RFID reader (its example is in Bus).
  The TCS34725's fix for a change of range, again on a tidy bench. The
  MPU-9250's heading through a whole turn (the bench's wires did not let it
  turn flat).
- Sensors on plain pins (DHT22, HC-SR04, HX711) and on a serial port
  (MH-Z19, PMS5003, PZEM-004T, LD2410): they run against their emulated
  twins in the simulator.
- A PCA9685's real oscillator against a scope, for `osc=`.
- A 25xx SPI EEPROM in the EEPROM app.
- The Riden over TTL, the Rigol over the LAN, and the terminal at 460800.
- The microphone's gain, and the speaker's latency and heating.
- The real-time clock with a cell.
- RF with a 433 MHz weather sensor (its decoders are tested with synthetic
  signals), and AM and narrow FM with real traffic: indoors, the airband
  and marine channel 16 gave next to nothing.

**Not done yet:**

- **0.35's new pieces with their hardware:** Surveillance and Vision with a
  real webcam on the board, the phone as a pad in a two-player game, Malla
  with a Meshtastic node over Bluetooth (the PIN), Mensajes and Correo with
  real accounts, the bot's `/ir` and a temperature rule.
- **The Store:** publishing an app from outside this repository has no
  kit yet, and a download with the Wi-Fi cut in the middle of it was not
  tried (a restart in the middle was).
- **RF:** FSK signals, a CC1101 module on the header as a second receiver
  and transmitter, and ADS-B.
- **ESP-NOW:** esp_hosted does not carry it (3.0.9 neither), so the two-device games of
  AmoledOS run alone here.
- **USB host:** MIDI is written but not tried with a device; Xbox pads
  (not HID) are not taken.
- **The network dying during an OTA:** seen twice on 0.6. The link to the
  C6 is now watched and the board restarts by itself in under 30 s, and the
  C6 runs a newer esp_hosted; the cause itself is not found
  ([docs/BUILDING.md](docs/BUILDING.md)).

The board-side checklist is in
[docs/plan/PRUEBAS-PLACA.md](docs/plan/PRUEBAS-PLACA.md) (Spanish).

## The hardware

| | |
|---|---|
| Board | [Waveshare ESP32-P4-WIFI6-Touch-LCD-5](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-5.htm), the model without a camera ([schematic and docs](https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-5)) |
| SoC | ESP32-P4, chip rev 1.3 here. Rev 3.x builds as a separate profile, and a binary for one does not boot on the other |
| Display | 720×1280 MIPI-DSI (HX8394) with three frame buffers, and GT911 touch with five fingers |
| Memory | 768 KB internal RAM, 32 MB PSRAM, 32 MB flash |
| Radio | ESP32-C6 over SDIO (esp_hosted 3.0.9): Wi-Fi 6 at 2.4 GHz |
| Audio | ES8311 (speaker) + ES7210 (two microphones), full duplex |
| Other | microSD (4-bit), CH340 serial, USB 2.0 OTG, the 40-pin header, BOOT, RESET and POWER |

### The 40-pin header

This drawing is the reference for every pin on the rear header: the
documents, the wiring drawings and the apps follow it.

<p align="center"><img src="docs/img/pinout.svg" width="760" alt="The 40-pin header as it faces you on the board, with the default ports of modules.txt (i2c.board, i2c.ext, uart.a for RS485, uart.b with the target's EN and BOOT and SWD, spi.a), the two USB host ports, the pins the apps start with (infrared on GPIO28 and GPIO32, CAN on GPIO46 and GPIO47) and the suggested ones (1-Wire on GPIO34, a LED strip or a servo on GPIO48)"></p>

<p align="center"><em>The header out of the box. Only the console, BOOT and
the board's own I2C bus are fixed: the rest is the default profile, and
<code>modules.txt</code> on the card or an app's own choice moves it.</em></p>

| For | GPIO (pin) | Set by |
|---|---|---|
| `i2c.ext`, the sensors' bus | SDA 21 (15), SCL 22 (17) | `modules.txt` |
| `i2c.board`, the board's own bus (touch, audio) | SDA 7 (4), SCL 8 (6) | fixed |
| `uart.a`, RS485 | TX 30 (22), RX 31 (24), DE 29 (20) | `modules.txt` |
| `uart.b`, the Terminal and the Flasher's target | TX 3 (12), RX 4 (14), EN 5 (11), BOOT 2 (8) | `modules.txt` |
| SWD | SWCLK 3 (12), SWDIO 4 (14), NRST 5 (11) | `uart.b`'s pins |
| `spi.a` | SCK 52 (38), MOSI 50 (34), MISO 51 (36), CS 49 (32) | `modules.txt` |
| USB host, Full Speed | D− 24 (21), D+ 25 (23), 5 V on pins 1 and 3 | Settings, USB |
| USB host, High Speed | pins 25 and 27, the OTG connector's lines | Settings, USB |
| Infrared | receiver 28 (16), LED 32 (31) | the Infrarrojo app's start |
| CAN | TX 46 (35), RX 47 (37) | the CAN app's start |
| 1-Wire | 34 (28) | suggested; Bus starts there |
| A LED strip, a servo, one PWM output | 48 (39) | suggested |
| The console and BOOT | 37, 38 (7, 9) and 35 (30) | the board: not for use |

Signals are 3.3 V on every pin. Pins 1 and 3 give 5 V even with the board
switched off. More in [docs/MODULES.md](docs/MODULES.md#suggested-pins).

The case on the photos is in [case/](case): a remix of a public-domain
enclosure, with the two USB host sockets on the back.

## Building

You need ESP-IDF **v5.5.7** (the C6 link runs esp_hosted 3.0.9 on it), with
the patches `tools/idf-patches/pin.sh` puts in place.
[docs/BUILDING.md](docs/BUILDING.md) has the details, and
[docs/C6.md](docs/C6.md) the C6's own firmware.

    tools/build_fw.sh rev1_3                 # the firmware (or rev3_x)
    tools/build_apps.sh                      # every app in apps/, checked against that firmware
    cd sim && cmake -B build && cmake --build build -j8 && ./build/p4os_sim

The first flash goes over the CH340 port:

    tools/build_fw.sh rev1_3 -p /dev/cu.wchusbserial<id> flash

After that, updates go over the air:

    tools/ota.sh p4os.local

The simulator needs SDL2, mbedtls and ffmpeg (`brew install sdl2 mbedtls
ffmpeg`) and LVGL 9.5.0 in `sim/lvgl`. The firmware build has to have
run once first, because it fetches the components whose headers the
simulator shares.

Each push builds both firmware profiles, the apps, the C6's firmware and
the emoji and Notes packs on GitHub Actions; the apps in six shares at
once, and none again from the same sources
([docs/BUILDING.md](docs/BUILDING.md), "The CI"). A release carries all of it
with a full-flash bundle, and what the Store reads: the catalogue
(`p4os-store.ndjson`), a package for each app (`<app>.p4app`) and their
pictures. `apps.zip`, `web.zip` and `lang.zip` still go out for whoever
fills a card by hand. Only the games' art packs are attached by hand.

### The card

    /apps/        <app>.so and <app>_p4.pak (the art packs, Notes' fonts)
    /apps/.store/ the Store's own: the catalogues, a receipt for each app
                  it installed, downloads in hand, the pictures it showed
    /web/         <app>.js — the apps' own pages in the portal
    /lang/        en/, de/, pt/, fr/, it/ — the language packs
    /fonts/       emoji.pak — the colour emoji
    /firmware/    c6.bin — a firmware for the C6, to install from Settings
    /music/ /photos/ /videos/ /maps/ /notas/
    /redes/       the network sweeps (and oui.txt, the makers' register, if put there)
    menu.txt      the home screen's order and folders
    modules.txt   what is wired to the header

## A note on what is written down

Most comments in this repository explain *why*, not *what*, and many of them
record something that was measured on the board. A few examples:

- **USB descriptors.** The Mac never configured the device until the
  network's notification interval changed from 50 to 9: at high speed that
  field is an exponent, not a count of frames. A MIDI OUT endpoint of 512
  bytes stalled `SET_CONFIGURATION` because esp_tinyusb's receive buffer is a
  fixed 64. And macOS does not list a gamepad that rides inside the keyboard's
  HID interface ([docs/USB.md](docs/USB.md)).
- **Internal RAM.** The free internal RAM went from 112 KB to ~300 KB: code
  out of IRAM, and statics, LVGL's buffers and the USB buffers moved to
  PSRAM. One thing cannot move: a task's control block in PSRAM panics at
  boot ([docs/MEMORY.md](docs/MEMORY.md)).
- **PSRAM bandwidth.** The panel's refresh reads PSRAM at ~100 MB/s, and a
  large `memcpy` there competes with it and flashes the screen. The games'
  bands stay in internal RAM: in PSRAM, Mila's frames took 22–27 ms against
  8–12.
- **Wi-Fi.** Modem sleep put the ping at ~200 ms and TCP at 170 KB/s, so on
  a wall plug the radio stays awake. With the board's own access point up,
  the station stops looking for the home network, because each search scans
  every channel and drops the phone.
- **The C6.** An RPC to the C6 made under LVGL's lock timed out once, froze
  the screen, and panicked inside esp_hosted. Since then the signal strength
  is a cached reading.
- **Listing a folder.** On FAT, a `stat()` per file is O(n²), tens of seconds
  for a few thousand files. Folders are read in one pass of FatFs's own
  records.
- **The build.** A fresh checkout used to build a firmware that had never
  been on the board, because four Wi-Fi settings lived only in the local
  build's `sdkconfig`. They are in `sdkconfig.defaults` now, and a clean build
  matches the board byte for byte in size.

Where something is a guess, it says so.

## Documentation

| | |
|---|---|
| [INSTALL.md](docs/INSTALL.md) | a new board from nothing, updating from 0.2x, adding apps, the firmware from GitHub |
| [BACKUP.md](docs/BACKUP.md) | backups: what one holds, plain and sealed, the copies the board makes by itself, a pendrive, a server by SFTP, restoring, the file's format, the portal's calls |
| [STORE.md](docs/STORE.md) | the Store: what it does and checks, other people's sources, a catalogue's format, the portal's calls, what was measured |
| [BUILDING.md](docs/BUILDING.md) | building, flashing, OTA, crash dumps, the watchdogs, the CI and how a release is made |
| [MEMORY.md](docs/MEMORY.md) | internal RAM vs PSRAM, the panel's three frame buffers, PSRAM bandwidth, the audit |
| [APPS-P4.md](docs/APPS-P4.md) | writing `.so` apps, what one says of itself for the Store, drawing a frame, measured fps |
| [USB.md](docs/USB.md) | the OTG port's modes, descriptors and measurements |
| [BLUETOOTH.md](docs/BLUETOOTH.md) | the phone (ANCS), the keyboard mode (HID over GATT), the portal's API |
| [C6.md](docs/C6.md) | the ESP32-C6's firmware: versions, updating it from the P4, throughput, recovery through J7 |
| [EMOJI.md](docs/EMOJI.md) | the colour emoji pack and how a text gets them |
| [MODULES.md](docs/MODULES.md) | the 40-pin header, `modules.txt`, I2C, SPI and GPIO from apps, Ethernet and the tools for the wire |
| [apps/emulador/README.md](apps/emulador/README.md) | the emulator: the consoles, the card's folders, the modules, what was measured |
| [apps/agenda/README.md](apps/agenda/README.md) | Agenda: repetitions and time zones, the files on the card, the reminders, subscriptions, the portal's page |
| [apps/github/README.md](apps/github/README.md) | Ramas: what works without an account, the token and its permissions, the Markdown reader, the limits |
| [apps/linux/README.md](apps/linux/README.md) | Linux: the machine, why semu, the guest and how it is built, the card's folders, what was measured |
| [apps/amiga](apps/amiga/README.md), [c64](apps/c64/README.md), [spectrum](apps/spectrum/README.md), [dos](apps/dos/README.md), [scummvm](apps/scummvm/README.md), [ti99](apps/ti99/README.md), [arduboy](apps/arduboy/README.md) | the old computers: what each machine has, the card's folders, the ROMs it asks for, what was measured on the board |
| [apps/karts/README.md](apps/karts/README.md) | Mila Kart: the engine, what a frame and a circuit cost, the settings, what was measured |
| [apps/atarist](apps/atarist/README.md), [pc386](apps/pc386/README.md) | the newer old computers: the machine, the card's folders, what was measured |
| [apps/pinball/README.md](apps/pinball/README.md) | the pinball: the tables, the rules, adding a table, rendering and packing, what was measured |
| [apps/bastion/README.md](apps/bastion/README.md) | Bastión: the towers and the aliens, how a frame is composed, the Blender scripts, the bot that sets the difficulty, what was measured |
| [apps/canos/README.md](apps/canos/README.md) | Caños: the modes, the generator, the six liquids and how they are drawn, what was measured |
| [apps/datalog/README.md](apps/datalog/README.md) | the data logger: a line's choices, the CSV, the alarms, logging in the background |
| [apps/rf/README.md](apps/rf/README.md) | the software radio: receivers, the signal chain, what was measured, the decoders and their tests |
| [apps/logica/README.md](apps/logica/README.md) | the logic analyser: the FX2 boxes and fx2lafw, the ESP32 firmware and its speed, the decoders, what was measured |
| [PORTAL-PAGES.md](docs/PORTAL-PAGES.md) | an app's own page in the web portal, from the card, with no firmware |
| [SECURITY.md](docs/SECURITY.md) | who may use the portal: trusted networks, the password, the token, and what is not covered |
| [GAMEPAD.md](docs/GAMEPAD.md) | a USB gamepad in the games: the buttons, game by game, and `aos_pad.h` |
| [MACROPAD.md](docs/MACROPAD.md) | the macro pad: pages, buttons, the gamepad and MIDI faces |
| [CAMERAS.md](docs/CAMERAS.md) | RTSP and MJPEG cameras on this board |
| [HOME-ASSISTANT.md](docs/HOME-ASSISTANT.md), [MQTT.md](docs/MQTT.md), [CLAUDE-APP.md](docs/CLAUDE-APP.md) | the home and service apps |
| [BENCH.md](docs/BENCH.md), [RETRO.md](docs/RETRO.md) | the hardware bench and the retro canvas |
| [docs/plan/](docs/plan) | the plan, the hardware survey, the UI and the expansion header (Spanish) |
| [CHANGELOG.md](CHANGELOG.md) | what each version brought |

## Names and marks

Claude and the Claude Code character belong to Anthropic. The Claude app,
Claudito and Claude Jump are an unofficial homage, made with affection for
the character, and are not affiliated with or endorsed by Anthropic. Doom is
id Software's, Duke Nukem is Gearbox Software's (the Duke Nukem 3D app is
unofficial), and Home Assistant is its owners'. The consoles the Emulador
plays are their makers' (Nintendo, Sega, SNK, NEC, Atari, Coleco), and the
app is not affiliated with any of them. Amiga and Commodore are their
owners' marks, ZX Spectrum is Sky's and its ROMs are Amstrad's, the TI-99/4A
is Texas Instruments', Arduboy is Arduboy Inc.'s, ScummVM is the ScummVM
team's, and the adventures it plays are their makers' (LucasArts, Sierra,
Revolution, Alcachofa Soft); the old-computer apps are not affiliated with
any of them. 3D Pinball Space Cadet is
Microsoft's, and the machines the Pinball 3D tables take ideas from are
their makers'; its tables, art and sounds are all its own. Firefox is Mozilla's, and
Excel and Word are Microsoft's; Oficina reads and writes their file formats
and is not affiliated with Microsoft. Windows and MS-DOS are Microsoft's too:
the DOS and PC 386 apps emulate PCs that run Windows 3.x and Windows 95, but
no part of Windows comes with P4OS (no disks, files or keys); the person brings their own licensed
copy. The football
clubs and national teams named in Metegol are their own; the app uses their
names and colours only, with no crests, and is not affiliated with or
endorsed by any of them, their leagues or federations. The other products
named in the apps belong to their owners too.

Python® is a registered trademark of the Python Software Foundation; the
Python app uses the name to say what it runs, and is not affiliated with or
endorsed by the PSF. MicroPython is Damien George's project, MIT-licensed.

## Licence

MIT, see [LICENSE](LICENSE). Third-party code, fonts, icons and data keep
their own licences; [THIRD-PARTY.md](THIRD-PARTY.md) lists each one and what
it asks for. `apps/doom/` is Chocolate Doom through doomgeneric, under the
GNU GPL v2, and no WAD is included. `apps/duke3d/` is Chocolate Duke3D, under
the GNU GPL v2 and, for its Build engine, Ken Silverman's Build licence; no
GRP is included. The old computers' apps keep each borrowed piece under its
licence, listed in their READMEs (ScummVM and FreeDOS under the GNU GPL;
Musashi and esp32ami under MIT); no ROM that is not free is included. `apps/linux/` keeps semu's machine under MIT; the Linux guest it boots
(the kernel, busybox and the rest, GPL and others) comes as a pack built
with buildroot, its sources named in its README.
`apps/emulador/` keeps each console's core in its own
module under that core's licence (GPL, AGPL, and two non-commercial:
Snes9x and the Mega Drive's Z80), listed in
[apps/emulador/README.md](apps/emulador/README.md); no game or official
BIOS is included.

## En castellano

P4OS es un sistema tipo iPhone para la
[placa de 5" de Waveshare con ESP32-P4](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-5.htm).
La interfaz está escrita en castellano y se traduce con los paquetes de
idioma de la tarjeta, la de la placa y la del portal web. Los documentos del plan y de las pruebas en la placa
(`docs/plan/`) están en castellano; el resto, en inglés.

| | |
|---|---|
| Qué hace | inicio con carpetas, pantalla de bloqueo con código, fotos de fondo para el inicio y el bloqueo, grabación de pantalla en MP4, 25 apps propias y más de 100 de la tarjeta (juegos, un pinball 3D de seis mesas, un metegol 3D de uno o dos jugadores, un hockey de mesa, tanques de juguete por turnos en 3D, un juego para aprender a programar con una tortuga, juegos de mesa en 3D (ajedrez, damas, ludo, backgammon...), sudoku, solitarios, un juego de caños con seis líquidos, Doom y Duke Nukem 3D, un emulador de catorce consolas, nueve computadoras y consolas viejas (un Amiga 500, un Atari ST, una Commodore 64 y 128 con CP/M, una ZX Spectrum, una TI-99/4A, una PC con FreeDOS (que desde la 0.40.1 corre Windows 3.x en modo estándar), una PC 386/486 que corre Windows 95 (instalado en la placa desde el CD propio; no viene incluido), las aventuras de ScummVM y la Arduboy, sin ROMs que no sean libres), un Linux de verdad en un RISC-V emulado que llega al prompt en 7 segundos y tiene red, notas, mapas, radio, video, Lua, Python (MicroPython, con consola, red y apps propias), una calculadora algebraica con gráficos y geometría, un registrador de datos de los sensores del header, una radio definida por software con RTL-SDR, un analizador de Bluetooth LE, la bolsa con gráficos de velas, un radar de vuelos, un traductor que anda sin red con paquetes de idioma, planillas xlsx y ods, un graficador de lo que llega por serie, el estado de los servicios de la casa, Telegram con la cuenta propia, correo por IMAP y SMTP, un cliente de Meshtastic, una cámara de seguridad con una webcam USB que graba H.264 y sirve RTSP, una cámara que reconoce caras, personas, objetos y códigos, el cielo de esta noche, un marcador con siete tanteadores, una botonera de sonidos, un memotest, un roguelike en pixel art, billar en 3D, un juego de piratas en 3D, un minigolf de seis mundos, un juego de armar puentes con física, dos rompecabezas, un corredor sin fin un todoterreno armado en cinco planetas y carreras de karts en 3D, una agenda con calendarios y recordatorios y un cliente de GitHub), un bot de Telegram propio de la placa con reglas, el sonido de la placa en parlantes AirPlay, Google Cast y DLNA, un reloj del inicio con cinco estilos, ADB para teléfonos y tablets Android, un analizador USB, un explorador MQTT con broker propio y puente a Home Assistant, una biblioteca de apps por categorías, un modo reposo con un reloj grande, widgets en la pantalla de bloqueo, el celular como joystick desde el portal, portal web con las páginas que trae cada app, USB como teclado, mouse, joystick, MIDI, red o disco, red Wi-Fi propia con QR (que puede compartir la salida de la placa), Ethernet optativo con un módulo W5500 y herramientas para la red por cable (probador de boca, encontrar un equipo de dirección desconocida, captura para Wireshark, vigía con Wake-on-LAN), Bluetooth con el iPhone (notificaciones con emojis en color, su música y atender o rechazar llamadas) y como teclado y mouse inalámbrico de una computadora, y teclados, mouses y joysticks Bluetooth para la placa, el firmware del C6 actualizable desde la placa, Zigbee (la placa como concentrador propio donde se prueba casi cualquier equipo, emisores IR de Tuya, y la placa haciéndose pasar por un equipo en la red de Home Assistant), íconos dibujados en dos estilos, SSH en los dos sentidos (una consola de la placa y un terminal a otras máquinas), un teclado con ñ y acentos, copiar y pegar (también desde la computadora por el portal), un buscador que se abre deslizando hacia abajo en el inicio, y taller con I2C, SPI, 1-Wire, GPIO, CAN, tiras LED direccionables y RS485: Modbus (maestro, esclavo, monitor, perfiles de equipos y pasarela TCP), DMX con RDM y nodo Art-Net/sACN, y una consola de luces que también se maneja desde el celular; y un analizador lógico (Lógica) con diez decodificadores, para las cajitas USB de 24 MHz y 8 canales o un ESP32 con su firmware propio, que se graba desde el Programador |
| Qué se probó | las siete computadoras viejas a la velocidad de la máquina real (el Amiga en Speedball 2 y Altered Beast, la C64, la Spectrum, la TI-99, ScummVM, la Arduboy y DOS a 5 millones de instrucciones por segundo), Wi-Fi y red propia, portal, OTA con vuelta atrás, USB contra una Mac, tarjeta, sonido, juegos y casi todas las herramientas, el emulador (GBA y Neo Geo a 60 cuadros, el táctil con varios dedos a la vez), el botón BOOT, un BME280 por I2C, SPI en lazo a 40 MHz, una termocupla MAX6675 y un DS18B20 registrados por Datalog en segundo plano, el C6 actualizado a esp_hosted 3.0.9 y vuelta al de fábrica sin cables, Bluetooth con un iPhone y una MacBook a la vez (notificaciones, música y llamadas), los barridos de red con las MAC, y el host USB con pendrive, teclado, mouse, joystick en los juegos, webcam, placa de sonido y adaptadores serie, RF con una RTL-SDR (2,4 Msps sin pérdidas, FM escuchada en el parlante), BLE escuchando con el iPhone y la Mac conectados y leyendo un termómetro Xiaomi cifrado con su clave, dos cámaras IP (un timbre H.264 directo a la pantalla y una MJPEG), la grabación de pantalla en MP4 por el codificador H.264 del P4, SSH desde la Mac y hacia una Raspberry Pi, un bus CAN real con un ESP32, el teclado, copiar y pegar y el buscador, y RS485 con un ESP32 y dos módulos automáticos: Modbus en las dos direcciones, DMX con una tira de pixeles, RDM y Art-Net desde la Mac, y Ethernet con un módulo W5500 (enlace a 100 Mbit/s, noches enteras sin cortes, el probador de boca, la lista de equipos, una captura de nueve minutos sin pérdidas y el vigía), y Lógica con un FX2 clonado y un ESP32-C3: hasta 24 MHz sin perder muestras, la prueba del header decodificada y una línea UART real leída entera, y Zigbee: siete equipos en la red propia de la placa, un código IR de la tele aprendido y mandado por el emisor, y la placa emulando un equipo en un Zigbee2MQTT con un Sonoff ZBDongle-E |
| Qué falta | probar en la placa el RC522, RF con un sensor de 433 MHz y con tráfico real de AM y FM angosta, encontrar por qué se cortó la red durante dos OTA, y con una computadora por cable: la red de banco, sus servicios y compartir la conexión en los dos sentidos |
| El conector de 40 pines | el dibujo de referencia de todos los pines, con los puertos, los pines con que arranca cada app y los sugeridos, está en [The 40-pin header](#the-40-pin-header); la carcasa impresa, en [case/](case) |
| Cómo se compila | ESP-IDF 5.5.7 (`tools/idf-patches/pin.sh`), `tools/build_fw.sh rev1_3`, `tools/build_apps.sh` |
| Cómo se instala | la primera vez por el CH340, con la imagen completa de la release; se pone una microSD en FAT32 (puede estar vacía), se conecta al Wi-Fi y las apps se bajan desde la **Tienda** de la placa. Después las apps se actualizan desde la Tienda y el firmware desde Ajustes → Actualización, que lo baja de GitHub. Paso a paso, y cómo venir desde 0.2x: [docs/INSTALL.md](docs/INSTALL.md) |
| La Tienda | desde la 0.30: lista, instala, actualiza y quita las apps desde un catálogo publicado con cada release, con sus packs de arte, su página del portal y sus idiomas; admite fuentes de terceros (se agregan sólo en la placa, con un aviso) y paquetes sueltos `.p4app`. [docs/STORE.md](docs/STORE.md) |
