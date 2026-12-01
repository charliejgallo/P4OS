# PAREJAS

A memory game for P4OS: the cards lie face down, you turn two over at a
time, and when they show the same picture they stay up. The folder and the
id (`demo.memotest`) keep its working name; on the launcher it is
**Parejas** ("Pairs" in English, "Paare" in German).

![The 4x4 board of animals, with three cards turning in the air](../../docs/img/app-memotest.png)

```bash
# in the simulator
cmake -S sim -B sim/build-memotest -DP4OS_SIM_APPS="hello_app;memotest" && cmake --build sim/build-memotest -j8
P4_SIM_SCRIPT="wait 800; open demo.memotest" ./sim/build-memotest/p4os_sim

# the .so for the microSD
tools/build_apps.sh memotest                     # apps/memotest/build/memotest.so
```

Nothing to install besides the `.so`: every picture and every sound is made
by the game.

## How it plays

- **Boards:** 4×3, 4×4, 5×4, 6×4, 6×5 and 6×6 (6 to 18 pairs). Upright the
  long side runs down the screen, lying down across it. Each game draws a
  random handful of the theme's eighteen pictures and shuffles them.
- **Themes**, each with its own back: animals (green cloth with paw
  prints), made-up flags (navy with a compass rose), food (a gingham
  tablecloth), faces (orange with polka dots) and shapes and colours
  (purple diamonds). The shapes theme is the hard one: the same shape comes
  in two colours and the same colour in three shapes.
- **Against the clock** and **fewest tries**: alone, with a record per
  board (best time, fewest tries) and up to three stars. A try is two cards
  turned over.
- **Two players** on the same screen: turns; whoever finds a pair plays
  again, and the one with more pairs wins. The pairs each one took carry a
  dot of their colour (blue, orange).
- **Against the board**, four levels. The board sees every card that is
  turned over, its own and yours, and keeps it with a chance (35, 60, 85 or
  100 %); at the end of every turn each card it remembers may slip away
  (22, 9, 3 or 0 %). On its turn it takes a pair it remembers if it has
  one; if not, it turns over a card it has never seen and then looks for the
  other one in its memory. An orange frame shows where it is going before
  it turns a card, so you can follow it.

**Stars.** Against the clock: three at up to 3 s per pair plus 6, two at up
to 5 s per pair plus 12. Counting tries: three at up to 1.5 tries per pair
plus 1, two at up to 2 per pair plus 2. Against the board, only if you win:
three with three quarters of the pairs, two with 60 %. The menu shows the
best of each board for the mode chosen.

The clock starts when the last card lands and stops while the pause is up.

![Against the board, made-up flags on 6×5](../../docs/img/app-memotest-board.png)

## The screen

Upright: the pause and three counters on top (time, tries, pairs; or the two
players' pairs with the one whose turn it is framed in their colour), the
board, and a line underneath ("Your turn", "A pair!"). Lying down the
counters go in a column on the left and the board fills the rest. Both
orientations are allowed: a turn of the screen rebuilds everything from the
game's state, which lives apart from the objects, and the cards are rendered
again at the new size.

The menu has a little table of five cards of the theme chosen that turn
over by themselves, the four modes, the board's memory (against the
board), the boards with their stars, the themes with their backs, the
record and the play button. The panels (pause, results) come over the
board; the results bring the stars one by one with a sparkle, a wave of
hopping cards and confetti.

![The results, with confetti](../../docs/img/app-memotest-end.png)

## How it is drawn

`mt_gfx.c` is a small painter of its own: shapes (circles, ellipses,
rounded rectangles, lines, arcs, polygons, stars, hearts, crescents) on a
premultiplied RGBA canvas, each pixel covered by its signed distance to the
edge, one pixel of it being the anti-aliasing and a wider band a soft
shadow. `mt_art.c` describes the ninety pictures and five backs in units of
the card, so the same description serves every board. A finished card is an
RGB565A8 image (three bytes a pixel, in PSRAM) with its resting shadow.

The flip is a perspective warp done by hand (`mt_warp`): for every column
of the picture it solves which column of the card is seen there, turned
around its vertical axis and seen from a camera 2.4 card widths away, how
tall it looks at that depth, and samples it; the side that comes closer
catches a little more light, the card lifts to 9 % bigger at the half turn,
and its shadow spreads and drops under it. A moving card borrows one of six
"slots" (images over the board, redrawn every frame); a still card is just
an `lv_image` of its picture. A pair that is found jumps (the same warp, no
turn), and two cards that are not a pair shake before they go down.

Everything but the sound runs from one 30 ms timer: the deal, the flips,
the shake, the wave, the confetti, the board's moves and the gamepad.
Nothing is set again to the value it already has (on the board a style set
to the same value still invalidates its object): the cards' translations
and the stars' scale are kept and only set when they change, and a moving
card's image is set once, then only invalidated as its pixels change. The
confetti is 24 pieces drawn by hand on one object over the board, and each
frame invalidates only each piece's box, where it was and where it is:
LVGL keeps 32 dirty areas a frame and repaints the whole screen past that. The game writes a line to the log
every five seconds with how many frames there were and how long its own
work took (`[memotest] 164 frames in 5023 ms, game work 186 us average`,
in the simulator).

On the board a card face is tens of milliseconds to paint, so they are
painted one per frame **before** the deal, with the table empty for a
fraction of a second; the deal starts when the last one is ready and stays
smooth.

**Memory:** the pictures of a game (the faces it uses and the back) are
about 1.2 MB on any board, and the six slots 1.8 MB at 4×3 (big cards)
and 0.7 MB at 6×6, all in PSRAM (`heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`). They are freed when the
game goes back to the menu, and the menu's own when a game starts.

## Sound

`mt_snd.c`: ten voices of filtered noise and gliding sines at 16 kHz (the
same small machine as Caños), pulled by the system: `aos_hal_snd_open`
(firmware 0.37, hence `"fw_min": "0.37.0"` in `store.json`) runs `fill()`
on a thread of its own, above LVGL and on the other core, and keeps 50 ms
queued, so a slow frame of the interface does not cut the sound. The game
only posts the sounds to start, through a small lock-free ring of commands
that `fill()` reads; the voices are touched by `fill()` alone (the HAL
cannot free a mutex, so one per opening would leak). A flip is a breath of air and the snap of
landing, a pair two rising notes of a pentatonic scale (higher with every
pair in a row), a miss two falling ones, and the win a little fanfare. The
stream is closed when the app goes to the background; without it (another
app holds the speaker) the game falls back to the system's beeps. The
pause has "Sound: on/off", kept in the preferences.

## Gamepad

`aos_pad.h` and `aos_pad_menu.h` (docs/GAMEPAD.md): on the board the D-pad
moves a white frame over the cards (in the player's colour with two
players; it wraps at the edges), A turns the card over, START pauses. In
the menu, the pause and the results the D-pad goes over the buttons and A
presses; START plays from the menu and again from the results, B closes the
pause and goes from the results to the menu. The frame only shows once the
pad is used, and a touch on the board hides it. The phone's **Mando** page plays the
same, as one more pad: with two players either player can use it on their
turn.

The BOOT button pauses and resumes.

## Preferences

`mt_mode`, `mt_size`, `mt_theme`, `mt_level` and `mt_snd` (what was chosen
last), and per board `mt_bt<n>` (best time, ms), `mt_bm<n>` (fewest tries)
and `mt_st<n>` (stars: two bits each for the clock, the tries and the
board).

## In the simulator

Two variables help to try it without playing by hand. They exist only in
the simulator's build:

- `MT_SIM_AUTO=<n>` finds n pairs by itself, in the human turns;
- `MT_SIM_MISS=<percent>` makes it miss now and then.

```bash
MT_SIM_AUTO=10 MT_SIM_MISS=20 P4_SIM_SCRIPT="wait 1500; open demo.memotest; wait 1200; tap 360 1196" ./sim/build-memotest/p4os_sim
```

That is how the screenshots in `docs/img` were taken (with `lang=en` in the
simulator's preferences).

![Two players, food, lying down](../../docs/img/land-memotest.png)

## Files

| File | What |
|---|---|
| `main/memotest.c` | the app: menu, board, modes, the board as a player, HUD, panels, gamepad, the frame |
| `main/mt_gfx.c` | the painter and the flip |
| `main/mt_art.c` | the five themes and their backs, the stars |
| `main/mt_snd.c` | the sound |
| `store.json` | the Store's card |
