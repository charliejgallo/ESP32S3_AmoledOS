# Gecko

An endless runner in the manner of the temple runners: a gecko sprints down
a stone causeway high over the jungle, a lost temple and the desert, seen
from just behind and above. Three lanes, logs to jump, beams to slide under,
gaps, coins, and corners taken with a twist of the wrist. The speed keeps
rising; the distance is the score.

> **Status: the four stages are done.** The gecko and the three worlds are
> rendered in Blender and come in `gecko.pak` (1.2 MB); measured in the
> simulator and on the Mac's bench, not yet on the board.

| | | |
|---|---|---|
| <img src="../../docs/img/app-gecko-menu.png" width="200"><br>The menu, over the gecko waiting at the start. | <img src="../../docs/img/app-gecko-jungle.png" width="200"><br>The jungle: giant trees rising from the canopy, mountains all round. | <img src="../../docs/img/app-gecko-temple.png" width="200"><br>The temple at dusk: broken columns from the abyss, ruined towers on the horizon. |
| <img src="../../docs/img/app-gecko-desert.png" width="200"><br>The desert: ducking under a beam between hoodoos. | <img src="../../docs/img/app-gecko-turn.png" width="200"><br>The first corners say TURN! with an arrow. | <img src="../../docs/img/app-gecko-result.png" width="200"><br>The end of a run. |

## Playing

- **Swipe left or right** to change lane.
- **Swipe up** to jump, **swipe down** to slide.
- **Corners**: the causeway ends in an L or a T. Turn with a **twist of the
  wrist** towards the side the path goes, or with a **swipe** that way while
  the gecko is on the corner (the swipe changes lane everywhere else). Miss
  it and the gecko runs off the edge.
- Jump over low things (roots, logs, fallen stones) and gaps, slide under
  high ones (branches, beams), change lane round the ones that fill a lane.
- **Pause**: the top-left corner, or BOOT.
- The twist's axis and sign are one chip in Settings and in the pause
  (`Y-` by default: the right edge of the watch going down turns right;
  `X±` is the forearm's own twist). The zero is taken at the start of each
  run, so hold the watch the way you are going to play.

## Plan

### Stage 1: what the other Blender games teach, and the technique

**Turbo** (`apps/turbo`) draws a road one screen row at a time with no pitch
in the camera (a lens shift puts the horizon at row 150) and puts Blender
sprites on it, scaled with mips; its frame never goes through LVGL: a worker
on core 0 renders into three or four PSRAM buffers in 64-row bands of
internal RAM, and an LVGL timer pushes the newest with
`aos_hal_display_blit()` (16.5 ms). 25-31 fps. Cars are one lighting pass
plus one region-id pass, coloured on the watch through a 16 x 32 table.
**Monster Hop** and **Mila** add per-pixel depth against a background cache,
packs in parts under 8 MB read as one file, a loading bar that measures
bytes, and the rule that everything a level does not use is let go before
the level loads.

A temple runner needs one thing Turbo's road cannot do: **right-angle
corners** you can see coming, with the camera swinging round them. A
pseudo-3D road bends; it cannot show a T junction 40 m ahead. So the
causeway is a real floor plan, drawn the way Mode 7 draws a plane:

- **The floor is two planes**, the causeway's top at y = 0 and the ground
  far below at y = -H (canopy, abyss, dunes). With a level camera each
  screen row meets a plane at one depth, so along a row the world
  coordinates move by a constant step: two additions per pixel. The
  causeway is a **toroidal cell map** (256 x 256 cells of 0.6 m, 64 KB),
  written by the generator as it lays the path ahead and cleared behind;
  a pixel whose cell is path takes the path's texture, any other the
  ground's. Textures are 8-bit, 128 x 128 with mips, coloured through a
  palette per fog step.
- **Runs are axis-aligned rectangles**, six cells wide (three lanes of
  1.2 m), their edges on the cell grid, so the map is exact. An L or T
  corner is two rectangles that overlap in a 3.6 m square; a gap is a run
  cut in two.
- **The causeway's sides** are the rectangles' vertical faces, drawn column
  by column (1/z is linear along a face), back faces culled. They hang from
  the top to the ground; the top always wins over a face, a face over the
  ground, and of two faces in a column the nearer, which with faces of one
  height is a single row per column.
- **Sprites** (the gecko, obstacles, coins, scenery) are drawn far to near
  after the floor. Scenery that stands on the ground below (trees, pillars,
  mesas) is hidden by a one-byte-per-pixel mask of the causeway, below the
  row where its base meets the causeway's plane.
- **The camera**: level, horizon by lens shift as in Turbo, F = 300 px,
  2.5 m up and 4 m behind the gecko, following its lane at 60 %. At a
  corner its heading swings 90 degrees in 0.3 s. The gecko itself is drawn
  from renders made from exactly that camera, so it never floats.

### Frame budget (target 25 fps, 40 ms on core 0)

| part | estimate | |
| --- | --- | --- |
| floor, both planes | 10-13 ms | ~120 k pixels below the horizon, ~20 cycles each |
| faces | 2-4 ms | up to ~12 visible, a division per column |
| sky | 1 ms | a 360-degree backdrop by heading, a copy per row |
| sprites | 6-10 ms | as Turbo's props: the gecko ~90 x 110 px coloured on the fly from id + light, obstacles and scenery with mips |
| HUD and copy | 4 ms | |

### Measured, and what moved it

On the board (charlie.local, v0.18.0, stage 4 `9e9d566c`): **12-14.6 fps**,
~78 ms a frame: sprites 28-36, floor 27-28, walls 4-6, copy 5, sky 2,
HUD 2. The scenery was three quarters of the sprites' time: ~20 tall trees
or columns a frame covering 40 % of the screen.

The Mac's clock is no use for comparing while other work runs on it, so
the bench counts **instructions** (`/usr/bin/time -l`), one part of the
frame at a time (`GKB_PARTS`: 1 sky, 2 walls, 4 floor, 8 sprites;
`GKB_KINDS`: the sprites by kind), over 600 frames of the bot, seeds 3 and 7:

| Part | before | after | | on the board, at that ratio |
| --- | --- | --- | --- | --- |
| sprites | 3.59 M | 1.48 M | 0.41 | 34 -> ~14 ms |
| floor | 2.98 M | 1.75 M | 0.59 | 28 -> ~16.5 ms |
| walls | 0.64 M | 0.30 M | 0.46 | 5 -> ~2.3 ms |
| sky | 0.31 M | 0.31 M | 1.0 | 2 ms |
| copy | | none | | 5 -> 0 ms |

(instructions a frame, the average of the two seeds.) About 37 ms, ~27
fps, if writing the frame straight to PSRAM costs about what the copy did.
What did it:

- **scenery**: half as many, further out (7-16 m from the middle, one every
  20-36 m on each side), none in the fog's last 30 %, and drawn in 2 x 2
  blocks (one source sample, fogged once, for four pixels; opaque pairs in
  one 32-bit write): it is the background
- **floor**: one sample for two pixels, a mip level up
- **walls**: one sample for two columns
- **no band in internal RAM**: the frame is drawn straight into its PSRAM
  buffer and the band's mask is in PSRAM too (Turbo measured that its band
  sped nothing up by itself); with the worker's stack at 8 KB (what
  aos_hal.h says the video decoder runs on) Gecko takes ~39 KB less
  internal RAM than before: the band (23.5 KB), the mask (11.8 KB), 4 KB of
  stack. Nothing has to be internal: the blit already took the PSRAM frame.
On the board each run appends a line to `/sdcard/apps/gecko_stats.txt` and
the log: the distance, frames, fps and the milliseconds of every part
(step, prep, sky, wall, floor, sprite, hud, copy, wait).

### PSRAM budget

| | |
| --- | --- |
| frame buffers | 3 x 330 KB, a fourth only if 600 KB stay free (Turbo's rule) |
| the canvas under the panels | 330 KB |
| cell map, face lists, masks | ~100 KB |
| floor textures, three worlds | ~0.6 MB (8-bit, mips, palettes per fog step) |
| backdrops | 3 x ~170 KB (1024 x 84, drawn at 2x: it is in the distance) |
| the gecko | ~0.8 MB: 5 cycles, ~60 frames, 2 bytes a pixel (id, alpha, light), coloured as drawn: a skin is a palette, not a render |
| obstacles and coins | ~1 MB, shared by the worlds where they can be |
| scenery | ~0.5 MB a world, only the current world and the next in memory |

About 5 MB, under what Turbo uses racing. Internal RAM: a 32-row band
(23 KB) plus its mask (12 KB) and the worker's 12 KB stack.

### Stage 3: the gecko in Blender

`tools/blender/gecko.py` builds the gecko from code (no .blend): a cartoon
gecko that sprints on its hind legs like a basilisk, big head, big eyes,
toe pads, a long tail. Cycles: run (12 frames), jump (10), slide on its
belly (8), fall off the edge (12), celebrate (12, it licks its eye), and a
lean left and right for lane changes. A **lighting pass** on grey and a
**region pass**: back, belly, pattern (spots and bands), eye, pupil, mouth,
toe pads, crest. Skins are palettes: leopard gecko, day gecko, crested,
tokay, albino, night. Stage S (the watchface gecko) reuses `gecko.py`.

### Stage 4: the worlds and the pack

`tools/blender/worlds.py` renders the textures (top views of the causeway's
paving, curbs and junction mosaics, its side walls, the ground below), the
backdrops, the obstacles and the scenery of three worlds that follow each
other on one run: **jungle** (planks and mossy stone over the canopy, giant
trees, roots and vines), **temple** (carved slabs over a misty abyss,
pillars, statues, braziers, fallen beams) and **desert** (sandstone over
dunes, mesas, obelisks, cacti, sand drifts). `tools/pack_assets.py` packs
them, LZ4, into `assets/gecko.pak`: ~3-4 MB, one part (the limit is 8 MB).
Without the pack the game runs with the prototype's shapes.

## Installing

`gecko.so` (`tools/build_apps.sh gecko`) and `assets/gecko.pak` (1.2 MB,
one part: the gecko and the three worlds) go in `/apps` on the card; it
needs firmware v0.4.10 or later (the worker on core 0). Without the pack the
game still plays, with the prototype's gecko in shapes and worlds made in
code.
The English and German texts are `demo.gecko.lang` in `lang/en` and
`lang/de`.

## How it is built

| File | What |
| --- | --- |
| `gk_world.c` | the generator: runs, corners, gaps, obstacles, coins and scenery ahead; the cell map and the rectangles |
| `gk_game.c` | the gecko: lanes, jump, slide, corners, collisions, the speed, the score; a bot |
| `gk_render.c` | the camera, the two floor planes, the faces, the sprites, the sky, by bands |
| `gk_tex.c` | a world from the pack (its palette through the fog, textures with mips, the horizon, scenery and obstacles), or the prototype's made in code |
| `gk_hud.c` | distance, coins, the banners, in the frame |
| `gk_gfx.c` | pixels: blends, discs, sprites with mips (Turbo's, renamed) |
| `gk_pak.c` | `gecko.pak`: the table, LZ4, the parts read as one file |
| `gk_art.c` | the gecko from the pack: 54 frames kept compressed in PSRAM (440 KB), the one on screen decoded when it changes; a skin is a 16 x 32 colour table |
| `gecko.c` | the app: the worker, the timer that pushes frames, touch and the IMU, the panels |
| `tools/gk_bench.c` | the test bench on the Mac (`tools/build.sh` -> `/tmp/gkb`): `frame`, `strip`, `corner` (frames through the first corner), `drive` (the bot runs: how far, how it ended), `bench`, `runs` |

The generator keeps the first 44 m and the first ~12 m after every corner
clear, no obstacles in the last 9 m before a corner, the first two corners
L-shaped (no T), and gaps only after 260 m. Difficulty (obstacle spacing,
two-lane blocks) and speed (8.5 m/s rising towards 18) follow the distance;
the world changes every 750 m. The bot runs 2-5 km on most seeds.

## Simulator switches

| | |
| --- | --- |
| `GK_PLAY=1` | straight into a run |
| `GK_AUTO=1` | the bot runs |
| `GK_SEED=n` | the same path every time |
| `GK_DIST=m` | start that far along (the speed, the difficulty and the world of that distance) |
| `GK_TRACE=1` | log every input and every event of the run |

The simulator reads `sim/sim_fs/apps/gecko.pak` (copy it there).

## Preferences

`gk_best` (metres), `gk_coins` (total), `gk_axis` (the twist: 0 X+, 1 X-,
2 Y+, 3 Y-), `gk_sfx`, `gk_skin` (0 leopard, 1 green, 2 orange, 3 blue).

## The gecko in Blender

`tools/blender/gecko.py` builds the gecko from code (no .blend): a metaball
torso and head, tapered tubes for the limbs and the tail, splayed toes
ending in round pads, amber eyes with slit pupils. Poses are data (`POSES`:
`run`, `happy`), skins are colours (`leopard`, `day`, `crested`, `tokay`).
`sample.png` and `sample_happy.png` are the approved style sample.

```bash
cd apps/gecko/tools/blender
/Applications/Blender.app/Contents/MacOS/Blender -b -P gecko.py -- --out /tmp/g --pose happy --view front,face,game,top
```

## The gecko of the game

`tools/blender/game_renders.py` poses `gecko.py`'s model frame by frame and
renders it from the game's own camera, the feet at the world's origin
(which the camera sees at (184, 319.5)): a lighting pass on grey and a
region pass, as for the watchface (the same ids and palettes). gecko.py is
not changed by it, so the watchface's frames are not either.

| Cycle | Frames | When |
| --- | --- | --- |
| `run_c` | 8 | running; the frame follows the distance (a stride is 3.6 m), so the legs keep pace with the ground |
| `run_l`, `run_r` | 8 + 8 | the same turned 18 degrees: a lane change, and the camera catching up after a corner |
| `jump` | 6 | 1-4 by the vertical speed: pushing off, rising, spread at the top, reaching for the ground |
| `slide` | 4 | squatting low and skating on its feet under a beam (0.75 m tall; the beams are at 1.05 m) |
| `fall` | 6 | pitching forward off the edge, arms flailing |
| `crash` | 4 | thrown back, eyes squeezed shut |
| `cheer` | 6 | the approved happy gecko, waving and hopping |
| `idle` | 4 | the menu: standing, breathing |

Arms and legs are plain and the spots are on the body and the tail only:
spots in a moving limb's own space would slide over it between frames.
`tools/pack_assets.py` packs the frames into `assets/gecko.pak` with the
skins' palettes; the bench draws them too (`GKB_PAK=assets/gecko.pak
GKB_SKIN=1 /tmp/gkb strip 3 60 out.ppm`).

```bash
cd apps/gecko/tools/blender
/Applications/Blender.app/Contents/MacOS/Blender -b -P game_renders.py -- --out ../../assets/gecko
cd .. && python3 pack_assets.py
```

## The worlds in Blender

`tools/blender/worlds.py` renders, for each world:

| | |
| --- | --- |
| textures | from straight above, lit by the game's sun, at twice their size: the lanes' flagstones, the curbs, a corner's mosaic, the side walls (from the side), the ground far below (canopy, abyss, dunes). They tile: every pattern is a function of whole cells or of the tile's UV through a torus (4D noise on (cos u, sin u, cos v, sin v)) |
| the horizon | an equirectangular panorama, 1536 x 72, 360 degrees round and 17 up: mountains, ruined towers, mesas, lost in each world's haze with the distance; the sky is still the game's gradient |
| obstacles | a log, a stone, a beam on two posts, a block (a mossy rock, a statue, a cactus), from a little above, 64 px a metre, the foot anchored |
| scenery | three tall things that stand on the ground below (giant trees, broken columns, hoodoos), 9 px a metre |
| coins | eight frames of a turn |

`tools/pack_assets.py` quantises each world's textures together to its 256
colours (each mip level resized from colour, then mapped), the horizon to
255 and a transparent 0, the sprites to RGB565 and alpha. In PSRAM the three
worlds take ~1.7 MB plus the sprites' mips, the gecko 0.44 MB (kept
compressed): all of it stays loaded, so a world change never reads the card
mid-run.

```bash
cd apps/gecko/tools/blender
/Applications/Blender.app/Contents/MacOS/Blender -b -P worlds.py -- --out ../../assets/world
cd .. && python3 pack_assets.py && cp ../assets/gecko.pak ../../../sim/sim_fs/apps/
```

## The watchface's pack

The gecko of the watchface (row S of the batch) walks on the glass, seen
from above. `tools/blender/face_renders.py` makes its frames from the same
shapes: the body is modelled straight and bent along a spine by a Curve
modifier, each pose being a curvature along the body (a walk's wave, a curl
to sleep, a wagging tail) plus where the feet, the eyes and the tongue are.
`tools/pack_face.py` packs them into `assets/face_gecko.pak` (**147 KB**)
and decodes the pack back into `assets/face_preview.png`, every frame in
every skin, as the proof of the format below.

```bash
cd apps/gecko/tools/blender
/Applications/Blender.app/Contents/MacOS/Blender -b -P face_renders.py -- --out ../../assets/face
cd .. && python3 pack_face.py
```

**What the frames are.** 128 x 128, orthographic from above, the head
towards the top of the canvas, the body's centre (the pivot, 0.8 m behind
the nose) at the canvas's centre (64, 64): the watchface turns the sprite
about it to where the gecko walks. 48 px a metre: 115 px from the nose to
the tail's tip along the body; the tail curls to the gecko's right so that
every frame stays inside the canvas. No shadow in the frames (the watchface
draws it, offset). The light comes from the canvas's top left, high.

| Pose | Frames | ms a frame | Loops | What |
| --- | --- | --- | --- | --- |
| `walk` | 8 (0-7) | 90 | yes | diagonal legs together, the spine's wave, the tail sweeping |
| `idle` | 4 (8-11) | 260 | yes | breathing, the tail's tip moving; frame 2 blinks (10) |
| `catch` | 6 (12-17) | 70 | no | a little lunge, the tongue out to 0.4 m ahead of the nose (frame 3, 15) and back |
| `happy` | 4 (18-21) | 150 | yes | eyes shut with joy, the head turning right and left, the tail wagging |
| `sleep` | 2 (22-23) | 1400 | yes | curled up, eyes shut, legs tucked, breathing |
| `cling` | 2 (24-25) | 110 | yes | flattened to the glass, legs and toes spread wide, a slight tremble |
| `lick` | 4 (26-29) | 150 | no | the tongue goes up to the right eye, which shuts (frame 2, 28) |
| the fly | 4 | 40 | yes | 24 x 24 from above, the wings' beat; final colour |

Frame numbers are their index in the frame table; the gecko's frames come
first, in the order above, then the fly's.

**The file**, little-endian:

| Offset | Size | |
| --- | --- | --- |
| 0 | 4 | `GKFC` |
| 4 | 2 | version, 1 |
| 6 | 2 | canvas, 128 |
| 8 | 1 | poses, 7 |
| 9 | 1 | skins, 4 |
| 10 | 1 | gecko frames, 30 |
| 11 | 1 | fly frames, 4 |
| 12 | 2 | the fly's size, 24 |
| 14 | 2 | `one`: the light that shows a palette colour as it is, 196 |
| 16 | 16 x poses | name (8 bytes, zero-padded ASCII), first frame (u8), frames (u8), ms a frame (u16), loops (u8), 3 bytes of padding |
| ... | 56 x skins | name (8 bytes), then 16 colours RGB888 indexed by region id |
| ... | 16 x frames | x, y, w, h (u16 each: where the crop sits in the canvas), offset of its data from the file's start (u32), its compressed size (u32) |
| ... | | the data: one LZ4 block per frame (the standard block format, no frame header; any LZ4 block decoder reads it) |

**A gecko pixel** is two bytes, rows of `w`, the crop's top left at
(x, y) of the canvas: byte 0 is `alpha4 << 4 | id`, byte 1 the light. The
colour is `palette[id] * light / one` per channel, clamped to 255 (a glint
goes over 196 on purpose); the alpha is `alpha4 * 17`. Decompressed size
`w * h * 2`.

**A fly pixel** is three bytes: RGB565 little-endian, then alpha (8 bits).
Decompressed size `w * h * 3` (its x, y are 0).

| Id | Region | leopard | day | crested | tokay |
| --- | --- | --- | --- | --- | --- |
| 0 | empty | | | | |
| 1 | back | F0BE48 | 52C83A | D8782E | 6A8CB8 |
| 2 | belly (hardly seen from above) | F8ECCE | E8EE9A | F4DCB0 | D8E2EE |
| 3 | spots | 3A2614 | D8301C | 7A3A16 | F08A30 |
| 4 | eye | E89A1C | E8B020 | D86A18 | E8C030 |
| 5 | pupil, shut-eye lines | 0C0A08 | the same | | |
| 6 | mouth, nostrils | 3A1A14 | the same | | |
| 7 | tongue | F07890 | the same | | |
| 8 | toe pads | F2D2AE | C8E890 | F0C090 | B8C8DC |
| 9 | glint | FFFFFF | the same | | |

A new skin is a new row of colours, here and in the pack (`SKINS` in
`pack_face.py`): no new render. For the dimmed watchface (AOD) there is no
separate pass: the silhouette is the alpha, and an outline its edge.
