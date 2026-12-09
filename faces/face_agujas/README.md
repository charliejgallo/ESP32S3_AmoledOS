# Hands (`face.agujas`)

<img src="../../docs/img/face-agujas.png" width="200" align="right" alt="Hands">

The time written by twenty-four small round clocks. Each clock has two
hands, and the hands are the strokes of the digits: every digit is a block
of 2x3 clocks, the hours in the top three rows and the minutes in the bottom
three. When the minute changes, every hand turns at once to its new place,
and for a couple of seconds the screen is a field of hands moving together
before the new time settles out of it.

<img src="../../docs/img/face-agujas-baile.png" width="760" alt="A change of minute, 14:27 to 14:28, in the swirl: circles, then rays, then the time">

## The digits

A clock draws with its two hands from its centre to its rim: a corner is two
hands at a right angle, a straight stretch two hands in line, the end of a
stroke the two hands on top of each other. Two hands cannot make a T, so where
a stroke would need three (the middle bar of a 3, a 6, an 8 or a 9) it stops
at the edge of the clock beside it: that small gap is the face's
handwriting.

A clock a digit does not use (the left column of a 1, the space in a 4 or a
7) is **free**: its hands are drawn at about 40 % against the dial, so they
read as background, and they **hang with gravity**. On the table they rest
on a diagonal; in the hand they hang down, and when the watch moves they
swing like pendulums and settle, the two hands damped a little differently
so a swing parts them. On a digit they are full brightness; a clock that
goes from free to a stroke (or back) brightens or fades along the dance.

## The dances

<img src="../../docs/img/face-agujas-baile.gif" width="184" align="right" alt="The swirl, moving">

A change of minute is one of these, chosen on its page; **mixed** (the
default) takes a different one each minute, and on the hour always the
swirl:

- **Wave** (`ola`): every hand makes one turn, the two hands of a clock
  opposite ways, the clocks setting off one after another: along a diagonal,
  the other diagonal, from the middle outwards, or from the top down.
  About 2.6 s.
- **All together** (`juntas`): every clock to a vertical line, then all open
  and close like scissors twice, then to the time. About 4.1 s.
- **Swirl** (`remolino`): the hands lie along circles round the middle of the
  grid, turn a quarter into rays, and go home, from the middle out.
  About 5 s.
- **At random** (`azar`): each hand its own way, one or two turns, with its
  own start and speed. About 3 s.

Each movement starts with a slight pull back and ends a touch past its mark
before it settles, the give of a mechanism.

A **shake** undoes the time: every hand spins off its own way, then they
find it again. A **tap** writes the date for five seconds, the day above and
the month below (`09` over `12` is the ninth of December), with a wave each
way; a second tap goes back at once. The long press is left alone: it opens
the picker.

## Between minutes

Nothing moves and nothing is drawn: the face costs nothing between one
minute and the next, except for the accelerometer (below) and a free clock
that is swinging.

With **the seconds** on (off by default) a small red dot steps round the rim
of every clock, once a second, all twenty-four together, like the seconds
hand of a station clock. Only the rows round the old and the new dot are
sent to the panel: six bands of about ten rows a second.

## The accelerometer

It is read about fifteen times a second while the face is lit and in view,
only when something uses it: a free clock on the screen with hanging on, or
the shake on. Both are on by default and both can be turned off on its page.
With the watch flat (gravity under 0.3 g in the screen's plane) the free
clocks rest on their diagonal instead of pointing somewhere random.

## Its page

<img src="../../docs/img/face-agujas-pagina.png" width="560" alt="Its page in the portal: a preview that dances, the palettes, the dial, the dance, and the switches">

`<watch>.local/face_agujas` writes `face_agujas.cfg` beside the face in the
flash, `key=value` lines:

| key | values | |
|---|---|---|
| `agujas` | `#RRGGBB` | the hands' colour, white by default |
| `esfera` | `oscura`, `contorno`, `nada`, `blanca` | the dials: very dark grey (default), only the rim, nothing, or white like the wall clocks (black hands on them; it lights seven times as much of the screen) |
| `baile` | `variado`, `ola`, `juntas`, `remolino`, `azar` | the dance |
| `segundos` | `0`, `1` | the seconds' dot |
| `cuelgan` | `1`, `0` | the free clocks hang with gravity |
| `sacudir` | `1`, `0` | a shake undoes the time |

Six palettes set the hands and the dials in one go: Night (white on dark
grey), Wall (black on white), Amber, Mint, Sky (the last two on rims only)
and Bare (white hands, no dials). Its preview draws the same grid and the
same dances, and turns to the next minute every few seconds to show them.
The face reads the file when it is made, when the screen lights and every
10 s while it is lit. It keeps no preference and needs no card.

<img src="../../docs/img/face-agujas-variantes.png" width="760" alt="In the hand, with the free clocks hanging; Wall with the seconds; Amber; Sky; Bare; the date; dimmed">

## Dimmed

No dials, the hands thinner (5 px instead of 7) and grey, the free clocks
empty: just the strokes of the four digits. The new time is drawn once a
minute, without the dance; when the screen lights, the clocks show the
time at once (a glance must read), and the next change of minute dances.

The mean light of the screen in the simulator (linear, 0 to 1): dimmed
0.0073 (Digital dimmed: 0.008); lit 0.06 on dark dials, 0.03 on rims, 0.41
on white ones.

## How it draws

At full resolution, in PSRAM, without LVGL objects beyond one canvas:

- The dial is the same for every clock, so it is drawn once into a tile of
  74x74 (11 KB) when the face is made or its colours change.
- A clock that changed is that tile copied into the canvas (368x448 RGB565,
  330 KB) and its two hands drawn over it with soft edges: each pixel of the
  box round the two hands is the nearer of the two segments, so where they
  overlap the edge is not blended twice, and a square root is taken only on
  the edge itself.
- Only the clocks whose hands moved (or whose brightness or seconds' dot
  changed) are drawn, and only their rows presented: straight to the panel
  in strips of 20 whole rows, in two PSRAM buffers that take turns
  (`aos_hal_display_blit`, as `faces/common/face_common.h` does), when
  nothing is over the face; through LVGL otherwise. The canvas is always
  current, so LVGL draws the right pixels whenever it has to.

Every buffer is `malloc`/`calloc` of more than 1 KB or `heap_caps_malloc`
with `MALLOC_CAP_SPIRAM`: about 370 KB of PSRAM, nothing internal.

### What a dance costs

Counted in the simulator (`AGUJAS_BENCH=1` prints one line per dance), from
10:58 to 10:59; the simulator runs it at 30 frames a second, and the work
per frame is what the board will do:

| dance | clocks redrawn a frame | hand pixels a frame | rows sent a frame |
|---|---|---|---|
| wave | 16 | 26 000 | 356 of 448 |
| all together | 20 | 27 000 | 406 |
| swirl | 18 | 37 000 | 362 |
| at random | 18 | 28 000 | 399 |
| shake | 19 | 33 000 | 419 |

So a frame of a dance is about 18 tile copies (100 KB through PSRAM), 30 000
pixels of distance to two segments, and 80-90 % of the screen's rows pushed
to the panel (the whole-screen push is ~16.5 ms). The guess for the board is
20-30 frames a second during a dance; the dance is timed by the clock, not by
frames, so a slower board shows fewer steps of the same length. A minute
costs one dance, 2.6-5 s, and nothing else.

## In the simulator

```bash
cd sim && AOS_SIM_FACE=face.agujas ./build/amoledos_sim
```

Development switches, read with `getenv()` (NULL on the board, so they cost
nothing there):

| | |
|---|---|
| `AGUJAS_HORA=14:27` | show that time, then run from it |
| `AGUJAS_DEMO=1000` | with `AGUJAS_HORA`: the next minute 1000 ms in, to look at a dance |
| `AGUJAS_BAILE=ola` | force a dance: `ola`, `juntas`, `remolino`, `azar`, `mareo` (the shake) |
| `AGUJAS_SEED=3` | the same random choices every run |
| `AGUJAS_DUMP=<dir>` | a PPM of the canvas every 100 ms while it dances |
| `AGUJAS_BENCH=1` | the cost of each dance, one line |

Checked there: every digit and the date; the five dances; the free clocks
hanging with the posture "in the hand" (`i` three times) and following the
mouse; the shake (`AGUJAS_BAILE=mareo`); the tap for the date and back; the
dimmed look (`a`); the four dials and the seconds; its page against
`tools/portal_dev_server.py` (the palettes, saving writes the file, the face
takes it within 10 s).

**Still to measure on the watch:** `face_fps` and `face_busy`
(`/api/status`) during a dance, for the wave and the swirl at least, with
the internal heap beside them; `face_busy` between minutes with the
accelerometer on (expected 1-2 %, its reads) and with the seconds on; that
the shake triggers on a real shake and not on a brisk wrist turn (its
threshold is a guess: three changes of more than 0.7 g within a few hundred
ms); and how the free clocks swing in the hand and in the pocket-watch case.

`face_agujas.so`: 16 KB, face ABI 1, 46 symbols.

## For the general README

**Hands, a watchface.** The time written by twenty-four small round clocks,
whose hands are the strokes of the digits. When the minute changes every
hand turns at once, in a wave, all together, in a swirl or at random, and the
new time settles out of it; the clocks a digit does not use hang with
gravity and swing when the watch moves. A shake undoes the time, a tap shows
the date. Colours, dials and the dance from its page in the portal.

| | |
|---|---|
| <img src="docs/img/face-agujas.png" width="110"> | <img src="docs/img/face-agujas-baile.png" width="420" alt="A change of minute in the swirl"> |
| [agujas](faces/face_agujas/README.md) | a change of minute, in the swirl |
