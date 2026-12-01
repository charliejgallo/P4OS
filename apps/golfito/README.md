# Golfito

Very colourful mini golf in six worlds, six holes each: Bahía Coco (a
tropical beach), Reino Caramelo (a candy kingdom), Templo Jade (a jungle
temple), Órbita Nueve (a space station), Feria de Medianoche (a fair at
night) and Arrecife Hondo (a reef). One to four players on the same board,
a scorecard, stars and records. Upright or lying down.

![Pier Windmill](../../docs/img/app-golfito.jpg)

## Playing

Put a finger anywhere and drag it back, like a slingshot: the arrow shows
where the ball goes and how hard, with a short dotted guide up to the first
bounce. Let go to shoot; bring the finger back near where it started to
cancel. The eye at the top right looks at the cup; the pause at the left has
the scorecard. Water (chocolate, the void, the trench) costs a stroke and
puts the ball back; a hole is picked up at par + 5 (10 at most).

Gamepad (or the phone from the portal's Mando page): the D-pad or stick aims
(left/right the direction, up/down the power, L/R fine), A shoots, B looks at
the hole, START pauses. Menus and panels: D-pad and A, B back.

Stars per course: one for finishing, two at its par or better, three at
three under. The best total and the stars are kept in `golfito.txt` in the
app's data folder.

## How it is made

- `gt_course.c`, `gt_holes.c`: a hole is shapes (circles, capsules, rounded
  boxes, convex polygons) with an operation each (floor, solid block, cut,
  water, sand, ice, boost pad, bridge, roof, paint), height operations (hills,
  bowls, terraces with their ramps, tilts, waves) and things that move or act
  (turnstiles, windmills, pendulums, sliders, bumpers, magnets, portals). They
  become grids: the signed distance to the wall (2 units a cell), the material
  and the height (4 units).
- `gt_phys.c`: the ball in steps of 1/480 s: friction by material, slopes,
  bounces off the distance grid and off the movers (with their speed), magnets,
  pads, portals and the cup, which takes a ball that comes slowly enough.
- `gt_bake.c`, `gt_props.c`: each hole is painted once into a picture bigger
  than the screen: a height and a colour per pixel (the green's mown stripes
  and grain, walls in the course's style, hazards, the ground around), lit from
  the upper left with shadows and contact darkening, and drawn row by row from
  the back (`y - z * 0.75`), so a nearer row covers what stands behind and
  walls show their faces; then the props (palms, lollipops, trees, antennas,
  tents, corals...) with their shadows. A depth byte per pixel lets the ball
  hide behind a wall (it shows as a ghost) and under a tunnel. It works along
  rows with rings of the rows it needs (the first version walked columns, and
  on the board every read was a miss in the PSRAM's cache: 13-17 s a hole),
  with no library trigonometry per pixel (`gt_fast.h`), on both cores, on a
  thread of its own below the game's that lets go of the core every 6 ms or
  so; a bar shows how far it is.
- `gt_scene.c`: every frame over the picture: the life of each course (gulls
  and crabs, sugar bubbles, fireflies, torches and butterflies, twinkling stars
  and beacons, the fair's bulbs, big wheel and fireworks, fish, kelp and
  bubbles), sparkles on the water, the moving things, the flag, the balls, the
  aim and the particles.
- `golfito.c`: the worker plays and draws. Each frame is first drawn without
  drawing: every drawing mixes its parameters into a hash for each 32x32 tile
  it would touch. Each of the panel's three buffers keeps the hashes of the
  frame it holds; only the tiles whose hash changed are copied back from the
  picture and drawn again, then the buffer is flipped. The whole window is
  copied only when the camera moved, when `aos_hal_display_back_age` says the
  buffer is not the one expected or LVGL drew into it. The bar on top is
  opaque and drawn when it changes. A log line every 5 s says the fps, what a
  frame costs by part, how many frames were whole and how many tiles the
  others drew; another says how long each hole took to paint. `gt_ui.c`:
  menus, panels and the HUD's sprites. `gt_snd.c`: all the sounds,
  synthesized on a thread of their own.

No pack: everything is drawn by the code.

## The harness

`tools/harness.sh` builds `tools/gt_harness.c` for the Mac:

    apps/golfito/tools/harness.sh solve          every hole: its fewest strokes against its par
    apps/golfito/tools/harness.sh bake 3 2 a.ppm a hole's picture (add "land" for lying down)
    apps/golfito/tools/harness.sh frame 5 5 1.0 a.ppm   a frame of play, and what the scene costs
    apps/golfito/tools/harness.sh shot 1 1 270 0.6      one shot from the tee, event by event

`solve` tries 180 directions by 18 powers from the tee (each starting at
another moment of the moving things), merges where they stop on a 12-unit
grid and searches the most promising again. The par a good player makes is
one more than the fewest, but an ace that under a quarter of a percent of the
shots find does not count, and one over 1.2 % makes it a par 2. Every hole
agrees (2026-11-30); no shot left the course or failed to stop:

| Hole | Name | Par | Fewest | Aces of 3240 |
|---|---|---|---|---|
| 1.1 | Arena tibia | 2 | 1 | 49 |
| 1.2 | La laguna | 3 | 2 | 0 |
| 1.3 | Caracola | 4 | 3 | 0 |
| 1.4 | Médano | 2 | 1 | 70 |
| 1.5 | Molino del muelle | 3 | 1 | 3 |
| 1.6 | Isla del tesoro | 4 | 3 | 0 |
| 2.1 | Gomitas | 2 | 1 | 21 |
| 2.2 | Río de chocolate | 3 | 2 | 0 |
| 2.3 | Bastón | 4 | 3 | 0 |
| 2.4 | Molinete de menta | 3 | 2 | 0 |
| 2.5 | Tobogán | 2 | 1 | 44 |
| 2.6 | El castillo | 3 | 2 | 0 |
| 3.1 | Escalinata | 3 | 1 | 2 |
| 3.2 | Péndulos de piedra | 3 | 1 | 5 |
| 3.3 | Río sagrado | 4 | 3 | 0 |
| 3.4 | Laberinto | 4 | 3 | 0 |
| 3.5 | Túnel del ídolo | 3 | 2 | 0 |
| 3.6 | El altar | 3 | 2 | 0 |
| 4.1 | Gravedad cero | 2 | 1 | 15 |
| 4.2 | Portal | 2 | 1 | 14 |
| 4.3 | Imanes | 2 | 1 | 14 |
| 4.4 | Esclusas | 3 | 1 | 4 |
| 4.5 | Aceleradores | 3 | 2 | 0 |
| 4.6 | El anillo | 3 | 1 | 4 |
| 5.1 | Patitos | 3 | 1 | 5 |
| 5.2 | La vuelta al mundo | 3 | 1 | 4 |
| 5.3 | Flipper | 2 | 1 | 20 |
| 5.4 | Montaña rusa | 2 | 1 | 14 |
| 5.5 | Calesita | 3 | 2 | 0 |
| 5.6 | Gran final | 3 | 1 | 2 |
| 6.1 | Corriente | 2 | 1 | 9 |
| 6.2 | La fosa | 3 | 2 | 0 |
| 6.3 | El ancla | 2 | 1 | 12 |
| 6.4 | Remolino | 2 | 1 | 17 |
| 6.5 | Cueva de coral | 3 | 1 | 6 |
| 6.6 | Tesoro hundido | 3 | 2 | 0 |

## In the simulator

`GT_PLAY=c,h` starts that hole, `GT_PLAYERS=n`, `GT_AIM=deg,power` shows the
aim (captures), `GT_AUTO=1` plays by itself straight at the cup (every phase,
up to the end of the course).
