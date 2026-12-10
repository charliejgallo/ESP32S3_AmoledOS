# Eyes (`face.ojos`)

<img src="../../docs/img/face-ojos.png" width="200" align="right" alt="Eyes">

Two big eyes over the time, with a mind of their own. They look where the
watch tilts and glance about when it is still; they blink when you touch
them; lifting the watch startles them, a loud noise makes them squint, a low
battery makes them sleepy, now and then they yawn, and at night they sleep.
The kind of eyes, their colours and which of these they do are chosen on its
page in the portal, `<watch>.local/face_ojos`.

<img src="../../docs/img/face-ojos-tipos.png" width="760" alt="The five kinds: human, cat, robot, cartoon and owl">

## The five kinds

- **Human** (`humano`, the default): white, a coloured iris and pupil, and an
  almond cut by the lids, with a line along the upper lid.
- **Cat** (`gato`): all iris, a slit pupil that opens towards a circle when
  startled, sharp corners turned up.
- **Robot** (`robot`): two lit screens with scanlines and a glow on the glass
  round them. They have no iris: the whole screen moves where it looks, and
  a blink squashes it.
- **Cartoon** (`dibujo`): tall, close together, a big iris and two highlights.
- **Owl** (`buho`): round, all iris, each in a disc of feathers; the eyes
  barely turn (an owl would turn its head), and their lids are feathers.

The page chooses two colours: the iris (the robot's light) and the lids'
line (the owl's feathers); "The usual ones" puts back the kind's own.

## What they do

<img src="../../docs/img/face-ojos-gestos.png" width="760" alt="Looking, startled, a loud noise, charging, low battery, a yawn, asleep, dimmed">

Each of these can be switched off on the page.

- **They look where the watch tilts** (`mirar`): towards the low side. Straight
  ahead is the way the watch has been held for the last few seconds, so a new
  way of holding it, on the wrist or in the hand, is looked through after a
  while.
- **They glance about** (`azar`) when the watch has been still for 1.5 s: a
  new place every 1.2 to 4.8 s, a third of the time straight ahead, now and
  then with a blink. They also blink by themselves every few seconds, and
  sometimes twice.
- **A tap** (`tocar`) on an eye makes them blink; a tap beside them, and they
  look at the finger for a moment.
- **Lifting the watch startles them** (`sorpresa`): the eyes open wide and
  the pupils shrink when the screen lights, and when the watch is jerked
  while lit (more than 0.6 g off the eased gravity).
- **A loud noise** (`ruido`) makes them squint, the inner corners down, for
  1.4 s after the last loud moment. The sensitivity is the level of the
  microphone's RMS over a frame: -12, -20 or -28 dBFS (low, medium, high).
- **Low battery** (`bateria`): under 20 % and not charging, the lids are
  heavy, they look down, blink slowly and yawn more often. Plugging the
  charger in makes them smile for 3 s.
- **A yawn** (`bostezo`) every two and a half to six minutes, every 35-80 s
  when sleepy: the lids go heavy, the eyes squeeze shut and a small mouth
  opens under them, then they open again, watery.
- **At night** (`noche`, from `desde` to `hasta`, 23:00 to 07:00 by default)
  they sleep: shut, with Zs rising over the right eye. A tap wakes them for
  14 s, drowsy, with a yawn, and they go back to sleep.

Dimmed, the eyes are shut, two grey lines, and the time is grey.

## Its page

<img src="../../docs/img/face-ojos-pagina.png" width="560" alt="Its page in the portal">

The kind, the two colours, the gestures, the microphone's sensitivity, the
night's hours, and whether the date shows. The preview draws the eyes with
the same per-pixel arithmetic as the watch (a port of `draw_eye()`), and its
buttons play each mood: a blink, surprise, noise, a yawn, charging, low
battery, the night; "Show it dimmed" too.

It writes `face_ojos.cfg` beside the face in the flash, `key=value` lines:
`tipo`, `color1`, `color2` (left out for the kind's own), `mirar`, `tocar`,
`ruido`, `sensibilidad`, `bateria`, `noche`, `desde`, `hasta`, `azar`,
`bostezo`, `sorpresa`, `fecha`. The face reads it when it is made, when the
screen lights, and every 10 s while it is lit. It keeps nothing else: no
preference, no file on the card.

## The microphone

As Echo does it: open only while the face is what the screen shows, lit,
with nothing over it. Closed dimmed or off; under the launcher or the
control centre (a timer of its own, alive only while it listens, notices);
under a toast or a notification, and deaf 10 s more (the alarm rings with
beeps under its toast, and a beep is dropped while the microphone holds the
codec); never opened while the player or the streaming speaker is playing.
Besides, it stays closed while the eyes sleep and when the gesture is off.
The first 300 ms after it opens are not heard: the tap that woke the watch.

Checked in the simulator by the log: open as the face shows, closed on
dimming and open again on waking (300 ms of warm-up, then the simulator's
synthetic voice, at -11 to -19 dBFS, makes them squint), closed when the
launcher comes up.

## How it draws

Not at half resolution like the other animated faces: the eyes are the whole
face, and doubled pixels would show on their edges. So it draws at the
screen's 368x448, straight into the canvas' own buffer, and only what changed:

- **An eye is drawn again only when its pose changes**: the gaze, the two
  lids, the smile, the slant, the size, the pupil, each quantized (a 48th of
  the gaze, a 96th of a lid). Still eyes draw nothing; a saccade or a blink
  draws for the frames it lasts.
- **Per pixel, a few additions and compares.** The outline, the iris, the
  pupil and the highlights are separable: their horizontal terms are worked
  out once per column, the vertical ones once per row, so a pixel adds two
  numbers per shape and compares. The lids are curves worked out per column
  (where the upper and the lower lid are, how steep, whether their line is
  inside the eye). A square root only on an edge, for its antialiasing. The
  colours are palettes of 32 by the square of the distance from the middle:
  no square root for the shading either. The owl's feathers are drawn once
  per setting into a buffer of their own (210 KB, PSRAM, only for the owl).
- **Only its rows are shown**: the union of where the eye was and is. When
  nothing is over the face they go straight to the panel
  (`aos_hal_display_blit`, whole rows, in two strips of 20 rows in PSRAM, one
  made while the other is on its way), as `face_common.h` does; through LVGL
  otherwise. The canvas' buffer is always the truth, so LVGL has it right
  whenever it draws it.
- The time and the date are masks (`face_common.h`'s `fc_mask_text`) blended
  into the rows under the eyes once a minute. The yawn's mouth and the Zs
  have rows of their own, drawn only while they move; the Zs eight times a
  second, only in the rows they were and are in.

20 frames a second (`frame_ms` 50) while something moves. Everything is in
PSRAM: the canvas (330 KB), the strips (29 KB), the owl's feathers, the
face's own state (the per-column tables and the rest, ~20 KB).

`OJOS_BENCH=1` in the simulator prints what set off each gesture and, every
two seconds, the frames, the eyes drawn, the rows shown a frame and the
loudest level heard; `OJOS_DEMO=<mood>` holds a mood for a screenshot
(`sorpresa`, `ruido`, `sueno`, `bostezo`, `contento`, `dormido`, `mirar`),
and `OJOS_TIPO=<kind>` picks a kind without the file. `getenv()` answers NULL
on the board.

## Measured

In the simulator (a Mac, so the times say nothing about the board, only the
proportions): with the eyes glancing about, 14-28 eyes drawn in 40 frames
and 30-80 rows shown a frame; asleep, nothing drawn but the Zs, 16-23 rows a
frame. Through the night with the real clock: asleep with Zs, a tap wakes
them, a yawn, and dimmed they are shut. Its page, against
`tools/portal_dev_server.py`: saving writes the file, and the face, lit,
takes it within 10 s (a sleeping cat turned into a red robot, awake).

**Still to measure on the watch:** `face_fps` and `face_busy`
(`/api/status`) with the eyes still, glancing, and during a blink or a
surprise, for the human and the owl (the largest box); the internal heap
beside them; what the open microphone costs the battery; whether -20 dBFS is
a loud noise in a real room; and whether the tilt (gain, the 0.6 g jerk) feels
right on the wrist and in the hand.

`face_ojos.so`: 28 KB, face ABI 1, 67 symbols.

## For the general README

The paragraph, after Crono's:

> **Ojos, eyes that watch you back.** Two big eyes over the time: human,
> cat, robot, cartoon or owl, in colours of your own. They look where you
> tilt the watch and glance about when it is still, blink when you touch
> them, are startled when you lift it, squint at a loud noise (the
> microphone, only with the screen lit), get sleepy with a low battery, yawn
> now and then and sleep at night with Zs rising. Which of these they do is
> chosen on its page in the portal. The eyes are drawn at the screen's full
> resolution, and only when they move.

The row:

```markdown
| | |
|---|---|
| <img src="docs/img/face-ojos.png" width="110"> | <img src="docs/img/face-ojos-tipos.png" width="420" alt="The five kinds of eyes: human, cat, robot, cartoon and owl"> |
| [ojos](faces/face_ojos/README.md) | human, cat, robot, cartoon and owl |
```
