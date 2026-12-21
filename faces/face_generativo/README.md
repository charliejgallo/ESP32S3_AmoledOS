# Generative art (`face.generativo`)

<img src="../../docs/img/face-generativo.png" width="200" align="right" alt="Generative art: a spirograph in neon">

The time over figures that draw themselves and change as it goes. Five
styles, or all five taking turns:

- **Spirograph:** hypotrochoids and epitrochoids (the gears of the toy, 5 to
  14 teeth on the ring, a smaller wheel inside or outside it, the pen anywhere
  from near its centre to past its rim) traced by a pen at an even pace. When
  one closes, the next starts with other gears over the old one, which fades
  in about a minute.
- **Lissajous:** a pen on two sines whose frequencies come from the time:
  across, 1, 2 or 3 as the hours go round (1 at one o'clock, 2 at two, 3 at
  three, 1 again at four); down, that plus one plus the quarter of the hour.
  So 2:3 at 23:05 and 2:6 (a 1:3) at 23:50. The phase between them drifts and
  the figure turns slowly; its trail is as long as the figure, the oldest part
  dim. A change of quarter glides into the new figure.
- **Fractal:** a slow dive into the Mandelbrot set towards one of ten points
  on its edge (the seahorse valley and nine more), each view a fifth deeper
  than the last, computed a few rows a frame from the middle outwards over the
  view before it. Deep enough (a view 4e-4 wide, where floats give out) it
  starts again somewhere else.
- **Tree:** a fractal tree that grows a level at a time, all its tips at once,
  sometimes three branches where it usually has two, and blossoms at the end
  of its eighth or ninth level. Then it stays as it is.
- **Flow:** forty particles following a field of smooth noise leave threads
  of colour, their tone the direction they go; the field changes slowly, so
  the threads drift and pile up.

**A new drawing** every 30 s to 10 min (one minute by default) and on **a
tap**: the drawing dissolves in two seconds and a new one starts, with other
parameters, another palette if it changes by itself, and the next style if
they take turns (a toast names it). A drawing is never the same twice.

**The time** is always on top: white, large, with a dark halo that keeps it
apart from whatever is behind it, and the date under it.

**Dimmed:** the last drawing, very faint (about a fifth of its brightness at most,
no white), still, and the time in grey.

<img src="../../docs/img/face-generativo-estilos.png" width="760" alt="The five styles: spirograph, Lissajous, fractal, tree and flow">

<img src="../../docs/img/face-generativo-paletas.png" width="760" alt="The flow in the seven palettes: rainbow, neon, aurora, fire, ocean, pastel and gold">

## Its page

<img src="../../docs/img/face-generativo-pagina.png" width="420" align="right" alt="The face's page in the portal">

At `<watch>.local/face_generativo`:

- **The style:** taking turns (the default), spirograph, Lissajous, fractal,
  tree or flow, each with a line saying what it does.
- **The colours:** changing by itself (the default: another palette with every
  new drawing) or one of seven: rainbow, neon, aurora, fire, ocean, pastel and
  gold.
- **The speed:** slow, normal or fast (the pens, the growth, the dive and the
  field at 0.5, 1 and 2).
- **A new drawing every** 30 s, 1, 2, 5 or 10 minutes.

The preview beside them draws the same styles with the same palettes and the
same ink as the watch (in JavaScript, at the scene's resolution); a click on
it starts another drawing, as a tap does on the watch.

The page writes `face_generativo.cfg` beside the face in the flash, `key=value`
lines:

| Key | Values |
| --- | --- |
| `estilo` | `alternar`, `espirografo`, `lissajous`, `fractal`, `arbol`, `flujo` |
| `paleta` | `auto`, `arcoiris`, `neon`, `aurora`, `fuego`, `oceano`, `pastel`, `oro` |
| `velocidad` | `lenta`, `normal`, `rapida` |
| `renovar` | seconds a drawing lasts, 15 to 3600 (the page offers 30 to 600) |

The face reads it when it is made, when the screen lights and every 10 s while
it is lit, so a save shows within 10 s: a new style starts at once, a new
palette recolours what is drawn. Without the file the styles take turns, the
palette changes by itself, normal speed, a new drawing every minute. When they
take turns, the style it is on is the preference `gen_turno` in the NVS, so
coming back from an app goes on with the round instead of starting it again.
It needs no card.

<br clear="right">

## How it draws

<img src="../../docs/img/face-generativo-variantes.png" width="760" alt="Dissolving after a tap, deep in the Mandelbrot set, a gold tree, and dimmed: the spirograph and the flow">

**The canvas** is face_common.h's half-resolution scene (184x224, doubled to
the screen), but what is kept is not colours: every cell has a level of ink
(0..255) and a tone (0..255, a place on the palette), 41 KB each in PSRAM.
Drawing adds ink (a line spreads it over the four cells round each point, so
it is smooth at any angle and any speed; the tree's thick branches are soft
round blots). A table of 256 tones x 64 levels (32 KB) turns them into
RGB565: dark to the full colour over most of the levels, the last fifth going
towards white, so fresh ink where strokes cross glows. Every palette is five
stops walked there and back, a ring, so a tone can wrap round without a seam.
Changing the palette, or dimming, is a new table and one repaint.

**Fading** takes a few levels off a band of rows each step, so the whole
screen is visited once a cycle (0.45 to 2 s, as long as the ink's life allows
with steps of a few levels) and the cost of fading is the same every frame;
a row with no ink costs nothing. How long ink lasts: the spirograph 70 s, the
flow 28 s, Lissajous 1.6 figures, the tree and the fractal until the next
drawing.

**Showing:** only the rows that changed since the last frame are made into
colours and presented, in as few bands as is cheap (face_draw.h's `fd_show`
does the same). A finished tree draws nothing at all.

**Pace:** the host calls every 50 ms; each style steps at its own rate, the
spirograph and the fractal 20 times a second (they touch few rows), the
Lissajous and the tree 15, the flow 8 (it touches rows all over the screen).

**The fractal** is computed in float, a row at a time from the middle
outwards, until it has spent 80,000 iterations in the frame (`FRACT_BUDGET`),
at least one row. The iterations allowed grow with the depth, 48 to 320; the
main cardioid and the period-2 bulb are skipped (they are inside). The colour
counts from the fewest iterations the last view had, so deep in it is not all
the brightest.

**Mounted again** (every app that closes mounts the face again) it starts a
new drawing and runs it a few seconds ahead before the first frame (the
spirograph 10 s, the flow 8, the tree 4, Lissajous 3; the fractal starts from
black, its rows being the expensive part), so it never comes back to an empty
screen.

**In the simulator:** `GEN_ESTILO=<style>` forces a style, `GEN_PALETA=<name>`
a palette, `GEN_SECS=<s>` runs that many seconds ahead before the first frame
(for screenshots), `GEN_SEED=<n>` fixes the randomness, `FK_BENCH=1` prints
every two seconds the frames that ran and the rows each showed. `getenv()`
answers NULL on the board.

## Measured

In the simulator only (its times say nothing about the board):

- All five styles draw, and taking turns goes from one to the next by itself
  at each renewal (seen with `renovar=15`: the spirograph, then the flow); a
  tap dissolves the drawing and the next one starts two seconds later.
- Dimmed, the last drawing stays very faint and still, the time in grey; lit
  again, it carries on.
- Its page against `tools/portal_dev_server.py`: saving writes the file, and
  the face, lit, changed from the spirograph in neon to the tree in gold
  within 10 s.
- Rows shown a frame with `FK_BENCH=1` (of 224, while drawing; the
  simulator's own frame rate is not the board's, so the rows a second are
  rows a frame times the style's pace): the spirograph 8-12 (about 200 rows a
  second, under one screen), the fractal 24-28, the tree 55 while it grows and
  0 once it is grown, the Lissajous 90-95 (some four screens a second at 15
  frames), the flow 130 (about four screens a second at 8 frames). For
  comparison, the Kaleidoscope sends nineteen whole screens a second.
- `create()` allocates ~700 KB, all in PSRAM (the scene, the canvas, the time's
  mask and face_clock.h's buffers, the ink, the tones, the table, the tree's
  tips).

**Still to measure on the watch:** `face_fps` and `face_busy` for each style
(the ceiling is ~40 %): the Lissajous and the flow touch the most rows, the
fractal spends the most CPU (`FRACT_BUDGET` and `STEP[]` are the knobs, and
the flow's `NPART`); that a finished tree drops to 0; the internal heap beside
them; how long `create()` takes with its run ahead (every app that closes
mounts it again); whether the thin lines read on the panel and the halo keeps
the time legible over the brightest fractal.

`face_generativo.so`: 20 KB, face ABI 1, 63 symbols.

## For the general README

A row for the faces' table:

> **Generative art** (`face.generativo`): the time over figures that draw
> themselves and change as it goes: spirographs, Lissajous curves that come
> from the time, a slow dive into the Mandelbrot set, a growing fractal tree
> or threads of colour on a field of noise, or all of them in turn. A new
> drawing every 30 s to 10 min, or with a tap. Style, seven palettes or
> changing by itself, speed and renewal on its page, `/face_generativo`.
