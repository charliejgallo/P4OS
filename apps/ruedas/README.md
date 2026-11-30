# Ruedas

A puzzle of wheels carrying coloured beads. Wheels touch or cross, and where
two tracks meet there is one slot that belongs to both: the bead sitting there
goes wherever either wheel takes it. That crossing is the only way a bead gets
from one wheel to another. The goal is every colour on its own wheel and a
pearl on every crossing.

Ported from AmoledOS's watch game (the same model, levels and solver) and
redrawn for the P4's 720x1280, upright or lying down.

![A level](../../docs/img/app-ruedas.jpg)

## Playing

Drag a wheel round and its beads follow the finger, lifted off the board; let
go and it settles on the nearest slot with a little overshoot and a clack. A
tap turns it one slot: clockwise on the right half of the wheel, anticlockwise
on the left. The header has the levels, undo and restart; below the board are
the moves made, the least possible and the stars it would earn now.

A move is one turn of one wheel by any amount; two turns of the same wheel in
a row are one move, and turning it back takes the move off. That is what the
solver counts, so three stars means as few turns as possible. Two stars a
little over it, one for solving it.

With a gamepad (or the phone as one, from the portal's Mando page): the D-pad
picks a wheel, A turns it clockwise and B the other way, L undoes, R
restarts, START goes to the levels. On the levels screen the D-pad walks the
tiles and A plays. The full row is in [docs/GAMEPAD.md](../../docs/GAMEPAD.md).

The menu's two switches: the sound, and a mark engraved on every colour's
beads (a ring, a square, a triangle, a diamond, a cross), so the colours can
be told apart without seeing them.

## 36 levels in nine layouts

| Levels | Layout | Wheels | Slots | Crossings | Least |
|---|---|---|---|---|---|
| 1-4 | **Par**: two wheels touching | 2 × 8 | 15 | 1 | 2-5 |
| 5-7 | **Triángulo**: three wheels, each touching the other two (new) | 3 × 6 | 15 | 3 | 3-5 |
| 8-11 | **Cruce**: two rings whose centres are a radius apart | 2 × 12 | 22 | 2 | 3-6 |
| 12-16 | **Ocho**: two racetracks sharing a straight | 2 × 12 | 21 | 3 | 3-7 |
| 17-20 | **Cadena**: three wheels in an arch | 3 × 8 | 22 | 2 | 4-7 |
| 21-24 | **Ronda**: four wheels in a ring, each touching two (new) | 4 × 8 | 28 | 4 | 5-8 |
| 25-28 | **Flor**: a big wheel with three small ones round it | 9 + 3 × 6 | 24 | 3 | 5-8 |
| 29-32 | **Trébol**: three rings over each other | 3 × 12 | 30 | 6 | 5-8 |
| 33-36 | **Cruz**: a wheel with one on each side | 5 × 8 | 36 | 4 | 5-8 |

The 24 of the watch are all here; the twelve new ones are Triángulo and Ronda
and a harder last level for Cruce, Ocho, Cadena, Flor and Trébol. A level is a
layout and a scramble written as turns (`"a3b5a1"`: wheel `a` three slots
clockwise, then `b` five...), played from the solved state, so every level is
solvable by construction. The least number of moves is not the scramble's
length: `tools/rd_harness.c` finds it with a two-sided breadth-first search
and checks it against the number written in `main/rd_levels.c`.

```bash
cd apps/ruedas/tools
cc -O2 -I../main rd_harness.c ../main/rd_model.c ../main/rd_levels.c \
   ../main/rd_art.c -lm -o /tmp/rdh
/tmp/rdh verify                    # every level: solvable, least as written
/tmp/rdh geom                      # every layout: slots, crossings, clearances
/tmp/rdh gen RONDA 7 3 42          # three Ronda scrambles whose least is 7
/tmp/rdh solve Par b5a6b3a2        # least moves for one scramble
/tmp/rdh ppm 18 /tmp/b.ppm 720 1280 0.5   # level 18 as the app draws it,
                                          # its first wheel half a slot on
```

The model works in the watch's design units (a 368x448 screen); the app
scales a copy of the geometry to fit the board (`rd_art_fit`), about twice
the size, so the rules, the levels and the solver did not change.

## How it is drawn

**The board is one canvas the size of the screen, RGB565, in PSRAM.** The
wood (planks of oak, cherry or walnut with their grain, in a rounded walnut
frame on a dark table) depends only on the orientation and the kind of wood,
so it is painted once and kept in a second buffer. A level copies it and
carves its tracks in: each groove with a brass or steel lip on both sides, the
wheel's colour along the inside, a socket at every slot, a raised brass ring
round every crossing, and where a wheel's middle is free, a plate of turned
wood or concentric brushed steel (the same all the way round, so it never has
to turn). The painting runs on the HAL's worker with half the rows on each
core (`aos_hal_worker_split`) while a curtain hides the board; the log says
how long it took (`[ruedas] level N (...): board painted in X ms`).

**Over it, lv_image objects:** the spokes of every round wheel with a free
middle (engraved lines and a pin per slot, turned with the wheel by
`lv_image_set_rotation`), the knob with the wheel's colour inlaid, and one
bead per slot. The beads are glass spheres lit from the upper left, with the
light that went through them glowing on the far side and their shadow in the
sprite; a wheel in hand switches its beads to a second set whose shadow is
further and softer, so they rise off the board. Turning a wheel moves its
beads and its spokes and nothing else, so LVGL repaints only there.

**The win:** every wheel goes once round in turn (a whole lap leaves every
bead where it was), the beads hop off their tracks in a wave, and the results
slide up with the stars popping in one by one over falling confetti.

**The sound** is synthesised (`rd_snd.c`, the voices of Parejas and Caños):
a knock for every slot a bead passes, a clack when a wheel settles, a glassy
ring when a pearl lands on a crossing, a marimba run for the win. It is
mixed on a thread of its own that keeps 60 ms in the stream, not on the
frame timer: on the board a slow frame of the results used to leave the
speaker without samples and cut the fanfare. The game hands it sounds
through a small queue, so the voices need no lock.

The results set each property only when its value changes and nothing once
they have settled: a style set invalidates the whole object, and the dim
covers the screen. The panel has no shadow, for the same reason.

## Simulator switches

Only in the simulator (`AOS_SIM_BUILTIN`):

| Variable | What it does |
|---|---|
| `RUEDAS_LEVEL=N` | opens level N straight away |
| `RUEDAS_TURN=h` | ... with its first wheel held h hundredths of a slot round, lifted |
| `RUEDAS_WIN=1` | ... and solves it by playing the scramble backwards |
| `RUEDAS_PLAY=c4a1b3c1d3` | ... and plays those turns (a solution, for a picture of three stars; that one solves level 25) |
| `RUEDAS_ALL=1` | every level open |
| `RUEDAS_STARS=N` | the first N levels solved, with stars from a pattern |

Stars are kept two bits a level in `ruedas_s0..2`, the best number of moves a
byte a level in `ruedas_b0..9`; a level opens when the one before it has any.

## Worth measuring on the board

- How long a level takes to paint (the log line above), with and without the
  wood; on the Mac it is 50-60 ms for both on one core.
- Frames per second while dragging Cruz (five wheels, 36 beads), and the game
  work the log gives every five seconds.
- The win, from the laps to the last star: `[ruedas] win: N frames in X ms,
  worst gap between frames Y ms` (in the simulator about 60 fps, 20-26 ms at
  worst).
