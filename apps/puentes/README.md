# Puentes

Build a bridge over a gap and watch whether it holds. Beams of road, wood,
steel, cable and hydraulics between joints on a snapping grid, within a
budget; *Probar* sends the vehicles across and the physics decides. Thirty
levels in five places (the valley, the canyon, the port, the mountain, the
plains), each passed on the Mac by a bridge of `tools/pu_test.c` within its
three stars' cost. Upright or lying down, by touch, gamepad or a phone as
the pad. Nothing comes in a pack: the landscapes, the beams, the vehicles
and the sounds are made by the app. `puentes.so` is 96 KB.

![A truck on a cable-stayed truss in the canyon](../../docs/img/app-puentes.jpg)

```bash
# the simulator
cmake -S sim -B sim/build-puentes -DCMAKE_BUILD_TYPE=Release -DP4OS_SIM_APPS="hello_app;puentes"
cmake --build sim/build-puentes -j8
cd sim && P4_SIM_SCRIPT="wait 1500; open demo.puentes" ./build-puentes/p4os_sim
#   PU_LEVEL=n opens the builder on level n (0..29), PU_TEST=1 tests it at
#   once, PU_SCREEN=levels the list, PU_ALL=1 opens every level

# the .so
tools/build_apps.sh puentes                  # apps/puentes/build/puentes.so

# on the Mac, no screen: every level passed, and a frame
S=/tmp/puentes; mkdir -p $S
cc -O2 -DPU_HOST -I apps/puentes/main -o $S/pt apps/puentes/tools/pu_test.c \
   apps/puentes/main/pu_phys.c apps/puentes/main/pu_terrain.c apps/puentes/main/pu_levels.c -lm
$S/pt                      # all thirty (about two minutes); exit 1 if one fails
$S/pt 14 v                 # level 15, every pattern it tries
$S/pt -1 save DIR          # each best bridge as DIR/NN.br: copied to the card's
                           # data/puentes, the levels open with it built
cc -O2 -DPU_HOST -I apps/puentes/main -o $S/pr apps/puentes/tools/pu_render.c \
   apps/puentes/main/pu_phys.c apps/puentes/main/pu_terrain.c apps/puentes/main/pu_levels.c \
   apps/puentes/main/pu_gfx.c apps/puentes/main/pu_draw.c -lm
$S/pr $S/a.ppm 8 4.0 720 1280 stress   # level 9 after 4 s, and what it cost
```

## Playing

- **Building:** a drag that starts on an anchor (the orange bolts) or a
  joint lays a beam of the chosen material to the grid point nearest the
  finger within the material's length; a label says its length and cost,
  red when it may not go there (too long, inside the rock, outside the
  building area). A drag elsewhere moves the view, two fingers bring it
  nearer. *Borrar*, or a long press, takes away the beam or joint touched.
  The undo button goes back up to 40 steps, the bin clears the bridge.
  *Grilla fina* snaps every half metre. Each level keeps its last bridge.
- **Testing:** the load settles for a moment (and a boat comes through
  first where there is one), then the vehicles drive. *x1* goes to x2 and
  slow motion (x1/4), *Fuerzas* tints every beam by its force (stretched:
  yellow to red, squeezed: light blue to blue), *Seguir* has the view
  follow the crossing. Everyone across is a win; a vehicle in the water or
  down the gap, one stuck for six seconds, or a boat that hits the bridge is
  a loss. Within the budget a win is one star, two and three for spending
  less.
- **Gamepad** (`aos_pad.h`): a cursor walks the grid; A starts a beam on a
  joint and lays it where the cursor is, then goes on from its end; B lets
  go, or undoes; L/R the material; START tests. Testing: L the speed, R the
  forces, the D-pad moves the view, A/B/START back. Menus: D-pad and A, B
  back, L/R change the place.

| Material | $/m | kg/m | Pulls / pushes | Longest |
|---|---|---|---|---|
| Road (*Calzada*) | 220 | 140 | 60 / 55 kN | 2.3 m |
| Wood | 110 | 40 | 48 / 38 kN | 2.9 m |
| Steel | 320 | 85 | 160 / 140 kN | 4.3 m |
| Cable (*Tirante*) | 140 | 12 | 130 kN / slack | 16 m |
| Hydraulic | 600 | 110 | 300 / 300 kN | 8.5 m |

A joint costs $40. A road may have a structural beam beside it on the same
two joints (drawn under the slab): that is how a deck chord is made
stronger.

## How it works

- **The physics** (`main/pu_phys.c`, no HAL; it runs in a thread of its
  own): the joints and the vehicles are particles, every beam a distance
  constraint solved by XPBD in 16 substeps of a 1/60 s step, with the
  compliance of its material (length / stiffness), so steel hardly gives
  and wood sags. The force of each beam is its multiplier over the
  substep squared; smoothed over a few milliseconds, past its limit pulled
  or pushed it breaks into two halves that keep hanging from their joints
  (and fall, splash and float). Cables only pull (slack ones hang in a
  curve), hydraulics ease to 55 % of their length while a boat comes and
  back after it. Joints and pieces collide with the banks and the rocks
  (polygons) and are slowed by the water. A vehicle is four particles (two
  wheels and the roof's corners) held by stiff constraints; the wheels
  roll on the road beams, their weight going into both joints by where
  they stand, and the motor pushes through the contact's friction towards
  its speed (less grip on snow). Wind is a gusty force on every beam's
  length and on the vehicles. Gravity comes in over 0.4 s so a bridge is
  not shocked by its own weight.
- **The levels** (`main/pu_levels.c`, `main/pu_terrain.c`): the gap, its
  banks' heights and depth, the water, rocks in the middle, extra anchors
  (cliff faces, towers), the materials offered, the vehicles in order (one
  may come from the right), a boat's mast and channel, snow, wind, and the
  budget and stars. `tools/pu_test.c` builds bridges from patterns (a deck
  of road beams, a Warren truss over or under it, deep in the middle or
  not, wood or steel chords and diagonals, chords beside the road, struts
  and cables to the other anchors, a hump for a mast, a hydraulic from a
  tower), tests the cheapest first until one crosses with no beam broken
  and none past 92 % of its limit, then takes beams out and turns steel to
  wood or cables while it still does. That cost is the three stars; two
  are 15 % more, the budget 35 % more.
- **The picture** (`main/pu_draw.c`, `main/pu_gfx.c`, no HAL): each place
  has its sky (a dithered gradient, sun or moon and stars, clouds), three
  ridges in parallax (rolling hills, mesas, the sea and a town, snowy
  peaks, plains with trees), water with its glints, banks of rock with a
  grain and strata under grass, sand, stone or snow, the roads on the
  banks (rails in the plains), pylons under anchors in the air. That is
  drawn into a background only when the camera moves. A frame copies the
  background into the box that changed and draws over it the beams
  (antialiased, each material textured: grain, I-beam flanges, an asphalt
  slab, sleepers and rails, a cylinder and its rod, bowing under heavy
  compression), the bolts, the vehicles (car, truck, bus, locomotive,
  wagons, spinning wheels), the boat (it comes from behind through the
  bridge's plane and on towards you), splinters, sparks, splashes, snow
  and wind. The worker draws into the canvas buffer not on screen, on both
  cores on the board; LVGL redraws only the box.
- **The sound** (`main/pu_snd.c`) is pulled by the system
  (`aos_hal_snd_open`, firmware 0.37): its thread keeps 50 ms queued and
  calls the app's fill() whatever the frames do, so a slow frame (the
  camera moving) does not break it. The voices are behind a lock of the
  app's, taken by fill() and by whoever plays a sound.

## Measured

In the simulator (the M2), 720x1280: a test runs at the timer's ~60 fps,
a frame of the box 0.6-1.0 ms, the whole landscape 11-30 ms; the physics
37-53 us a step on the small levels. `tools/pu_test.c` on one Mac core:
5-30 us a step on most levels, 145 us the worst (*El último puente*, a
train on a 30 m bridge, ~240 beams). Not measured on the board yet: at
Tanques' ratio (one board core is 60-75 Mac cores for this kind of work)
that is 0.3-2 ms a step and ~11 ms at worst, under the 16.7 ms of a step
on one core; the landscape ~1 s once, and a test frame is mostly LVGL
pushing the box of the canvas (half the screen on the big levels):
expect ~20-30 fps while testing and fewer while the camera moves.
The app holds 5.6 MB of PSRAM: two frames and the background (1.8 MB
each), two copies of the physics and 40 steps of undo.
