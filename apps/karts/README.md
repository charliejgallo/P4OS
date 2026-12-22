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
  and the haze are in the table that turns it into a colour, chosen every 8
  pixels: shading and fog cost no arithmetic a pixel. The ground's table has
  one axis more, from sand to grass to rock, so the materials meet along the
  grain of the texture and not along a triangle's edge. Every texture is made
  by code.
- **The karts and the characters** (`kt_mesh.c`) are smooth shaded meshes
  built by code once, in parts (body, wheels, driver, head) that move apart.

## The budget, for 30 frames a second

A frame has 33 ms. Everything in this table is an **estimate**, from what the
board did in other apps: none of it is measured, and the Mac's times say
nothing about it.

| At 640 x 360, both cores | ms | From |
|---|---|---|
| Vertices and triangles (4 to 5 thousand vertices, 2 to 3 thousand triangles) | 2-4 | Visor 3D, measured: 103 000 triangles in 16 ms of vertices and 49 of triangles |
| The pixels of the world and the karts (230 000, a third covered twice) | 10-15 | 25 to 30 cycles a pixel, a guess |
| The sky, the effects, the instruments | 2-4 | Explorador's over pass, measured: 4.3 at 426 x 240 |
| The race, the rivals | under 1 | Explorador's step |
| **A frame** | **15-24** | |
| The PPA putting it on the panel, beside it | 19-23 | measured in three games at 640 x 360 |

So the PPA would be the limit, near 40 a second, and there would be 10 ms to
be wrong by. If the board says otherwise there is 426 x 240 (0.44 of the
pixels, 12-13 ms of PPA), and the vector unit for the runs of one colour and
the clearing, which this version leaves alone.

**The split screen** has two views of 640 x 180, one over the other: the same
pixels, twice the vertices and triangles. Estimated 3 to 5 ms more.

**PSRAM**, estimated before the first build (what it came to is under
"Measured"):

| | MB |
|---|---|
| Three frames of 640 x 360 | 1.4 |
| The circuit and its world, in polygons, with its levels and lists | 0.8 |
| Textures and their tables | 1.0 |
| The frame's list of triangles | 0.5 |
| Words, meshes, the rest | 0.4 |
| **Racing** | **4** |
| The menus' canvas, not while racing | 1.8 |

The other three hold 8 to 12 MB. No internal RAM is asked for: the strips'
depth in it is one of the bench's modes, to know what it would be worth.
