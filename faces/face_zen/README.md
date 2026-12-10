# Jardín zen (`face.zen`)

<img src="../../docs/img/face-zen.png" width="200" align="right" alt="Jardín zen: raked light sand round the time, three stones, a few furrows drawn by a finger">

A karesansui round the time: raked sand, a few stones, the rings of the rake
round each stone and round the time, straight lines across the rest. **Drag
a finger over the sand and a rake follows it**, four tines wide, cutting new
furrows through the pattern. They fade by themselves over the hours, slowly
softening into the sand, until it is raked clean again.

<br clear="right">

<img src="../../docs/img/face-zen-variantes.png" width="760" alt="Light, grey and dark sand with furrows of different ages, and dimmed; the waves, circles and squares patterns, and the dark sand with the squares and two stones moved">

## The garden

- **The sand** is a height field lit by a grazing light from the upper
  left: the ridges catch it, the furrows fall into shade, and every grain
  is part of the height, so the light picks out a fine texture over the
  whole screen. Three sands: **clara** (light, the default), **gris** (grey)
  and **oscura** (dark). Dark costs the least battery on the AMOLED.
- **The pattern** (`patron=`): **lineas**, straight lines as in the old
  gardens, with rings round the stones and the time; **ondas**, gentle waves;
  **circulos**, rings round the time across the whole screen; **cuadros**,
  a chequerboard of squares raked one way and the other (ichimatsu). Where
  two sets of rings meet they merge, as a rake would do it.
- **The stones**: up to five, small, medium or large, placed anywhere from
  the page. Each one is a granite boulder seen from above: an irregular
  outline (from its position, so it keeps its shape), a dome lit from the
  same side as the sand, speckled grains, a soft shadow down to the right
  and a dark line where it sits in the sand. The rings round it follow its
  outline and round off as they go out.
- **The time** lies on the sand like a flat stone, with its own soft shadow;
  the date, optional, under it. The rings go round a fixed island, the size
  of "00:00", so the pattern does not shift as the minutes change.

## The finger

<img src="../../docs/img/face-zen-surcos.png" width="760" alt="Two furrows raked with the finger; then three furrows fading, in the simulator's fast demo, until the sand is clean">

- **Put a finger down and drag it**: the rake follows, four tines and the
  sand it pushes aside into a low rim on either side. A furrow raked over
  another takes its sand, as a real rake does; old ones show under new ones
  only at their edges.
- **They fade over the hours**: after 1, 3, **6** (the default), 12 hours or
  a day, set on the page. They stay crisp a while and then give way faster,
  the furrow flattening into the pattern under it. Nothing moves meanwhile:
  the fading is worked out every 30 s and a furrow is drawn again only when
  its strength drops a step (one of 32: every ~11 minutes for six hours).
- **Kept**: the furrows go to `face_zen.surcos` beside the face in the flash
  a couple of seconds after the finger lifts, and come back after an app,
  a restart or the next morning, faded as much as the time that passed.
- **Rake it all now**, on the page, smooths everything at once.

### What the system keeps, and what the face takes

A face that draws with the finger shares it with the system's gestures. What
it does:

- **A quick swipe is still the system's**: up opens the launcher, down the
  control centre, from anywhere on the sand. A stroke is held back for its
  first 120 ms; if the finger swept far enough in that time to be a swipe,
  the system takes it and nothing is drawn.
- **A slower stroke is the face's**: after those 120 ms (and 6 px of travel)
  the furrow appears from where the finger came down, and the system's
  swipes are held off (`aos_ui_block_gestures`) until it lifts, so a long
  furrow can then go fast and in any direction.
- **The picker**: a finger held still on the sand is the long press, and it
  opens, as on every face; so does the double tap. While raking, the long
  press is the face's (LVGL sends it even while the finger moves), so
  raking slowly never opens it.
- **What cannot be done**: a furrow that starts with a fast flick is a
  swipe, not a furrow; begin a little slower and it rakes. A tap draws
  nothing. Anything below y = 395 can be seen but not raked (the touch
  reports nothing lower).

The 120 ms, and whether a quick start to a furrow feels lost, are the thing
to try on the watch: `ARM_MS` in `face_zen.c`.

## Its page

<img src="../../docs/img/face-zen-pagina.png" width="760" alt="Its page: the preview, where stones are placed and dragged, the sand, the raking, the stones, how long furrows last, the date">

`/face_zen` in the portal: the preview is drawn as the watch draws it (the
same heights, the same light, the same stones); **touch the sand to place a
stone** and drag it, and give it a size or take it away. The sand, the
pattern, *no stones* or *the usual ones*, how long a furrow lasts, the date,
and *Rake it all now*.

It writes `face_zen.cfg` beside the face, `key=value` lines:

| Key | Values |
|---|---|
| `arena` | `clara` (default), `gris`, `oscura` |
| `patron` | `lineas` (default), `ondas`, `circulos`, `cuadros` |
| `piedras` | `x,y,size;...` up to five, screen pixels, size 1-3 (default `74,78,3;286,352,2;330,398,1`) |
| `borrado` | hours until a furrow is gone: 1, 3, 6 (default), 12, 24 |
| `fecha` | `1` (default) or `0` |
| `rastrillar` | a counter: when it changes, every furrow is smoothed away |

The face reads it when it is made, when the screen lights and every 10 s
while lit (not while a finger is down).

## Dimmed

Black, the time in grey and the date darker. Nothing moves and nothing is
drawn until the minute changes.

## How it draws

- **The pattern's heights** are made once into `hb`, a byte a pixel at the
  screen's resolution (165 KB): the phase of the lines, or the distance to
  the nearest stone or to the time's island inside the rings (a smooth
  minimum where rings meet), through a table of the raked profile, plus a
  slow undulation and the grain. Only when the settings change.
- **The finger's furrows** are a distance field at half resolution: per
  cell, which stroke is nearest and how far (two bytes, 82 KB). A segment
  marks the cells within 22 px of it. A pixel reads its cell (and averages
  the distance with its neighbours of the same stroke), looks up the
  furrow's profile and how much of the sand it takes by that distance, and
  blends the base height toward it by the stroke's weight.
- **A pixel** is that height's slope toward the lower right, plus the grain,
  minus the stones' and the text's shadows, through a 256-colour table of
  the sand (computed in floats and rounded: truncating to RGB565 turned the
  dark sand green); then the stones' sprites and the text over it.
- **Only what the finger touches**: each segment marks a rectangle; at most
  30 times a second `frame()` makes those pixels again into the canvas' own
  buffer and shows their rows, straight to the panel when nothing is over
  the face (whole rows, two PSRAM strips of 20, as `face_common.h` does),
  through LVGL otherwise. Still, `frame()` returns at once and draws
  nothing.
- **The stones** are sprites made once (their colour, their coverage and
  their shadow: 15-53 KB each by size).
- Everything is in PSRAM: the canvas 330 KB, the heights 165 KB, the
  furrows 82 KB, the strokes' points 26 KB (40 strokes of up to 160 points;
  a longer furrow chains into the next), the strips 29 KB, the default
  three stones ~100 KB: about 730 KB.

`ZEN_DEMO=1` in the simulator draws three furrows two hours apart, for the
screenshots; `ZEN_DEMO=2` makes the hours seconds (they fade in 40 s, looked
at every 2 s). `getenv()` answers NULL on the board.

## Measured

In the simulator only (its times say nothing about the board):

- Furrows raked through the real touch path (`AOS_SIM_KEYS` drags of 0.9
  and 1.4 s) appear under the finger; the system's swipes are held off from
  120 ms to the finger lifting and given back after it. A 120 ms flick up
  from the sand opens the launcher and draws nothing, also right after a
  furrow; a finger held still opens the picker.
- The furrows are saved and come back after a restart; *Rake it all now*
  smooths them within 10 s. With the hours made seconds, three furrows fade
  step by step to clean sand.
- Its page against `tools/portal_dev_server.py`: saving writes the file,
  and the face, lit, changes sand, pattern, stones and date within 10 s.

**Still to measure on the watch:** `face_fps` and `face_busy` while raking
(slowly and fast, a long furrow across the screen) and with the finger
still (should be 0 % busy); the internal heap beside them; how long
`create()` takes (the heights and the stones are made there: every app that
closes mounts it again), and the full redraw when the screen lights or a
setting changes; whether 120 ms lets swipes through and still rakes a
furrow that starts briskly, on the wrist and in the hand; whether the
grazing light reads on the real panel, and how much the light sand costs
against the dark one.

`face_zen.so`: 24 KB, face ABI 1, 59 symbols.

## For the general README

**Jardín zen**, a karesansui round the time: raked sand with up to five
stones, the rings of the rake round each stone and round the time, lines,
waves, circles or a chequerboard across the rest, lit by a grazing light
that picks out every grain. Drag a finger over the sand and a rake follows
it, cutting new furrows; they fade by themselves over the hours until the
sand is raked clean again. A quick swipe is still the launcher or the
control centre. Sand, pattern, stones (placed by touch on the page) and how
long a furrow lasts on its page in the portal.

| |
|---|
| <img src="docs/img/face-zen.png" width="110"> |
| [jardín zen](faces/face_zen/README.md) |
