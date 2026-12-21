# Christmas (`face.navidad`)

<img src="../../docs/img/face-navidad.png" width="200" align="right" alt="Christmas">

A Christmas tree with twinkling lights on a snowy night, under a crescent
moon, with the time above it. The snow falls, swaying, and **piles up** on the
ground, on the branches and on the presents. **Tilt the watch** and the snow
slides to the low side; **shake it** and it flies up and falls again.

Under the date, a small countdown: "4 days to Christmas", and on the night of
the 24th the hours and minutes to midnight ("2 h 30 min to Christmas"), then
"Merry Christmas!" all the 25th, and the same again to New Year. From 1
December to 6 January the tree; the rest of the year a winter night with a
cabin and pines and no countdown.

The lights, how much snow, the scene and the countdown are chosen on its page
in the portal, `<watch>.local/face_navidad`.

<img src="../../docs/img/face-navidad-variantes.png" width="760" alt="Standing, tilted left (the snow slides), just shaken, and dimmed">

## The countdown

<img src="../../docs/img/face-navidad-fechas.png" width="760" alt="The night of the 24th, Christmas Day, New Year's Eve, and the winter night after 6 January">

| When | What it says |
| --- | --- |
| 7 January to 23 December | "N days to Christmas" (from 1 December; all year if the page chose the tree) |
| 24 December until 18:00 | "1 day to Christmas" |
| 24 December from 18:00 | the hours and minutes to midnight, "2 h 30 min to Christmas", then "45 min to Christmas" |
| 25 December | "Merry Christmas!" |
| 26 to 30 December | "N days to New Year" |
| 31 December | as the 24th, to New Year |
| 1 January | "Happy New Year!" |
| 2 to 6 January | nothing: the tree is still up |

Days are counted by the calendar (the 24th is one day to Christmas at any
hour), with the modules' own arithmetic: a face has no `mktime`, and this
needs none (H. Hinnant's `days_from_civil`). A long language makes the line
smaller rather than letting the screen cut it.

## Its page

<img src="../../docs/img/face-navidad-pagina.png" width="420" align="right" alt="The face's page in the portal">

- **The lights:** coloured (the default), warm white, cold blue, or red and
  gold.
- **The snow:** a little, normal or a lot: how many flakes are in the air
  (20, 40, 70) and how much snow the ground keeps (1300, 2500, 3800 grains;
  past that, a flake that lands melts).
- **The scene:** by the date (the tree from 1 December to 6 January, the
  winter night the rest of the year), always the tree, or always the winter
  night.
- **The countdown:** on or off.

The preview beside them is a sketch of the face, not the face itself.

The page writes `face_navidad.cfg` beside the face in the flash, `key=value`
lines:

| Key | Values |
| --- | --- |
| `luces` | `multi`, `calidas`, `frias`, `rojas` |
| `nieve` | `poca`, `normal`, `mucha` |
| `cuenta` | `1` to show the countdown, `0` not to |
| `escena` | `auto`, `arbol`, `invierno` |

The face reads it when it is made, when the screen lights and every 10 s while
it is lit, so a save shows within 10 s. Without the file it is coloured
lights, normal snow, the countdown on, the scene by the date. It needs no
card.

<br clear="right">

<img src="../../docs/img/face-navidad-luces.png" width="620" alt="The four lights: coloured, warm white, cold blue, red and gold">

## How the snow works

Two kinds of snow:

- **In the air**, particles. Each has a depth: the far ones are dim, slow
  (16–22 px/s at the scene's half resolution) and pass behind the tree and the
  snow; the near ones are brighter, faster (22–30 px/s), the biggest three
  pixels wide (never taller: a row is what the panel costs), and they land. They fall along gravity, swaying across it, and
  are born again upwind when they leave the screen.
- **Lying**, a grid at the scene's resolution (184x224: a cell is 2x2 screen
  pixels), the same kind of cellular automaton as Sand's. A near flake that
  touches anything (the ground, the tree, a present, the cabin's roof, other
  snow) stops in the cell before it and becomes a grain. A grain falls along
  gravity, quantised to eight directions, or slides to one of the two cells
  beside that; failing that it steps across where the next cell over has a
  drop, so a heap rests at about 27 degrees instead of sand's 45 and spreads
  as snow does. **Standing, a grain that touches the tree stays where it
  landed**: that is what keeps a coat of snow along the branches, and the rest
  slides off to the tier below or to the ground.

Gravity is the accelerometer's (`aos_watchface_gravity`, read every frame),
low-passed over ~0.4 s. Within 14 degrees of upright the snow keeps still, so
the sensor's noise does not stir the heaps; past that it slides that way, and
the snow on the tree's low side falls off. Flat on the wrist, where the
screen's plane has little gravity in it, it leans back to standing (the Lava
lamp's rule), so the snow keeps falling down the picture. Upside down it all
goes to the top.

**A shake** is the jolt, the raw reading against a quicker low-pass (0.25 s):
over 0.6 g, a share of the lying snow (15 % for a small jolt, up to 60 %) is
thrown up against gravity, slowed by the air, and falls again; the screen's
edges keep it in.

When the face appears it already has snow: 55 % of the ground's share,
dropped grain by grain from just under the text and let settle (no
automaton, a few milliseconds).

## How it draws

The still scene (the sky's gradient, dithered so the dark blues do not band,
the stars, the moon, the ground, the tree with its shading and needles, the
garlands, the presents; or the winter night's hills, pines and cabin) is made
once into a buffer of its own when the face is made or the scene changes.

A frame draws again **only the rows something changed on**: where the flakes
are now and were the frame before, where snow moved or landed (and the rows
next to them, since a grain's shade depends on the cell above it), and the
rows of the lights and the star when they step. Each such row is made from
the still scene, then the lying snow (the side of a heap facing "up" bright,
the rest a shade bluer), the lights (each twinkling at its own rate: a soft
halo and a core), the star and the flakes; of those rows only the ones that
differ from the screen are sent. The time, the date and the countdown are
masks at full resolution with a dark halo, over everything.

The automaton runs only while something can move, two steps a frame, and
each step looks only at the rows where something changed in the step before
(a landing, a grain that moved, all of them after a tilt or a shake); once
nothing moved it sleeps until the next landing. Whether a cell is next to the
tree (where snow sticks) is worked out once with the scene.

**10 frames a second** (`frame_ms` 100), **the lights 4 times a second**.
The push to the panel costs by the row, so that is what was cut: in the
simulator ~65 of the scene's 224 rows a frame, standing, 85–100 while the
heap slides after a tilt.

**The first build was too heavy:** on the watch, 11–12 frames a second busy
50–54 % of the time, 195 ms to open. It copied and compared the whole scene
every frame, twinkled the lights every frame, had 70 flakes (some three rows
tall) at 12 frames a second, ran the automaton over every row with snow and
dropped the starting snow grain by grain from under the text. The simulator
showed ~125 rows a frame then: with the rate, 57 % fewer rows a second now.
The snow that is there when the face appears now falls straight to each
column's top instead of walking down to it, and the sky is made a row at a
time.

**The second build, on the watch** (2026-12-20): 9 frames a second, busy
26–29 % of the time, 69–74 rows a frame, ~26 ms inside each `frame()`;
196–315 ms to open. Once, right after installing it and restarting, it stood
still twice in a row (`face_fps` 0, the screen unchanging); a build with the
log on (`NAVIDAD_LOG`, below) never did it again, after restarts, changes of
face and waking from dimmed, and there is no other difference between the
two. If it comes back, that build's log says whether the host is calling
`frame()` at all. Since then the map of where snow sticks to the tree is
made from the tree's cells outwards, not by reading nine neighbours of every
cell, to open faster.

**Memory**, all PSRAM: the scene 82 KB, the grid, its stamps and the
tree-contact map 123 KB, the flakes 123 KB (room for a shake of 4400), plus
`face_clock.h`'s buffers (~560 KB).

**Dimmed:** black, the tree still and dark with its lights as dim dots and
the star dim gold (the winter night: the two pines and the cabin's window),
the time in grey, the date and the countdown dimmer. Nothing moves.

## What the simulator showed, and what to measure on the watch

In the simulator (which says nothing about speed): the snow piles on the
ground and coats the branches; tilted right or left the heaps slide to that
side and the low side of the tree sheds its snow; a shake throws the snow up
and it settles again within ~10 s; the countdown is right across the edges (checked
for every case above with a small harness of the face's own code, and on the
screen with `NAVIDAD_FECHA`); the page changes the face within 10 s; German
and the pseudo-language fit.

To measure on the watch, with `/api/status`:

- `face_fps` and `face_busy`, held still (the flakes falling, the snow at
  rest) and while tilting and shaking, on each snow setting. The aim is
  30 % or less (the first build: 50–54 %).
- The heap (`heap`) with the face on, against another face: everything is
  PSRAM.
- How long `create()` takes (the log's `face face.navidad opened ... in N
  ms`, and coming back from an app): it draws the scene and drops ~1400
  grains of snow.
- That a tilt in the TPU pocket-watch case slides the snow within a second or
  two, that flat on the wrist it stays still, and that raising the wrist does
  not count as a shake (`SHAKE_G` is 0.6 g, the Kaleidoscope's is 0.55).
- That the lights read as lights on the panel, and the dimmed tree is visible
  but dark.

**Development switches** (simulator only; `getenv()` is NULL on the board):
`NAVIDAD_FECHA="2026-12-24 21:30"` starts the face's clock there (the time
shown moves with it), `NAVIDAD_SACUDIDA=<ms>` shakes it at that uptime,
`NAVIDAD_SEED=<n>` makes the snow the same every run, for screenshots.
Uncommenting `#define NAVIDAD_LOG` in the source puts in the log, on the
watch too, when the face is made and in how long, every `set_aod`, the first
three `frame()` calls and every 10 s lit how many calls came, how many drew
and the rows a frame.
`FK_BENCH=1` prints the rows a frame sends.

## For the general README

A row for the faces' table and a line for the release notes, to be added by
whoever writes them:

> **Navidad**, a Christmas tree with twinkling lights on a snowy night: the
> snow piles up on the ground and the branches, slides where you tilt the
> watch and flies up when you shake it, and a small countdown under the time
> says how long until Christmas (on the night of the 24th, the hours and
> minutes to midnight) and then until New Year. After 6 January, a winter
> night with a cabin.

```
| <img src="docs/img/face-navidad.png" width="110"> |
| [navidad](faces/face_navidad/README.md) |
```
