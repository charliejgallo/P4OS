# Billar

Pool and three-cushion billiards in 3D, upright: 8-ball, 9-ball and
three cushions against the board (four levels) or two on the same screen,
free practice with all fifteen balls and eleven set-up shots. The camera
turns round the table, comes nearer, goes behind the cue ball or looks
from above.

Nothing comes in a pack: the table, the room and the lamp's light are a
mesh the app builds and draws itself, the balls are traced per pixel,
their numbers come from the theme's font, and the sounds are made when it
opens. `billar.so` (96 KB) is all there is.

```bash
# the simulator
cmake -S sim -B sim/build-billar -DCMAKE_BUILD_TYPE=Release -DP4OS_SIM_APPS="hello_app;billar"
cmake --build sim/build-billar -j8
cd sim && P4_SIM_SCRIPT="wait 1500; open demo.billar" ./build-billar/p4os_sim

# the .so
tools/build_apps.sh billar                    # apps/billar/build/billar.so

# on the Mac, no screen: the physics, whole games of the board against itself, a frame
S=/tmp/billar; mkdir -p $S
cc -O2 -DBI_HOST -I apps/billar/main -o $S/pt apps/billar/tools/phys_test.c apps/billar/main/bi_phys.c -lm
cc -O2 -DBI_HOST -I apps/billar/main -o $S/bh apps/billar/tools/harness.c \
   apps/billar/main/bi_phys.c apps/billar/main/bi_game.c apps/billar/main/bi_ai.c -lm
cc -O2 -DBI_HOST -I apps/billar/main -o $S/rt apps/billar/tools/render_test.c \
   apps/billar/main/bi_render.c apps/billar/main/bi_mesh.c apps/billar/main/bi_phys.c apps/billar/main/bi_game.c -lm
$S/pt                       # a cut, stun / draw / follow, side off a cushion, the break...
$S/bh 0 3 0 12              # 8-ball, level 3 against level 0, 12 games (1: 9-ball, 2: three cushions)
$S/rt $S/a.ppm 0 1.16 2.89  # a frame (yaw, pitch, distance) and what it cost
```

## Playing

- **Aiming:** a finger on the table aims the shot from the cue ball towards
  the cloth under it, and follows it while it moves. The ridged wheel on
  the left turns the aim a little at a time. The guide line (short, long or
  none, in Settings or the pause) goes to the ghost ball where the cue ball
  would touch the first ball, red when that ball is not a legal first, and
  shows where the object ball goes; the long one shows the cue ball's
  tangent too.
- **Strength:** the slot on the right is the cue: a finger in it pulls the
  cue back as far as it goes down (the cue on the table goes back with it),
  and letting go shoots. Back up to the top and let go, and nothing
  happens.
- **Spin:** the white ball on the bottom left is the cue ball's face:
  touching it puts the tip there. Top is follow, bottom draw, the sides side
  spin (it changes the angle off a cushion and pushes the ball a little off
  the line). A double tap centres it.
- **Ball in hand:** a finger on the cue ball carries it (behind the head
  string on the break).
- **The camera:** two fingers turn it round the table (sideways), tilt it
  (up and down) and bring it nearer (pinch). *Arriba* looks from above
  (*3D* goes back), *Detrás* puts it behind the cue ball, following the
  aim. During a shot a tap on the table runs the balls three times as fast.
- **Pause:** the round button on the top left, the system's back, or the
  BOOT button: go on, start again (in a drill, the next or the previous
  shot), the guide line, the sound, the menu.
- **A gamepad** (`aos_pad.h`, any of them; the portal's *Mando* page makes
  a phone one): left and right or the stick turn the aim (a quarter of a
  degree a press, more while held), up and down a little; A held pulls the
  cue back and letting go shoots; B held with the directions moves the tip;
  L and R turn the camera, both at once the view from above; with the ball
  in hand the directions carry it and A sets it down (B lifts it again);
  START pauses; during a shot A hurries the balls. In the menus, the d-pad
  and A, B back, START plays from the game's screen.

## The games

| Game | Rules |
|---|---|
| Bola 8 | open table after the break; the first ball pocketed legally after it gives the shooter their group (solids 1-7, stripes 9-15); a foul (the cue ball in, nothing touched, a ball not one's own first, with the table open the 8 first, no ball to a cushion after the contact) gives the other the ball in hand anywhere; the 8 last: pocketed legally once the group is cleared it wins, before or on a foul it loses; on the break it goes back to its spot |
| Bola 9 | the lowest ball on the table first, always; whatever falls on a legal shot counts and the shooter plays on; the 9 pocketed legally wins (on the break, in a combination); on a foul it goes back to its spot; three fouls in a row lose |
| Tres bandas | carom table (2.84 x 1.42 m, no pockets); white for player 1, yellow for player 2, and the red; a point is one's ball touching both others with three cushions or more before the second; a point plays again; to 10, 15 or 25; the panel at the end says the innings and the best run |
| Práctica | the fifteen balls with no rules (a new rack when they are all in), or a set-up shot: straight, a 30 degree cut, a thin cut, stop, draw, follow, a bank, a combination, snookered (off a cushion), and two three-cushion ones. Each says what is asked, counts the tries and the good ones, and sets itself up again |

Against the board, four levels: *Principiante*, *Aficionado*, *Bueno*,
*Experto*. Tables: oak, walnut, mahogany and black wood; green, blue,
burgundy, grey and teal cloth.

## How it works

- **The physics** (`main/bi_phys.c`, no HAL): the table seen from above in
  metres (pool 2.54 x 1.27 m, balls of 57.15 mm; carom 2.84 x 1.42, 61.5 mm),
  in steps of 0.5 ms. Each ball has a velocity and an angular velocity in
  3D: while the contact point slips it slides, the cloth's friction (0.2)
  pulling it towards rolling; rolling, a resistance of 0.011; the spin
  about the vertical decays on its own. That is what makes draw come back,
  follow run on and a stun stop. Balls meet as impulses with restitution
  0.95 and a little friction (throw, and spin handed across); cushions at
  their nose's height, above the ball's centre, with the rubber's
  restitution (0.76, carom 0.84) and friction, so side spin changes the
  angle and a rolling ball leaves a cushion with less topspin. The cushions
  are their noses and their jaws as segments, so a ball can rattle in a
  pocket's mouth; it falls when its centre goes over the hole. Strength to
  speed: 0.15 to 8 m/s (carom 7), on a curve that leaves room for soft
  shots. `tools/phys_test.c` checks a cut into the corner, stun, draw and
  follow, a cushion with and without side, how far each speed rolls, the
  break and a pocket's jaw.
- **The rules** (`main/bi_game.c`): what a shot did (the first ball the
  cue ball touched, the second, its cushions before it, a cushion after
  the contact, what fell and where) decides the foul, the turn, the ball in
  hand, the groups, the respots and the end. The set-up shots are built
  from the geometry (the ghost ball for a cut of so many degrees, the
  pocket's image across a cushion for the bank).
- **The board** (`main/bi_ai.c`): every legal ball into every pocket is a
  candidate if the cue ball's way to the ghost ball and the object ball's
  way to the pocket are clear and the cut is not too thin, rated by the cut
  and the distances, with the speed that takes the object ball past the
  pocket. *Principiante* plays the best rated; the others try the best 3,
  5 or 9 on a copy of the game with the same physics, with stun, follow,
  draw and two speeds, and keep the best result: the game won, the turn
  kept with an easy next shot (rated the same way), or, failing that, the
  hardest next shot for the other player. Ball in hand: straight behind a
  ghost ball. Nothing clear: a soft safety on a legal ball, or a kick off a
  cushion, tried. Three cushions: shots across each other ball's width
  with two or three sides and speeds are tried until each one's point is
  known (a try stops as soon as it is), and the chosen one has the most
  points among its neighbours, so a small error still scores. Then the
  level's hand: an error in the aim (1.3 degrees to 0.07), the speed and the
  tip. It thinks 12 ms a frame in the worker, so the picture keeps going,
  then turns its aim, pulls the cue back and shoots.
- **The picture** (`main/bi_render.c`, `main/bi_mesh.c`, no HAL): the room
  and the table are a mesh of about 3 000 triangles built from the
  physics' own geometry: a dense cloth (the cushions' shade on it reads),
  the cushions' tops, noses and jaws, the rails with a bevel and their
  sights, the pockets through the slate and the rail with their liners,
  the body, the legs and the floor. It is lit once per vertex by the lamp:
  three bulbs over the table under shades that throw the light down in a
  cone, so the cloth is brightest under them and the room fades to dark.
  It is rasterised in fixed point with a 16-bit depth buffer (1/z) and an
  ordered dither, the felt with a grain, into a background, on both cores
  (half the rows each), **only when the camera moves**. Over it, every
  frame, the things that move are composed in 16 x 16 tiles: the balls'
  soft shadows on the cloth (the screen mapped back onto the cloth's
  plane), the guide, the balls, traced per pixel as spheres (their own
  orientation turns the number in its circle and the stripe; Lambert and
  the three bulbs' highlights, the room above and the cloth's green from
  below; anti-aliased edges; depth-tested against the rails and each
  other), the cue (a turned shaft of maple, a ferrule, a joint, a dark butt
  with its wrap, as triangles), and the HUD. A tile is drawn again only
  when what is on it changed (a hash of its things, per buffer: the panel
  has three), straight into the panel's free buffer and flipped.
- **A moving camera** (easing to a view, two fingers, the view behind the
  cue ball following the aim) draws at half the pixels, composed over the
  background itself, and the PPA scales it up into the free buffer, with
  the HUD over it at full size; when the camera stops, one whole frame. If
  a half-size frame still takes over 45 ms, the moving camera goes to a
  quarter of the pixels, and back when that is quick.
- **The HUD** (`main/bi_hud.c`): its pieces (the top bar with the players,
  their groups as little balls or their points, whose turn and the ball
  on; the shot's message; the hint; the spin ball; the cue's slot; the
  wheel; the two camera buttons) are sprites LVGL draws on its own thread,
  through a canvas that is never shown, into ARGB buffers, again only when
  what they say changes. The balls' numbers are the theme's font drawn once
  into an atlas.
- **The sound** (`main/bi_audio.c`): made when the app opens: two balls (a
  bright click of three partials over a burst of noise, a softer kiss), a
  cushion (a dull knock), a pocket (the drop, rattles against the liner,
  the roll away), the cue's tip; eight voices at 16 kHz, each as loud as
  its impact. The system pulls the mix (`aos_hal_snd_open`, firmware 0.37):
  its thread keeps 50 ms queued whatever the frames do, and the voices are
  under a lock of the app's.
- **Saved:** the settings in the data folder (`billar_ajustes.txt`). A game
  in progress is not kept when the app closes.

## Measured

On the Mac (an M2, one core), `tools/render_test.c` and the simulator's
log:

| | Mac, one core |
|---|---|
| the background, whole (720 x 1280, ~2 800 triangles on the screen) | 5.5-6.5 ms |
| the background, half size | 1.9-2.1 ms |
| composing every tile (a camera that moved) | 1.0-1.3 ms |
| a frame with a ball rolling (~230 tiles) | 0.1 ms |
| a frame of a break (all moving) | 0.3-0.7 ms |
| the board thinking, pool (levels 1-3) | 3-11 ms a shot, 60 at most |
| the board thinking, three cushions (levels 0-3) | 11-67 ms a shot, 82 at most |

`tools/harness.c`, the board against itself (12 games of 8-ball a pair):
*Experto* beats *Principiante* 12-0, *Bueno* beats *Aficionado* 8-4, *Experto*
beats *Bueno* 8-4, *Aficionado* beats *Principiante* 12-0; a game of 8-ball
between two *Expertos* takes 19 shots, between two *Principiantes* 49 (with
15 fouls). Three cushions: *Principiante* scores about 0.13 a turn, *Experto*
about 0.5; 9-ball between *Expertos*, 16 shots.

**Expected on the board** (not measured yet): Hockey's tiles ran about 20
times slower there than on the Mac, Golf's 3D view about 35 times (on two
cores). By that, a frame of balls moving is 2-25 ms (the worker's 16 ms
timer: ~60 fps; the panel at 60 Hz while a game is on), the whole
background when the camera stops 110-200 ms once, a moving camera at half
size 9-15 fps (the quarter size then takes over: ~25-35 fps), the board's
thinking 0.1-0.4 s at pool and up to 1.5-3 s at three cushions on *Experto*
(plus the half second it always shows). PSRAM: about 10 MB while a game is
on (the background and its depth at three sizes 4.7 MB, the HUD's sprites
2.3, LVGL's canvas 1.8, the mesh and its triangles 1.0). The log says every
5 s:
`billar: 52.0 fps, a frame: sim 0.07 ms, board 0.06 ms, background 2.1 ms x11, draw 0.17 ms, 190 tiles, 10 half-size frames, flip 0, 10072 KB held`.

## Simulator switches

`BI_PLAY=<n>` starts a game at once (0 8-ball, 1 9-ball, 2 three
cushions, 3 a drill, 4 free practice), `BI_WHO=<n>` (0 against the board,
1 two players, 2 practice), `BI_DRILL=<n>`, `BI_LEVEL=<0..3>`,
`BI_DEMO=1` the board plays both sides, `BI_FAST=1` every shot three times
as fast, `BI_VIEW=<n>` (0 3D, 1 above, 2 behind), `BI_WOOD`, `BI_CLOTH`,
`BI_GUIDE=<0..2>`, `BI_LO=2` the moving camera always at a quarter;
for screenshots `BI_BREAK=<seed>` (the break played quietly, then player
1 aims), `BI_AIM=<degrees>`, `BI_SPIN=<-0.5..0.5>`, `BI_POWER=<0..1>` (the
cue held back).

## Pending

- The board: the frame rates above, the camera moving, the board's
  thinking at three cushions (it may want both cores), two fingers by hand.
- Keeping a game in progress when the app closes.
- Landscape (the camera's frame would only need the other aspect; the HUD
  is laid out upright).
- The lamp itself, seen in the low views.
