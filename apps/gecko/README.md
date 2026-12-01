# Gecko (`apps/gecko`, `demo.gecko`)

An endless runner in the manner of the temple runners: a gecko sprints down
a stone causeway high over the jungle, a lost temple, the desert and a
glacier, seen from just behind and above. Three lanes, logs to jump, beams
to duck under, gaps, coins and right-angle corners. The speed keeps rising;
the distance is the score.

| | | | |
|---|---|---|---|
| <img src="../../docs/img/app-gecko.jpg" width="180"><br>The jungle: a corner ahead. | <img src="../../docs/img/app-gecko-glacier.jpg" width="180"><br>The glacier, new on the P4. | <img src="../../docs/img/app-gecko-temple.jpg" width="180"><br>The temple at dusk: ducking under a beam. | <img src="../../docs/img/land-gecko.jpg" width="320"><br>The desert, lying down. |

This is the AmoledOS watch game (`ESP32S3_AmoledOS/apps/gecko`) on the P4's
5" screen, upright and lying down. The world, the gecko's run and the
renderer are the watch's; what changed is below.

## Playing

- **Swipe left or right** to change lane, **up** to jump, **down** to duck.
- **Corners**: the causeway ends in an L or a T. Swipe the way the path
  goes while the gecko is on the corner (the watch also turned with a twist
  of the wrist; the P4 has no IMU). Miss it and the gecko runs off the edge.
- **Pause**: the top-left corner, the system's back, or the BOOT button.
- **Gamepad** (`aos_pad.h`, the phone's Pad page too): left/right on the
  D-pad, the stick or L/R change lane and turn, up or A jumps, down or B
  ducks, START pauses. On the panels the D-pad walks the buttons, A
  presses, B goes back, START runs again.
- **Keyboard**: the arrows or WASD, space to jump, P or Esc to pause.
- **The start**: every world reached once can be where the next run starts
  (*Salida* in the menu). The score counts from there.
- **Records**: the best distance, the coins and the five best runs.
- **Settings**: four skins, sound and music.

## How it draws on the P4

The watch drew a 368 x 448 frame on one 240 MHz core. The P4 draws
**360 x 640 upright or 640 x 360 lying down** (the same pixels: the three
frame buffers serve both) and the PPA scales it twice onto the 720 x 1280
screen, bilinear, into the panel's free buffer, which is then flipped to
(`aos_hal_display_blit_into_fit` + `aos_hal_display_flip`, Planeo's way).
Two frame buffers do: the PPA copies a frame out at once.

- **The world, live**: the causeway is a real floor plan (a toroidal cell
  map), the floor two planes drawn as Mode 7 draws them (the causeway's
  top and the ground far below), the causeway's sides column by column.
  The camera turns 90 degrees round each corner.
- **Blender for the rest**: the gecko (54 frames in nine cycles, a lighting
  pass and a region pass, coloured per skin as drawn), the obstacles, the
  scenery, the coins and the horizon all round, now rendered at **twice the
  watch's size** (`--scale 2`). The gecko comes at F = 600 and is drawn
  from a box-filtered half-size copy upright (F = 300).
- **Both cores**: the worker (core 0) steps the game and prepares the
  frame once (the draw list, the gecko's frame decoded); then
  `aos_hal_worker_split` has each core draw every other band of 32 rows,
  each with its own mask and scratch.
- **The floor near the camera** is sampled at every pixel (closer than
  8 m); further away once every two pixels, as on the watch.
- **Lying down** the camera stands a little higher and further back
  (2.6 m up, 4.6 m behind, F = 330) so the wider frame keeps the causeway
  ahead in view. The screen can turn in the middle of a run: it pauses and
  the worker takes the new frame before the next.

### Speed

The log says every 5 s what a frame costs (`/api/log` on the board):

```
gecko: 31.0 fps 360x640, frame 24.1 ms (core 0: step 40 prep 120 sky 700 wall 500 floor 9000 sprite 6000 hud 400 us), present 12.0 ms, jungle
```

(the numbers above are the format, not a measure). Not measured on the
board yet. The bench (`tools/bench.c`, `tools/estimate.sh`) counts the
instructions of 300 frames of the bot in each world against Visor 3D's
renders, whose time on one board core is known:

| | jungle | temple | desert | glacier |
| --- | --- | --- | --- | --- |
| upright 360 x 640 | ~30 ms | ~29 ms | ~31 ms | ~31 ms |
| lying down 640 x 360 | ~33 ms | ~31 ms | ~32 ms | ~33 ms |

on two cores, so ~30-34 fps, with the PPA's scaling beside it on LVGL's
core. Timed instead of counted (with the Mac idle) the same bench says
~23 ms upright and ~18 ms lying down. In the simulator, where one core
draws both halves, it runs at the timer's 60-odd fps.

### Memory

The first version kept the four worlds in PSRAM, 11.8 MB of the 15.5 the
board had free when it opened, and ran out (the cell map asked for later
came back NULL and the worker read it). Now:

- **Only the gecko's world and the next are in memory.** A thread of the
  app's (`loader_fn`, below the worker) reads the next one from the card
  while the run goes on, and the worker takes it between frames; a world
  is let go once no run of the causeway is left in it, and the next is
  read only after that, so there are never three. A menu's run reads what
  it needs before it starts.
- **The art is smaller** where it did not show: the ground far below at
  the watch's 256, the horizon at 2048 x 96, obstacles and coins at 96 px
  a metre, the scenery at 12 (`pack_assets.py`).
- **Two frame buffers** instead of three; the cell map is taken when the
  app opens.

Measured in the simulator: ~3.8 MB when the app opens (two frames of
450 KB, the canvas under the panels 1.8 MB, the map, the HUD), the gecko
and the coins 1.7 MB, a world 1.4-1.8 MB; with two worlds read ~4.9 MB
over the opening, where the first version took 12.9. On the board that
should leave ~6-7 MB of the 15.5. The log says the PSRAM left after each
world is read or let go:

```
gecko: world temple read | psram 14959840 B free, internal ...
gecko: world glacier let go | psram 16547040 B free, internal ...
```

**Running out never hangs it**: every allocation of the game is checked
(PSRAM only, no fallback to internal RAM). Without memory for the pack's
table or the gecko the app says so; without its world the menu says so
and *Run* tries again; without the next world the run goes on, drawing
the causeway ahead with the textures of the gecko's, and the loader tries
again every 3 s. In the simulator `GK_FAIL_KB=<n>` makes the game's
allocations fail past n KB asked for, to try it (every case went clean
under AddressSanitizer).

## The pack

`gecko_p4.pak` (3.6 MB, one part) goes in `/apps` on the card next to
`gecko.so`; the Store installs it with the game (`"need": true`). Without
it the app says it is missing. It is not in git, nor are the renders.

```bash
# the renders (~5 min on an M2)
cd apps/gecko/tools/blender
/Applications/Blender.app/Contents/MacOS/Blender -b -P game_renders.py -- --out ../../assets/gecko
/Applications/Blender.app/Contents/MacOS/Blender -b -P worlds.py -- --out ../../assets/world
cd ../../../..
# the pack
python3 apps/gecko/tools/pack_assets.py        # -> apps/gecko/build/gecko_p4.pak
```

| | Watch | P4 |
| --- | --- | --- |
| The gecko | 368 x 448 canvas, F = 300 | 736 x 896, F = 600 (`--scale 2`) |
| Obstacles, coins | 64 px a metre | rendered at 128, packed at 96 |
| Scenery | 9 px a metre | rendered at 18, packed at 12 |
| Horizon | 1536 x 72 | rendered 3072 x 144, packed 2048 x 96 |
| Causeway textures | 128 a 1.2 m tile (renders halved) | 256 (as rendered), six mips |
| Ground below | 256 a 9.6 m tile | 256 |
| Worlds | jungle, temple, desert | and the glacier: frosted slabs, a snowfield cut by crevasses, giant firs and seracs, ice boulders, icicles under the beams, crystal clusters, snowy peaks |
| Pack | 1.2 MB | 3.6 MB |

## The sound

Synthesised as it plays (`gk_snd.c`) and pulled by the system's sound
thread (`aos_hal_snd_open`, firmware 0.37), which keeps 50 ms queued
whatever the frames do, so a slow frame no longer breaks it; the voices
are under a lock of the app's, and the stream closes while the app is in
the background. The steps and the
wind of the run, the cues (a coin climbs a scale when they come in a row,
the jump, the duck, a lane, a corner, the crash, the fall, a record, a new
world) and a little tune of the app's own for each world, four bars made
from the world's seed and played by its instrument: a marimba in the
jungle, plucked strings in the temple and the desert, bells on the glacier,
with a bass and drums, the tempo following the gecko's speed. The
simulator's speaker does not sound.

## Files

| File | What |
| --- | --- |
| `main/gecko.c` | the app: the worker and its jobs, the frame on both cores, putting it on the screen, touch, the pad and the keyboard, the panels for either orientation, the records |
| `main/gk_world.c` | the generator: runs, corners, gaps, obstacles, coins and scenery ahead (the watch's) |
| `main/gk_game.c` | the gecko, the camera, the score; a bot (the watch's) |
| `main/gk_render.c` | the frame, by bands: sky, walls, floor, sprites; the view (`gk_render_view`) |
| `main/gk_tex.c` | the worlds from the pack |
| `main/gk_art.c` | the gecko from the pack, decoded once a frame before the bands, and its half-size copy |
| `main/gk_hud.c` | distance, coins, the banners, in the frame |
| `main/gk_gfx.c`, `gk_pak.c` | pixels and the pack (the watch's) |
| `main/gk_snd.c` | the sound and the music |
| `tools/blender/` | the watch's Blender scripts with `--scale`, and the glacier |
| `tools/pack_assets.py` | the pack |
| `tools/bench.c`, `tools/estimate.sh` | the bench on the Mac |

## Development

- Simulator: `GK_AUTO=1` the bot runs straight away, `GK_SEED=n` the same
  path, `GK_WORLD=0..3` start in that world, `GK_PLAY=1` straight into a
  run, `GK_SCREEN=records|settings`, `GK_TRACE=1` every input and event,
  `GK_FAIL_KB=n` allocations fail past n KB, `GK_SNDTAP=<file>` the sound.
  It reads `sim/sim_fs/apps/gecko_p4.pak` (copy it there).
- On the board, `gecko_dev.txt` with the word `auto` in the app's data
  folder has the bot run, to measure without hands.

## Preferences

`gk_best` (metres), `gk_coins`, `gk_far` (the furthest point reached, which
opens the worlds), `gk_start` (the world a run starts in), `gk_sfx`,
`gk_music`, `gk_skin`, and the five best runs `gk_td0..4` (metres),
`gk_tc0..4` (coins), `gk_tw0..4` (the world it ended in).
