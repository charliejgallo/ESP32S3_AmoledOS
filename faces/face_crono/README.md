# Crono (`face.crono`)

<img src="../../docs/img/face-crono.png" width="200" align="right" alt="Crono: a round blue chronograph dial at ten past ten">

A dress chronograph, the dial of an expensive watch and nothing round it: a
tachymeter bezel, a textured dial, applied faceted indices, three recessed
subdials, a date window and faceted dauphine hands that catch the light as
they turn. No case, no lugs: the dial takes the whole screen, either round
or in the screen's own shape. **The chronograph works**: the mark on the
right edge at 2 o'clock starts and stops it, the one at 4 o'clock sets it
back to zero.

<br clear="right">

<img src="../../docs/img/face-crono-paletas.png" width="760" alt="Round and screen-shaped, each in Midnight, Ebony and Panda, and dimmed">

## Two shapes

- **Redonda** (round, the default): a circle as wide as the screen,
  368 px, on black. The bezel is the outermost ring; the corners stay black.
- **Pantalla** (the screen's): the dial is the screen's own rounded
  rectangle, with the tachymeter running round its edge, the scale on the
  rays from the centre as a square chronograph's is, its numbers turned to
  the edge they are on and upright along the bottom. The subdials have room
  to spread: the hours' one sits lower, the date under it.

Both are drawn by the same code: whatever follows the edge (the bezel, its
print, the minute track, the indices, the dimmed marks) is placed by the
distance to the edge, a circle's or a rounded rectangle's, and the rest is
scaled to the dial's size (the hands are 13-14 % longer than on the first
Crono, which had a case round it).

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
  The light comes from the upper left everywhere, and every hand and index
  casts a soft shadow down and to the right.

Three palettes, chosen on its page:

| | Dial | Metal | Chronograph hand |
|---|---|---|---|
| **Medianoche** (Midnight, the default) | blue sunburst | steel | orange-red |
| **Ébano** (Ebony) | black clous de Paris | yellow gold | gold |
| **Panda** | silver sunburst, black subdials | steel, black hands | red |

Panda is a light dial: on an AMOLED screen it lights far more pixels. Mean
light of the screen in the simulator (linear, 0 to 1):

| | Midnight | Ebony | Panda | dimmed |
|---|---|---|---|---|
| round | 0.064 | 0.030 | 0.19 | 0.0017 |
| the screen's | 0.088 | 0.036 | 0.34 | 0.0017 |

Panda costs three to four times the others lit; its page says so.

## The pushers

<img src="../../docs/img/face-crono-pagina.png" width="560" alt="Its page in the portal">

With no case there are no pushers to draw on it. What is left of them is
two short polished bars standing out of the right edge of the screen, where
the rays at 2 and 4 o'clock meet it (y = 118 and 330), as a pusher looks
from the front. The upper one starts and stops the chronograph; stopped, the
lower one sets it to zero. A push is told from any other touch by all of
these:

- **Only the edge counts.** The finger has to come down within 42 px of the
  right edge and 38 px above or below a mark. In the round dial that is the
  black corner and the bezel's rim; in the screen's shape the bezel. The dial
  never is: a tap on it does nothing, and the face does not take it.
- **The mark goes in under the finger**, and the chronograph answers as it
  comes out, like a pusher.
- **A push is short and still:** the finger comes up within 650 ms, without
  sliding more than 20 px or off the mark. A slide is nothing (the mark
  comes back out); a long press is the picker's, as on every face, and the
  mark comes back out without doing anything.
- **Reset only works stopped**, as on a mechanical chronograph: a brush
  against the lower mark while it runs cannot lose a time.
- **The touch that lit the screen is not a push:** presses in the first
  half second after waking are ignored.

One limit, the host's: two pushes of the same mark within a third of a
second are the double tap that opens the picker. The push still counts.

The chronograph counts up to 12 hours and goes round. Its state is the
preference `crono_st` (`run,acc_ms,start_epoch,start_uptime`), written only
when a push acts: it keeps running under an app, through the face being
mounted again, and across a restart. Within one boot it is timed by the
uptime, to the millisecond; after a restart by the clock (to the second). If
the clock was not set when it was started, a restart leaves it stopped
where it was.

## Its page

`<watch>.local/face_crono`, under Watchfaces: the palette and the shape,
with a sketch of the dial, and what the small seconds does with the
chronograph stopped. It writes `face_crono.cfg` beside the face:

```
paleta=medianoche|ebano|panda
forma=redonda|pantalla
segundero=salto|barrido
```

The face reads it when it is made, when the screen lights and every 10 s
while it is lit; a new palette or shape redraws the dial.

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
and its hand; the marks follow the shape. Redrawn once a minute, only where
a hand moved. Mean light in the simulator 0.0017 (Digital dimmed: 0.008).

## How it draws

Everything is at the screen's full resolution: at half of it (the way the
animated faces of `faces/common` draw) the print and the hands looked like a
picture of a watch.

- **The still part is drawn once** into `bg`, 368x448 RGB565 in PSRAM: the
  bezel, the gap and the dial's surface in one pass over the screen (each
  pixel's distance to the edge says which), then the track, the indices,
  the subdials, the text (LVGL draws each word once into an alpha scratch;
  the face places it turned along the edge, bilinear), the date window.
  Again only when the palette or the shape changes; at midnight only the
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
  a highlight), which is all the indices, the pushers' marks and the hands
  are.

PSRAM: `bg` and `big`, 330 KB each, and two 15 KB strips for the blit.
Nothing in internal RAM besides the context (about 400 bytes).

## Measured

### In the simulator

`CRONO_BENCH=1` prints every 5 s what went to the screen, counted as the
board sends it (whole rows):

| | draws a second | rows sent a second | pixels drawn a second |
|---|---|---|---|
| chronograph stopped, `salto` | 1.0 | 23-68 (5-15 % of a screen) | 1 300-5 000 |
| stopped, `barrido` (first Crono) | 8.0 | 330-400 (75-90 %) | 9 400-11 000 |
| running | 8.0 | 540-1 560 (120-350 %) | 110 000-190 000 |

The same in both shapes: the hands are the same size in both. Running, the
rows depend on where the chronograph's hand is: upright it spans about 190
rows, across 15. On the board a whole screen's blit is 16.5 ms, so running
costs the panel at most ~60 ms a second.

The dial is drawn in 2-6 ms on the Mac, which says nothing about the board;
the face logs it (`/registro`: `dial drawn in N ms`).

Checked in the simulator, in both shapes: start, stop, reset (ignored
while running); taps beside the band (on the dial, on the bezel further in)
doing nothing; the mark going in while held and a long press opening the
picker without touching the chronograph; the state across an app opened and
closed (same boot: timed by the uptime) and across a restart of the
simulator (timed by the clock); the page writing the file and the face
taking a new palette within 10 s while lit, and the shape from the file;
the three palettes and the dimmed look.

### On the watch

Measured on 2026-12-09, round shape, Midnight:

| | |
|---|---|
| the dial drawn (`dial drawn in N ms` in `/registro`) | 452-455 ms, every time the face is mounted (leaving an app or the picker); not when the screen dims and lights again |
| chronograph stopped | `face_busy` 0 % |
| chronograph running | `face_busy` 7-17 %, `face_fps` 36-38 (the calls; it draws 8 times a second) |
| internal heap | 139-152 KB |

The beat is cheap; the dial is not: at 452 ms it is four and a half times
the ~100 ms a face should take to mount, and it is paid on every return
from an app. The heavy parts are the per-pixel pass over the screen (a fast
atan2 a pixel for the sunburst, a square root a pixel for the round shape)
and the 40-odd words of text.

### Still to measure on the watch

- The screen's shape (`forma=pantalla`): the dial's time (its pass covers
  the whole screen) and `face_busy`.
- **The battery** lit, against Digital: stopped, running, and the Panda
  palette.
- That the marks are easy to hit and hard to hit by accident, on the
  wrist and in the hand; and how the screen-shaped dial's corners sit
  against the panel's real rounded corners (drawn for a 56 px radius).

`face_crono.so`: 28 KB (22 KB of `.text`), face ABI 1, 55 symbols.

## For trying it

| | |
|---|---|
| `CRONO_PALETA=ebano` | that palette, over the file's |
| `CRONO_FORMA=pantalla` | that shape, over the file's |
| `CRONO_DEMO=754000` / `754000,run` | the chronograph at 12:34, stopped / running |
| `CRONO_HORA=10:09:37` | that time, going on from there |
| `CRONO_BENCH=1` | what goes to the screen, every 5 s |

Only in the simulator: `getenv()` answers NULL on the board.

## For the general README

The paragraph, for the watchfaces' part:

> **Crono, a chronograph that works.** The dial of an expensive watch, on
> the whole screen: a tachymeter bezel, a sunburst or clous de Paris dial,
> applied faceted indices, three recessed subdials, a date window, and
> dauphine hands that catch the light as they turn. Round, or in the
> screen's own shape. A mark on the right edge at 2 starts and stops the
> chronograph and the one at 4 sets it to zero; its seconds beat eight times
> a second, like a movement at 28 800 vibrations an hour. Three palettes on
> its page: Midnight, Ebony and Panda. The dial is drawn once; each beat
> redraws only the hands that moved.

The row:

```
| <img src="docs/img/face-crono.png" width="110"> | <img src="docs/img/face-crono-paletas.png" width="420" alt="Crono round and in the screen's shape, in its three palettes, and dimmed"> |
| [crono](faces/face_crono/README.md) | round and the screen's shape: Midnight, Ebony, Panda, and dimmed |
```
