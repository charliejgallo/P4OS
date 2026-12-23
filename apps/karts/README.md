# Karts (`apps/karts`, `demo.karts`)

Kart races with P4OS's own characters on circuits set in the worlds of its
own games, drawn live in 3D by the board. Against the board, or two people on
a split screen. Lying down only. "Karts" is a working name.

**Where it stands: the first sample**, made to choose the style and to
measure the engine. One circuit, four karts, one thing to throw, the split
screen as a draft. Nothing here has run on the board yet.

## How it draws, and why not in columns

Explorador, Corsario and Planeo draw their worlds in columns from a height
map of 2 m texels. A kart race asks for three things that way cannot give:

- **the road is the picture.** The eye is 2 m over it and a texel of the
  height map there is 130 pixels wide. A road needs a clean edge, a kerb, a
  line, at a metre from the wheels;
- **a height map has one height**: no bridge to pass under, no tunnel, no
  loop of the road over itself;
- its cost is reads scattered over 4 MB of PSRAM and columns written down the
  frame, a cache line a pixel, and the board said that memory is the limit
  (`apps/rover/README.md`, "What a texel costs").

So the world here is **polygons with textures**, drawn the way the board's
memory likes:

- **In bands** (`kt_render.c`). A frame is cut in strips of 16 rows and each
  is finished before the next: the world, the karts, the sky, the effects and
  the instruments. A strip's colour and depth are 40 KB at 640 across: they
  stay in the cache (64 KB and 256 KB) through every pass, and each pixel
  goes to PSRAM about once, by rows. The depth is one strip a core, used
  again and again, not a whole frame's.
- **Both cores take strips from one counter**, so neither waits for the
  other: no share to balance, and the core LVGL interrupts simply takes
  fewer.
- **What can be seen is known beforehand** (`kt_world.c`). The circuit is
  closed and the camera rides it, so it is cut in stretches of 12 m and, as
  the world is made, each one gets the list of pieces of the world visible
  from it, nearest first, each with its level of detail. A frame takes its
  stretch's list and drops what is outside the view. The list comes from
  drawing the world's pieces as numbers, small, in the four directions, from
  several points across each stretch: whatever left a pixel is on it.
- **Textures of 64 colours** (`kt_tex.c`). A texel is a byte, and the light
  and the haze are in the table that turns it into a colour, chosen every 8 to 16
  pixels: shading and fog cost no arithmetic a pixel. The ground's table has
  one axis more, from sand to grass to rock, so the materials meet along the
  grain of the texture and not along a triangle's edge. Every texture is made
  by code.
- **The karts and the characters** (`kt_mesh.c`) are smooth shaded meshes
  built by code once, in parts (body, wheels, driver, head) that move apart.

## The budget, for 30 frames a second

A frame has 33 ms. The **counts** are the sample's own, from its bench; the
**times** are estimates, from what the board did in other apps. None is
measured, and the Mac's times say nothing about it.

| At 640 x 360, both cores | ms | From |
|---|---|---|
| Vertices and triangles: 14 000 corners and 5 000 triangles drawn, 7 600 in the worst frame | 4-7 | Visor 3D, measured: 103 000 triangles in 16 ms of vertices and 49 of triangles |
| The pixels of the world and the karts: 416 000 tried for 230 000 on the screen (1.8 times) | 13-18 | 20 to 30 cycles a pixel, a guess |
| The sky, the sea, the effects, the instruments | 3-5 | Explorador's over pass, measured: 4.3 at 426 x 240 |
| The race, the rivals | under 1 | Explorador's step |
| **A frame** | **20-31** | |
| The PPA putting it on the panel, beside it | 19-23 | measured in three games at 640 x 360 |

The first design had counted 3 000 triangles and a third of the pixels
covered twice; the sample came to more of both, so the margin it had is
gone and 30 a second is tight. What there is to give, in order: 426 x 240
(0.44 of the pixels, 12-13 ms of PPA; it is in the settings), the distances
of the levels of detail, and the vector unit for the clearing and the runs
of one colour, which this version leaves alone.

**The split screen** has two views of 640 x 180, one over the other: nearly
the same pixels (473 000), 24 000 corners and 7 600 triangles, 13 500 in the
worst frame, with the four karts together. Estimated 5 to 8 ms more: it is
the case most likely to need the small frame.

**PSRAM**, as the app counts it: **6.6 MB racing** (the design said 4), and
1.8 more for the menus' canvas, which the board lets go while it races. The
three frames are 1.4, the list of triangles 1.5, the island with its levels
and lists 1.4; textures, meshes, words and the lists of what is drawn are the
rest. The other three games hold 8 to 12. No internal RAM is asked for: the
strips' depth in it is one of the bench's modes, to know what it would be
worth.

## Levels of detail

By what a thing measures on the screen, not by its metres: a lower frame or
the split screen's wider lens moves them by itself. A kart has three: all of
it (3 000 triangles) for the own one and those within 8 m, the same shapes
with half the sides and no cut edges, and 260 triangles from 24 m. The ground
has three, the props two.

## The bench

`karts_dev.txt` in the app's data folder, words in any order:

| Word | |
|---|---|
| `bench` | measures the engine as the app opens, then goes to the menu |
| `auto` | starts a race that the board drives by itself, again and again |
| `split` | with `auto`: of two views |
| `426`, `640` | with `auto`: the frame's width, whatever the settings say |

The bench races with a fixed step, so its frames are always the same: 24 of
them, one every 2.3 s of the race, at 640 and at 426, whole and split. From
each instant the frame is drawn in seven ways and timed: the normal one; in
two halves in place of strips; without the list of what is seen; far things
first; the strips' depth in internal RAM; all the detail; and the normal one
again, which says what the order does to the times. The log (`karts`) gives
for each the times, the counts, a sum of its pixels and how many differ from
the normal mode's. **None may differ**, but for these:

- *no list*: it draws what is on the list and then all the rest, so a pixel
  that differs is one the list lacked. It lacks 7 of 230 000, in slivers near
  the horizon;
- *far first*: about 100, where two things are at the same depth;
- *all detail*: it is meant to show, and it does not fit the triangles' list
  (`lost` says how many).

While racing, the log says every 5 s the frames a second and what a frame
costs, by parts.

In the simulator the same by environment: `KT_BENCH`, `KT_AUTO`, `KT_SPLIT`,
`KT_SIZE=426`; and `KT_THREADS=1` (a second thread for the second core's
half), `KT_SPEED=n`, `KT_DUMP=folder` with `KT_DUMP_MODE=n` (the bench's
frames, raw 565). `tools/look.c` draws any place of the circuit, or a
character on a turntable, without the simulator.

## Playing it

The kart goes by itself; the hands steer, slide, throw and brake.

| | Slide | Throw | Brake, reverse | Steer |
|---|---|---|---|---|
| Fingers | the orange button | the pink one | the grey one | left half of the screen |
| Gamepad | A or R | B | L | the stick or the cross |
| Keyboard | space | enter | down or shift | left, right |

A slide heats the tyres: warm, hot, white. Letting go gives a push as long
as they were hot. The yarn rolls along the road after whoever is ahead and
ties them up; thrown while braking it goes behind. The green strips push.

Two people: a gamepad each, or one and the keyboard. The fingers have the
lower view when nobody else has it. A view without anybody is driven by the
board.

## The files

| File | |
|---|---|
| `karts.c` | life cycle, the worker, frames to the panel, the hands, the bench |
| `kt_menu.c` | the screens |
| `kt_game.c` | the race: the karts, the rivals, the yarn, the camera, what goes in the picture |
| `kt_hud.c`, `kt_text.c` | the instruments and their words |
| `kt_world.c` | the island, its pieces and props, what is seen from each stretch |
| `kt_track.c` | the circuit |
| `kt_models.c`, `kt_mesh.c` | characters, karts and props, and the shapes they are made of |
| `kt_render.c` | the 3D |
| `kt_tex.c` | textures, colours, the sky, the sea |
| `kt_mem.c` | PSRAM, counted |

## Tried, and not

In the simulator, with ASan and UBSan: a race, the pause and its buttons,
the settings, two views, a simulated gamepad, closing in the middle of a race
and opening again, closing while the island is being made, and the whole
bench with two threads. They found a read outside the ground's tables, by a
triangle a hair wide; it is closed.

**Not tried**: anything on the board. How long the island takes to make there
(0.4 s on the Mac; a guess of 2 to 6), the frame's times, the PPA's path, two
real gamepads, a real keyboard.

**Not made yet**: sound, saving, choosing a character, the cup, the time
trial, more circuits, the shortcuts' signs, the translations.
