# Notas de la release 0.36.0

Las notas de la release `v0.36.0`, publicada el 2026-11-28 (tag en
`25a5c31a`). El texto entre las rayas, en
inglés como las demás, es el que va a GitHub. Publicar lo decide el
usuario.

---

P4OS 0.36.0 for the [Waveshare ESP32-P4-WIFI6-Touch-LCD-5](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-5.htm). **Four new games, accessibility, and the Zigbee devices and the board itself in Home Assistant.** [CHANGELOG.md](https://github.com/charliejgallo/P4OS/blob/v0.36.0/CHANGELOG.md) has every change.

<img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.36.0/docs/img/app-lumbre.jpg" width="200" alt="Lumbre: the Bone Abbess's hall in the crypt, candles in the corners, the guardian with her shield and a wraith in the dark"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.36.0/docs/img/app-billar.jpg" width="200" alt="Billar: a pool table in 3D seen from behind the cue ball"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.36.0/docs/img/app-piratas.jpg" width="356" alt="Corsario: a pirate ship under sail among islands, drawn live in 3D">

## Updating

- **The board's firmware:** Settings → Update → **From GitHub** → 0.36.0. Nothing else to do first: no radio firmware this time.
- **The new games:** Store → **New**. Lumbre brings its art pack with it.
- **The icon packs** (3D toy and Line, now 116 apps) and **the languages** come as updates of the System parts in the Store.
- **From 0.2x:** as [0.30.0's notes](https://github.com/charliejgallo/P4OS/releases/tag/v0.30.0) say. **A new board:** [docs/INSTALL.md](https://github.com/charliejgallo/P4OS/blob/main/docs/INSTALL.md).

## New games

- **Parejas** (Pairs): the memory game, cards turning over in 3D, six boards from 4×3 to 6×6 and five themes drawn by the game; alone against the clock, two on one screen, or against the board at four levels of memory.
- **Lumbre**: a turn-based roguelike in high-resolution pixel art. A well of twelve floors made from each run's seed, where you see only what is lit; four heroes, fourteen monsters, four bosses and a daily run.
- **Billar** (Billiards): 8-ball, 9-ball and three cushions in 3D, with spin, a camera that turns round the table, the board at four levels and eleven practice shots.
- **Corsario** (Corsair): a pirate ship in 3D on Planeo's engine with a sea of moving waves. Five worlds with their weather, from the Caribbean at noon to a storm and a night of fog and ghost ships; courses, smuggling, races, convoys, a shipyard and a free voyage.

All four play with a USB gamepad or the phone as one, and come in English, German, French, Italian and Portuguese.

## Accessibility

Settings → Accessibility: **larger text** in two steps, **more contrast**, **reduce motion**, **flash alerts** for notifications and alarms, and a **floating button** over everything with Home, Back, the control centre, notifications, a screenshot and Lock.

## Home Assistant over MQTT

- **The Zigbee devices of the board's own network** appear in Home Assistant by themselves, the way Zigbee2MQTT does it: sensors, switches and dimmers, which Home Assistant drives back. A switch in the Zigbee app (My network) and a card on the portal's Zigbee page.
- **The board itself** as a device: CPU, temperature, memory, Wi-Fi, the card's free space, when it started, firmware, and a restart button. A switch in the MQTT app and on the portal's MQTT page.
- A **last will**, so Home Assistant marks everything unavailable when the board goes. [docs/MQTT.md](https://github.com/charliejgallo/P4OS/blob/v0.36.0/docs/MQTT.md).

## Fixes

- **Zigbee no longer loses frames to the radio quietly**: under load it could stop the whole board, and on an update's first boot undo the update. If the radio still does not come back, Zigbee stops with a notification instead of the board restarting.
- **Zigbee keeps its frame counter across restarts**: after several restarts the devices could ignore everything the board sent.
- **Names and errors that came in Spanish** with the board in another language: Luces' fixture types, the GPIO sensors, Ethernet's errors, Cartero and Infrarrojo.

---

## Cómo se hace (el orden de `docs/plan/TIENDA.md`)

1. Los packs nuevos a la última publicada: hecho el 2026-11-28 (`v0.35.1`:
   `lumbre_p4.pak`, `juguete.pak` y `linea.pak` con 116 apps), comparados
   por SHA-256 después de bajarlos, anotados en `store/packs.json`
   (`c6.bin` se dejó en `v0.33.0`) y en `CARRIED_PACKS`.
2. `main` y su CI; revisar su catálogo (las cuatro apps nuevas, Lumbre con
   su pack, los íconos).
3. Tag `v0.36.0` y su CI (borrador).
4. Hecho el 2026-11-28: tag en `25a5c31a`, el CI del tag pasó (borrador
   con 113 archivos). Las 519 referencias del catálogo (paquetes, packs,
   partes del sistema y capturas), cada una en su release (42 en
   `v0.36.0`, 3 en `v0.35.1`, 39 en `v0.35.0`, 4 en `v0.34.2`, 1 en
   `v0.34.1`, 103 en `v0.33.0`, 4 en `v0.32.1`, 16 en `v0.32.0`, 65 en
   `v0.31.0`, 214 en `v0.30.0`, 13 en `v0.29.0`, 15 en `v0.28.0`), con su
   tamaño, y 197 también por SHA-256: sin un error. Las dos imágenes del
   firmware dicen `v0.36.0` y coinciden. El catálogo: 89 apps (4 en
   "Nuevas") y 11 partes del sistema.
5. Estas notas en el borrador, y publicada con el OK del usuario el
   2026-11-28; `releases/latest` sirve el catálogo de `v0.36.0`.
