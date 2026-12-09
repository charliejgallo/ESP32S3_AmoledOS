# Sorteos

Leaving things to chance, on the watch: a **coin**, a **wheel** of 2 to 12
numbered slices, and a **name drawn from a list**. You draw with the big
button, with the physical button, or by shaking the watch, worn on the wrist
or held in the hand. A dynamic app: it produces a `sorteos.so` that goes to
`/sdcard/apps/`, and its portal page `sorteos.html` goes next to it.

```bash
./tools/build_apps.sh sorteos
./tools/install_apps.sh <board-ip> sorteos      # the .so and the page
```

<img src="../../docs/img/app-sorteos.png" width="200"> <img src="../../docs/img/app-sorteos-moneda.png" width="200"> <img src="../../docs/img/app-sorteos-nombres.png" width="200">

## How it works

Three tabs at the top, remembered between visits.

- **Moneda.** *Lanzar* tosses a coin: it flies up, turns ten or eleven half
  turns and lands on *Cara* (gold) or *Ceca* (silver). The tally of the
  session is below.
- **Ruleta.** *Girar* spins a needle over a wheel of numbered slices; it slows
  down with a click at every line it crosses and stops well inside a slice,
  which lights up while the others dim. **-** and **+** set 2 to 12 slices.
  Below: the result and the last few.
- **Nombres.** *Sacar* runs the names of the current list past like a slot
  machine, slowing down until one stays, in yellow. **◀ ▶** change the list
  (when there is more than one). **Sin repetir** keeps the names already drawn
  out until everyone has come out (turns, teams, who does the dishes); the
  count says how many are left, *¡Salieron todos!* says when the round is
  over, and the next draw starts another round. The pool is saved per list,
  so it survives closing the app. Below: the last three names.

Every draw can also be started by **tapping the coin, the wheel or the name**,
by the **physical button** (a click; the long press stays the system's), or
by **shaking the watch**.

### The shake, on the wrist and in the hand

The detector is Dados', unchanged: every 100 ms it reads the accelerometer
and measures the size of the change since the previous reading; past 0.9 g it
is a shake, with 0.9 s of cooldown. It is a **vector difference**, so it does
not care which way the watch faces or which axis moves: worn on the wrist,
held in the hand in its pocket-watch case, or picked up from the table, a
flick reads the same. Two things are new:

- **0.7 s of arming after the app opens**, so that the gesture of opening it
  (raising the wrist, taking the watch out) is not a draw.
- **The accelerometer feeds the dice.** Every reading is stirred into the
  random generator (xorshift32, seeded from the uptime and the clock), and the
  shake that starts a draw stirs in the gyroscope too. Picks are uniform,
  without the bias of a bare modulo.

While a draw is running the accelerometer is not watched, and the cooldown
counts from the result.

## The lists: a file on the card and a portal page

Typing twenty names on a 368 px keyboard is what `docs/APP-GUIDE.md`
section 10 says not to do, so the lists come from the portal:
**`http://<watch>.local/sorteos`**, which the watch adds to the side menu by
itself. Each list is a card with its title and a box with one name per line;
*Agregar una lista*, *Borrar* and *Guardar en el reloj*. The page counts the
names, warns past the limits and points out characters the watch's fonts
cannot draw (anything beyond Latin-1, emoji for instance).

It writes one plain text file through the generic file API
(`/api/upload?dir=sd/data&name=sorteos.txt`), so **no firmware is involved**:

```
# Familia
Ana
Beto

# Fútbol 5
Juan Martín
...
```

A line starting with `#` opens a list and names it; every other non-empty
line is a name. Names before the first `#` form a list with no title. Blank
lines, a BOM, CRLF and spaces at the ends are ignored; repeating a name gives
it more chances. Limits: 12 lists, 64 names per list, 256 names in all, 47
bytes per name (cut on a UTF-8 boundary). The file can also be edited by hand
on the card.

**The app notices a save by itself.** While the *Nombres* tab is open it
looks at the file's date and size every 3 s and reloads it when they change,
keeping the list on screen if one with the same title is still there. A saved
"no repeats" pool is trusted only for the same names: each pool is stored with
a fingerprint of its list, and a list that changed starts afresh.

Without a file, the tab says so and gives the page's address, with the
watch's own name (`aos_hal_device_name()`).

## Drawing, and what it costs

Nothing is rotated or scaled, so LVGL never draws through a layer.

- **The coin** is one round `lv_obj` whose **width** follows `|cos|` of the
  turn while it rises and falls on a parabola; its colour is darkened as it
  turns edge-on, quantised to sixteen steps so a colour is written only when
  it changes. The engraved ring narrows with it and the word shows only while
  the face is turned enough to read. What gets redrawn per frame is the
  coin's box, at most 168 x 218 px.
- **The wheel does not turn; the needle does.** The wheel is a 232 x 232
  RGB565 canvas in PSRAM drawn by `so_wheel.c`: once per number of slices,
  `sw_layout()` works out for every pixel its slice and how much of it is
  disc, rim and dividing line (an `atan2f` and a `sqrtf` per pixel, with
  antialiased edges); `sw_paint()` turns that into colours with a table and
  three blends per pixel, and runs again only when a slice lights up. The
  needle is one `lv_line` whose object sits on the needle's bounding box, so
  each frame invalidates that box and nothing else. Measured on the Mac with
  `tools/sl_test.c`: layout 1.4 ms, paint 0.27 ms; on the board, at the usual
  20-30x, some 30-40 ms when the number of slices changes and under 10 ms
  when the result lights up, both while nothing moves.
- **The names** are one label whose text changes at most every 45 ms, picked
  at the largest font it fits in (48 px on one line, else 28 px wrapped) and
  centred in its box.

Memory, all PSRAM (`heap_caps_malloc(MALLOC_CAP_SPIRAM)` on the board, even
for the context): the canvas 105 KB, the wheel's per-pixel maps 210 KB, the
lists 13 KB, and a 24 KB buffer only while the file is read. `.bss` is 196
bytes. The internal heap should not move with the app open: worth checking
in `/api/status` on the watch.

## Files

| | |
| --- | --- |
| `main/sorteos.c` | the app: tabs, coin, wheel, names, shake, preferences |
| `main/so_lists.c/.h` | the lists file: format and parser, no LVGL |
| `main/so_wheel.c/.h` | the wheel into an RGB565 buffer, no LVGL |
| `web/sorteos.html` | the portal page that edits `data/sorteos.txt` |
| `tools/sl_test.c` | tests for the parser and the wheel, plain `cc` (command at its top) |

Preferences (`data/sorteos.prefs` on the card, since v0.20.0), all with the app's own `so_` prefix: `so_mode`,
`so_slices`, `so_list`, `so_norep`, and `so_pool<N>_lo/_hi/_sig` per list (13 characters at most). Translations:
`sim/sim_fs/lang/{en,de}/demo.sorteos.lang` (22 strings) and the name in
`_sistema.lang` (*Draws*, *Auslosen*).

## Development switches

Simulator only (`getenv()` is NULL on the board):

- `SORTEOS_MODE=0|1|2` opens on the coin, the wheel or the names.
- `SORTEOS_AUTO=1` draws once as soon as the app opens.
- `SORTEOS_SEED=n` fixes the random generator (the screenshots use it).

```bash
SORTEOS_MODE=1 SORTEOS_AUTO=1 AOS_SIM_VIEW=demo.sorteos ./build/amoledos_sim
```

The simulator has no shake, but its "in the hand" posture does: switching to
it (`AOS_SIM_KEYS="pose:3"`, or the `i` key) is a 1.3 g change and fires a
draw, as does a jump of the mouse tilt in that posture.

## What to try on the watch

- The shake, **held in the hand in the case** first and then on the wrist: a
  flick should draw, walking and raising the wrist to look should not. The log
  says `sorteos: shake N g` each time (`/api/log`).
- The wheel's spin: smoothness of the needle and that the clicks do not trail
  behind (they are spaced at least 70 ms). `/api/mem?fps=10` during a spin,
  with the internal heap of `/api/status`.
- The portal page: save a list with the app open on *Nombres* and see it
  arrive within 3 s.

## Row for the general README

| <img src="docs/img/app-sorteos.png" width="200"><br>**Sorteos** — leaving things to chance: a coin, a wheel of 2 to 12 numbered slices and names drawn from your lists. Draw with the button, the side button or by shaking the watch, on the wrist or in the hand. | <img src="docs/img/app-sorteos-moneda.png" width="200"><br>The coin turns by changing its width, the wheel's needle spins over a canvas drawn once: nothing is rotated, so LVGL never needs a layer. | <img src="docs/img/app-sorteos-nombres.png" width="200"><br>The lists are a text file on the card written from the app's own portal page, `/sorteos`, and the app reloads it by itself. *Sin repetir* keeps who already came out aside until everyone has. More in [apps/sorteos/README.md](apps/sorteos/README.md). |
