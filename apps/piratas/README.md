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
  sky take half of the columns each, the ships, the effects and the
  instruments half of the rows each. The small frame (426 x 240 at the
  normal quality) is scaled by the PPA into the panel's free buffer and
  flipped to, while the worker draws the next.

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

Not on the board yet. Timed on the Mac with `tools/bench.c` and Planeo's
calibration against Visor 3D, 426 x 240 should run at about 22-29 fps on the
board: the fog world is the lightest (it ends near), the storm the heaviest
(its swell raises the waves near the eye, so more lines are needed). The
waves are about half of the world's pass, and that is arithmetic, which the
calibration likely overrates; the "Fast" quality (320 x 180) has about 1.8
times fewer pixels. A world is made in about 2 s, and ~9 MB of PSRAM are
held while sailing. The log has a line every 5 s:

```
piratas: 60.3 fps 426x240 (drawn 302), frame 2.0 ms (world+sky 1.5, ships+fx 0.1, hud 0.1), present 0.4 ms, 84 k samples, 199 lines, caribe, mission 0, 1 ships
```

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
- `tools/bench.c`, compiled as its header says, makes every world on the
  Mac, sails it with three ships and a broadside now and then, saves
  pictures and times frames next to Visor 3D's rasteriser.
