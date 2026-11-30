# CAUCE

A sliding puzzle in a wooden box, for P4OS. One square of the board is
empty. Every piece carries a stretch of groove: straight, a quarter bend, a
crossing, or nothing. The red entry, where a steel ball waits in its well,
and the blue exit, where it drops, are screwed down; so are the stone blocks
and the steel pieces, which have a groove of their own. Slide the wooden
pieces until the groove runs unbroken from the entry to the exit, and the
ball rolls along it into the hole. On the launcher it is **Cauce**
("Runnel" in English, "Rinne" in German).

It comes from the round watch's game of the same name (AmoledOS); the rules
and the first 24 levels are the same, everything drawn and heard is new.

![Level 22: the ball rolling round the bends of a cherry 5x5 board](../../docs/img/app-cauce.jpg)

```bash
# in the simulator
cmake -S sim -B sim/build-cauce -DP4OS_SIM_APPS="hello_app;cauce" && cmake --build sim/build-cauce -j8
P4_SIM_SCRIPT="wait 800; open demo.cauce" ./sim/build-cauce/p4os_sim

# the .so for the microSD
tools/build_apps.sh cauce                        # apps/cauce/build/cauce.so
```

Nothing to install besides the `.so`: every picture and every sound is made
by the game.

## How it plays

- **Drag** a piece next to the gap towards it; let go past a third of the
  way and it goes, short of that it slides back. A piece further along the
  same row or column, with only wood in between, drags the whole line.
- **Tap** a piece in line with the gap and it slides in, with the pieces
  between (each piece one move). A tap on something screwed down gives a
  dull click and the piece budges.
- Under the box: the moves made, the least possible, and the stars you
  would get if it were solved now, with your best for the level. Undo and
  start over below that (the BOOT button undoes too).
- Pieces never turn: a bend stays the bend it is.

48 levels, each with its least number of moves. Three stars at the least,
two up to half as many again (at least two over), one for solving it. A
level opens when the one before it is solved.

| Levels | Wood | Board | New | Least |
|---|---|---|---|---|
| 1-4 | maple | 4x4 | wood only, short ways | 2-5 |
| 5-8 | maple | 4x4 | a stone block, a steel bend | 6-9 |
| 9-16 | maple | 4x4 | crossings, more steel | 10-20 |
| 17-32 | cherry | 5x5 | all of it | 12-28 |
| 33-48 | ash | 6x6 | all of it, longer ways | 15-27 |

**Gamepad** ([docs/GAMEPAD.md](../../docs/GAMEPAD.md)): a direction slides
the piece next to the gap that way; B or L undo, R starts over, START goes
to the level list. On the list the D-pad walks the levels and A opens one
(START plays the next); on the results the D-pad and A, START for the next
level. The phone's Mando page plays the same, as one more pad.

## The rules and the levels

`cc_game.c`, with neither LVGL nor the HAL. A cell holds a kind (hole,
plain, straight west-east or north-south, the four bends named by the sides
they join, crossing) and a material (wood, entry, exit, stone, metal). Only
wood moves. The way is followed from the entry's opening: into the next
cell through the side facing it, out through the other end of its groove
(straight on through a crossing), until it reaches the exit through the
exit's opening, or runs into a wall, the hole, or a side with no groove.

A level is a text map, one character a cell (the legend is at the top of
`cc_game.c`), with its least number of moves and one solution of that
length written as the ways the pieces slide:

```c
{ "F<##/|#F#/|#-s/L-J.",  2, "RD" },
```

`tools/cc_harness.c` runs a breadth-first search over the positions of the
movable pieces until the first position whose groove runs through. Pieces
of the same kind are interchangeable, so a position is just a kind per
cell, four bits each (three 64-bit words for 36 cells). The 6x6 levels
search up to 17 million positions; `verify` checks all 48 in 20 seconds.
The new levels were made by the same tool: a random way from the entry to
the exit (crossing itself now and then), steel on some of it and stone off
it, the other cells filled with plain wood and decoy grooves, the hole
walked about to scramble it, kept when the least was the one wanted.

```bash
cd apps/cauce/tools
cc -O2 -I../main cc_harness.c ../main/cc_game.c ../main/cc_levels.c \
   ../main/cc_art.c -lm -o /tmp/cch
/tmp/cch verify                       # every level: least as written, solution solves it
/tmp/cch solve "F<##/|#F#/|#-s/L-J."  # least and a solution for any map
/tmp/cch gen 6 20 26 8 505 2 1 1 30 18 # eight 6x6 maps of least 20 to 26 with two
                                      # stones, steel and crossings, 30 % plain
                                      # fillers, a way about 18 cells long
/tmp/cch ppm 46 /tmp/l46.ppm          # level 46 drawn with the game's own art
```

## How it is drawn

`cc_art.c` paints into plain buffers, per pixel in single-precision floats,
with a sine table for the wood's waves:

- **The box** (one RGB565 image, painted once per orientation): a walnut
  frame with its grain along each side, mitred at the corners, rounded over
  on the outside, chamfered down to the tray, a brass screw in each corner;
  the tray lined with green felt that the frame's lip shades.
- **Every piece** is an image of its own (RGB565A8, 165 px on 4x4, 132 on
  5x5, 110 on 6x6), painted when a level opens: the wood with its grain and
  pores (each piece seeded by the cell it starts on, so no two look alike
  and the same piece looks the same every time), stained red or blue for
  the entry and exit, granite with its crystals, or brushed steel; the
  groove carved as a U lit from the upper left, its edge catching a glint;
  the bevel; brass slotted screws on the stained pieces and steel cross
  screws on the metal; the entry's well and arrow, the exit's drop with its
  brass ring; round it all, the piece's own soft shadow on the felt. A slide
  moves one object, and LVGL repaints only where it was and where it is.
- **The ball** is painted again every frame it rolls: polished steel that
  mirrors a lamp, the ceiling, the walnut round the horizon and the dark
  groove below, all fixed while a few faint marks and a ground band turn
  with the ball (a rotation matrix it carries), so it is seen to roll.

The log says how long each part took: `[cauce] box 712 px painted in N ms`
and `[cauce] level N (6x6): 35 pieces of 110 px painted in N ms` (10 to
20 ms in the simulator on the Mac).

## The roll

Speeds are in pieces a second, so every board feels the same. The ball
eases out of its well, a gentle slope pulls it on at 3.2 pieces/s², each
bend brakes it with the square of its speed, and it tops out at 6.5. Fast
round a bend it rides up the outer wall a little. Where the groove meets the
brass ring it goes over: slower, smaller and darker over 0.4 s, then the
results.

## The sound

`cc_snd.c` mixes everything into the speaker stream at 16 kHz on a thread
of its own, which tops the queue up to 80 ms every 10 ms, so a slow frame
of the interface cannot leave the speaker dry (the game posts sounds to it
through a small lock-free ring): a lasting rub of wood on wood whose level follows the
finger's speed (or the slide's), a hollow knock when a piece lands, the
ball's rumble and hiss growing with its speed with a slow beat at the rate
it turns, a tick at every seam between pieces, the clunk on the brass and
the rattle down the hole, and a marimba run for the results. Without the
stream (another app holds the speaker) a few beeps stand in.

## Development switches

Simulator only (`getenv` is NULL on the board). With any of them on, no
progress is saved: the simulator's prefs are shared.

| Variable | What it does |
|---|---|
| `CAUCE_LEVEL=N` | opens level N straight away |
| `CAUCE_PLAY=k` | ... and plays the first k moves of its solution |
| `CAUCE_WIN=1` | ... and plays all of it, so the ball rolls |
| `CAUCE_ROLL=p` | with `CAUCE_WIN`: the ball stopped p per cent along the way |
| `CAUCE_DRAG=p` | a piece next to the gap shown dragged p per cent of the way |
| `CAUCE_EXTRA=k` | k moves of detour before the solution (to see fewer stars) |
| `CAUCE_PROGRESS=N` | the first N levels shown as solved, with mixed stars |
| `CAUCE_ALL=1` | every level open |

The best for each level is kept as two hex digits a level in the
preference `cauce_best`; the stars come from it.

## Worth measuring on the board

- How long the pieces take to paint (the log line above): 35 squares of
  110 px for a 6x6 level, expect a few tenths of a second at most.
- The game's work per frame while the ball rolls (the log prints it every
  five seconds while something moves), and that the sound does not break.
- The results: `[cauce] results: N frames in N ms, worst frame N ms`, once
  the panel, the stars and the sparks have settled.
- Whether a drag feels attached to the finger, and that a quick flick on a
  piece next to the gap moves it.
