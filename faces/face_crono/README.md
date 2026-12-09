# Crono (`face.crono`)

<img src="../../docs/img/face-crono.png" width="200" align="right" alt="Crono: a blue chronograph dial at ten past ten">

A dress chronograph, the dial of an expensive watch: a polished case with
its lugs and crown, a tachymeter bezel, a textured dial, applied faceted
indices, three recessed subdials, a date window and faceted dauphine hands
that catch the light as they turn. **The chronograph works**: the pusher at
2 o'clock starts and stops it, the one at 4 o'clock sets it back to zero.

<br clear="right">

<img src="../../docs/img/face-crono-paletas.png" width="760" alt="Midnight, Ebony and Panda, and the face dimmed">

## The dial

- **The subdials:** at 9 the running seconds (the time's own seconds hand,
  as on a real chronograph); at 3 the chronograph's 30 minutes, with longer
  marks at 3, 6 and 9 minutes; at 6 its 12 hours. Recessed, with concentric
  azurage grooves and a wall that catches the light on its far side.
- **The centre seconds hand is the chronograph's**: at rest it stands at 12.
- **The bezel** is a tachymeter: start the chronograph at a mile post, stop
  it at the next, and the hand points at the speed in miles an hour (or any
  unit an hour).
- **The date** at 6, under the hours' subdial.
- **The hands** are dauphines: two long faces meeting at a ridge, each lit by
  where it looks, so as they go round the bright face and the dark one swap.
  The light comes from the upper left everywhere (case, indices, hands), and
  every hand and index casts a soft shadow down and to the right.

Three palettes, chosen on its page:

| | Dial | Metal | Chronograph hand |
|---|---|---|---|
| **Medianoche** (Midnight, the default) | blue sunburst | steel | orange-red |
| **Ébano** (Ebony) | black clous de Paris | yellow gold | gold |
| **Panda** | silver sunburst, black subdials | steel, black hands | red |

Panda is a light dial: on an AMOLED screen it lights far more pixels. Mean
light of the screen in the simulator (linear, 0 to 1): Midnight 0.092, Ebony
0.055, Panda 0.19, so lit it costs roughly twice the others; its page says
so.

## The pushers

<img src="../../docs/img/face-crono-pagina.png" width="560" alt="Its page in the portal">

The pusher at 2 starts the chronograph and stops it; stopped, the one at 4
sets it to zero. A push is told from any other touch by all of these:

- **Only the pushers count.** The finger has to come down on the pusher or
  the edge of the case right round it (between 148 and 230 px from the
  centre, within 17 degrees of the pusher). A tap on the dial, the bezel's
  other parts or the crown does nothing, and the face does not take it.
- **The pusher goes in under the finger**, and the chronograph answers as it
  comes out, like the real one.
- **A push is short and still:** the finger comes up within 650 ms, without
  sliding more than 20 px or off the pusher. A slide is nothing (the pusher
  comes back out); a long press is the picker's, as on every face, and the
  pusher comes back out without doing anything.
- **Reset only works stopped**, as on a mechanical chronograph: a brush
  against the lower pusher while it runs cannot lose a time.
- **The touch that lit the screen is not a push:** presses in the first
  half second after waking are ignored.

One limit, the host's: two pushes of the same pusher within a third of a
second are the double tap that opens the picker. The push still counts.

The chronograph counts up to 12 hours and goes round. Its state is the
preference `crono_st` (`run,acc_ms,start_epoch,start_uptime`), written only
when a pusher acts: it keeps running under an app, through the face being
mounted again, and across a restart. Within one boot it is timed by the
uptime, to the millisecond; after a restart by the clock (to the second). If
the clock was not set when it was started, a restart leaves it stopped
where it was.

## Its page

`<watch>.local/face_crono`, under Watchfaces: the palette, with a sketch of
the dial in its colours, and what the small seconds does with the
chronograph stopped. It writes `face_crono.cfg` beside the face:

```
paleta=medianoche|ebano|panda
segundero=salto|barrido
```

The face reads it when it is made, when the screen lights and every 10 s
while it is lit; a new palette redraws the dial.

## The beat, and the battery

The chronograph's seconds and the small seconds advance in eighths of a
second, as a movement at 28 800 vibrations an hour does. With the
chronograph running both beat together (one escapement drives both: the
small seconds steps on the chronograph's beats), so each beat is one draw.
With it stopped the small seconds jumps once a second (`segundero=salto`,
the default) or keeps beating eight times a second (`barrido`), and the
other hands move once every 10 s (the minute hand, a degree) or once a
minute (the hour hand, half a degree).

`frame()` is called every 25 ms so a beat lands within 25 ms of its time;
most of those calls compare two numbers and return. So `face_fps` in
`/api/status` reads 40 (the calls), not the draws.

Dimmed: black, twelve faint marks, the hour and minute hands in grey, and,
when the chronograph is not at zero, its minutes' subdial as six faint marks
and its hand. Redrawn once a minute, only where a hand moved. Mean light in
the simulator 0.0013 (Digital dimmed: 0.008).

## How it draws

Everything is at the screen's full resolution: at half of it (the way the
animated faces of `faces/common` draw) the print and the hands looked like a
picture of a watch.

- **The still part is drawn once** into `bg`, 368x448 RGB565 in PSRAM: the
  case, the bezel and the dial in one pass over the circle, the lugs, the
  crown, the indices, the subdials, the text (LVGL draws each word once into
  an alpha scratch; the face places it turned along the bezel, bilinear), the
  date window. Again only when the palette changes; at midnight only the
  date window, which is drawn opaque over its own box.
- **The hands are items**, each with the box it covered when last drawn.
  When one moves, its old box and its new one are copied back from `bg` into
  `big` (the canvas, another 368x448) and every item crossing them is drawn
  again, clipped, in order: the shadows, the hands, the chronograph's hand,
  the cap. Boxes that touch are merged; boxes sharing rows go to the panel as
  one band.
- **To the panel** by rows, with `aos_hal_display_blit`, as `faces/common`
  does, when nothing is over the face; through LVGL otherwise. `big` is
  always current, so LVGL never draws something old.
- The shapes are the face's own: a convex polygon filler that fills the
  inside of each row without measuring it and anti-aliases only the edges
  (one pixel, or a few for a soft shadow), a disc that can be a polished
  dome, and an environment-lit metal (bright up and to the left, dark below,
  a highlight), which is all the case, the lugs, the pushers and the hands
  are.

PSRAM: `bg` and `big`, 330 KB each, and two 15 KB strips for the blit.
Nothing in internal RAM besides the context (about 400 bytes).

## Measured

### In the simulator

`CRONO_BENCH=1` prints every 5 s what went to the screen, counted as the
board sends it (whole rows):

| | draws a second | rows sent a second | pixels drawn a second |
|---|---|---|---|
| chronograph stopped, `salto` | 1.0 | 46 (10 % of a screen) | 1 200-3 100 |
| stopped, `barrido` | 8.0 | 330-400 (75-90 %) | 9 400-11 000 |
| running | 8.0 | 475-1 400 (105-310 %) | 89 000-147 000 |

Running, the rows depend on where the chronograph's hand is: upright it
spans 170 rows, across 15. On the board a whole screen's blit is 16.5 ms,
so running costs the panel at most ~50 ms a second.

The dial is drawn in 2-6 ms on the Mac, which says nothing about the board;
the face logs it (`/registro`: `dial drawn in N ms`).

Checked in the simulator: start, stop, reset (ignored while running), the
pusher going in while held and a long press opening the picker without
touching the chronograph; the state across an app opened and closed (same
boot: timed by the uptime) and across a restart of the simulator (timed by
the clock); the page writing the file and the face taking a new palette
within 10 s while lit; the three palettes and the dimmed look.

### Still to measure on the watch

- **How long the dial takes to draw** (`dial drawn in N ms` in the log): it
  is drawn every time the face is mounted, after every app. The aim is
  under ~100 ms; the heavy parts are the per-pixel pass over the dial (a
  fast atan2 and a square root a pixel for the sunburst) and the 40-odd
  words of text.
- `face_fps` (40: the calls) and **`face_busy`** with the chronograph
  stopped and running, and with `barrido`; the internal heap beside them.
- **The battery** lit, against Digital: stopped, running, and the Panda
  palette.
- That the pushers are easy to hit and hard to hit by accident, on the
  wrist and in the hand.

`face_crono.so`: 28 KB (21 KB of `.text`), face ABI 1, 54 symbols.

## For trying it

| | |
|---|---|
| `CRONO_PALETA=ebano` | that palette, over the file's |
| `CRONO_DEMO=754000` / `754000,run` | the chronograph at 12:34, stopped / running |
| `CRONO_HORA=10:09:37` | that time, going on from there |
| `CRONO_BENCH=1` | what goes to the screen, every 5 s |

Only in the simulator: `getenv()` answers NULL on the board.

## For the general README

The paragraph, for the watchfaces' part:

> **Crono, a chronograph that works.** The dial of an expensive watch: a
> polished case, a tachymeter bezel, a sunburst or clous de Paris dial,
> applied faceted indices, three recessed subdials, a date window, and
> dauphine hands that catch the light as they turn. The pusher at 2 starts
> and stops the chronograph and the one at 4 sets it to zero; its seconds
> beat eight times a second, like a movement at 28 800 vibrations an hour.
> Three palettes on its page: Midnight, Ebony and Panda. The dial is drawn
> once; each beat redraws only the hands that moved.

The row:

```
| <img src="docs/img/face-crono.png" width="110"> | <img src="docs/img/face-crono-paletas.png" width="420" alt="Crono's three palettes, and dimmed"> |
| [crono](faces/face_crono/README.md) | Midnight, Ebony, Panda, and dimmed |
```
