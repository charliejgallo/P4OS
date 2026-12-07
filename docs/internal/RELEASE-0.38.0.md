# Notas de la release 0.38.0

Las notas de la release `v0.38.0`. El texto entre las rayas, en inglés como
las demás, es el que va a GitHub. Publicar lo decide el usuario.

---

P4OS 0.38.0 for the [Waveshare ESP32-P4-WIFI6-Touch-LCD-5](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-5.htm). **Three tools for the bench, a rover game, the board's sound on AirPlay, Google Cast and DLNA speakers, a setup assistant and a firmware 650 KB smaller.** [CHANGELOG.md](https://github.com/charliejgallo/P4OS/blob/v0.38.0/CHANGELOG.md) has every change.

<img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.38.0/docs/img/app-rover.jpg" width="285" alt="Explorer: an armed rover on an alien planet, rocks and strange plants around"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.38.0/docs/img/app-analizador_usb.png" width="160" alt="The USB analyser: the devices on the board's USB host, each hub with its ports and its supply"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.38.0/docs/img/app-adb-logcat.png" width="160" alt="ADB: an Android tablet's logcat, live, coloured by level"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.38.0/docs/img/app-mqttx.png" width="160" alt="MQTT hub: the topics of the house as a tree, with their last values">

<img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.38.0/docs/img/sys-audio-output.png" width="160" alt="The Control Centre's audio output picker: this board, an AirPlay, a Google Cast and a DLNA speaker"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.38.0/docs/img/sys-setup-language.png" width="160" alt="The setup assistant's first page: the language, in six"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.38.0/docs/img/sys-setup-screen.png" width="160" alt="The setup assistant's screen page: a test of the touch on five dots, and two fingers at once"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.38.0/docs/img/sys-clock-faces.png" width="160" alt="The home screen with the clock widget in five faces: flip cards, analogue, a calendar's sheet, with seconds and digital">

## Updating

- **The board's firmware:** Settings → Update → **From GitHub** → 0.38.0. Nothing else to do first: no radio firmware this time.
- **The new apps:** Store → **New**. The USB analyser needs this firmware (the Store says so).
- **The icon packs** (3D toy and Line, now 125 apps) and **the languages** come as updates of the System parts in the Store.
- **From 0.2x:** as [0.30.0's notes](https://github.com/charliejgallo/P4OS/releases/tag/v0.30.0) say. **A new board:** [docs/INSTALL.md](https://github.com/charliejgallo/P4OS/blob/main/docs/INSTALL.md), and the setup assistant takes it from there.

## New apps

- **ADB**: Android phones and tablets over USB or Wi-Fi, by ADB and fastboot: their details, a live logcat with filters, a shell, their files and apps, a screenshot to the card, and fastboot to flash bootloader images.
- **USB analyser** (Analizador USB): what is plugged into the board's USB host, its descriptors explained field by field, HID reports live (also a keyboard or mouse the system holds, without opening it), control requests by hand, the bulk speed of a test device, each hub with its ports and its supply, and why a device behind a hub does not work.
- **MQTT hub** (Central MQTT): an MQTT explorer with a broker of the board's own, and a bridge to Home Assistant's broker or another one.
- **Explorer** (Explorador): an armed rover on five planets drawn live in 3D, with martians, robots, giant spiders and saucers, 25 missions, a free mode and a garage. Two sticks on the screen, or a gamepad.

## The system

- **Network speakers**: the board's sound on AirPlay (receivers that take it unencrypted), Google Cast and DLNA speakers, chosen from the Control Centre's now-playing tile. In stereo at 44.1 kHz, the music straight from the decoder.
- **A setup assistant** for a new board: the language, a touch test that corrects touches that land off, the Wi-Fi, the time zone, the board's name, a guide to the gestures, and apps by theme from the Store. Settings → About opens it again.
- **The firmware is 650 KB smaller**, built for size except where it is drawn, with nothing measured slower on the board.
- **USB hubs**: plugging one in no longer restarts the board, a glitch no longer drops it, and the hubs show in Settings → USB with their ports and supply. A keyboard or mouse behind a USB 2.0 hub works on pins 21/23, not on 25/27 (the host has no transaction translator): the board now says so instead of hiding it.
- **The clock widget** in five faces (digital, analogue, flip cards, seconds, a calendar) and as a 4 × 1 strip.
- **A crash says why** in the log a restart keeps, even when its core dump cannot.
- **The Store installs several times faster.** Corsair runs at 22-28 fps on the board. Apps get 16 TCP and UDP handles.

---

## Cómo se hace (el orden de `docs/plan/TIENDA.md`)

1. Los packs nuevos a la última publicada (`v0.37.0`): `juguete.pak` y
   `linea.pak` con 125 apps (las 121 de la 0.37 más ADB, Analizador USB,
   Central MQTT y Explorador), de
   `.claude/worktrees/iconos-estilo-365bbb/tools/icons/out/`. Comparados por
   SHA-256 después de subirlos, anotados con `gen_store.py packs --tag
   v0.37.0` en `store/packs.json` (`c6.bin` se deja en `v0.33.0`). Ya están
   en `CARRIED_PACKS`. Explorador no tiene pack.
2. `main` y su CI; revisar su catálogo.
3. Tag `v0.38.0` y su CI (el borrador).
4. Revisar el borrador archivo por archivo contra el catálogo
   (`verify_draft.py`); las dos imágenes tienen que decir `v0.38.0`.
5. Estas notas en el borrador, y **publicar cuando el usuario lo diga**.

## Cómo se hizo (2026-12-07)

- Los dos packs de íconos (125 apps) subidos a `v0.37.0`, bajados de nuevo y
  comparados por SHA-256; `store/packs.json` con esos dos y nada más
  (`c6.bin` de vuelta en `v0.33.0`).
- `main` y su CI en verde. Al mirar su catálogo: 28 apps tenían el nombre en
  castellano en todos los idiomas (el de la app no estaba en su catálogo
  sino en `_sistema.lang`); `gen_store.py` busca ahí también desde
  `d2e23003`, y los packs dicen 125 íconos. Otra vuelta de CI, verde.
- El tag `v0.38.0` en `d2e23003` y su CI: borrador con 127 archivos. Las
  **565 referencias** del catálogo, cada una en su release con su tamaño (55
  en `v0.38.0`, 35 en `v0.37.0`, 20 en `v0.36.0`, 1 en `v0.35.1`, 34 en
  `v0.35.0`, 4 en `v0.34.2`, 89 en `v0.33.0`, 4 en `v0.32.1`, 16 en
  `v0.32.0`, 65 en `v0.31.0`, 214 en `v0.30.0`, 13 en `v0.29.0`, 15 en
  `v0.28.0`), y las 53 de `v0.38.0` y `v0.37.0` también por SHA-256: sin un
  error. Las dos imágenes del firmware dicen `v0.38.0`. El catálogo: 109
  entradas, 4 en "Nuevas" (Explorador, ADB, Analizador USB, Central MQTT).
- Las notas de arriba, cargadas en el borrador.
- Publicada con el OK del usuario el 2026-12-07; `releases/latest` sirve el
  catálogo de `v0.38.0`.
