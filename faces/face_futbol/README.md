# Football (`face.futbol`)

<img src="../../docs/img/face-futbol.png" width="200" align="right" alt="Football: a pitch seen from above with striped grass, the two goals, a ball near the centre, and the scoreboard over the stands reading 10 - 25">

A football pitch seen from above, with the time on the stadium's
scoreboard: **the hours are the home side's goals and the minutes the
visitors'** ("10 - 25" at 10:25), the two shirts beside the score and the
date under it. **A tap kicks the ball**, tilting the watch rolls it, and
when it goes into a goal the scoreboard shouts it.

<br clear="right">

<img src="../../docs/img/face-futbol-variantes.png" width="760" alt="A goal at the top with GOAL! on the scoreboard, the night pitch under floodlights with the keepers, other shirts, and dimmed">

## The ball

- **A tap kicks it away from the finger.** The nearer the tap, the harder:
  a tap touching the ball sends it the length of the pitch, one 200 px away
  barely moves it, further does nothing. Right on its centre it goes
  towards the far goal.
- **Tilting the watch rolls it**, against the grass's rolling resistance,
  so it slows and stops by itself. It bounces off the boards at the sides,
  off the goal lines and off the posts (a post rings).
- **Level is however the watch is held.** The gravity of the moment the
  screen lights is the reference, and it follows the gravity slowly (6 s):
  on the wrist, in the hand, standing or flat on a table, the ball rests
  until the watch is tipped from there, and a tip held long enough becomes
  the new level. A tip of under about 5 degrees does not start it (the
  grass holds it), so the hand's tremor and the IMU's noise leave it still.
- **Where it was left** is kept in the NVS and is where it is the next time
  the face appears.

## The goal

When the whole ball is over the line between the posts:

- **"¡GOL!" in the watch's language** blinks large on the scoreboard for
  three and a half seconds ("GOAL!", "TOR!", "BUT !", "GOL!"), the board's
  border in the colour of the side that scored. The home side attacks the
  top goal.
- **The crowd roars** on the speaker: noise made on the watch (two
  band-passes, a swell and a fade, a slow surge), streamed through the
  speaker for 2.7 s. No file.
- **The commentator** (v0.25.0): the watch shouts "¡Gooool!" with its own
  voice, after the roar (`aos_hal_say`, in the system's language). Without
  a voice on the card it says nothing.
- The net holds the ball; then it goes back to the centre spot.

## The keepers

With the keepers on, one stands in each goal (yellow at the top, orange at
the bottom) and **walks from post to post while the ball is in play**, out
of step with the other; the ball bounces off his arms and gloves, and a
keeper walking into a still ball pushes it. Two and a half seconds after
the ball stops they stop too, so nothing is drawn.

## Its page

<img src="../../docs/img/face-futbol-pagina.png" width="760" alt="Its page: a preview of the pitch and the scoreboard, the two shirts with their colours, pattern and twelve to pick from, the pitch by day or at night, keepers, sound and commentator">

`/face_futbol` in the portal writes `face_futbol.cfg` beside the face in the
flash; the face reads it when it is made, when the screen lights and every
10 s while lit.

| Key | Values | |
| --- | --- | --- |
| `local=`, `local2=` | `#rrggbb` (default `#6cace4`, `#ffffff`) | the home shirt's two colours |
| `local_d=` | `liso`, `rayas` (default), `franja`, `banda`, `mitades` | its pattern: plain (the second colour at the cuffs), stripes, a band across, a sash, halves |
| `visita=`, `visita2=`, `visita_d=` | the same (default `#d62828`, `#ffffff`, `liso`) | the visitors' |
| `cancha=` | `dia` (default), `noche` | by day with one shadow, or at night: darker grass lit by four floodlights beyond the corners, and the ball with four faint shadows |
| `arquero=` | `0` (default), `1` | the keepers |
| `sonido=` | `1` (default), `0` | a thud for the kick, a ping for a post, the crowd at a goal |
| `relator=` | `1` (default), `0` | the commentator's shout |

The page shows the shirts as the face draws them (the same shape and
patterns) with twelve to pick from, two colours and a pattern each, no
club's name.

## The finger

A face gets the touch as the host gives it ([FACE-GUIDE.md](../../docs/FACE-GUIDE.md)):

- **The kick goes on the release** of a touch shorter than 350 ms that
  moved less than 14 px, not on the `TAP` the host sends 300 ms later
  (it waits to see whether a second tap makes a double tap): a kick has to
  answer at once.
- The face takes nothing else: **a finger held still** opens the picker,
  **the double tap** too (its first tap kicks), and a swipe up or down is
  still the launcher's and the control centre's.
- The touch reports nothing below y = 395, so a ball in the bottom goal
  area is kicked from above it or rolled out by tilting.

**Dimmed**: black, the scoreboard alone in the middle of the screen, in
grey, the shirts at a third of their colour. A goal being celebrated ends,
and the ball waits at the centre spot.

## How it is drawn

- **At the screen's resolution**, into two buffers in PSRAM: `bg`, the
  pitch, the stands and the scoreboard, drawn once (and again when the
  settings change or the minute turns, the scoreboard alone); and `big`,
  the canvas.
- **A frame draws only what moved**: the rectangles of the ball and its
  shadow where they were and where they are now, of a keeper that walked,
  of the scoreboard when it blinks. Each is copied from `bg`, the ball, the
  keepers and the nets are drawn over the copy, and only those rows are
  sent: straight to the panel when nothing is over the face
  (`aos_watchface_can_blit`), through LVGL otherwise. Rectangles that meet
  go as one.
- **With the ball still**, the keepers standing and nothing blinking,
  `frame()` reads the IMU five times a second and draws nothing.
  `frame_ms` is 33.
- **The ball is a sphere with its twelve pentagons**: it keeps an
  orientation that turns as it rolls (about the axis across its motion, by
  the distance over the radius), and each pixel looks up whether its point
  on the sphere falls on a pentagon (the icosahedron's vertices), lit from
  the top left with a highlight. About 400 pixels.
- **The nets are drawn over the ball**, so a ball in the goal is under the
  mesh.
- **The scoreboard** is an LED board: the digits are the system's large font
  scaled, seen through a grid of dark rows and columns; the dash is drawn
  (an en dash is not in the fonts). The shirts are worked out from a
  shape and a pattern, supersampled.
- Everything in PSRAM: the canvas 330 KB, `bg` 330 KB, the two strips
  29 KB: about 690 KB.

In the simulator: `FUTBOL_BALL="x,y"` puts the ball there,
`FUTBOL_KEEPERS="x,x"` the keepers, `FUTBOL_GOL=1` (or `2`, the bottom
goal) shows the scoreboard's goal; `FUTBOL_BENCH=1` prints the gravity, the
reference and the ball each time the IMU is read, and every two seconds the
frames drawn and the rows they sent. `getenv()` answers NULL on the board.

## Measured

In the simulator only (its times say nothing about the board):

- Kicked through the real touch path (`AOS_SIM_KEYS` taps): a tap under the
  ball at the centre spot scores in the top goal, one above it in the
  bottom goal; the ball stays in the net under the mesh, "¡GOL!" blinks,
  the commentator speaks after the roar (`[say sys] ¡Gooool!`) and the
  ball goes back to the centre spot.
- Rolled by tilting (`tilt:0.3x0` steps): from rest it sets off within a
  fifth of a second and runs to the boards; with no tilt it stays put.
- A finger held still on the ball opens the picker and does not kick it.
  The double tap could not be scripted (the simulator's two taps do not
  make one on Lava either); the host opens the picker on it without asking
  the face, and the face's first tap kicks.
- Its page against `tools/portal_dev_server.py`: saving writes the file and
  the face, lit, turns to the night pitch with the keepers within 10 s.
- `tools/build_apps.sh face_futbol`: ok, 28 KB, face ABI 1, 66 symbols.

**Still to measure on the watch:** `face_fps` and `face_busy` while the
ball rolls and while the keepers walk, and that both drop to 0 with
everything still; the internal heap beside them; how long `create()` takes
(it draws the whole pitch: every app that closes mounts it again); whether
5 degrees and 6 s feel right on the wrist and in the hand; the crowd's
loudness and the commentator's voice on the speaker; whether a kick on the
release feels immediate.

## For the general README

A cell for the faces' table, beside the others of v0.25.0:

```markdown
| <img src="docs/img/face-futbol.png" width="110"> |
| [fútbol](faces/face_futbol/README.md) |
```

And for the list of what is new: **Football**, a pitch seen from above with
the time on the scoreboard (the hours the home side's goals, the minutes
the visitors'): a tap kicks the ball, tilting rolls it, and a goal blinks
"¡GOL!" with the crowd's roar and, with a voice on the card, the
commentator's shout.
