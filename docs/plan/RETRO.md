# Computadoras viejas en P4OS

Un plan (2026-12-09), pedido del usuario: apps para emular computadoras de
los 80 y 90, una por máquina, lanzadas de a una en sesiones propias. Las
consolas ya están en el Emulador (`apps/emulador`: NES, SNES, Game Boy y
GBA, Mega Drive, Master System, PC Engine, Neo Geo, Atari 2600/7800/Lynx,
ColecoVision) y la Arduboy en su app (`apps/arduboy`, en su rama). Que el
Emulador corra SNES, GBA y Neo Geo a velocidad dice cuánto da el P4 (dos
núcleos RISC-V a 400 MHz, 32 MB de PSRAM): las de 8 bits sobran, las de 16
bits con chips propios (Amiga) son el límite.

## Lo que comparten todas

Una computadora no es una consola: se le escribe, carga de disquetes y
cintas, y su software espera un teclado. Cada app tiene que traer:

- **El teclado de la máquina en pantalla**, con su disposición (el del
  C64 no es el del Spectrum), y un teclado USB o Bluetooth de verdad
  mapeado a ella. **Configurable** (pedido del usuario): mostrar el de
  pantalla siempre, nunca, o sólo cuando no hay un teclado conectado; y
  ocultarlo o mostrarlo al vuelo desde el juego.
- **El mouse** donde la máquina lo usa (ScummVM, el Amiga, el ST): con el
  dedo en la pantalla, o con un mouse USB o Bluetooth conectado
  (`aos_hwmouse`, el del sistema).
- **Los medios desde la tarjeta** (`/<app>/`): disquetes, cintas,
  cartuchos, programas sueltos, en una lista con imagen cuando la hay, y
  zip como en el Emulador. Cambiar de disco en caliente.
- **Joystick** (`docs/GAMEPAD.md`), mapeado al de la máquina (Kempston,
  el puerto 2 del C64...), y teclas a botones por juego.
- **La pantalla** con los shaders y la consola a medida de Arduboy
  (`ab_view.c`): paletas, scanlines, la máscara de un monitor CRT, el
  escalado, el borde.
- **Guardar donde quedó** (el estado entero de la máquina) y la velocidad
  rápida para las cargas de cinta.
- **Las ROM:** lo que no se puede distribuir lo pone el usuario en
  `bios/`, como en el Emulador, y la app dice qué falta. Nada con
  copyright en git ni en los packs; un pack opcional sólo con software de
  distribución libre (con su licencia anotada).
- Su ficha de la Tienda, capturas en inglés, el README con las licencias
  (`docs/internal/HANDOFF-APPS.md`, sección 7c).

Antes de la primera, conviene sacar de Arduboy lo que se repite (los
shaders, la consola a medida, la lista de la tarjeta, el zip) a un lugar
común de las apps, o copiarlo y unificarlo después: lo decide la primera
sesión.

## El listado, en el orden propuesto

| # | App | Máquina | En el P4 | Base posible (licencia) | ROM | Qué se juega/usa |
|---|---|---|---|---|---|---|
| 1 | **ZX Spectrum** | 48K, 128K, +2/+3 | fácil: un Z80 a 3,5 MHz | ESPectrum (GPL-3, ya corre en un ESP32), Fuse/libspectrum (GPL-2), o un Z80 propio | **se pueden incluir**: Amstrad permite distribuir las ROM del Spectrum con emuladores | miles de juegos en `.tap`, `.tzx`, `.z80`, `.sna`; muchos de libre distribución (World of Spectrum, los homebrew nuevos) |
| 2 | **Commodore 64** | C64 (PAL/NTSC), 1541 | posible a velocidad real con un emulador no exacto por ciclo; el VIC-II y el SID son lo caro | Frodo (GPL-2), VICE `x64` (GPL-2, el rápido, no `x64sc`), o propio; el SID con reSID en modo rápido | KERNAL/BASIC/CHARGEN con copyright: **las pone el usuario**; MEGA65 OpenROMs (libres) como alternativa parcial | `.d64`, `.t64`, `.prg`, `.crt`; la escena demo y juegos homebrew libres |
| 3 | **ScummVM** (no es una máquina: los motores de las aventuras, nativos) | LucasArts, Sierra, Revolution... | muy bien: no emula una PC, corre el juego | ScummVM (GPL-3), con una selección de motores (SCUMM, AGI, SCI, Sky, Queen, Lure, Drascula) | no hay ROM; los juegos los pone el usuario | **con juegos libres que se pueden ofrecer**: Beneath a Steel Sky, Flight of the Amazon Queen, Lure of the Temptress, Drascula; más los que el usuario tenga |
| 4 | **DOS (PC XT/AT)** | 8086/286 con CGA/EGA, Sound Blaster básico | posible para la era XT/286 (juegos de 1981-1990); un 386 con VGA no | FabGL PCEmulator (GPL-3, ya corre FreeDOS en un ESP32), 8086tiny (MIT), o el núcleo de DOSBox (GPL-2, más pesado) | FreeDOS (libre) va incluido | juegos de CGA/EGA, Alley Cat, los shareware de la época; la parte "DOS" de lo que pidió el usuario, junto con ScummVM |
| 5 | **TI-99/4A** | con la expansión de 32K y el disco | fácil-medio: TMS9900 a 3 MHz y el VDP TMS9918 | ti99sim (GPL-2) o propio (el TMS9918 se comparte con ColecoVision y MSX) | **las pone el usuario** (copyright de TI) | cartuchos `.rpk`/`.bin`, discos `.dsk` |
| 6 | **Amiga** | A500 (68000, OCS/ECS) | **el límite**, medido: da (abajo). UAE4ALL lo hacía en ARM de 200 MHz con un 68000 en ensamblador; esp32ami ya corre a velocidad real en dos placas con un P4 | esp32ami + Musashi (MIT), no UAE | Kickstart con copyright: **la pone el usuario**; AROS ROM (libre) con compatibilidad parcial | `.adf`; demos y juegos de la época. **Primero una prueba de velocidad** antes de la app entera |
| 7 | **Commodore 128** | C128 en modo 128 y CP/M (Z80, VDC de 80 columnas) | difícil: dos CPU y el VDC; el modo C64 ya lo da la app 2 | VICE `x128` (GPL-2), pesado | las pone el usuario | se deja para después de la 2; puede ser un modo de la misma app |

Otras que el P4 hace bien y se pueden sumar al listado: **MSX** (C-BIOS,
la BIOS libre, deja incluirla), **Amstrad CPC** (las ROM, también con
permiso de Amstrad), **Atari 8 bits** (Atari800, con el sistema libre de
Altirra), **Atari ST** (Hatari con EmuTOS, libre; a medir como el Amiga),
**BBC Micro**, **Apple II** (ROM del usuario).

## Cómo se lanza cada sesión

Una por vez, en su rama y worktree, con este archivo y la sección "Lo que
comparten todas" como brief, más lo propio de su máquina. Cada una
termina con la app compilando con `tools/build_apps.sh`, andando en el
simulador con un par de programas libres, la ficha y las capturas, y sin
tocar la placa. Después: probarla en la placa (la velocidad), los íconos
(la sesión de íconos), los idiomas fr/it/pt (la de idiomas) y el merge.

## Dónde quedó

- 2026-12-09: el listado. Lanzadas las tres primeras (ZX Spectrum,
  Commodore 64, ScummVM), cada una en su rama.
- 2026-12-09: las tres terminadas en sus ramas (`claude/app-spectrum-fb9d47`,
  `claude/app-c64-713f78`, `claude/app-scummvm-0c3570`), andando en el
  simulador, sin probar en la placa ni mergear; Arduboy igual
  (`claude/app-arduboy-2aa5c9`). Lanzadas la 4 (DOS) y la 5 (TI-99/4A).
- 2026-12-09: **Amiga, la prueba de velocidad: da.** En vez de UAE4ALL (su
  68000 rápido es Cyclone, en ensamblador de ARM) se tomó esp32ami (MIT),
  un Amiga hecho para el ESP32-P4 con el 68000 de Musashi en C, que ya
  corre al 100 % en la Tab5 de M5Stack (360 MHz) y en el Tanmatsu (sus
  parches, MIT, vienen también). En la Mac (M2, un núcleo) el peor caso
  propio (`carga.adf`: CPU a fondo, blitter, 5 planos, copper por línea, 4
  canales) cuesta 0,14 ms por cuadro de emulación y 0,06 ms de imagen; con
  la relación Mac/placa de Neo Geo (55-70 veces) son 6-11 ms de los 20 de
  un cuadro PAL en un núcleo, y la imagen 3-7 ms en el otro. Lo que se
  cortaría si la placa dice otra cosa: dibujar la mitad de los cuadros (ya
  en el menú), la imagen siempre en lores, el sonido a 22 kHz. Detalle en
  `apps/amiga/README.md`.
- 2026-12-09: Amiga terminada en su rama (`claude/app-amiga-7b1088`):
  Kickstart del usuario o AROS libre, .adf/.adz/zip con DF0: y DF1: en
  caliente, teclado A500 en pantalla configurable, la imagen como
  touchpad y mouse USB, joystick en el puerto 2, scanlines y máscara CRT,
  guardar y seguir; andando en el simulador, sin probar en la placa.
