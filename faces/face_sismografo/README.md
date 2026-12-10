# Seismograph (`face.sismografo`)

<img src="../../docs/img/face-sismografo.png" width="200" align="right" alt="Seismograph">

A pen writes how the watch moves on a strip of paper that runs under it, and
the time above it is written in the same ink. Every jolt of the wrist, every
step, a hand that is not quite still, comes out as a trace; a knock leaves the
ringing tail a real seismogram has. **A swipe sideways** (or a tap) turns to
the whole day: a helicorder sheet, one line an hour, whose swing is how much
the watch moved. The paper, the colours, the scale and the speed are chosen
on its page in the portal, `<watch>.local/face_sismografo`.

<img src="../../docs/img/face-sismografo-papeles.png" width="760" alt="The four papers: classic, electrocardiogram, polygraph and night">

## The four papers

- **Classic** (`clasico`, the default): cream paper, black ink, a faint dotted
  grid, the minute stamped under the trace with a tick at the top edge, as a
  drum's clock marks it.
- **Electrocardiogram** (`ecg`): pink paper with its red millimetre grid.
- **Polygraph** (`poligrafo`): pale green paper and **three pens**, one per
  axis of the accelerometer (across the screen, along it, through the glass),
  in ink, red and blue.
- **Night** (`noche`): black paper, a phosphor green trace. On an AMOLED a
  black pixel costs nothing, so this is the one that uses least battery lit;
  the light papers fill the screen (as Crono's white dial does, which uses
  three to four times the battery lit).

The ink and the paper can be any colour; the page brings each paper's own
when the paper changes, and has a button to go back to them.

## The pen

What moves it is the accelerometer with gravity taken out: the reading, minus
a slow low-pass of itself (0.7 s). With one pen the signal is the motion
along gravity (a step, a bounce) plus a little of the sway across the screen;
with three, each axis on its own. The pen is a damped spring pulled towards
that signal (2.5 Hz, lightly damped), so after a knock it rings and settles,
and the trace looks like a seismogram rather than a graph. Its swing is
squeezed softly towards the paper's edge (a tanh), so a big jolt saturates
instead of leaving the paper.

**The scale** is what takes the pen to the paper's edge: ±0.05 g (the pulse in
a still hand shows), ±0.2 g (the default: steps and gestures), ±0.5 g or ±1 g
(only knocks). **The speed** is 8, 16 or 32 px a second: 45, 20 or 10 seconds
of paper on the screen.

It works the same on the wrist and in the hand (or in the pocket-watch case):
nothing depends on which way the watch is held, since gravity is taken out
whatever its direction.

## The day

<img src="../../docs/img/face-sismografo-dia.png" width="560" alt="The day as a helicorder sheet, on the classic and the night paper, and dimmed">

A swipe sideways, or a tap, shows the day as a seismic observatory keeps it:
24 lines, one an hour, the minutes along the top. Each line is a trace whose
swing is how much the watch moved in each two minutes; the lines take turns
in four colours, as a helicorder's pens do. The pen's dot is where the day is
now; the hours to come are blank paper. Another swipe or tap goes back to the
strip, and so do 30 s without a touch and the screen dimming. The touch that
lights the screen does neither.

Where it comes from, since the firmware keeps no hour-by-hour record (only
today's total and seven days, `aos_hal_steps_get`):

- **The steps the firmware counts in the background.** The face samples
  today's total whenever it refreshes, which is five times a second lit and
  once a minute dimmed, and puts the steps since the last sample in the two
  minutes they fell in. While it is on the wrist dimmed, that is minute by
  minute, all day.
- **The accelerometer while the strip is on the screen:** the pen's peak in
  each two minutes, so a wrist that moves without walking shows too.
- **When the face was away** (under an app, another face chosen, the watch
  restarted), the steps taken meanwhile are spread evenly over the gap and
  drawn paler: an estimate, not a record. Minutes with no record at all (the
  watch off) are a dotted line.

The log is 720 bytes (one level, 0 to 63, per two minutes), kept in the NVS
as the preference `sismo_dia` every ten minutes, when the screen dims (at
most every two minutes) and when the face goes, so it survives faces being changed and restarts. It starts
again at midnight. No card is needed.

## Its page

<img src="../../docs/img/face-sismografo-pagina.png" width="560" alt="Its page in the portal">

The paper; the ink and the paper's colour; the scale; how fast the paper
runs. The preview draws the face as the watch does (the same spring, the same
columns), with an invented movement: the hand's tremor, a knock that dies
away, a few steps; and it can show the day and the dimmed face.

It writes `face_sismografo.cfg` beside the face in the flash, `key=value`
lines:

```
papel=clasico          clasico | ecg | poligrafo | noche
tinta=#1b1b1f          the pen and the time
fondo=#f1ebdd          the paper
escala=200             what takes the pen to the edge, in mg (50, 200, 500, 1000)
velocidad=normal       lenta | normal | rapida: 8, 16 or 32 px a second
```

The face reads it when it is made, when the screen lights, and every 10 s
while it is lit, so a save shows within ten seconds without touching the
watch. A missing colour is the paper's own.

## How it draws

The strip moves all the time, so it was designed cheap from the start:

- **The paper is a ring of columns** in PSRAM, 368 x 216 RGB565 (155 KB), kept
  in the panel's byte order. The paper never moves in memory: a head index
  does. A frame draws only the column under the pen (blank paper copied from
  one of three ready-made columns, plain, minor line or major line, and the
  ink over it, soft at its ends) and wipes the one that comes in at the right
  edge. The pen is sampled every 8 ms inside the frame and each sample goes to
  the column that was under it, so the trace is as fine at 32 px a second as
  at 8.
- **Showing it is two `memcpy` per row** (the ring is rotated, not copied),
  plus the arm over the few rows it crosses, straight to the panel in strips
  of 20 rows when nothing is over the face (`aos_watchface_can_blit`). The
  canvas is brought up to date only when LVGL is about to draw it (an overlay
  leaving), as `face_common.h` does.
- **Everything outside the band** (the time, the date, the scale and the
  steps) is drawn into the canvas once a minute. The time is a text mask
  rendered once (`fc_mask_text`), in the ink's colour.
- **15 frames a second at most.** When the paper moved, the band's 216 rows
  go out; when it did not, only the rows the pen and its arm changed. When
  the watch lies still for 2 s, the band is shown five times a second: a flat
  line does not need more.
- **The day** is drawn once into the canvas when it opens and again every two
  minutes; nothing animates under it.
- **Dimmed** it is the time in grey and one faint line, the pen at rest;
  nothing moves (frames stop with the screen dimmed).

All of it in PSRAM: the canvas (322 KB), the ring (155 KB), the two strips
(29 KB) and the templates (1.3 KB). Nothing asks for internal RAM.

## Measured

### In the simulator

Tried with `AOS_SIM_FACE=face.sismografo`: the four papers, the strip with
the made-up quake and with tilts of the simulator's accelerometer, the swipe
left to the day and right back, the tap, dimmed, English and German, and its
page against `tools/portal_dev_server.py`: a save from the page (the
polygraph at ±0.05 g) showed on the running face within ten seconds.
`tools/build_apps.sh face_sismografo`: `ok face_sismografo.so 20K ABI 1 67
symbols`.

The simulator's frame rate says nothing about the board (it has no panel to
push to), so none is given here.

### Still to measure on the watch

- `face_fps` and `face_busy` from `/api/status`, with the watch still and
  moving, at the three speeds, on the classic and the night paper; the
  internal heap beside them.
- The battery lit with the classic paper against the night one.
- That the swipe sideways turns the page reliably on the real touch (LVGL
  takes it as a gesture after ~30 px, and the face turns on 24).
- The board's accelerometer noise at ±0.05 g: whether the trace at rest is a
  lively line or a scribble.
- The day after a real day on the wrist: whether the steps sampled once a
  minute dimmed give the shape of the day.

## For trying it

```bash
cd sim && cmake --build build -j8
AOS_SIM_FACE=face.sismografo ./build/amoledos_sim
```

Development switches (`getenv` answers NULL on the watch, so they cost
nothing there): `SISMO_DEMO=1` adds a made-up quake every nine seconds and
fills the day with a made-up one (a walk to work, lunch, a run in the
evening); `SISMO_VIEW=dia` starts on the day; `SISMO_HORA=21` pretends it is
that hour. The mouse is the wrist (`i` three times for "in the hand").

## For the general README

The paragraph:

> **Sismógrafo, the watch's own seismogram.** A pen writes how the watch moves
> on a strip of paper that runs under it, and the time above is written in
> the same ink: a step, a jolt of the wrist, a knock that rings and dies away.
> Four papers (a classic seismograph, an electrocardiogram, a polygraph with a
> pen per axis, and a black one for the night), any ink, four scales from
> ±0.05 g to ±1 g, from its page in the portal. A swipe sideways shows the
> whole day as a helicorder sheet, one line an hour, from the steps the watch
> counts and what the face measured. The paper is a ring of columns in PSRAM:
> each frame draws one column and sends two `memcpy` per row.

The row:

```
| | |
|---|---|
| <img src="docs/img/face-sismografo.png" width="110"> | <img src="docs/img/face-sismografo-papeles.png" width="420" alt="The Seismograph's four papers"> |
| [sismografo](faces/face_sismografo/README.md) | four papers: classic, electrocardiogram, polygraph, night |
```
