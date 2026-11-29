# Respirar

Guided breathing for AmoledOS. A flower on a black screen opens while you
breathe in, stays open while you hold, and closes while you breathe out, with
the word and the count above and inside it. A dynamic app: it produces a
`respirar.so` that goes to `/sdcard/apps/`.

```bash
./tools/build_apps.sh respirar
cp apps/respirar/build/respirar.so /Volumes/<sd>/apps/
```

<img src="../../docs/img/app-respirar.png" width="200"> <img src="../../docs/img/app-respirar-menu.png" width="200"> <img src="../../docs/img/app-respirar-fin.png" width="200">

## How it works

- **Four patterns.** 4-7-8 (in 4, hold 7, out 8), box (4-4-4-4), coherence
  (5-5, six breaths a minute) and your own. Tap *Propio* once to choose it and
  again (the pencil) to set its four phases, from 1 to 12 seconds for the
  breaths and 0 to 12 for the two holds.
- **One, three or five minutes.** A session is a whole number of breaths, the
  nearest to the time chosen, and it ends on an out-breath: 4-7-8 for three
  minutes is nine breaths, 2:51. The time left is at the bottom.
- **A three-second lead-in** ("Preparate"), while the flower opens from a seed.
- **Sound, optional.** A soft bell (the firmware's `aos_hal_beep()`, a sine
  with a fast attack and a long decay) at every change: up for the in-breath,
  down for the out-breath, a third note for the holds, and three notes at the
  end. The speaker button on the menu turns it off. The watch has no
  vibration motor, so this is the only cue that does not need the eyes.
- **A tap, the back gesture or the side button pauses**; the pause offers
  *Seguir* and *Terminar*, and back from the pause ends the session.
- **The summary** gives the time, the breaths, the pattern and the **streak of
  days**: a day counts when you breathe at least a minute in it, and the
  streak survives until the end of the next day. Best streak, sessions today
  and the totals are kept too. Without the time set there is no streak, and
  the summary says so.

The screen stays on only while a session runs (`KEEP_AWAKE` set and cleared
live through `self->desc.flags`); the menus time out as usual.

## The drawing, and what it costs

The flower is not an LVGL object. It is drawn into a 300x300 RGB565 canvas in
PSRAM by `rs_flower.c`, which never touches LVGL and is tested on its own.

**Every pixel's colour depends only on where it is, never on how big the
flower is.** The outline is `r(θ) = R · (0.8 + 0.2 · sqrt|sin 3θ|)`, six
petals with a tip straight up; each pixel stores `s`, its distance from the
centre divided by that outline, and is inside the flower of size R exactly
when `s < R`. Its colour comes from its distance (deep teal in the heart, mint
towards the rim, lavender at the very edge) and its angle (the middle of each
petal a little brighter), dithered with a 4x4 Bayer matrix so the gradient
shows no rings. What a pixel shows is that colour times an alpha that depends
only on `R - s`: full inside, a 1.25 px ramp at the edge and a 6 px glow
outside. So when R changes, the only pixels that can change are those with `s`
near the old or the new R: a thin ring. Everything inside it stays as it was.

Each frame walks one quadrant (the flower is symmetric about both axes),
writes only the pixels whose value changed, mirrors them, and reports the
change as at most 24 rectangles (six bands of rows per half, a rectangle per
side, joined across the middle when they meet), which are what gets
invalidated. Measured in the simulator and in `tools/rs_harness.c`: **about
7.6 % of the screen per frame**, against 100 % for a full repaint.

**It is drawn by distance, not by time.** A 33 ms timer (LVGL's refresh
period) works out where the edge should be and draws only once it has moved
a pixel since the last frame. The edge never jumps more than 1.9 px; the fast
middle of an in-breath runs near 30 fps, the slow ends of a breath and the
holds cost next to nothing. The harness compared both ways over whole
one-minute sessions:

| | frames drawn per second | pixels pushed per second | largest jump of the edge |
| --- | --- | --- | --- |
| fixed 15 fps, 4-7-8 | 9.5 (15 while it moves) | 122 000 | 2.2 px |
| fixed 20 fps, 4-7-8 | 12.5 (20 while it moves) | 158 000 | 1.7 px |
| **by distance, 1 px, 4-7-8** | **7.8 (31 at the peak)** | **99 000** | **1.9 px** |
| by distance, 1.25 px, 4-7-8 | 5.9 (19 at the peak) | 75 000 | 2.4 px |
| **by distance, 1 px, box** | **9.2** | **119 000** | **2.0 px** |
| **by distance, 1 px, coherence** | **11.8** | **154 000** | **1.9 px** |

The 1 px step was chosen: smoother than a fixed 15 fps and cheaper. At the
board's ~0.28 µs a pixel for a canvas (46 ms for a whole screen,
`bench_full_refresh()`), 99 000 pixels a second is under 3 % of one core. The
glow costs almost nothing: with 2 px instead of 6 the pixels per frame drop
from 12 700 to 11 100, because what dominates is how loosely the rectangles
fit the ring.

Memory, all PSRAM: the canvas 176 KB, the tables 83 KB (`s` 45, colour 22, the
colour-by-alpha table 16), and the contexts, allocated with
`heap_caps_malloc(MALLOC_CAP_SPIRAM)` on the board so that not even the small
ones land in internal RAM. Building the tables when the app opens is ~22 500
`atan2f`/`sqrtf`/`powf`.

### Measuring it on the watch

The app logs what it drew, once a minute and at the end of every session, to
`/api/log`:

```
respirar: session: 466 frames in 60 s (7.7/s), 7.6 % of the screen each, 16 ms drawing the flower
```

(that line is the simulator's, 4-7-8 for a minute; on the board the last
number is the one worth reading). Together with `/api/mem?fps=10` during an
in-breath (rendered frames per second; expected near 30) and the firmware's
own `frame X ms = draw + flush` line, and the internal heap of
`/api/status` with the app open and closed (it should not move).

## Development switches

Simulator only (`getenv()` is NULL on the board):

- `RESPIRAR_RUN=1` starts a session as soon as the app opens.
- `RESPIRAR_FAST=n` runs sessions n times faster, for the summary.

```bash
AOS_SIM_VIEW=demo.respirar RESPIRAR_RUN=1 RESPIRAR_FAST=20 ./build/amoledos_sim
```

`tools/rs_harness.c` compiles with plain `cc` (the command is at its top):
it plays whole sessions of each pattern at several frame rates and both
drawing policies, checks every incremental frame against a full repaint and
that every changed pixel lies inside a reported rectangle, prints the table
above, and checks the day arithmetic and the streak.

## Files

| | |
| --- | --- |
| `main/respirar.c` | the screens, the session timer, sound, preferences |
| `main/rs_flower.c` | the flower: tables, incremental drawing, rectangles |
| `main/rs_core.c` | patterns, the timeline of a session, days and the streak |
| `tools/rs_harness.c` | the bench |

Preferences, all `resp_*`: the pattern, the minutes, the sound, the own
pattern (four bytes in one integer), the last day counted, the streak, the
best streak, sessions that day, and the totals.
