# Mila Kart (`apps/karts`, `demo.karts`)

Kart races with P4OS's own characters on circuits set in the worlds of its
own games, drawn live in 3D by the board. A cup, single races, a time trial
against one's own best run, and two people on a split screen. Lying down only.

The folder and the id say `karts`; the name on the screen is Mila Kart, after
the cat. It is a proper name and is not translated.

**Where it stands: the whole game, played on the board**: 20 frames a second
at 640 x 360 on the Bay (2026-12-24), where the first version gave 14.6. The
engine and the making of a circuit were made faster without touching the
picture. The other three circuits have not been measured with it.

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
- **What is behind is left before it is worked out.** For every 16 pixels of a
  strip's rows it is known which are covered and how near the farthest of
  them is. Things come nearest first, so a triangle, or a run of 16 pixels,
  behind all that is dropped with one comparison: of the 346 000 pixels of
  the world tried in a frame of the Bay, 166 000 are left.
- **Both cores take strips from one counter**, so neither waits for the
  other: no share to balance, and the core LVGL interrupts simply takes
  fewer.
- **What can be seen is known beforehand** (`kt_world.c`). The circuit is
  closed and the camera rides it, so it is cut in stretches of 12 m and each
  one has the list of pieces of the world visible from it, nearest first (the
  road before the ground it covers), each with its level of detail. A frame takes its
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

## How long a frame takes

The board's bench on the first version (commit 1ad4634c), the Bay, mean of 24
frames, and what the present one takes **in a model**: the board's own code
run on the Mac by an emulator that counts cycles and caches. The model was
set by the board's times of the first version, and gives them within 2 %.
**The board then said** (`f85e047a`, 2026-12-23, the Bay): 44.2 ms at
640 x 360, 27.4 at 426 x 240, and 61.3 and 40.2 split: the model's, within 3 %.

| The Bay | Board, first version | Model, first version | Model, now | Frames a second |
|---|---|---|---|---|
| 640 x 360 | 63.4 ms | 64.3 | **44.6** | 16 to 22 |
| 640 x 360 split | 86.6 | 87.7 | **62.9** | 12 to 16 |
| 426 x 240 | 39.0 | 39.7 | **28.1** | 26 to 36 |

At 640 x 360 the model says 40.2 for Óxido, 43.1 for Desguace and 46.0 for
Jardín (59.5, 63.8 and 67.3 before). Played by a person, the Bay gave 12.1 to
17.9 frames a second, mean 14.6; with the present version, over 110 s, 13.9
to 26.3, mean 20.1, its worst frame 114 ms.
Of the 44.6 ms, 1.2 are the scene, 9.6 the geometry and 33.8 the strips. The
PPA puts the frame on the panel in 22 ms, beside it and without being waited for.

**What was changed, and the picture was not.** 48 frames of each circuit,
whole and split, at both sizes, compared pixel by pixel with the first
version's: at 640 x 360 between 7 and 14 pixels of 230 400 differ in a frame
(88 in the worst), where the road and the ground are at the same depth and
now the road is drawn first. All the rest gives the same bits:

- what is behind is dropped by 16 pixels, by triangle and by thing (above);
- each corner of a mesh is worked out once, and its light only if a triangle
  that shows needs it; the meshes' triangles are three numbers, not three
  planes, so far less goes out to PSRAM and comes back;
- which strips and columns a triangle is in is kept apart, 6 bytes each, and
  a strip looks at that alone;
- two pixels are written at once; the sky, four;
- the instruments' numbers are only put in words in the strips they are in.

**25 a second at 640 x 360 is not reached** in the mean: it asks for 40 ms.
What is left to try without touching the picture gives under 1 ms each. Tried
and not worth it: strips of 8 rows, and the depth in internal RAM (62.8 ms
against 63.4 on the board), so none is asked for. What would reach it costs
picture, and is not done: 426 x 240, which is in the settings; haze and light
in longer steps; shorter distances of the levels of detail.

## How long a circuit takes to make

The first version took 13 to 18.5 s on the board: 7.6 to 12.4 in working out
what is seen and 4.7 to 5.2 in the textures. Now, in the model, **1.5 to 1.7 s**
(it gave 12 for the first one); on the board, 2.4 to 2.6 s.

- **What is seen comes with the app** (`kt_seen.c`, 21 KB for the four): the
  answer is always the same. It carries the counts of the world it was made
  for and the sums of its places and sizes; if the world made is another, the
  app works it out as before and the log says `NOT the one kept`. After a
  change of the land, a circuit, a prop or a level of detail:
  `tools/seen.sh`; `tools/seen.sh --check` says whether it is needed.
- **The textures are still made by code**, by both cores and with a quicker
  noise: the same texels. The search for each one's colour starts from its
  neighbour's.

Nothing is kept on the card, so there is nothing there to go stale.

**The split screen** has two views of 640 x 180, one over the other: nearly
the same pixels, 24 000 corners and 7 600 triangles, 13 500 in the worst
frame, with the four karts together. It is the case that most asks for the
small frame.

**The four circuits**, a frame at 640 x 360, from the bench (mean of 24):

| | Things drawn | Triangles | Most | Split: triangles, most |
|---|---|---|---|---|
| Bahía | 106 | 4 800 | 8 100 | 7 400, 12 700 |
| Óxido | 80 | 4 000 | 5 500 | 5 300, 6 900 |
| Desguace | 101 | 4 400 | 5 500 | 6 300, 8 600 |
| Jardín | 122 | 4 600 | 6 300 | 6 600, 10 000 |

None loses a triangle for lack of room in the list.

**PSRAM**, as the app counts it: 6.4 to 7.1 MB racing, and 1.8 more for the
menus' canvas, which the board lets go while it races; 8.9 at most (the
first version's peak on the board was 9.2). All of it goes back on closing.
No internal RAM is asked for.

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
| `bahia`, `oxido`, `desguace`, `jardin` | the circuit for any of those |

The bench races with a fixed step, so its frames are always the same: 24 of
them, one every 2.3 s of the race, at 640 and at 426, whole and split. From
each instant the frame is drawn in six ways and timed: the normal one; without
skipping what is behind (`no skipping`: every pixel is tried against the
depth); without the list of what is seen; far things first; all the detail;
and the normal one again, which says what the order does to the times. The log (`karts`) gives
for each the times, the counts, a sum of its pixels and how many differ from
the normal mode's. **None may differ**, but for these:

- *no list*: it draws what is on the list and then all the rest, so a pixel
  that differs is one the list lacked. It lacks 1 to 14 of 230 000, in slivers
  near the horizon. Up to 40 were missing while the list was made with coarser
  land than the picture's: a mesa's side came out fuller and hid its neighbour;
- *far first*: about 100, where two things are at the same depth;
- *all detail*: it is meant to show, and it does not fit the triangles' list
  (`lost` says how many).

While racing, the log says every 5 s the frames a second and what a frame
costs, by parts. `k px` are the world's pixels tried, without the meshes'.

In the simulator the same by environment: `KT_BENCH`, `KT_AUTO`, `KT_SPLIT`,
`KT_SIZE=426`, `KT_WORLD=0..3`; `KT_PILOT=1`, which drives for the player so
that a cup or a time trial can be run to the end; and `KT_THREADS=1` (a second
thread for the second core's half), `KT_SPEED=n`, `KT_DUMP=folder` with
`KT_DUMP_MODE=n` (the bench's frames, raw 565). `tools/look.c` draws any place of the circuit, or a
character on a turntable, without the simulator.

## Playing it

The kart goes by itself; the hands steer, slide, use and brake.

| | Slide | Use | Brake, reverse | Steer |
|---|---|---|---|---|
| Fingers | the orange button | the pink one | the grey one | left half of the screen |
| Gamepad | A or R | B | L | the stick or the cross |
| Keyboard | space | enter | down or shift | left, right |
| A second person at it | Q | E | S | A, D |

A slide heats the tyres: warm, hot, white. Letting go gives a push as long
as they were hot. The green strips push too.

The capsules hold one of four things, and whoever is behind gets the better
ones more often:

| | |
|---|---|
| Yarn | rolls along the road after whoever is ahead and ties them up; used while braking it goes behind |
| Tuna | a push |
| Hairballs | stay on the road behind, for whoever comes |
| Box | cardboard over the kart for 8 s: it takes one blow |

**Who drives** (`kc_ride` in `kt_models.c`): Mila turns best, the gecko minds
the grass least, Zyx picks up speed first and weighs least, Chatarra is the
fastest and the heaviest, Tommy is good at everything and best at nothing.
Four race; the one of the five left out changes from race to race.

**The circuits** (`kt_theme.c` for their colours and rules, `kt_track.c` for
the road, `kt_world.c` for what stands on them):

| | From | Laps | |
|---|---|---|---|
| Bahía | Corsario | 3 | a bridge, a tunnel, a jump, the sea |
| Óxido | Explorador | 2 | low gravity, mesas, crystals, a jump over a pit |
| Desguace | Chatarra | 2 | heaps, cranes, a giant pipe, a jump |
| Jardín | Mila | 2 | night, a pond, a log, a jump, mushrooms |

**The ways to play**: the cup (four races, points, a podium), a race on any
circuit, the time trial (nobody else and no capsules; the best run goes beside
as a drawing of wires), two people, and watching. Three difficulties. A lap is
50 to 73 s for the board's drivers.

Two people: a gamepad each, or one and the keyboard. The fingers have the
lower view when nobody else has it. A view without anybody is driven by the
board.

**What is kept**, in the app's data folder: `karts.sav` (best laps, best runs,
cups, last choices) and `karts_run<n>.bin`, the run to race against on each
circuit. Both carry a sum, and are written aside and renamed. A file that does
not add up is left out, and the game starts without it. The settings (picture,
frames a second, sound) are preferences.

**Sound** (`kt_snd.c`) is made by code: engines, tyres, bumps, cues. There is
no music.

## The files

| File | |
|---|---|
| `karts.c` | life cycle, the worker, frames to the panel, the hands, the ways to play, the bench |
| `kt_menu.c` | the screens |
| `kt_game.c` | the race: the karts, the rivals, the things, the camera, what goes in the picture |
| `kt_save.c` | what is kept |
| `kt_snd.c` | the sound |
| `kt_hud.c`, `kt_text.c` | the instruments and their words |
| `kt_theme.c` | the worlds: colours, gravity, laps |
| `kt_world.c` | the land, its pieces and props, what is seen from each stretch |
| `kt_seen.c` | the same, worked out: written by `tools/seen.sh` |
| `kt_track.c` | the circuits |
| `kt_models.c`, `kt_mesh.c` | characters, karts and props, and the shapes they are made of |
| `kt_render.c` | the 3D |
| `kt_tex.c` | textures, colours, the sky, the sea |
| `kt_mem.c` | PSRAM, counted |

## Tried, and not

In the simulator, with ASan and UBSan, without a finding: a whole cup, the
time trial twice, two views with a simulated gamepad, the pause and its
buttons, closing in the middle of a race and opening again, closing while a
circuit is being made and while changing from one to another. The bench on the
four circuits, with one thread and with two, gives the same pixels. The
board's own drivers finish on the four circuits at the three difficulties.

**On the board**, the first version: played on the Bay, the four circuits
driven by themselves, the bench; no crash, and the PSRAM back on closing.

The present version (2026-12-23 and 24): the bench and a race on the Bay, played by
hand, with no error in the log.

**Not tried on the board**: the present version on the other three circuits,
two real gamepads and a real keyboard. Whether the difficulties are fair to
a person, only playing says.
