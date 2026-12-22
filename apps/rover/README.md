# Explorador (`apps/rover`, `demo.rover`)

An armed rover on five planets nobody has seen, drawn live in 3D by the
board: Óxido's red mesas and canyons, Escarcha's ice and methane under a
ringed giant, Espora's night of glowing giant mushrooms, Brasa's black rock
and rivers of lava, and Prisma's crystals under two suns, where the
gravity is so light the rover flies off every crest. Five missions on each
planet and its boss; a free mode with a base. Lying down only.

![Explorador](../../docs/img/app-rover.jpg)

No pack: every planet is made from a seed when it is entered, and the
rover, the creatures and the props are made of triangles by code. It is
Corsario's engine (`apps/piratas`) with land where Corsario had sea. The
folder and the id stay `rover`, the name it had while it was a sample.

## How it draws

- **The planet** (`rv_world.c`): Corsario's height map of 1024 x 1024
  texels of 2 m that tiles, with five smaller levels. A texel keeps its
  colour lit by the planet's sun (with the shadows the hills cast), or for
  a pool (methane, acid, lava) its depth and a little noise. Each planet
  has its shapes: terraced mesas with banded walls, canyons along a ridged
  noise, craters; ice ridges and crevasses; soft hills with glowing moss;
  volcanoes with lava in their craters and rivers of lava down the
  valleys; swells to jump off and crystal ridges.
- **The sky** (`rv_render.c`): the gradient, thin clouds or a nebula,
  stars where the sky is dark enough, and the bodies: moons with their
  seas and their lit side, a ringed giant (the ring in front of the planet
  and behind it), a second sun with its halo.
- **The ground** is Corsario's column renderer: lines of equal depth, each
  sample projected and drawn up from where the column was left. Near the
  eye a grain of quarter texels keeps the ground from turning into tiles.
  The pools take a palette made each frame (depth, the sky they mirror, a
  shimmer that runs across them, the sun's glitter on the still ones; the
  acid and the lava give light). A column already covered above the
  planet's highest point at that depth takes no sample.
- **The things of triangles** (`rv_mesh.c`): the rover (four wheels on
  their springs, the front ones steered, a roll cage, a turret of two
  barrels that turns apart from the body), martians in silver suits and
  bubble helmets, walking robots, giant spiders, saucers, the truck, the
  antenna, the astronauts, the lander, the worm; and the props the height
  map cannot hold (mushrooms, crystals, spires, boulders). Each is built
  each frame in its own space with its animation in it (wheels, legs,
  turret, the worm's arch out of the ground), and every triangle of the
  frame goes into one list put in order far first by a radix sort.
  Hidden by the ground where the ground pass left it nearer.
- **The effects** (`rv_fx.c`): the shots as streaks of light, the dust
  the wheels throw (snow, spores, ash), sparks, smoke, fire, debris, the
  beacons' columns of light, the embers in Brasa's air.
- **Both cores**: the ground and the sky cut by columns, the triangles,
  the effects and the instruments by rows, the cut balanced each frame so
  both halves end together. Sines come from a table.
- **On the panel**: three frames in turn; the small frame (426 x 240 at
  the normal quality) is scaled by the PPA into the panel's free buffer
  and flipped to, beside the drawing.

## How it plays

- **The rover** (`rv_game.c`): engine, brakes and reverse, the slope, the
  steering; it climbs what its suspension lets it and flies off a crest
  when the ground falls away faster than gravity brings it down (far, on
  Prisma). Pools stop it; lava and acid hurt.
- **The turret** turns towards where the right cross leans (up is ahead
  of the rover) and fires while it is held; the guns lean to the creature
  nearest their line and up or down to it (arcade). Fired too long they
  overheat.
- **The creatures**: martians keep their range and circle, robots shoot
  harder, spiders run at the rover and bite, saucers circle and, in an
  escort, hover over the truck taking it. Each planet has its mix.
- **The bosses**: the worms travel under the ground (a trail of dust or
  embers), rise near the rover and spit, and can only be hurt risen; the
  titan walks slowly with salvos and a homing missile; the queen charges
  and lays spiderlings; the mothership circles with bursts and drones.
- **Arcade**: the armour mends itself slowly, repair boxes lie about,
  the shots of the creatures are not sure.

## Missions

Five a planet, 25 in all; stars open the planets (5, 11, 18 and 26).

| Kind | What | Stars |
| --- | --- | --- |
| Cacería | so many invaders to destroy | times |
| Patrulla | six beacons in order before the time runs out | times |
| Escolta | a truck along a road to the base, the creatures after it | the truck's health |
| Supervivencia | waves that grow until the ship comes | the damage taken |
| Defensa | the antenna, against waves that come for it | the antenna's health |
| Rescate | five stranded astronauts (below 50 km/h), and back to the ship | times |
| Recolección | twelve crystals before the time runs out | times |
| Jefe | the planet's boss | times |

Each pays credits (more for stars and for each creature destroyed). The
free mode has every planet from the start: crystals give credits, the
creatures keep coming, and the base (the lander by the start, its green
column) mends the rover and sells upgrades when the rover stops on it.

## The garage

- **Performance**: engine (speed, acceleration), suspension (steeper
  slopes), tyres (steering), armour (less damage).
- **Weapons**: fire rate, cooling, power (plasma that splashes at the
  top), homing rockets fired by themselves, a shield that recharges.
- **Looks**: paint, stripe, rims, the guns' light, the pennant; each
  option bought once.

## Controls

- **Fingers**: a round stick under the left thumb (Planeo's: its base
  where the thumb lands) drives; a cross under the right turns the turret
  and fires while held. Pause and camera in the top corners; the camera
  rides behind the rover, near and low or far and high (Corsario's two),
  and is kept. The words under the controls show only the first time;
  the pause has a help page.
- **Gamepad** (`aos_pad.h`): the left stick or the d-pad drives, the right
  stick (Z/Rz or Rx/Ry, whichever the pad has) aims and fires, A fires
  where the turret looks, L and R turn the turret (for pads without a
  second stick, and the phone as a gamepad), B the camera, START the
  pause. In the menus the d-pad walks the buttons, A presses, B goes back.
- **Keyboard**: WASD drives, the arrows aim and fire, space fires, C the
  camera, P the pause.
- The board's button pauses.

## The sound

Made as it plays (`rv_snd.c`, Corsario's way, `aos_hal_snd_open`): an
engine whose growl follows the speed and the throttle (higher in the
air), the tyres on the ground, the planet's wind; and the cues: the guns,
the creatures' shots, hits, blasts, rockets, the shield, pickups, the
count, the waves, the boss, the end.

## Measured

**On the board, 2026-12-05** (the user, Espora, firmware with `-Os`, 14
samples): **8.7-21.5 fps, 17.8 the median**; a frame 55.7 ms (111.7 at
the worst): things 19.2 (up to 3632 triangles, 90 things), ground+sky
16.7-18.3, over+hud 15.9 with spikes to 72 ms (the drops to 9 fps), the
presentation 11.3 beside it. A planet made in 3.7-4.4 s. **The least
PSRAM free was 576 KB**: the 3.4 MB a planet takes while it is made came
on top of the menus' canvas (1.8 MB) and the words of the frame (1.4 MB).

**The same board on 2026-12-21** (the user, Óxido, firmware 0.41.0-39, 9
samples), with what is listed below in: **32.9-38.1 fps, 34.9 the
median**; a frame 28.2 ms: things 4.5 (504 triangles), ground+sky 17.3,
over+hud 4.3, the presentation 12.0 beside it.

**What a texel costs (2026-12-22).** Two thirds of that frame were the
ground and the sky, some 120-140 cycles a sample. The suspect was PSRAM,
where every buffer is, and writing the frame there; the bench below, on
the board, said that the writing was not it:

| the frame, ms (as it was in the first row) | Óxido | Escarcha | Espora | Brasa | Prisma |
|---|---|---|---|---|---|
| as it was | 29.1 | 33.1 | 36.0 | 27.8 | 31.3 |
| the columns' state (3 KB) in internal RAM | 28.1 | 32.7 | 35.8 | 27.7 | 30.2 |
| the ground in strips of 32 columns through internal RAM | 32.4 | 35.6 | 37.6 | 30.7 | 34.0 |
| the triangles on one core beside the ground on the other | 28.3 | 32.1 | 34.9 | 27.2 | 30.3 |

The strips lost 1.6 to 3.8 ms against the row above them: they are gone.
What was done instead, less arithmetic:

- **a texel is worked out once** for all the columns in a row that see it
  (ten of them at 50 m): some 28 000 a frame, where 92 000 were. The
  clouds' the same;
- the triangles, the effects and the instruments' state are made on one
  core while the other is already at the ground, whose cut allows for it;
- the columns' state is in internal RAM (why: the innermost loops read and
  write it for every sample; without room it is in PSRAM as before);
- the props about the camera are a list, made again every 40 m, instead of
  going through all three thousand a frame; the instruments' discs and
  rings work out a distance only at their edges.

The picture is the same, pixel for pixel. On the board, the second build:

| the frame, ms | Óxido | Escarcha | Espora | Brasa | Prisma |
|---|---|---|---|---|---|
| the old way, in this build | 31.0 | 35.2 | 38.9 | 30.2 | 33.8 |
| a texel worked out once, alone | 26.4 | 30.3 | 32.6 | 24.6 | 27.9 |
| all of it (what the app does) | 27.3 | 29.0 | 31.5 | 24.1 | 27.5 |

The old way is 2 to 3 ms slower in this build than in the first one (the
table above), so the honest gain is against that one: 1.8 ms in Óxido and
3.7 to 4.5 in the others, 6 to 13%. A third of the samples worked out took
only 15-26% off the ground's time: it still costs 90-115 cycles for each
column and line, worked out or not.

**Where the ground's time goes.** `RVR_PROBE`, the bench's last line on each
planet, draws the ground of one frame alone on one core in several ways
(the board, 2026-12-22, ms, the best of three):

| | Óxido | Escarcha | Espora | Brasa | Prisma |
|---|---|---|---|---|---|
| the ground | 19.7 | 20.2 | 17.1 | 17.9 | 20.5 |
| its pixels written to a line of internal RAM | 18.9 | 19.5 | 15.8 | 17.3 | 19.7 |
| every column covered (the loop, nothing drawn) | 2.5 | 2.3 | 2.2 | 2.2 | 2.3 |

Drawing it a second time at once took the same. So writing the frame is 3-7%
and going through the columns 11-13%. The map's reads do not look like the
rest either, by a model of the chip's data caches (64 KB and 256 KB, LRU,
run over the same reads in the simulator, not measured): of some 30 000
reads a frame 9-13% would reach PSRAM, 2 or 3 ms. What is left is the work
on each column that is still open, some 90 000 a frame.

A try at that, a texel's whole run of columns found at once and drawn, gave
the same picture and nothing else: over the five planets it went from 0.4 ms
less a frame to 0.9 more, and the ground's own time was up in every one. It
is gone (commit 294c4d04 has it).

Three runs of the bench on the board, the mean of the five planets: 33.7 ms
the old way in the same build, 28.0 with the texels worked out once, 27.8
with the triangles beside the ground and the columns' state in internal RAM
as well. Those two are worth 0.8 to 2.1 ms in Escarcha and lose as much as 1
in Óxido and Prisma; the bench now also times it without the internal RAM, to give the
3 KB back if they are worth nothing.

**640 x 360 (2026-12-22).** The fine quality, which was 512 x 288, draws
frames of 640 x 360, half the screen each way ("640" in
`/data/rover_dev.txt`, or `RV_640=1` in the simulator, does it whatever the
settings say). The ground and the clouds take their columns
in pairs (`rv_proj_t.step`): as many across as a frame of 320 and every row
down, so the ground has some 75 000 samples a frame, where 426 x 240 has
92 000. The triangles, the effects, the bodies of the sky, the instruments
and the words have every pixel, 2.25 times as many as at 426 x 240. A star
smaller than a pair is in one column only. The three frames are allocated at the largest
size whatever is chosen: 0.5 MB more of PSRAM than before.

The board, the bench's frame in ms:

| | Óxido | Escarcha | Espora | Brasa | Prisma |
|---|---|---|---|---|---|
| 426 x 240 (the mean of three runs) | 26.4 | 28.7 | 32.2 | 24.1 | 27.6 |
| 640 x 360 | 31.8 | 38.0 | 38.4 | 30.1 | 34.2 |
| 640 x 360, the ground in every column | 35.2 | 42.8 | 42.6 | 33.6 | 37.9 |

26 to 33 frames a second. The columns' state in internal RAM is worth 0.7 ms
a frame here (34.5 against 35.2, the mean of the planets), so it stays. In
Escarcha the sky took 17.8 ms of both cores, two or three times the others'
in all but Espora: the ringed giant looked at every pixel of its box. Since
then each row looks only at the columns the disc and the ring can have, and
the bands take their sine from the table (the picture differs in 3 pixels of
10 000, by one shade or two): not measured on the board yet.

**The bench.** "bench" in `/data/rover_dev.txt` makes the app, when it
opens, drive itself over the five planets with a fixed step and time the
same frames in each way of drawing (`rvr_mode`: 0 is the engine as it
was), with a sum of their pixels: the same in all of them, at the three
qualities. In the simulator, `RV_BENCH=1`. With "640" as well it runs at that size, and
its last mode is the ground in every column (`RVR_EVERY`), another picture.
`RV_DUMP=folder`, also only there, writes some of its frames (RGB565, raw):
the same instants at any size.

What followed (2026-12-05):

- **The discs** (dust, smoke, fire, glows): drawn a row at a time from one
  root a row, the glow's falloff from a table, and never wider than 30
  pixels (14 solid): a disc of a hundred pixels right in front of the
  camera (the wheels' dust, a blast's flash) was most of the over pass.
  Less dust, fewer and smaller puffs in a blast.
- **The triangles**: the props (mushrooms, crystals, spires, boulders)
  never move, so each kind, variant and level of detail is built once at
  height 1 and kept (they were built every frame); each vertex is
  projected once (a triangle used to divide for each of its corners); a
  triangle off the frame or smaller than half a pixel is dropped before it
  is lit; three levels of detail by distance (70 and 150 m). In the
  simulator, Espora's frame went from ~2600 triangles to ~1250.
- **The bands**: each triangle keeps the rows it covers, so the core
  drawing the other band skips it without working it out.
- **Memory**: the words of the frame are made only at the sizes they are
  drawn at (1.4 MB to ~0.4); the menus' canvas is let go before a planet
  is made (the drive goes through the PPA) and taken again by the pause and
  the results; the menus' tabs no longer make another planet behind them;
  the heights at half resolution are kept in 16 bits while a planet is
  made (half a megabyte less). The planet's levels were already reused in
  place, never two at once.
- **The log** has a third line: the PSRAM held, free and the least seen
  (also while a planet is made), the over pass by parts (both cores' time:
  triangles, effects, instruments; the frame's worst), and the pixels the
  triangles and the discs covered (the frame's worst too).

Expected on the board, not measured: things ~8 ms, over+hud ~9 ms with
no spike past ~20, a frame ~35-38 ms (26-28 fps); at the least ~3.7 MB of
PSRAM free while a planet is made, ~6 MB while driving.

```
rover: 59.3 fps 426x240 (drawn 297), frame 2.3 ms: things 0.2, effects 0.0, pre 0.0, ground+sky 1.4, over+hud 0.5, hud state 0.0, step 0.0
rover:   present 0.5 ms beside it, waited 0.0, share 50/50 %, 90 k samples, 212 lines, 80 things, 1340 triangles, espora, mission 13
rover:   psram held 9382 KB, free 13964 KB, least 11100 KB | over cpu: tris 0.2, effects 0.0, hud 0.2, worst over 2.7 ms | px: tris 19 k (worst 20 k), discs 1 k (worst 9 k)
```

(the simulator's: the Mac does in 2 ms what the board does in 50).

## Development

- In the simulator (`sim/build-rover`):
  - `RV_MISSION=0..24` goes straight into a mission (planet * 5 + its
    place), `RV_FREE=0..4` into the free mode, `RV_WORLD=0..4` the planet
    the menus open on, `RV_SCREEN=n` a menu screen (`RN_*`), `RV_TAB=0..2`
    the garage's tab;
  - `RV_AUTO=1` drives by itself (to the objective, out of corners,
    firing at the nearest), `RV_SPEED=n` runs n times faster;
    `RV_STAGE=1` drives straight on with the creatures ahead, `2`
    standing (pictures); `RV_SHOWCASE=1` the rover and the creatures in a
    row, without the menu; `RV_CAM=1` a low camera beside the rover;
  - `RV_STARS=n`, `RV_CREDITS=n`, `RV_UP=n` (none kept), `RV_VIEW=1` the
    high camera.
  - The simulator looks for the language packs in `sim_fs` under the
    folder it runs from (`sim/build-rover/sim_fs/lang`).
- On the board, a file `rover_dev.txt` with the word `auto` in the app's
  data folder drives by itself, to measure without hands.
- `PROPUESTA.md` is the proposal the game started from, with the choices
  the user made.
