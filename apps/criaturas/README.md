# Criaturas

A sanctuary of mythical creatures for AmoledOS that grows a little at a
time and keeps producing while the watch sleeps. Open it, collect, decide
one thing, close it: a visit takes under a minute. A dynamic app: it
produces a `criaturas.so` that goes to `/sdcard/apps/`.

```bash
./tools/build_apps.sh criaturas
cp apps/criaturas/build/criaturas.so /Volumes/<sd>/apps/
```

<img src="../../docs/img/app-criaturas.png" width="200"> <img src="../../docs/img/app-criaturas-ficha.png" width="200"> <img src="../../docs/img/app-criaturas-ausencia.png" width="200">

<img src="../../docs/img/app-criaturas-bestiario.png" width="200"> <img src="../../docs/img/app-criaturas-duelo.png" width="200"> <img src="../../docs/img/app-criaturas-vuelo.png" width="200"> <img src="../../docs/img/app-criaturas-runas.png" width="200">

## How it plays

- **The sanctuary.** Six nests in a 2 x 3 grid, two open from the start; the
  others are bought with essence (1.5 k, 15 k, 200 k, 3 M). Each creature
  produces essence by the hour; the number at the top is all you have and
  under it what the sanctuary makes an hour.
- **Eggs.** The incubator holds one egg at a time. It costs essence and takes
  from one minute (phoenix) to four hours (yeti) to hatch, and it hatches
  with the app closed: when it is due, it goes into the first free nest, or
  waits for one ("¡Listo! Falta nido"). The very first egg, a phoenix, is
  free and hatches in twenty seconds.
- **Ten species, in a chain.** Fénix, Dragón, Kitsune, Grifo, Unicornio,
  Kraken, Hidra, Mantícora, Basilisco, Yeti. Raising one opens the next
  one's egg.
- **Growing.** A creature's page upgrades it, level 1 to 10: production
  x1.6 a level, the price x1.9. From level 5 it is an adult: it is drawn
  bigger and it can cross.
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

Every creature is drawn by `tools/gen_art.py` with Lumbre's pencil
(`apps/lumbre/tools/px.py`): solid shapes with a surface normal, lit from
the upper left and quantised to six steps of a ramp, with an outline. Each is
rendered at the size it is shown, never scaled up on the watch: 64 and 48
pixels (adult and young) in the nests and the games, 128 and 96 on its page,
in duels and cards. The silhouette is anti-aliased from a drawing four times
finer, and the eyes are round, with a glint.

The script keeps not the colour but which colour: each pixel is a palette
index (five bits) and its alpha (three), and the maps are run-length coded,
215 KB in all. So the watch paints any body with any element's palette - a
rare creature costs no art of its own - and the bestiary's 32-pixel cells
are the small adult averaged 2 x 2. The palettes come from four base colours
per element through `px.ramp()`.

```bash
python3 apps/criaturas/tools/gen_art.py                     # main/cr_art_data.c
python3 apps/criaturas/tools/gen_art.py --preview sheet.png  # all of it, to look at
```

## The drawing, and what it costs

LVGL objects over still backgrounds (APP-GUIDE 6.1 and 6.4). A creature is
an `lv_image` with its three looks - idle, action, eyes shut - painted once
into RGB565A8 buffers in PSRAM when it appears or grows up. One timer at
125 ms (8 frames a second at most) gives each creature, every 2.5 to 8
seconds, a short action: a blink, a flap or a hop, of 3 to 6 frames, which is
swapping the image's source or moving it a few pixels. In between nothing is
invalidated; the numbers are written once a second and only when they
changed; with the screen off or dimmed the timer returns at once. The games
run their own 33 ms timer, only while they are open, and keep the screen on.

Memory, all in PSRAM: up to 220 KB of images for six adults in the nests
(three looks of 64 x 64 each), 150 KB for the creature on its page, 220 KB
for the bestiary only while it is open. The `.so` is 260 KB, most of it the
art.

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

## Files

| | |
| --- | --- |
| `main/criaturas.c` | the screens, the card, time, saving, the creatures' small actions |
| `main/cr_game.c` | the rules: production, eggs, crosses, the time away, duel strength |
| `main/cr_mini.c` | Duelo, Vuelo and Runas |
| `main/cr_art.c` | decoding the maps into images, with a palette |
| `main/cr_art_data.c` | generated by `tools/gen_art.py` |
| `main/cr_text.c` | names of species and elements, numbers and durations |
| `tools/gen_art.py` | the art |
| `tools/cr_harness.c` | the rules on the Mac |

Preferences, all `cr_*`: the essence (two halves), the fraction, the stamp,
the nests open, each nest (species, element and level in one integer) and
its rest, the egg and when it hatches, the bestiary (four integers), the
arena rank and the births.

## For the general README

**Criaturas** — a sanctuary of mythical creatures that grows a little at a
time and keeps producing while the watch sleeps: open it, collect, decide
one thing, close it. Ten species from the phoenix to the yeti hatch from
eggs that take from a minute to four hours; two adults of different
elements cross into one of 90 rare creatures for a bestiary of 10 x 10; and
three short games with a creature (a duel, a flight after stardust, a rune
sequence) pay in essence. On opening, what the sanctuary made while you were
away, up to twelve hours, all from the saved time: nothing runs in the
background.

| <img src="docs/img/app-criaturas.png" width="200"><br>**Criaturas** — a sanctuary of mythical creatures that keeps producing essence while the watch sleeps: ten species from the phoenix to the yeti, eggs that hatch with the app closed, nests to open and creatures to raise to level 10. On opening, "Mientras no estabas": what it made since the last visit, up to twelve hours. | <img src="docs/img/app-criaturas-bestiario.png" width="200"><br>Two adults of different elements cross into a rare one: the body of the first in the colours of the second. Ten bodies by ten elements are the bestiary, 10 pure and 90 rare. Duel, Flight (tilting the watch, in the hand or on the wrist) and Runes are short games with a creature that pay in essence. | <img src="docs/img/app-criaturas-ficha.png" width="200"><br>The creatures are drawn by a script at the size they are shown, 64 and 128 px, with an anti-aliased edge; each pixel is a palette index, so any body takes any element's colours. Every few seconds one blinks, flaps or hops at 8 fps; in between, nothing is drawn. More in [apps/criaturas/README.md](apps/criaturas/README.md). |
