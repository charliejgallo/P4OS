# Planeo (`apps/vuelo`, `demo.vuelo`)

A small plane over 3D worlds the board draws live: islands, canyons, snow,
a volcano and a city. Each world has three missions (rings against the
clock, a race against a rival plane, package deliveries); there is free
flight too, with any open world at any hour. Stars open the next worlds,
and each mission keeps its record. Lying down only.

![Planeo](../../docs/img/app-vuelo.jpg)

No pack: every world is made from a seed when it is entered, and the plane
is made of triangles by code.

## How it draws

- **The world** (`vu_world.c`): a height map of 1024 x 1024 texels of 2 m
  that tiles (the flight never meets an edge), with five smaller levels for
  what is far away. A texel is 32 bits: the colour in RGB565, already lit
  by the sun of the world's hour (with the shadows the hills cast and a
  little darkness in the hollows), the height in sixteenths of a metre, and
  whether it is water. Trees and buildings are part of the heights. The
  map is kept in tiles of 8 x 8 texels, so the samples of one line of the
  renderer stay close in memory whichever way it looks.
- **The ground** (`vu_render.c`): columns in the "voxel space" way. Lines of
  equal depth are marched from near to far, all the columns at once, and
  each sample's height is drawn from where its column was left up to it.
  Fog, water that takes the sky's colour with distance and ripples near,
  and a darker colour where a sample rose a lot (cliffs, walls).
- **The sky**: a gradient, a cloud deck that is a ceiling at a fixed height
  (linear along each row), the sun's glow, the stars at night.
- **Looking up or down** moves the horizon. **The bank** turns the whole
  picture: the upright picture is drawn as big as the turned frame needs,
  and the output samples it.
- **Over it**: the rings and the columns of light (`vu_marks.c`), the plane
  and the rival (`vu_plane.c`: ~150 triangles, flat shaded, sorted, with a
  shadow on the ground and the propeller's blur), the instruments
  (`vu_hud.c`; the words rendered by LVGL into masks in the language of the
  moment, `vu_text.c`).
- **Both cores**: every pass is split in two with `aos_hal_worker_split`.
  The ground and the sky take half of the columns each, and the turn and
  everything drawn over it take half of the rows each.
- **On the panel**: the frame is small (426 x 240 at the normal quality).
  From LVGL's timer, the PPA scales it into the panel's free buffer and the
  app flips to it (`aos_hal_display_blit_into_fit` + `flip`), while the
  worker already draws the next. The menus are LVGL over a still frame in
  a canvas. The simulator has no panel to flip to, so its frames go
  through the canvas.

## Measured on the board

Measured on 2026-11-23, before the map's tiles, flying with the
autopilot. The log has a line every 5 s:

| Frame | fps | A frame on both cores |
| --- | --- | --- |
| 320 x 180 | 20-36 | |
| 426 x 240 | 37 straight, 17-34 turning (25-32 most of the time) | 27-59 ms; the PPA 12-14 ms beside it |
| 512 x 288 | 14-15 | 67-75 ms |
| 640 x 360 | 11-12 | 82-89 ms |

Again on 2026-11-24, with the map's tiles, the cheaper noise and fewer
far lines (367 instead of 461), in free flight with the autopilot:
426 x 240 at 26-34 fps (about 30), a frame 29-38 ms (the ground and sky
21-29), the PPA 12-13 ms beside it; a world made in 4.0 s (the heights
2.3). The drops with the heading are gone. What costs now is filling the
columns of the upright picture, which is in PSRAM and written down its
columns: each pixel is another cache line. The next step is to keep it
by columns.

The spread at 426 x 240 came from the heading: a line looking north or
south took every sample from another row of the map. The tiles are the
fix, still to be measured. Making a world took 5.3-6.6 s, before the
cheaper noise. PSRAM in flight is ~8 MB, with ~11.5 MB at the peak while
a world is made.

```
vuelo: 30.6 fps 426x240 (drawn 153, upright 144 kpx), frame 32.7 ms (ground+sky 24.7, turn+over 4.7, hud 2.4), present 12.6 ms, 214 k samples, 461 lines, ...
```

**Explorador's engine work, brought here (2026-12-22).** On the board, the
mean of the five worlds with the word `bench` (below), a frame on both
cores:

| Frame | Before | Now |
| --- | --- | --- |
| 426 x 240, nearly level | 28.8 ms | 21.9 ms |
| 426 x 240, turning all the way round | 36.7 ms | 27.5 ms |
| 640 x 360, nearly level | 35.2 ms | 25.6 ms |
| 640 x 360, turning all the way round | 56.0 ms | 38.5 ms |

"Before" is the same build with the old way of drawing the world, which at
640 x 360 has its columns in pairs already: with every column the new one
takes 44.7 ms turning. Free flight by itself: 29-38 fps at 426 x 240 and
22-27 at 640 x 360, where it was 11-12 (the PPA 13 and 23 ms, beside it).

- A texel seen by several columns in a row is read from the map and worked
  out once (`VR_RUNS`; `apps/rover/README.md`, "What a texel costs"): 37 to
  42 thousand map reads a frame, where they were 83 to 155. A column (or a
  whole line) that the world's highest thing could not show in is left
  alone, and so are the clouds that several pixels share.
- **Only what the turned frame shows** of the upright picture (`VR_SEEN`):
  with the wings banked the picture is drawn bigger than the frame, and its
  corners were drawn and never seen, near half of it at 45 degrees. Level,
  it is drawn in its place, with nothing to copy.
- The planes' and the rings' triangles are made on one core while the other
  is already at the ground (`VR_BESIDE`), the cores' share is balanced each
  frame (it was half and half). The columns' heights in internal RAM
  gained nothing on the board, and were taken out.
- **The turn goes in blocks** of 32 x 32 pixels (`VR_BLOCKS`): a row of a
  steeply banked frame crosses hundreds of rows of the upright picture,
  each another line of the cache. At 640 x 360, turned all the way round,
  the turn and what is drawn over it went from 23.8 ms to 16.2; in a gentle
  bank, and at 426 x 240, it is about the same.
- The instruments are drawn by both cores, each in its rows; the words keep
  their dark edge made once, as Corsario's.
- The picture is the same to the bit, wings level or turned all the way
  round, but for that edge of the words, a shade lighter or darker.
- The fine quality is **640 x 360** (it was 512 x 288), exactly half the
  screen each way. The ground and the clouds take their columns in pairs;
  the planes, the rings and the instruments have every pixel. The frames and
  the upright picture take 0.8 MB more of PSRAM, whatever the quality.
- The words' masks are made only at the sizes they are drawn in: 0.5 MB
  less at the fine quality. The game holds 12 MB there while a world is
  made, and 8.4 in flight.

## Controls

- **Fingers**: a stick under the left thumb (where it lands), the throttle on
  the right edge, the pedals (the rudder: the nose sideways without banking)
  along the bottom right, pause and camera in the top corners.
- **Gamepad** (`aos_pad.h`): the left stick or the d-pad steers, A and B are
  the throttle, L and R the pedals (both together change the camera), START
  pauses. In the menus the d-pad walks the buttons, A presses, B goes back.
- **Keyboard**: the arrows steer, W and S are the throttle, A and D the
  pedals, C changes the camera, P pauses.
- The board's button pauses.

## Development

- In the simulator (`sim/build-vuelo`):
  - `VU_MISSION=0..14` goes straight into a mission;
  - `VU_FREE=<world*10+hour>` goes into a free flight;
  - `VU_AUTO=1` flies by itself (deliveries complete; rings sometimes
    need a second lap);
  - `VU_STARS=n` gives the first n missions three stars, not kept.
- On the board, a file `planeo_dev.txt` with the word `auto` in the app's
  data folder (`PUT /api/fs/put` from the portal) does the same, to measure
  without hands: free flight wanders, missions fly to the next target.
- With the word `bench` in it (`VU_BENCH=1` in the simulator) the first
  mission of each world is flown with a fixed step and 24 frames are timed
  in each mode of the engine (`vr_mode`), the old one first; the log gives
  the times and a sum of the pixels, which must not change from one mode to
  another. `640` beside it (`VU_640=1`) asks for frames of 640 x 360,
  `roll 17` (`VU_ROLL=17`) turns the camera that many degrees more at each
  frame, and `VU_DUMP=folder` keeps some of them, raw.
- `tools/bench.c`, compiled as its header says, makes every world on the
  Mac, flies it with the autopilot, saves pictures and times frames next to
  Visor 3D's rasteriser. Its times on the board are known, so the Mac's
  numbers can be turned into the board's (the same calibration as Tanques').
- The log line every 5 s also lists what LVGL redraws over the flipped
  frames, if anything. A user once saw two patches of the root's colour
  flicker, and they did not come back after reinstalling.
