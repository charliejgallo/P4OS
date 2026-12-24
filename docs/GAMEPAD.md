# A gamepad in the games

Since 0.9.1 every game on P4OS plays with a USB gamepad or joystick on the
board's USB host ([USB.md](USB.md), "The USB host"), from its title screen
to its last panel, without touching the screen. The screen keeps working as
before: the pad adds to it.

## The same buttons everywhere

HID has no standard layout and cheap pads number their buttons differently,
so each role takes two of them:

| Role | Buttons | What it does |
|---|---|---|
| A | 1 or 2 | the main action: jump, fire, confirm, play, retry |
| B | 3 or 4 | the second action, or back/cancel inside the game's own panels (it never closes the app) |
| L, R | 5 or 7, 6 or 8 | secondary: change club, car, tab, weapon... |
| START | 9 or 10 | pause and resume; "play" on a title screen |
| Directions | the D-pad (hat) or the left stick past half way | move; held, they repeat |

`/api/usb` shows the pad's buttons live, to see which is which.

On a game's panels (title, pause, shop, settings, game over) the D-pad
moves a white outline to the nearest button in that direction and A presses
it. The outline appears with the first press of the pad, so whoever plays
by touch never sees it. Board games put a cursor on the board the same way.

## The phone as a pad (#mando, since 0.35)

The portal's **Mando** page turns a phone into one more pad: a stick on the
left (analog; past half way it is also the directions) and A, B, L, R and
Start on the right, several fingers at once, a short buzz on each press.
The page talks to the board over a WebSocket (`GET /api/pad/ws`, the first
the portal has: over HTTPS a request per key press would pay a handshake
each time) and the board puts it in its table of pads with
`aos_hal_pad_virtual_open`: a game reads it as a USB pad in the next free
place, so the second player of Metegol, Hockey or Juegos de mesa can be a
phone and nothing in the games changed. It says on top which player it is.

- It sends "buttons hat x y" on every change and every half second; the
  board lets the place go when the page closes or says nothing for 3 s,
  and the page reconnects by itself.
- The WebSocket holds one of the portal's eight connections while it is
  open: two phones, two of them.
- A USB pad plugged in afterwards takes the next free place; up to four
  pads in all, phones included.

## Game by game

| Game | Controls |
|---|---|
| 2043 | stick flies the ship (speed follows the lean), D-pad full speed · A fire (hold) · B or R barrel roll · START pause |
| ARKANOS | D-pad or stick moves the paddle · A serves, and fires the laser while held · START pause |
| Atasco | D-pad moves a frame · A takes the car, the D-pad slides it, A or B lets go · B (nothing held) or L undo · R restart · START levels |
| Bastión | D-pad moves a frame from pad to pad · A picks the pad and goes into its panel (D-pad + A there, B back) · R calls the next wave, or changes the speed during one · L the powers · START pause · in the campaign L/R change world, in the laboratory its tab |
| Blackjack | A deals / hits / next hand · B stands (and clears, refuses insurance) · L double · R split · START menu |
| Burbujas | stick aims by speed, D-pad in fine steps (up = straight up) · A shoots · B swaps the bubble · START pause |
| Buscaminas | D-pad moves a cursor · A digs (or chords) · B flags · START new board · L/R difficulty |
| Cauce | D-pad slides the piece next to the gap that way · B or L undo · R restart · START levels · in the level list the D-pad walks the levels, A opens one, START plays the next · results: D-pad and A, START next level, B levels |
| Chatarra | D-pad walks a cell at a time · A talks, opens, fights or uses what is in front · START menu · L/R zoom · in every menu and fight, D-pad + A, B back; on the scrap belt a claw (A grabs, B ends) |
| Claude Jump | D-pad or stick walks · START pause · L/R costumes in the shop |
| Claudito | left/right go along the action bar, A presses · with the sponge or the hand, the D-pad moves it and A held is the finger · B strokes it (or wakes it) |
| Dados | D-pad over the dice and buttons · A or START rolls · L/R change the die |
| Deriva | An analog stick aims the ship and, pushed past half way, thrusts · D-pad turns, up thrusts · A or L fires · B or R jumps · START pause · two players: with two gamepads each has one, with one gamepad it is player 2's and player 1 plays on the screen · menus and the workshop: D-pad and A, B back |
| Doom | stick or D-pad moves and turns · A fire / Enter · B use / back · L/R strafe, both together next weapon · START menu (held 2 s leaves) |
| Flappy | A flaps, starts and retries · START pause |
| Fusión | D-pad slides the tiles · B or L undo · START pause · menu, pause, achievements and the end: D-pad and A (START plays from the menu, B closes the pause and the achievements) |
| Gecko | left/right (D-pad, stick or L/R) change lane, and turn at a corner · up or A jump · down or B duck · START pause; in the menus D-pad + A, B back, START runs again |
| Gemas | D-pad moves a frame · A picks a jewel, a direction swaps it · START pause |
| Golf | stick turns the line by speed, D-pad by 0.25° · L/R club · A is every tap of the swing and the putt · B from the 3D view back to the map · up/down move the putt's marker · START pause |
| Golfito | D-pad or stick aims (left/right turn the aim, up/down the power), L/R fine-tune · A shoots (the first press shows the aim) · B looks at the hole and back · START pause · menus and panels: D-pad and A, B back |
| Explorador | left stick or D-pad drives · right stick aims and fires · A fires where the turret looks · L/R turn the turret · B the camera · START pause · menus and the garage: D-pad and A, B back |
| Hockey de mesa | D-pad or stick pushes the mallet · A held pushes it fast (a shot) · B takes it back to the goal · START pause; a second gamepad plays player 2, with its directions turned (they sit at the other end) · against the board both gamepads play player 1 · menus: D-pad and A, B back, START plays |
| Juegos de mesa | D-pad moves a frame from cell to cell · A takes a piece and sets it down (and rolls the dice) · B puts it back · L/R undo/redo · START the menu; in the sheets and panels the D-pad and A, B back |
| Lua (Atrapa) | D-pad or stick steers the basket · A or START plays · START pause; in the app, the D-pad goes down the scripts and A opens one |
| Metegol | D-pad or stick moves the rods · A kicks · B raises the figures · L/R choose the rod when they go one at a time · START pause; a second gamepad plays player 2 · menus: D-pad and A, B back, START plays |
| Mila | D-pad a step at a time · B undo · R restart · L held shows the whole level · START pause · at home B pets her, R a toy, L the present |
| Atari ST | the D-pad or stick and A are the joystick in port 1 · B, L and R do what the menu chooses (Space, Esc and Return at first; mouse clicks and keys too) · START the menu · menu: D-pad and A, L/R the tab, B back |
| Mila Kart | stick or D-pad steers (the kart goes by itself) · A or R held drifts, letting go gives the push · B uses what you have · L brakes and, held, reverses; with L or down held the yarn goes backwards · START pause · two players: with two gamepads each has one, with one gamepad the other view is the keyboard's or the fingers' · menus: D-pad and A, B back |
| Monster Hop | D-pad hops (held, it keeps hopping) · A action · START pause, Play on the title · L/R tabs and zones |
| Neon Snakes | D-pad or stick turns · START pause |
| Pinball 3D | L or left the left flippers, R or right the right ones · A launches (held, it charges) · up nudges · START pause · in the carousel left/right pick a table, A or START plays, up the settings |
| Planeo | Left stick or D-pad: roll and pitch · A / B throttle up / down · L / R the pedals (rudder), both together change the camera · START pause · menus: D-pad and A, B back |
| Puentes | Building: D-pad moves a cursor on the grid · A starts a beam on a joint and lays it where the cursor is, then goes on from its end · B lets go, or undoes · L/R change the material · START tests · Testing: L the speed, R the forces, D-pad moves the view, A, B or START back to building · menus: D-pad and A, B back, L/R change the place |
| Ruedas | D-pad picks a wheel (a frame shows which) · A turns it clockwise one place, B the other way · L undo · R restart · START the levels · levels: D-pad over the tiles (up/down to the next layout), A plays, START plays the next unsolved · results: D-pad and A, B the levels, START the next level |
| ScummVM | D-pad or stick move the pointer (faster after half a second) · A the left button, B the right one (held as long as they are) · START ScummVM's menu (save, load, options, quit) · L Esc (skips a scene) · R shows or hides the keyboard · the list and the settings: D-pad and A, B back |
| Simon | the four directions are the four pads, clockwise from the top left (up green) · A or START starts |
| Solitario | D-pad walks the piles (up/down in a column choose how many cards) · A picks up and drops (on the same pile, to its best place) · B cancels · L undo · R hint · START menu; in the panels D-pad + A, B back |
| Sudoku | D-pad walks the cells · A places the chosen number · B notes it · L/R change the number · START pause (with hint, undo, restart and menu); menus and shop D-pad + A, B back |
| Tanques | Driving: D-pad or stick moves a cursor on the map, A drives there, START or R aims · Aiming: left/right turn the turret, up/down raise the barrel, L/R change weapon, A fires, B back to driving · menus and hangar: D-pad and A, B back, L/R change the hangar's tank |
| Topos | D-pad moves a frame over the holes · A or B whacks · START pause |
| Tortuga | START runs or stops · R steps · L changes the speed · blocks: D-pad up/down chooses a block, left/right a piece of the palette, A puts it, B deletes · menus: D-pad and A, B back |
| Truco | D-pad over your cards and the calls · A lifts and plays a card, answers · B puts a lifted card back · START menu |
| Turbo | stick is an analog wheel (D-pad the arrows) · A gas · B brake · START pause · L/R car in the garage |
| Vitral | left/right move (repeating) · down soft drop · up drops · A turns clockwise, B the other way · L or R hold · START pause; a second gamepad plays player 2 in a match · menus: D-pad and A, B back, START plays |
| Vuelos (not a game) | D-pad or stick moves the map · L/R zoom out/in · A picks the aircraft nearest the centre, the next one at every press · B lets it go · START the list; in the panels B or START goes back |

Two-board games (Neon Snakes, Monster Hop's race, Mila's visits, Truco,
Golf) take the pad on each board for its own player.

## In an app

Two headers, in `components/aos_hal/include`, header only: an app that uses
them needs no newer firmware than 0.9.0.

- `aos_pad.h`: `aos_pad_update(&pad, lv_tick_get())` once a frame reads
  every pad into the roles above, with `held`, `pressed`, `released`,
  `repeat` (directions repeat while held, for menus and grids) and the left
  stick in `pad.x`/`pad.y` for analog use. Many cheap pads report their
  D-pad as the X/Y axes, all or nothing, with no hat: `pad.x`/`pad.y` stay
  0 until an axis has been seen part way (only a real stick does that),
  so such a D-pad is read as directions, not as a stick pushed to the end.
- `aos_pad_menu.h`: `aos_pad_menu_set(&menu, buttons, n, first)` hands it a
  panel's LVGL buttons and `aos_pad_menu_step(&menu, &pad)` does the rest:
  the D-pad moves the outline, A sends `LV_EVENT_CLICKED`. Set it again (or
  with no buttons) whenever the buttons change or go.

Things the games ran into:

- The app's `tick` comes five times a second, too slow for a D-pad: read
  the pad from the game's own frame timer, or an `lv_timer` of ~30 ms.
- The outline is drawn 9 px outside the button, and a parent clips it to
  its own area: a row that holds its buttons tight needs some padding (or
  `LV_OBJ_FLAG_OVERFLOW_VISIBLE` and a bigger draw area).
- A screen that has just come up should not take the press that brought it
  (a START that paused must not resume at once): `aos_pad_reset()` when
  it changes.
- On the retro canvas ([RETRO.md](RETRO.md)) the pad already presses the
  canvas's buttons; a game reads them through `aos_retro_buttons()`.

The Lua scripts have `aos.pad()` ([apps/lua/README.md](../apps/lua/README.md)).

In the simulator `P4_SIM_PAD=1` makes the keyboard a pad (the arrows, z/c
= A, x/v = B, a/d = L/R, Return = START, Shift = button 9), and a script's
`pad <buttons> <x> <y> [ms] [hat]` holds one (sim/main.c); a stick at
the end (32767) acts as such a D-pad until one `pad` has held it part way
(say 16000).
