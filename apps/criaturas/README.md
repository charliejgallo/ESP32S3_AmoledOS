# Criaturas

A sanctuary of mythical creatures for AmoledOS that grows a little at a
time and keeps producing while the watch sleeps. Open it, collect, decide
one thing, close it: a visit takes under a minute. The creatures are 3D,
modelled and rendered in Blender by script, and they evolve through four
forms as they grow. A dynamic app: a `criaturas.so` and its art,
`criaturas.pak` (3.5 MB), both in `/sdcard/apps/`.

```bash
./tools/build_apps.sh criaturas
./tools/install_apps.sh <ip> criaturas          # the .so and assets/criaturas.pak
```

<img src="../../docs/img/app-criaturas.png" width="200"> <img src="../../docs/img/app-criaturas-ficha.png" width="200"> <img src="../../docs/img/app-criaturas-ausencia.png" width="200">

<img src="../../docs/img/app-criaturas-bestiario.png" width="200"> <img src="../../docs/img/app-criaturas-duelo.png" width="200"> <img src="../../docs/img/app-criaturas-vuelo.png" width="200"> <img src="../../docs/img/app-criaturas-runas.png" width="200">

## How it plays

- **The sanctuary.** A floating island with six nests, two open from the
  start; the others are bought with essence (1.5 k, 15 k, 200 k, 3 M). Each
  creature produces essence by the hour; the number at the top is all you
  have and under it what the sanctuary makes an hour. A tap on a creature
  opens its page.
- **Eggs.** The incubator holds one egg at a time. It costs essence and takes
  from one minute (phoenix) to four hours (yeti) to hatch, and it hatches
  with the app closed: when it is due, it goes into the first free nest, or
  waits for one ("¡Listo! Falta nido"). The very first egg, a phoenix, is
  free and hatches in twenty seconds.
- **Ten species, in a chain.** Fénix, Dragón, Kitsune, Grifo, Unicornio,
  Kraken, Hidra, Mantícora, Basilisco, Yeti. Raising one opens the next
  one's egg.
- **Growing and evolving.** A creature's page upgrades it, level 1 to 10:
  production x1.6 a level, the price x1.9. It changes form as it grows: a
  **cría** in its shell (levels 1-2), **joven** (3-4), **adulta** (5-7), which
  can cross, and **ascendida** (8-10), each species its own way: the
  phoenix's wings and tail of fire grow, the dragon's horns turn to crystal,
  the kitsune goes from one tail to three, five and nine, the hydra from one
  head to two, three and five, the manticore gets its wings...

  <img src="../../docs/img/criaturas-etapas.png" width="620">
- **Crosses.** Two adults of different elements give an egg with the body of
  the first and the element - the colours - of the second: a "Grifo de
  brasa" is a griffin in the phoenix's fire. A rare creature produces three
  times the average of its two species. Ten bodies by ten elements make the
  **bestiary** of 10 x 10: the ten pure ones on the diagonal and 90 rare
  ones around it, with the silhouettes still to find and, on a tap, how to
  get each one ("Cruzá Kitsune con Dragón, las dos adultas").
- **Releasing** a creature frees its nest and gives back half its egg's
  price. It stays in the bestiary.
- **Three games**, from a creature's page, each under a minute. Afterwards the
  creature rests ten minutes (it sleeps in its nest, "z z"), so the games
  add to the sanctuary instead of replacing it. The prize is minutes of the
  sanctuary's production, with a floor of 50 essence a minute so that they
  count at the start.
  - **Duelo**: turns against a wild creature. Attacking, a needle sweeps a
    bar: a tap in the green hits, in the gold is a critical. Defending, a ring
    closes on a circle: a tap when they meet blocks. Strength comes from the
    level, the species and being rare; every win climbs a rank of the arena,
    and the wild ones, the needle and the ring get harder. 8 minutes of
    production for a win, more with the rank.
  - **Vuelo**: thirty seconds catching stardust as it falls. The creature
    moves by tilting the watch, measured against how it was held when the
    game began, so it works in the hand and on the wrist alike, or by holding
    a side of the screen. Big stars are worth three, shadows take two away.
  - **Runas**: the creature lights runes in order, with a tone each, and they
    are repeated, one more each round. A minute of production a round.

The numbers were tuned with a greedy player (`tools/cr_harness.c`) who
visits every two hours: the dragon comes in the first sessions, the yeti in
about nine days of visits around the clock, so one to two weeks for a person.
The crosses and the games make it faster for whoever plays more.

## Time away

Nothing runs in the background. The game keeps the epoch second of its last
accrual; on opening, and when the screen comes back on with the app open,
`cr_advance()` counts what the sanctuary produced since then, **twelve hours
at most**, and the card says so: "Mientras no estabas... Pasaron 5 h 25 min.
El santuario juntó 1,6 M de esencia." An egg that was due in the middle of
the absence hatches at the moment it was due, and the time after it counts
with the new creature too. A clock that went back counts nothing. If the
watch's clock was never set, the game runs on the uptime and counts no time
away.

The game is saved in the app's own preferences file on the card
(`data/criaturas.prefs`, through `aos_hal_pref_*`): after every purchase,
once a minute, when the screen turns off and on leaving.

## The art

Monster Hop's recipe (`apps/monsterhop/tools/blender/SPEC.md`): every model
is built from scratch for each frame by a Python script for Blender 3.3, no
`.blend` in the repo, and rendered with Monster Hop's `mh_common` (Cycles on
Metal, its passes and its `meta.json`) through a camera of our own: 28
degrees down and 12 to the right, 72 px a metre, so the faces show.

- `tools/blender/cr_creatures.py`: the ten species in their four forms,
  chibi, from ellipsoids, tubes swept along curves, cones and membranes, with
  big glossy eyes. Four frames of an idle loop each (breathing, wings,
  tails, the embers of the ascended), at two sizes: the nests' and games'
  (72 px a metre) and the creature's page (twice that); a thumbnail of the
  adult for the bestiary; the egg; the essence crystal.
- `tools/blender/cr_scene.py`: the island, in its final colours, with the
  pixel where each nest lands.
- `tools/pack_assets.py`: everything into `assets/criaturas.pak`, LZ4 blocks,
  in 7 MB parts under `assets/card/` if it ever grows past 8 MB.

A creature is rendered as Monster Hop's characters are: `light` (the shading
on neutral grey) and `id` (the region of each pixel: body, wings, accent,
glow, belly, pupil, catchlight, shell), plus its shadow on the ground. The
pack keeps two bytes a pixel - the light, and the region with a 4-bit alpha -
and the watch colours it `palette[element][region] * light / 196`. So a rare
creature is the same frames with another element's palette: ten species
make a hundred creatures at no cost in art. The blink is the same trick: the
pupils painted in the body's colour. `tools/blender/cr_compose.py` does the
colouring in Python, for sheets and mock-ups, and holds the palettes the
packer writes into the pack.

```bash
cd apps/criaturas/tools/blender
B=/Applications/Blender.app/Contents/MacOS/Blender
$B -b -P cr_creatures.py -- --out ../../assets/render --all      # ~10 min, 330 images
$B -b -P cr_scene.py -- --out ../../assets/render
$B -b -P cr_creatures.py -- --out x --only kitsune --stages 0,1,2,3   # to look at one
cd ../.. && python3 tools/pack_assets.py                            # assets/criaturas.pak
```

## The drawing, and what it costs

LVGL objects over still backgrounds (APP-GUIDE 6.1 and 6.4). The island is
one image; a creature is an `lv_image` whose four idle frames and blink are
unpacked from the pack and coloured once into RGB565A8 buffers in PSRAM,
when it appears or evolves. One timer at 125 ms (8 frames a second at most)
gives each creature, every 2.5 to 8 seconds, a short action: a blink, its
idle loop twice, or a hop, which is swapping the image's source or moving it
a few pixels. In between nothing is invalidated; the numbers are written
once a second and only when they changed; with the screen off or dimmed the
timer returns at once. The games run their own 33 ms timer, only while they
are open, and keep the screen on.

Memory, all in PSRAM: the island (about 400 KB), up to 6 x 5 frames of the
nests' creatures (about 150 KB each for winged ascended ones, less for the
rest), the creature on its page at twice the size, the bestiary (220 KB)
only while it is open. The `.so` is 52 KB; the art is in the pack, read from
the card as it is needed.

## Development switches

Simulator only (`getenv()` is NULL on the board):

| | |
| --- | --- |
| `CRIATURAS_NEW=1` | start from the first egg, ignoring the saved game |
| `CRIATURAS_DEMO=1` | a sanctuary well on its way, for pictures |
| `CRIATURAS_AWAY=<s>` | as if the watch had been away `<s>` seconds: the time away, the cap, the summary |
| `CRIATURAS_SKIP=<s>` | each press of the physical button (space) moves the clock `<s>` seconds on |
| `CRIATURAS_RICH=<n>` | `n` more essence |
| `CRIATURAS_SHOW=<scr>` | open a screen: `beast`, `play`, `pick`, `incub`, `shop`, `best`, `duel`, `flight`, `runes` |

```bash
AOS_SIM_VIEW=demo.criaturas CRIATURAS_NEW=1 CRIATURAS_SKIP=600 ./build/amoledos_sim
AOS_SIM_VIEW=demo.criaturas CRIATURAS_AWAY=90000 ./build/amoledos_sim   # 25 h: counts 12
```

`tools/cr_harness.c` compiles with plain `cc` (the command is at its top):
it checks the time away, the cap, an egg hatching in the middle of an
absence, the clock going back, the waiting egg, crosses and rare production,
and plays sixty days as a greedy player to print when each species arrives.

## What to try on the watch

- Leave it for some hours and open it: the summary, and the essence.
- With the app open, let the screen turn off and come back after ten minutes:
  the summary again.
- Vuelo held in the hand and on the wrist: the creature should follow the
  tilt both ways, and holding a side of the screen too.
- That the nests' animation stops with the screen dimmed, and the heap.
- How long the island takes to appear on opening (six creatures, five frames
  each, unpacked from the card).

## Files

| | |
| --- | --- |
| `main/criaturas.c` | the screens, the card, time, saving, the creatures' small actions |
| `main/cr_game.c` | the rules: production, eggs, crosses, the time away, duel strength |
| `main/cr_mini.c` | Duelo, Vuelo and Runas |
| `main/cr_art.c` | colouring the pack's frames into images, by region |
| `main/cr_pak.c` | reading `criaturas.pak` (LZ4, in parts) |
| `main/cr_text.c` | names of species and elements, numbers and durations |
| `tools/blender/` | the creatures, the island, the colouring for sheets |
| `tools/pack_assets.py` | the pack |
| `assets/render/` | the renders (tracked, like Monster Hop's) |
| `tools/cr_harness.c` | the rules on the Mac |

Preferences, all `cr_*`: the essence (two halves), the fraction, the stamp,
the nests open, each nest (species, element and level in one integer) and
its rest, the egg and when it hatches, the bestiary (four integers), the
arena rank and the births.

## For the general README

**Criaturas** — a sanctuary of mythical creatures on a floating island that
grows a little at a time and keeps producing while the watch sleeps: open
it, collect, decide one thing, close it. Ten species from the phoenix to the
yeti, modelled in 3D in Blender, hatch from eggs and evolve through four
forms as they level up; two adults of different elements cross into one of
90 rare creatures for a bestiary of 10 x 10; three short games with a
creature (a duel, a flight after stardust, a rune sequence) pay in essence.
On opening, what the sanctuary made while you were away, up to twelve hours,
all from the saved time: nothing runs in the background.

| <img src="docs/img/app-criaturas.png" width="200"><br>**Criaturas** — a sanctuary of mythical creatures on a floating island that keeps producing essence while the watch sleeps: ten species from the phoenix to the yeti, eggs that hatch with the app closed, and creatures that evolve from a hatchling in its shell to an ascended form. On opening, "Mientras no estabas": what it made since the last visit, up to twelve hours. | <img src="docs/img/app-criaturas-bestiario.png" width="200"><br>Two adults of different elements cross into a rare one: the body of the first in the colours of the second. Ten bodies by ten elements are the bestiary, 10 pure and 90 rare. Duel, Flight (tilting the watch, in the hand or on the wrist) and Runes are short games with a creature that pay in essence. | <img src="docs/img/app-criaturas-ficha.png" width="200"><br>The creatures are 3D, built and rendered by Python scripts in Blender as Monster Hop's are, in four forms of four idle frames each. The pack keeps each pixel's shading and region, and the watch colours them, so any body takes any element's colours. More in [apps/criaturas/README.md](apps/criaturas/README.md). |
