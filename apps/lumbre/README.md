# Lumbre

A turn-based roguelike in high-resolution pixel art. Under a ruined village
a well goes down twelve floors to the Heartfire (*la Ascua*), the ember that
kept the sun alight, and it is going out. Four heroes go down with the only
thing they have: light. What the hero sees is what is lit, by the hero's own
light or by the torches, candles, glowing mushrooms and lava of the floor;
the rest is dark, or the dim blue of what the hero remembers.

<p align="center">
  <img src="../../docs/img/app-lumbre.jpg" width="200" alt="The Bone Abbess's hall in the crypt: candles in the corners, her candelabrum, the guardian with her shield, a wraith in the dark">
  <img src="../../docs/img/app-lumbre-crypt.jpg" width="200" alt="The Lamplighter's flare in a crypt hall: a skeleton and a wraith take damage, torches on the wall">
  <img src="../../docs/img/app-lumbre-caves.jpg" width="200" alt="The Witch's firebolt in the mushroom caves, a spitcap hit, the remembered caves in blue">
</p>
<p align="center">
  <img src="../../docs/img/land-lumbre.jpg" width="420" alt="Lying down in the flooded ruins: the Shade, a toad, giant rats, water and torches">
</p>

## The game

- **Floors made from the run's seed:** the Crypt (rooms and corridors,
  coffins, candles, bones), the Mushroom Caves (a cellular automaton, glowing
  mushrooms and crystals), the Flooded Ruins (pools, some too deep to cross)
  and the Forge (lava, braziers, grates over glowing pits). Three floors
  each; every third floor has an arena with its guardian, and its stairs
  appear when the guardian dies (on the last floor, the altar of the
  Heartfire: stepping on it wins). Hazards never cut the way: a pool or a
  lava flow that would strand part of the floor gets a bridge.
- **Four heroes, two skills each**, paid with ember (it comes back by
  itself, faster for the Witch):

  | Hero | Skills | Gear |
  |---|---|---|
  | Brena, the Guardian | Shield Bash (push back and stun a neighbour), Bulwark (five turns: half the damage, every blow returned) | sword, chain mail |
  | Iska, the Shade | Shadow Step (leap to a visible cell up to five away), Fade (eight turns unseen, the first blow triples); double damage on anything that has not noticed her | daggers, leather |
  | Ceniza, the Witch | Firebolt (burns), Frost (freezes everyone near) | staff, runed robe; her crystal is a light |
  | Tobías, the Lamplighter | Flare (stuns, burns the undead), Lantern (a light left on the floor; wraiths will not enter strong light) | hammer, leather; the biggest light in the game |

  The Guardian and the Witch come from the start; the Shade and the
  Lamplighter are bought at the camp (and both join after a win).
- **Fourteen monsters with minds of their own:** rats flee when hurt and
  come in packs, skeletons pull themselves together unless finished with
  fire or light, wraiths go through walls, steal ember and shun strong
  light, bats flutter, the spitcap never moves but spits poison, the slug
  is slow and poisons, the beetle charges down a line, the drowned heals in
  water, the eel never leaves deep water, the toad leaps and pulls you in
  with its tongue, the imp flies, keeps away and throws fire, the automaton
  is slow and brutal, the slag splits when hit hard.
- **Four guardians:** the Bone Abbess raises skeletons and shoots souls;
  Mother Mycel never moves, spits spores and gives birth to beetles and
  slugs; the Drowned King sinks into the water and comes up beside you;
  the Ash Smith's hammer sets the floor on fire, and at half his life he
  calls his imps.
- **Items:** six potions and three scrolls whose colours and seals are
  shuffled every run (unknown until used; healing is always known), six
  weapons (the mace stuns, the daggers sometimes strike twice, the staff
  gives ember, the axe is uneven), four armours, four rings, gold, and the
  cinders of the Heartfire. A bag of twelve; potions and scrolls stack.
  Chests open by walking into them.
- **Levels:** experience from every kill; each level gives life, every
  other one strength, every third one more ember.
- **Death is for good,** but the cinders found on the way (and half the
  depth reached) are kept, and the camp spends them on the two heroes and on
  three upgrades of three steps each: more life, more ember, more in the bag.
- **The daily run:** the date is the seed and picks the hero, so it is the
  same well for everyone that day; the camp's upgrades do not apply. The
  best score of the day is kept. It needs the board's clock (SNTP); without
  it the button is not shown.

The run is saved on the card whenever a floor begins and whenever the app
goes to the background or closes (`<data>/lumbre_run.sav`); "Continue the
run" picks it up. The camp is in preferences (`lmb_*`).

## Controls

| | Touch | Gamepad (and the phone as one, `#mando`) | Keyboard |
|---|---|---|---|
| walk | tap a cell: the hero walks there over what has been seen, and stops if a monster shows up or something hurts | D-pad a step at a time; two directions within 70 ms are a diagonal | arrows, WASD, numpad (7 9 1 3 diagonals) |
| attack, open, a chest | tap the neighbour | walk into it | walk into it |
| wait, pick up, take the stairs | tap the hero, or the fifth button | A | space, Enter, 5 |
| skills | the first two buttons; then tap one of the pulsing targets | L, R; the D-pad moves the frame, L/R jump between targets, A fires, B gives up | Q, E |
| quick potion | the third button | - | - |
| bag | the fourth button | B | I |
| what is that? | hold a finger on it | - | - |
| pause | the button at the top, or the back gesture | START | Esc, P |

In every panel the gamepad moves an outline over the buttons
(`aos_pad_menu.h`) and B closes it.

## The art

Nothing is painted by hand and nothing is borrowed: every pixel comes from
the scripts in `tools/`, and they always draw the same thing.

- `px.py` is the pencil: a sprite is a few dozen solid shapes (capsules,
  ellipsoids, bevelled polygons) that each write a material and a surface
  normal; `render()` lights every pixel from the upper left and picks the
  step of the material's colour ramp (hue-shifted toward violet in the dark
  and yellow in the light), then draws a tinted outline round the silhouette
  and a thinner one where a part sits in front of another.
- `rig.py` turns a pose (a handful of joint angles) into joints; every frame
  of an animation is the same figure in another pose, so proportions and
  shading stay put from frame to frame.
- `heroes.py`, `monsters.py`, `beasts.py`, `bosses.py`: the figures (heroes
  and monsters 56 x 56 at 1.2 x detail; bosses 96 x 96 at 2 x), each with
  idle, move, attack, hurt and, for the heroes, cast and death.
- `tiles.py`: the four themes' floors, walls' faces and tops from height
  maps (slabs, Voronoi cobbles, bricks, cracks, moss, a tide line),
  and the water and lava, four frames each.
- `props.py`, `props2.py`: torches and candles with animated flames,
  coffins, bones, cobwebs, mushrooms, crystals, columns, a drowned statue,
  anvils, braziers, chests, doors and stairs; the items; the HUD's icons;
  the logo.
- `pack.py` crops every frame, turns it into RGB565 with a byte per pixel
  that says clear, lit by the scene or glowing (flames ignore the light), and
  writes where each light sits: `build/lumbre_p4.pak`, 138 sets, 2.5 MB.
- `mock.py` was the style sample: a still composed in Python with the same
  light model, before the engine existed.

```bash
python3 apps/lumbre/tools/pack.py       # -> apps/lumbre/build/lumbre_p4.pak (2 s)
```

Neither the pack nor anything in `build/` is in git.

## The picture

The retro canvas (`aos_retro.h`) at the screen in halves, 360 x 640 or
640 x 360, shown x 2; a cell is 32 x 32. Every frame (`lmb_render.c`):

1. the floor's albedo, built once per floor in PSRAM (40 x 40 cells, 3.2 MB:
   tiles, faces and tops, contact shadows under walls and round water,
   decals, blood where things died) is copied in for the camera's window,
   and the water's frame over it;
2. the light: a grid of nodes every 16 px, each the sum of the lights that
   reach it (falloff, colour, flicker, and each light's own shadowcast mask,
   so walls throw shadows; lava is baked per floor), interpolated over every
   16 x 16 block and multiplied in; the theme's mist rides on the light. A
   block of a cell remembered but not seen goes through a 64 K table to its
   dim blue memory; one never seen stays black;
3. lava, flames, mushrooms and halos, unlit;
4. figures and tall things in depth order, each lit by the light at its
   feet and never darker than a third; see-through for the wraith, a white
   blink when hit, dissolving into embers when they die;
5. particles (embers off flames and lava, spores in the caves, drips in the
   ruins, dust in the crypt's light), bolts, bursts, damage numbers, the
   aim, the path, the guardian's life.

The hero sees a cell when it is in sight (shadowcasting) and either inside
the hero's own light or lit by something else, so a torch-lit hall shows
from across a dark room.

Words never go on the canvas: the HUD, the log and every panel are LVGL
objects over it, in the game's colours.

Measured in the simulator (M-series Mac, release): 29-30 fps, 0.3-1.3 ms
to draw a frame. On the board it is still to be measured: the log writes
the fps and the draw time every five seconds (`[lumbre] 29.6 fps | draw
...`).

## Building and trying it

```bash
# the art
python3 apps/lumbre/tools/pack.py

# the simulator
cmake -S sim -B sim/build-lumbre -DCMAKE_BUILD_TYPE=Release -DP4OS_SIM_APPS="hello_app;lumbre"
cmake --build sim/build-lumbre -j8
mkdir -p sim/sim_fs/apps && cp apps/lumbre/build/lumbre_p4.pak sim/sim_fs/apps/
cd sim && P4_SIM_SCRIPT="wait 1500; open demo.lumbre" ./build-lumbre/p4os_sim

# the .so for the card
tools/build_apps.sh lumbre                       # apps/lumbre/build/lumbre.so
```

On the card: `lumbre.so` and `lumbre_p4.pak` in `/apps`. Without the pack
the app says so and does nothing else.

Simulator switches (`AOS_SIM_BUILTIN` only):

| Variable | What for |
|---|---|
| `LMB_CLASS=0..3` | starts a run with that hero at once (`LMB_DAILY=1`: the daily run) |
| `LMB_DEPTH=n` | ... on that floor, with a hero fit for it |
| `LMB_SEED=n` | ... with that seed |
| `LMB_REVEAL=1` | every floor already seen |
| `LMB_NEAR=n` | the hero a few steps from the n-th monster of the floor, awake |
| `LMB_BOSS=1` | the hero by the floor's guardian, awake |
| `LMB_SHARDS=n`, `LMB_UNLOCK=1` | cinders to spend, every hero |
| `LMB_TITLE=n` | the hero shown on the title |
| `LMB_TOUCHLOG=1` | logs every tap and the cell it lands on |
| `LMB_BOT=1` | plays by itself and starts again when it dies, each run on a random floor (`LMB_BOTDEPTH=n`: always that one); with AddressSanitizer it is the test for writes out of bounds |

Tested this way (2026-11-28): five minutes of the bot under
AddressSanitizer, runs on floors 4, 7, 9 and 11 and every theme's monsters,
deaths and new runs, no error; from floor 1 it reaches the first guardian.

The pictures above come from these, with `lang=en` in the simulator's
preferences and the gamepad of the script (`pad 10 0 0 100` is L, `pad 1`
is A).

## Files

| File | What |
|---|---|
| `main/lumbre.c` | the app: life cycle, the canvas, the frame, runs and floors |
| `main/lmb.h` | the shared types |
| `main/lmb_data.c` | heroes, monsters, props, items, themes |
| `main/lmb_gen.c` | a floor |
| `main/lmb_fov.c` | shadowcasting: sight and each light's reach |
| `main/lmb_game.c` | turns, combat, the monsters' minds, the bosses, items, skills, levels |
| `main/lmb_render.c` | the picture |
| `main/lmb_ui.c` | the HUD, the log, the bag, the panels, the title |
| `main/lmb_input.c` | fingers, gamepad, keyboard, aiming, paths |
| `main/lmb_snd.c` | 21 sounds synthesised at 16 kHz, mixed in eight voices and pulled by the system (`aos_hal_snd_open`, firmware 0.37) |
| `main/lmb_save.c` | the run on the card, the camp in preferences |
| `main/lmb_pack.c` | the pack into PSRAM |
| `tools/*.py` | the art and the pack |
