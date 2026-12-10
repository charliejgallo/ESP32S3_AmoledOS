# Lava lamp (`face.lava`)

<img src="../../docs/img/face-lava.png" width="200" align="right" alt="Lava lamp">

The time in front of a lava lamp. Blobs of wax rise slowly from a pool,
stretch, melt into each other and sink again behind the digits: the low end
of the lamp warms them, the top cools them. **Tilt the watch** and the pool
slides to the low side, the heat goes with it and the blobs climb the other
way. **A tap on a blob** warms it and sends it up.

The colours of the wax and the liquid and the speed are chosen on its page in
the portal, `<watch>.local/face_lava`.

<img src="../../docs/img/face-lava-colores.png" width="760" alt="The six classic pairs: orange in purple, red in yellow, white in blue, pink in teal, green in midnight blue, embers in black">

## Its page

<img src="../../docs/img/face-lava-pagina.png" width="420" align="right" alt="The face's page in the portal">

- **The colours:** six classic pairs, orange in purple (the default), red in
  yellow (the 1960s original), white in blue, pink in teal, green in midnight
  blue and embers in black, or any two with the colour pickers. A light liquid
  lights most of the screen and the page says so: on an AMOLED that costs
  battery while the screen is lit. Embers in black costs least.
- **The speed:** slow, normal or fast (the lamp's time at 0.6, 1 and 1.7).
- **Smoother:** 25 frames a second instead of 12.

The preview beside them runs the same lamp as the watch (the same physics,
field and palette, in JavaScript), standing.

The page writes `face_lava.cfg` beside the face in the flash, `key=value`
lines:

| Key | Values |
| --- | --- |
| `cera` | the wax, `#rrggbb` |
| `liquido` | the liquid, `#rrggbb` |
| `velocidad` | `lenta`, `normal`, `rapida` |
| `fluida` | `1` for 25 frames a second, `0` for 12 |

The face reads it when it is made, when the screen lights and every 10 s while
it is lit, so a save shows within 10 s. Without the file it is orange in
purple, normal, 12 frames a second. It needs no card.

<br clear="right">

## How it moves

<img src="../../docs/img/face-lava-variantes.png" width="760" alt="Rising from the pool, a column stretching, tilted right and left, and dimmed">

Twelve balls of wax, radii 9 to 25 (in the scene's half-resolution pixels),
each with a temperature from 0 to 1:

- **Heat.** Along the lamp's axis, the low 16 % warms a ball, the top 16 %
  cools it fast and the middle cools it slowly. Small balls warm and cool
  faster than big ones (their rate goes as 1/radius), so they leave the pool
  first and the big ones linger in it.
- **Buoyancy.** Over 0.5 a ball rises, under it sinks, against a thick liquid
  (a drag that leaves ~15 px/s at most, some 15 s from the bottom to the top at
  normal speed); a slow sideways wander of its own keeps them from moving in
  file.
- **The wax together.** Where two balls overlap they push apart a little (on
  the screen they melt together; they do not collapse into a point), drag
  each other along and share heat. The glass is soft walls a little inside
  the screen, so the pool presses against the low edge and spreads along it.
- **The stretch.** Each ball is drawn longer along its velocity (up to 1.75
  times, with its width shrunk to keep its area), which is what pulls a rising
  blob out of the pool as a column with a neck.
- **The tilt.** The lamp's "down" is gravity in the screen's plane, through a
  low-pass of about a second. Flat on the wrist, where the screen's plane has
  little gravity in it, it leans back to standing (the bottom edge low), so the
  lamp keeps going face up. Upside down it works too: the pool goes to the top
  edge and the blobs rise down the screen.

The face starts with 40 s of lamp already run (physics only, 800 steps), so
it does not open on a heap of cold balls.

## How it draws

Metaballs, computed small:

1. **The field** at a quarter of the screen, 93x113 cells (cell *i, j* is
   the scene's pixel *2i, 2j*): every ball adds (1 − d²/R²)² with R 1.75 times
   its radius, only inside its own box. The wax is where the sum passes 0.42
   (one ball's edge at its radius), and below that the same sum is the soft
   glow round each blob. A second sum, weighted the same, says which side of
   the wax faces the bulb. Floats, from ~250 cells for the smallest ball to
   ~6 000 for the biggest one stretched.
2. **The palette:** 256 levels (128 is the wax's edge) for each of 32 bands
   across the lamp, made once per change of colours (16 KB). Low bands are
   lit by the bulb: brighter liquid, hotter wax. Under the edge: the liquid
   with the wax's glow coming up as the fourth power of the level; at the edge,
   8 levels of anti-aliasing; inside, the wax from a deeper rim to a lit
   middle.
3. **The scene**, 184x224: each pixel is the field doubled by linear
   interpolation and a palette read. Its band is linear in x and y along the
   lamp's axis (16.16), shifted up to 14 bands by which side of the wax faces
   the bulb (a blob is lit from below), with a 4x4 ordered dither so the
   liquid's dark gradient has no steps in RGB565. Per pixel: a few adds and a
   table read.
4. **The present:** `face_clock.h`'s `fk_show`, only the rows that changed
   (with the wax moving all over the lamp, most of them). The time and the
   date are its masks, at full resolution with a dark halo, so the wax passes
   behind them.

The host calls `frame()` every 40 ms; unless "smoother" is on, every other
call returns at once and the lamp draws 12 times a second. This is how the
setting changes the rate without a restart (the host reads `frame_ms` once,
when the face is mounted). **On the watch, `face_fps` counts the host's calls:
it should read ~25 either way**, and `face_busy` is what tells the two apart.

Memory, all PSRAM (`malloc`): the two fields 2 x 41 KB, their levels 2 x
10 KB, the palette 16 KB (~120 KB of its own), plus `face_clock.h`'s next
frame and digits (~120 KB) and `face_common.h`'s scene, canvas and strips
(~440 KB): ~680 KB, nothing internal.

**Dimmed:** the same field with a palette of black liquid and the wax at a
tenth of its colour, no glow, drawn once; the time in grey with a hint of the
wax. Nothing moves and there are no frames.

## What the simulator showed, and what to measure on the watch

Only the simulator: it says nothing about speed. There the throttle holds
(12.4 frames a second, 24.8 with "smoother") and a frame changes 80–95 % of
the scene's rows. To measure on the watch, with `/api/status`:

- `face_busy` at 12 frames a second and with "smoother", standing in the hand
  and flat on the wrist. Plasma and Fire, which also change most of the
  screen, get 19–24 fps at 65–85 % busy; this one should be well under that at
  12.
- The heap (`heap` in `/api/status`) with the face on, against another face:
  everything is PSRAM, so it should not move.
- That a tilt in the TPU pocket-watch case sends the pool to the low side
  within a second or two, and that flat on the wrist it still runs as if
  standing.
- That the light liquids (red in yellow, white in blue) are not too bright on
  the panel, and the dark ones not too dark (the liquid is 29–64 % of its
  colour, darkest at the top).

**Development switches** (simulator only; `getenv()` is NULL on the board):
`LAVA_SECS=<s>` runs that many seconds of lamp before the first frame
(default 40), `LAVA_SEED=<n>` makes the balls the same every run, for
screenshots.

## For the general README

**Lámpara de lava**, the time in front of a lava lamp: blobs of wax rise from
a pool, stretch, melt into each other and sink again behind the digits, and
the pool slides to wherever you tilt the watch while the blobs climb the
other way; a tap on a blob warms it and sends it up. Six classic pairs of wax
and liquid, or any two colours, and the speed, on its page in the portal; 12
frames a second, 25 with "smoother".

| <img src="docs/img/face-lava.png" width="110"> |
|---|
| [lámpara de lava](faces/face_lava/README.md) |
