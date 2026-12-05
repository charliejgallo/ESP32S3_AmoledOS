# Lumbre

A turn-based roguelike in pixel art. Under a ruined village a well goes down
twelve floors to the Heartfire (*la Ascua*), the ember that kept the sun
alight, and it is going out. Four heroes go down with the only thing they
have: light. What the hero sees is what is lit, by the hero's own light or by
the torches, candles, glowing mushrooms and lava of the floor; the rest is
dark, or the dim blue of what the hero remembers.

It is a port of P4OS's Lumbre (`P4OS/apps/lumbre`): the rules, the floors,
the monsters, the items and the scripts that draw the art came over as they
were; the picture, the HUD, the controls and the save were made again for
this screen and one finger.

<p align="center">
  <img src="../../docs/img/app-lumbre.png" width="220" alt="The crypt: the Guardian fights a skeleton by candlelight, a rat beside it">
  <img src="../../docs/img/app-lumbre-aim.png" width="220" alt="The Witch aims her firebolt: the targets she can hit are framed in amber">
  <img src="../../docs/img/app-lumbre-boss.png" width="220" alt="The Bone Abbess's hall, her life across the top of the map">
</p>
<p align="center">
  <img src="../../docs/img/app-lumbre-camp.png" width="220" alt="The camp by the well: the four heroes round the fire, the chosen one in front">
  <img src="../../docs/img/app-lumbre-forge.png" width="220" alt="The forge: a lava flow lighting the floor, chains and an anvil">
</p>

```bash
# the art (2.6 s; needs numpy)
python3 apps/lumbre/tools/pack.py        # -> apps/lumbre/assets/lumbre.pak

# the simulator (the pack must be in sim/sim_fs/apps/lumbre.pak)
cp apps/lumbre/assets/lumbre.pak sim/sim_fs/apps/
cd sim && AOS_SIM_VIEW=demo.lumbre ./build/amoledos_sim

# the .so for the card
./tools/build_apps.sh lumbre             # apps/lumbre/build/lumbre.so
#   apps/lumbre/assets/lumbre.pak goes next to it, in /sdcard/apps/
#   (install_apps.sh takes it from assets/ by itself)
```

Without the pack the app says so and does nothing else.

## The game

- **Floors made from the run's seed:** the Crypt (rooms and corridors,
  coffins, candles, bones), the Mushroom Caves (a cellular automaton,
  glowing mushrooms and crystals), the Flooded Ruins (pools, some too deep
  to cross) and the Forge (lava, braziers, grates over glowing pits). Three
  floors each; every third floor has an arena with its guardian, and its
  stairs appear when the guardian dies (on the last floor, the altar of the
  Heartfire: stepping on it wins).
- **Four heroes, two skills each**, paid with ember, which comes back by
  itself: Brena the Guardian (Shield Bash, Bulwark), Iska the Shade (Shadow
  Step, Fade), Ceniza the Witch (Firebolt, Frost) and Tobías the
  Lamplighter (Flare, Lantern). The Guardian and the Witch come from the
  start; the Shade and the Lamplighter are bought at the camp.
- **Fourteen monsters with minds of their own** and **four guardians**:
  rats that flee when hurt, skeletons that pull themselves together unless
  finished with fire or light, wraiths that go through walls and shun
  strong light, the spitcap, the toad's tongue, imps that keep away and
  throw fire; the Bone Abbess, Mother Mycel, the Drowned King, the Ash
  Smith.
- **Items:** six potions and three scrolls whose colours and seals are
  shuffled every run (unknown until used; healing is always known), six
  weapons, four armours, four rings, gold, and the cinders of the
  Heartfire. A bag of twelve.
- **Death is for good,** but the cinders found on the way (and half the
  depth reached) are kept, and the camp spends them on the two heroes and
  on three upgrades of three steps each.
- **The daily run:** the date is the seed and picks the hero, the same well
  for everyone that day; the camp's upgrades do not apply. It needs the
  watch's clock; without it the menu does not offer it.

All of that is P4OS's `lmb_game.c`, `lmb_gen.c`, `lmb_fov.c` and
`lmb_data.c`, unchanged but for the pixel lengths of its effects.

## Controls: one finger

P4OS played with a finger on a big screen, a gamepad and a keyboard. Here
there is one finger, a 40 px cell, and a touch that ends at y 390:

| | |
|---|---|
| walk, attack, open | tap the cell next to the hero, or **swipe** the way to go (eight ways, diagonals too). Any tap within a cell and a half of the hero is read by its direction, so a finger on the corner of the right cell is still that step |
| walk further | tap a cell further away: the hero walks there over what has been seen, and stops when a monster shows up or something hurts (a tap stops it too) |
| wait, pick up, go down | tap the hero, or the fifth button |
| skills | the first two buttons; the targets get amber corners, a tap on one fires, a tap elsewhere gives up |
| quick potion, bag | the third and fourth buttons |
| what is that? | hold a finger on it |
| pause | tap the top bar, or the button; the button again from the pause leaves (the run is kept) |

The CST820 also reports quick swipes on its own, in four ways, when it is
too fast to send the coordinates; those count too, unless the recogniser
already took the same swipe (400 ms).

## The screen

```
   0 -  44   the top bar: life, ember, the floor and the level; a tap pauses
  44 - 346   the map: 9 x 7.5 cells of 40 px, the hero in the middle
 350 - 390   five buttons: two skills, the quick potion, the bag, wait
 392 - 446   the last two lines of the log, to read
```

The bars are opaque and outside the map, so a frame of the map invalidates
the map's band and nothing else. Panels (the bag, the pause, the camp, the
help, what something is, the end of a run) are a card over a veil, never
below y 390, and scroll when they are taller.

The camp, the title, is the well and the four heroes round a fire, the
chosen one in front; the arrows, a tap on either side of the scene or a
swipe turn them round. Below, *Bajar al pozo* (or *Seguir la partida* when a
run is saved) and a menu with the daily run, the camp, the help and a new
run over the saved one.

## The art: drawn again, not scaled

P4OS's art is 32 px a cell (figures 56 x 56) shown x2 on a 720 x 1280
panel: 64 physical pixels a cell. Here the choice was:

- **as it is, x1:** 11.5 cells across, but a cell 2.5 mm wide on this
  1.8" screen, figures 3 mm tall, and four times the pixels to light every
  frame;
- **scaled to 40 px:** a non-integer resample of pixel art, which blurs the
  outlines and the ramps the whole style rests on;
- **drawn again at 20 px, shown x2:** what was done.

P4OS's art is not painted: every sprite is a few dozen solid shapes
(capsules, ellipsoids, bevelled polygons) in *design units*, shaded by
`px.py` into colour ramps with a one-pixel outline. So the same scripts draw
it again smaller: `px.SCALE = 0.625` makes every `Sprite` 5/8 of its size
with the same shapes, and the outline stays one pixel. The tiles are height
maps sized by `T`; their measures (the cap's lip, the grout, the grate's
bars, the noise scales) were rewritten as `S(n)`, a length of the 32 px
design at 20. The result is a cell of 20 px shown at 40, figures about 25
px tall shown at 50: real pixel art at this size, not a shrunk picture.

`tools/` is P4OS's (`px.py`, `rig.py`, `heroes.py`, `monsters.py`,
`beasts.py`, `bosses.py`, `tiles.py`, `props.py`, `props2.py`) with that
scale; `pack.py` writes `assets/lumbre.pak`: 138 sets, 1030 KB, version 2
(P4OS's is version 1, at 32 px, and this app refuses it).

## The picture

`lmb_render.c` is P4OS's renderer with the cell at 20 px: the floor's albedo
built once per floor in PSRAM (40 x 40 cells, 1.3 MB); light from a grid of
nodes every 10 px (half a cell), each the sum of the lights that reach it
through their own shadowcast masks, interpolated over every block and
multiplied in, with the theme's mist; what is remembered but not seen
through a 64 K table to its dim blue; flames, lava and halos unlit; figures
in depth order, lit by the light at their feet; particles, bolts, bursts and
numbers.

The canvas is the screen in halves, 184 x 224 RGB565 in PSRAM. In a run only
the map's band (151 rows) is drawn, blown up x2 into the `lv_canvas`'s
368 x 448 buffer (PSRAM too) and invalidated: 67 % of the screen a frame.
The frame is a 50 ms timer; after four seconds with nothing happening it
draws every 150 ms (the torches still flicker), and under a panel the map
stands still.

Measured in the simulator (M-series Mac): 19.7 fps, 1 ms to draw a frame.
**On the board it is to be measured:** the log writes every five seconds

```
[lumbre] 19.7 fps | draw 1 ms avg, 3 max | 67% of the screen a frame | lights 24 parts 26 | heap int ...
```

## Memory

Everything big is PSRAM: the pack (1 MB), the albedo (1.3 MB), the canvas
and its x2 (82 + 330 KB), the memory table (128 KB), the button and bag
icons (230 KB), the run (10 KB), the sounds (rendered once when the speaker
first opens). The pack is read by the app's worker in 32 KB pieces while
the title says *Encendiendo la lumbre…*; the worker has 4 KB of stack and
ends when the file is in. No other task.

## Sound

P4OS's 21 sounds, synthesised at 16 kHz and mixed in eight voices. P4OS's
system pulled them from a thread; here the frame pushes them into the
streaming speaker (`aos_hal_spk_*`), 160 ms ahead so a slow frame does not
cut them. The speaker opens on the first frame that has sound to make; with
the sound off (in the pause) it is never opened and the music player keeps
playing.

## What is kept

One file, `<data>/lumbre.sav`, and **no preferences** (the NVS is nearly
full; P4OS used seven `lmb_*` keys): a header, the camp (cinders, heroes,
upgrades, records, the daily best, the sound) and, behind it, the whole run.
The camp is written at the front without touching the run and the run
behind the camp, both in place. The run is written when a floor begins and
when the app hides or closes; its flag goes to 0 when the run ends.

## Simulator switches

`AOS_SIM_BUILTIN` only; none of them writes the save file.

| Variable | What for |
|---|---|
| `LMB_CLASS=0..3` | starts a run with that hero at once (`LMB_DAILY=1`: the daily run) |
| `LMB_DEPTH=n` | ... on that floor, with a hero fit for it |
| `LMB_SEED=n` | ... with that seed |
| `LMB_REVEAL=1` | every floor already seen |
| `LMB_NEAR=n` | the hero a couple of steps from the n-th monster of the floor, awake |
| `LMB_BOSS=1` | the hero by the floor's guardian, awake |
| `LMB_SHARDS=n`, `LMB_UNLOCK=1` | cinders to spend, every hero |
| `LMB_TITLE=n` | the hero chosen on the camp |
| `LMB_PANEL=bag\|pause\|info\|end\|camp\|help` | that panel open, for pictures |
| `LMB_TOUCHLOG=1` | logs every tap and the cell it lands on |
| `LMB_BOT=1` | plays by itself and starts again when it dies, each run on a random floor (`LMB_BOTDEPTH=n`: always that one) |

Tested this way (2026-12-04): the bot under AddressSanitizer for eight
minutes, runs from floor 1 to 12 and every theme, deaths and new runs; and
a run left through the pause and the button (the app destroyed), with no
error.

## To measure on the watch

- the fps and the draw time in the log, walking and in a fight, and the
  internal heap (`/api/status` "heap") with the app open;
- the pack's load: how long *Encendiendo la lumbre…* stays;
- that the swipes in diagonal arrive (the recogniser's drag; the chip's
  own are four ways only);
- the sound's latency (160 ms ahead) and that a long frame does not cut it.

## Files

| File | What |
|---|---|
| `main/lumbre.c` | the app: life cycle, the canvas, the frame, runs and floors |
| `main/lmb.h` | the shared types |
| `main/lmb_data.c` | heroes, monsters, props, items, themes (P4OS) |
| `main/lmb_gen.c` | a floor (P4OS) |
| `main/lmb_fov.c` | shadowcasting: sight and each light's reach (P4OS) |
| `main/lmb_game.c` | turns, combat, the monsters' minds, the bosses, items, skills, levels (P4OS) |
| `main/lmb_render.c` | the picture, at 20 px a cell, and the x2 onto the screen |
| `main/lmb_ui.c` | the HUD, the log, the bag, the panels, the camp |
| `main/lmb_input.c` | one finger: taps, swipes, long presses, aiming, paths; the bot |
| `main/lmb_snd.c` | 21 sounds, pushed into the streaming speaker |
| `main/lmb_save.c` | the camp and the run, one file |
| `main/lmb_pack.c` | the pack into PSRAM, read by the worker |
| `tools/*.py` | the art and the pack (P4OS's scripts, at 5/8) |
| `assets/lumbre.pak` | the art, made by `tools/pack.py` |
