# Notas de la release 0.37.0

Las notas de la release `v0.37.0` (borrador). El texto entre las rayas, en
inglés como las demás, es el que va a GitHub. Publicar lo decide el
usuario.

---

P4OS 0.37.0 for the [Waveshare ESP32-P4-WIFI6-Touch-LCD-5](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-5.htm). **Five new games, standby, apps' own notifications, and voice messages and stickers in Mensajes.** [CHANGELOG.md](https://github.com/charliejgallo/P4OS/blob/v0.37.0/CHANGELOG.md) has every change.

<img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.37.0/docs/img/app-golfito.jpg" width="200" alt="Golfito: a mini golf hole on a tropical beach, a windmill over the green, palm trees and umbrellas around"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.37.0/docs/img/app-puentes.jpg" width="200" alt="Bridges: a truck crossing a bridge of beams over a gap, the beams coloured by their stress"> <img src="https://raw.githubusercontent.com/charliejgallo/P4OS/v0.37.0/docs/img/app-gecko.jpg" width="200" alt="Gecko: a gecko running down a stone causeway over the jungle">

## Updating

- **The board's firmware:** Settings → Update → **From GitHub** → 0.37.0. Nothing else to do first: no radio firmware this time.
- **The new games:** Store → **New**. Gecko brings its art pack with it. Several apps updated in this release need this firmware (the Store says so).
- **The icon packs** (3D toy and Line, now 121 apps) and **the languages** come as updates of the System parts in the Store.
- **German** no longer travels inside the firmware (it made room in the flash): a board left in German with no German on its card shows English until the language is got from the Store, System.
- **From 0.2x:** as [0.30.0's notes](https://github.com/charliejgallo/P4OS/releases/tag/v0.30.0) say. **A new board:** [docs/INSTALL.md](https://github.com/charliejgallo/P4OS/blob/main/docs/INSTALL.md).

## New games

- **Golfito**: mini golf in six colourful worlds (a tropical bay, a candy kingdom, a jungle temple, a space station, a night fair, a reef), 36 holes with windmills, tunnels, magnets, portals and ice, every par checked; 1 to 4 players.
- **Bridges** (Puentes): build a bridge within a budget and watch a truck, a train or a ship find out whether it holds; beams coloured by their stress, which bend and snap. 30 levels in five places.
- **Wheels** (Ruedas) and **Runnel** (Cauce): two puzzles remade for this screen, wheels of beads that share a slot where they cross, and a wooden box of sliding grooves for a steel ball, each level with its least moves.
- **Gecko**: an endless runner over the jungle, a temple, the desert and a glacier.

## The system

- **Standby** (Settings, Display): left alone, instead of going off, the screen becomes a big clock to see from across the room, lying down or standing: alone, with the lock screen's widgets or over its photo, red and dim at night.
- **Apps' own notifications**: Mensajes, Correo, Malla and Cielo's notices open the chat, the mail or the satellite they are about when touched.
- **Mensajes plays voice messages and draws stickers**, with their decoders inside the app.
- **The games' sound no longer breaks** when a frame is slow: the system pulls it on a thread of its own. And the games' wins no longer stutter.
- **Card apps leave the background** when they have nothing to do, which keeps memory in one piece for the next one.
- **An app's texts in the board's language from behind too** (a toast an app made while another was in front came out in Spanish).
- For the apps: STARTTLS, the server's certificate, a ping, and an app in two Store categories (Tortuga is in Programming and Games).

---

## Cómo se hace (el orden de `docs/plan/TIENDA.md`)

1. Los packs nuevos a la última publicada: hecho el 2026-11-30 (`v0.36.0`:
   `gecko_p4.pak`, `juguete.pak` y `linea.pak` con 121 apps), comparados
   por SHA-256 después de bajarlos, anotados en `store/packs.json`
   (`c6.bin` se dejó en `v0.33.0`) y en `CARRIED_PACKS`.
2. `main` y su CI; revisar su catálogo.
3. Tag `v0.37.0` y su CI (borrador).
4. Revisar el borrador: cada archivo que nombra el catálogo en su release,
   por tamaño y SHA-256, y las capturas.
5. Estas notas en el borrador; publicar con el OK del usuario.
