# Corsario (`apps/piratas`, `demo.piratas`)

A pirate ship among islands the board draws live in 3D: the Caribbean at
noon, a volcano's reefs at dusk, a sea of fog by moonlight, a storm, and the
ice of the north. Each world has four missions (a course of buoys, a
smuggling run, a race against other ships, an attack on a convoy); there is
a free voyage too, with ports to put in at, mend the ship and buy upgrades.
Stars open the next worlds; gold buys sails, hull, guns and reloading.
Lying down only.

![Corsario](../../docs/img/app-piratas.jpg)

No pack: every world is made from a seed when it is entered, and the ships
are made of triangles by code. It is Planeo's engine (`apps/vuelo`) with a
sea added.

## How it draws

- **The world** (`pr_world.c`): Planeo's height map of 1024 x 1024 texels of
  2 m that tiles, with five smaller levels. Most of it is sea: islands, the
  shelves of shallow water round them, reefs, rocks, floating ice. A land
  texel keeps its colour lit by the world's sun; a water texel keeps the
  sea's depth (32 steps of a square law, fine near the shore) and a little
  noise instead. Palms, trees, ports (a pier, a square, houses, a
  lighthouse) are part of the heights.
- **The sea** (`pr_sea.c`, `pr_render.c`): four trains of waves, each a
  sharpened sine (pointed crests, flat troughs) moving at the speed its
  length gives it, with whole cycles across the world so it tiles. A line
  of equal depth crosses each train with a phase that grows by the same
  step from column to column: a sample adds four steps and reads four
  tables of 256 words made once a frame, each word holding the height and
  the slope along the view. So no sine is computed per sample and the waves
  are smooth right under the bow. The waves rise in the columns like the
  land does, so a storm's swell hides what is behind it.
- **The water's colour**: a palette made each frame by distance band, depth
  and shade: the water's own colour (turquoise in the shallows, blue in the
  deep), the sky it mirrors (more of it far away and on the facets tilted
  away from the eye), foam on the crests over a height each world sets
  (calm in the Caribbean, white all over in the storm), bands of foam
  running in to the beaches, and the sun's or the moon's glitter on the
  facets turned to it.
- **The camera never rolls**: the ship rolls and the horizon stays level.
  Planeo drew an upright picture as big as the turned frame's diagonal and
  turned it; here the frame is drawn straight into the output, about 30 %
  fewer pixels. Lines of equal depth also follow the eye's height: far
  away a low eye sees the sea edge on, so they stop being one per texel.
- **The ships** (`pr_ship.c`): a sloop, a brig (the player's) and a galleon
  from rings of stations, with a painted wale and gun ports, bulwarks, a
  deck, the quarterdeck with windows and lanterns, the masts, the bowsprit.
  The rig is made each frame: the yards braced to the wind, the square
  sails bellied by it or flapping head to wind, reefed as they are set, the
  jib to leeward, the flag downwind. 300-600 triangles a ship, flat shaded,
  fogged, sorted, cut at the near plane (the deck's camera stands inside
  her).
- **Hidden by the world**: the ground pass keeps, per column, how far down
  the world had covered it at twelve depths. A ship behind an island, or
  the hull behind a crest near the camera, is not drawn there.
- **The effects** (`pr_fx.c`): the wakes (a churned strip and the two arms
  of a V spreading with age), the foam round the hulls and the bow wave,
  smoke, spray, splinters, fire, the muzzle flashes, the cannonballs, the
  lanterns' and the lighthouses' glow at night, the rain.
- **Both cores**: Planeo's split (`aos_hal_worker_split`): the world and the
  sky are cut by columns, the ships, the effects and the instruments by
  rows, each core drawing its part. The worker is on core 0; the other
  part runs on LVGL's core below LVGL's priority, so it waits while LVGL
  works (presenting a frame is 11 ms there). The cut moves every frame so
  both parts end together (the log says the first core's share).
- **On the panel**: three frames in turn. The small frame (426 x 240 at the
  normal quality) is scaled by the PPA into the panel's free buffer and
  flipped to from LVGL's timer, while the worker already draws the next
  one into another slot: the presentation is beside the drawing, not after
  it (the log says how long the worker ever waited for a free slot).

## How it sails

- **The wind** (`pr_sea.c`, `pr_boat.c`): each world blows from its own way,
  with gusts and a slow swing. What the sails give depends on the angle
  between the bow and where the wind comes from: nothing within about 40
  degrees of it (the sails flap, "PROA AL VIENTO"), the most on a broad
  reach, a little less running before it. The wind's strength and the
  canvas set decide the rest. The chart's rim shows where it comes from,
  green when it gives, amber close hauled, red head to wind.
- **The rudder** bites with the speed: a ship that has stopped does not
  turn. She heels to leeward and out of the turns, makes a little leeway,
  and rides the waves: her height, pitch and roll follow the sea under her
  bow, stern and sides through springs.
- **The guns**: a broadside from one side, every port of it a moment after
  the last, aimed a little at the nearest enemy abeam on that side (led by
  its speed) or straight out. A side reloads in a few seconds. A ball that
  strikes a hull takes some of it and throws splinters; a ship under 60 %
  smokes, under 30 % burns, and at nothing sinks. A hurt ship is slower and
  lists. Ships that touch push apart, and a hard blow hurts both.
- **The helmsmen** (`pr_game.c`): the other ships sail to a point round the
  land, tacking when the wind is ahead. Traders go from port to port; navy
  ships patrol and chase whoever they see (nearer in the fog); escorts and
  armed rivals come to the player's beam and fire when it bears.

## Missions

| Kind | What | Stars |
| --- | --- | --- |
| Boyas | seven buoys in order, against the clock | times |
| Contrabando | the cargo at a cove (go in slowly), to the farthest port before the time runs out, past navy ships | times |
| Regata | five buoys against two or three rival ships; from the third world they fire | finish, win, win fast |
| Ataque | a convoy of two to four merchants to sink, its escort firing back | times |

The courses come from the world's seed: a mission is the same every time
and a record means something. Each pays gold (more for stars and for each
ship sunk). The free voyage has every world from the start, traders about,
and the ports: come in slowly by one (the lighthouse marks it, orange on the
chart) and its panel mends the hull and sells upgrades. The shipyard in the
menu sells them too.

## Controls

- **Fingers**: the wheel under the left thumb (it turns as far as the thumb
  goes, and springs back), the sails on the right edge, the two broadsides
  (port, starboard) at the bottom right, pause and camera in the top
  corners. The camera goes behind, far, and on deck.
- **Gamepad** (`aos_pad.h`, and so the phone with the portal's Mando page):
  left and right (stick or d-pad) the rudder, up and down the sails, L a
  broadside to port, R to starboard, A to the side where the nearest enemy
  is, B the camera, START the pause. In the menus the d-pad walks the
  buttons, A presses, B goes back.
- **Keyboard**: the arrows (left and right the rudder, up and down the
  sails), Q and E the broadsides, C the camera, P the pause.
- The board's button pauses.

## Measured

**On the board, 2026-12-04** (the user, the ice world, 426 x 240, through
the PPA): **17-20 fps**, below the 22-29 the Mac's bench had guessed. A
frame took 46-57 ms on the worker: the world and the sky 23-28, the ships
and the effects 1-9 (more in a battle), the instruments ~6 and about 20 ms
the log did not name; the PPA's 11.2 ms ran beside it. A world was made in
2.8-3 s; 6.6 MB of PSRAM free (2.1 at the least); the panel never late.

What followed (2026-12-04), aimed at what the Mac does for free and the
board does not:

- The triangles of each ship, of the wakes and the foam, and the discs of
  the smoke were put in order with insertion sorts that moved whole
  32-byte entries in PSRAM, growing with n^2 (two ships with their wakes:
  ~800 entries). Now a radix sort of their indices (`prr_order_far`).
- No more sines from libm in the frame: the sea's tables and every
  `prs_height` (the wakes, the foam, the floating) read a table of 1024;
  the sun's glitter keeps its columns' bearings; the sails' belly by rows.
- The instruments are drawn by both cores, each in its band of rows
  (they were last, on one core). The words keep their dark edge made once
  (it was nine blends a covered pixel each frame), discs take a square
  root only on their soft edge, the chart steps its texels along a row.
- The split between the cores is balanced each frame (above).
- The log names the rest: the ships' preparation, the effects, the sea's
  tables, the world and sky, ships + effects + instruments, the step, the
  wait for a free frame, the first core's share.

**Measured on the board, 2026-12-05** (33 samples in 4 minutes, the ice
world): **22-28 fps, 24.9 the median**, where it was 17-20. A frame 39.3 ms
(34.8-44): the world and the sky 23.6, ships + effects + instruments 5.9,
the presentation 11.4 beside it, and the worker never waiting for a free
frame.

Then (2026-12-05), for the world's pass, which is nearly all of the 23 ms
(the sky is a few per cent): a column already covered above where the
world's highest thing could reach at a line's depth takes no sample there
(no map read, no waves), and water under a column covered above the
highest crest computes no waves. The picture is the same to the bit (the
bench compares them); the samples computed fall by 15-25 % (in the ice
world from 106 to 80 thousand), behind the islands mostly. The Mac's
bench hardly notices (a skipped sample is cheap there too); on the board
each sample pays its map read: expected 3-4 ms less, not measured. The
log is two lines now (one line went past the log's 255 characters):

```
piratas: 59.9 fps 426x240 (drawn 300), frame 2.9 ms: ships 0.0, effects 0.0, sea 0.0, world+sky 2.0, over+hud 0.7, hud state 0.0, step 0.0
piratas:   present 0.5 ms beside it, waited 0.0, share 50/50 %, 88 k samples, 207 lines, hielo, mission -1, 2 ships
```

**Explorador's engine work, brought here (2026-12-22).** On the board, the
mean of the five worlds with the word `bench` (below), a frame on both
cores:

| Frame | Before | Now |
| --- | --- | --- |
| 426 x 240 | 40.0 ms | 34.1 ms |
| 640 x 360, the world's columns in pairs | 43.7 ms | 38.8 ms |
| 640 x 360, every column | | 54.3 ms |

"Before" is the same build with the old way of drawing the world. Sailing
by itself in the first world, with ships and broadsides around: 26-28 fps
at 426 x 240, 21-24 at 640 x 360 (the PPA 12 and 19 ms, beside it).

- A texel seen by several columns in a row is read from the map and worked
  out once (`PRR_RUNS`; `apps/rover/README.md`, "What a texel costs"). The
  waved water keeps its height and shade for each column, which move with
  the waves, and saves only the map's read. The map is read 14 to 28
  thousand times a frame, where it was 93 to 119.
- A line that no column can show is left without going through them, and
  the clouds are worked out once for the pixels that see the same of them.
- The ships' and the effects' triangles are made on one core while the
  other is already at the sea (`PRR_BESIDE`): about half a millisecond.
  The columns' heights in internal RAM gained nothing on the board, and
  were taken out.
- **The smoke** of a broadside near the camera covered up to the whole
  frame, one puff over another (220 thousand pixels). Each now goes only
  through the pixels it changes, with the falloff from a table: at
  640 x 360 the pass over the world in a battle went from 17 ms to 12. No
  colour is more than a level away from what it was, but for a stray pixel.
- The discs of the instruments have no distance to work out inside.
- With all that the picture is the same to the bit at 320 x 180 and
  426 x 240. The only change in it is that the clouds are counted from the
  first column, so that where the two halves meet no longer moves them.
- The fine quality is **640 x 360** (it was 512 x 288), exactly half the
  screen each way. The world and the clouds take their columns in pairs;
  the ships, the effects and the instruments have every pixel. The frames
  take 0.5 MB more of PSRAM, whatever the quality.
- The words' masks are made only at the sizes they are drawn in: 0.8 MB
  less at the fine quality. The game holds 11.7 MB there while a world is
  made, and 8.1 sailing.

The first Mac estimate, for comparison: 22-29 fps (the fog world the
lightest, the storm the heaviest); the "Fast" quality (320 x 180) has
about 1.8 times fewer pixels.

## Development

- In the simulator (`sim/build-piratas`):
  - `PI_MISSION=0..19` goes straight into a mission (world * 4 + kind);
  - `PI_FREE=0..4` goes into a free voyage;
  - `PI_AUTO=1` sails by itself (to the next mark, round the land, firing
    at whatever is abeam); `PI_SPEED=n` runs n times faster; with
    `PI_PORT=n` a free voyage sails into port n;
  - `PI_STARS=n` gives the first n missions three stars, `PI_GOLD=n` gold
    (neither kept); `PI_VIEW=0..2` the camera.
- On the board, a file `piratas_dev.txt` with the word `auto` in the app's
  data folder does the same as `PI_AUTO`, to measure without hands.
- With the word `bench` in it (`PI_BENCH=1` in the simulator) the first
  mission of each world sails with a fixed step and 24 frames are timed in
  each mode of the engine (`prr_mode`), the old one first; the log gives
  the times and a sum of the pixels, which must not change from one mode
  to another. `640` beside it (`PI_640=1`) asks for frames of 640 x 360,
  and `PI_DUMP=folder` keeps some of them, raw.
- `tools/bench.c`, compiled as its header says, makes every world on the
  Mac, sails it with three ships and a broadside now and then, saves
  pictures and times frames next to Visor 3D's rasteriser.
