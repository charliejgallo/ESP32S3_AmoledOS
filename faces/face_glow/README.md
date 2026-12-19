# Touch glow (`face.glow`)

<img src="../../docs/img/face-glow.png" width="200" align="right" alt="Touch glow: the time on black with three green neon strokes of different ages, the newest bright, the oldest dim">

A black screen with only the time. **Wherever a finger touches or drags, a
neon trace lights up** and fades by itself, the way a UV lamp leaves a
glowing mark on photoreactive paper: a white-hot flash under the finger, a
quick drop to the neon's colour, then a long dim afterglow until the screen
is black again, with only the time.

<br clear="right">

<img src="../../docs/img/face-glow-desvanecido.png" width="760" alt="Three strokes fading over 15 s: at 0.3 s white-hot with a halo, at 1.5 s neon, at 4 and 8 s dimmer and thinner, at 13 s a faint trace">

## The glow

- **A bright core and a soft halo.** Across a stroke the finger leaves a
  core with soft edges and, round it, a glow close to the core and a faint
  wide bloom. The brightest part goes white, so a fresh stroke is a white
  line in a coloured halo, like a lit neon tube.
- **The fade imitates phosphorescence**: half of it a quick exponential
  (the flash is gone in the first few percent of the time), half a slow
  tail that lingers dim for most of it. The halo starts lower on that curve
  than the core, so it dies first: a trace thins as it fades.
- **Touching a dim trace again** lights it again, as the lamp would.
- **The time** is a mask over the glow with a dark halo round the digits,
  so it reads over the brightest neon.

<img src="../../docs/img/face-glow-variantes.png" width="760" alt="The rainbow, fine cyan, thick magenta, orange, and dimmed (only the time, in grey)">

## Its page

<img src="../../docs/img/face-glow-pagina.png" width="760" alt="Its page: a preview to draw on, the eight colours, the width and how long a trace takes to fade">

`/face_glow` in the portal writes `face_glow.cfg` beside the face in the
flash; the face reads it when it is made, when the screen lights and every
10 s while lit. Its preview runs the face's own model (the curve, the
profile, the colours): draw on it with the mouse or a finger.

| Key | Values | |
| --- | --- | --- |
| `color=` | `verde` (default), `cian`, `azul`, `violeta`, `magenta`, `rojo`, `naranja`, `arcoiris` | the neon. With the rainbow the colour of what is drawn turns with the time (a full turn every 4 s), so a long stroke is a gradient; each cell keeps its own. A new colour recolours what is still glowing. |
| `grosor=` | `fino`, `medio` (default), `grueso` | the core 6, 9 or 14 px wide; the halo grows with it |
| `desvanecido=` | `5`, `15`, `30` (default), `60`, `120`, `300` | seconds until a trace is black |

## The finger

The same as Jardín zen, with one change:

- **A touch glows at once** where it lands, even a tap.
- **A stroke that sets off up or down** is held back for its first 120 ms:
  a quick flick in that time is still the system's (up the launcher, down
  the control centre) and leaves only the dot where it started.
- **A stroke that sets off sideways** is the face's after 6 px, however
  fast. On the bare face a sideways swipe does nothing, and LVGL calls any
  stroke of more than 30 px a swipe: at 120 ms a brisk stroke would have
  been taken by the system before the face could claim it.
- Once a stroke is the face's, the system's swipes are held off
  (`aos_ui_block_gestures`) until the finger lifts, and the long press while
  drawing is the face's too. **A finger held still** is the long press and
  opens the picker; so does the double tap.
- The touch reports nothing below y = 395, so the bottom strip cannot be
  drawn on.

**Dimmed**: the time in grey on black; whatever was glowing is cleared, and
the screen lights again black.

## How it is drawn

- **Half resolution**: 184x224 cells of 2x2 pixels, through
  `faces/common/face_common.h` (the scene doubled by hand, the time as a
  mask, straight to the panel when nothing is over the face).
- **A phase per cell, not a brightness**: `u` (0 just lit, 4095 black) is
  where the cell is on the afterglow curve; its brightness is `curve[u]`.
  Fading is the same for every cell, `u += du`, with `du` from the time that
  passed and the fade chosen. A deposit that is brighter than what a cell
  has left moves it back to the phase of that brightness (`inv[]`).
- **A colour table**, 64 hues x 256 brightnesses, so a cell is one lookup.
- **Only what glows**: each row keeps the span of its lit cells and the
  fade walks those spans only; only the rows whose colours changed are
  shown, in runs. When everything is black `frame()` returns at once and
  nothing is drawn until the next touch. `frame_ms` is 40: at most 25
  frames a second while something glows.
- **Its own clock**, not `frame()`'s `dt`: back from an app, what was
  glowing has gone on fading all the while.
- Everything in PSRAM: the canvas 330 KB, the scene 82 KB, the phases 82 KB,
  the hues 41 KB, the colour table 32 KB, the strips 29 KB: about 600 KB.

`GLOW_DEMO=1` in the simulator draws three strokes of different ages, for
the screenshots; `GLOW_DEMO=2` the three fresh, to watch them fade;
`GLOW_BENCH=1` prints every two seconds the frames that ran, those that drew
and the rows they showed. `getenv()` answers NULL on the board.

## Measured

In the simulator only (its times say nothing about the board):

- Strokes drawn through the real touch path (`AOS_SIM_KEYS` drags and taps)
  light under the finger and fade to black. A fast sideways drag is the
  face's; a fast drag downwards opens the control centre and leaves a dot;
  a slow vertical drag is drawn; a finger held still opens the picker.
- `GLOW_BENCH=1` with a 5 s fade and two strokes across the screen: 25
  frames a second while they fade (about 120 of the 224 rows a frame),
  then **0 frames drawn** once they are black.
- Six create/destroy cycles through the picker without errors.
- Its page against `tools/portal_dev_server.py`: saving writes the file,
  and the face, lit, changes colour within 10 s, recolouring what still
  glows.

**Still to measure on the watch:** `face_fps` and `face_busy` while drawing
(a slow stroke, fast scribbles over the whole screen) and while a full
screen fades, with each fade; that both drop to 0 once it is black; the
internal heap beside them; how long `create()` takes (it builds the tables:
every app that closes mounts it again); whether the 6 px sideways rule and
the 120 ms rule feel right on the wrist and in the hand; whether the white
core and the dim tail read on the real panel (RGB565 gives the tail few
steps); and how the screen timeout meets the longer fades (dimming clears
the glow).

`face_glow.so`: 16 KB, face ABI 1, 55 symbols.

## For the general README

**Touch glow** (`face.glow`): a black screen with only the time; wherever
a finger touches or drags, a neon trace lights up with a white-hot core and
a soft halo, then fades like a mark on photoreactive paper, quickly at first
and then lingering dim, until only the time is left. The colour (seven neons
or a rainbow that turns with time), the width and how long it takes to fade
on its page, `/face_glow`. All black, it draws nothing.

Its column in the table of faces (an image row and a link row):

| |
|---|
| <img src="docs/img/face-glow.png" width="110"> |
| [touch glow](faces/face_glow/README.md) |
