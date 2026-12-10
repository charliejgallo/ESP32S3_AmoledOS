# Horizon (`face.horizonte`)

<img src="../../docs/img/face-horizonte.png" width="200" align="right" alt="Horizon">

The attitude indicator of a cockpit, with the time in the middle. Sky and
ground lean with the watch: the horizon stays level with the real one
whichever way the watch is turned in its own plane, and climbs or sinks as
its top tips towards or away from you. Under it, a turn indicator reads the
gyroscope: turn on the spot with the watch in your hand and the little
aircraft banks into the turn. Its style and colours are chosen on its page in
the portal, `<watch>.local/face_horizonte`.

It was made for the hand as much as for the wrist: in a pocket-watch case,
held the way one reads a pocket watch, the round instrument sits in the round
case, and **a tap levels it** wherever it is held, like the knob that sets the
little aircraft of a real one.

<img src="../../docs/img/face-horizonte-estilos.png" width="760" alt="Analog and glass cockpit, in the Classic colours and in Night and Dusk">

## The two styles

- **Analog** (`analogico`, the default): the classic round instrument in its
  bezel, with four screws in the panel. The disc inside pitches and banks,
  with its ladder every 5 degrees; the ring round it only banks, and carries
  the white sky pointer; the bank scale (10, 20, 30, 45, 60, 90) and the
  orange index are on the case. The aircraft is the two orange wings either
  side of the time; the date is on the bezel. Under the instrument, a **turn
  coordinator**: a small white aircraft that banks with the rate of turn (a
  wing on the lower mark is a turn of 30 degrees a second, a person turning
  briskly on the spot) and the ball in its tube, which rolls to the low side
  and slops when the hand jolts.
- **Glass cockpit** (`glass`): a primary flight display. Sky and ground fill
  the screen; the pitch ladder every 2.5 degrees with its numbers every 10;
  the bank arc at the top with its pointer and the slip bar under it; the
  yellow aircraft round the time; and at the bottom a **heading tape** that
  turns with the gyroscope, its heading in the box and the **magenta bar of
  the rate of turn** growing from it (to the marks at 30 degrees a second).
  The heading is relative: the watch has no compass, so it counts from where
  the face started, and drifts a little with time, as a gyro does.

Dimmed, it is the time and the two wings in grey on black.

<img src="../../docs/img/face-horizonte-variantes.png" width="760" alt="In the hand nose up, just levelled with a tap, and dimmed in both styles">

## How it reads the watch

The watch is the aircraft: its nose points into the glass, its right wing to
the right edge. So turning the watch clockwise in your hand banks right, and
tipping the face up to the sky is a dive, as it would be in a cockpit. Since
nobody reads a watch standing straight up, *level* is a **reading angle**:
35 degrees of the face tipped up by default (the page sets 0 to 80), and a
tap levels it wherever you hold it then. The tap's level is kept in the NVS
(`hz_cero`) and lasts across restarts, until the page sets another angle.

- **Bank and pitch** come from the accelerometer (`aos_watchface_gravity`):
  low-passed (0.1 s), then followed by a critically damped spring, so the
  instrument moves smoothly and settles without overshoot, with the slight
  lag of a gyro instrument. Lying flat, the bank means nothing and stays
  where it was.
- **The rate of turn** is the gyroscope along gravity (`aos_hal_imu_read`,
  the dot product of the two), so it is the turn about the vertical whatever
  way the watch is held. A bias is learnt while it is still, and the rate is
  smoothed over a third of a second. If on the watch it turns the wrong way,
  the page has *Turn indicator: reversed* (`viraje=invertido`).
- **The ball** is the raw sideways gravity against the tube's curve, a
  lightly damped spring: it follows the bank and jumps when the hand does.

## What it costs

Designed to be cheap from the start:

- **12 frames a second** (`frame_ms` 80), 25 with *more fluid* on its page;
  the frame rate is read when the face is mounted.
- **It draws only when something moved**: more than a third of a degree of
  bank or pitch, half a degree of the coordinator, a step of the ball or the
  heading. A watch lying still draws nothing.
- **What does not move is drawn once**, when the face is made or the style
  changes: the bezel, the screws and the tube in one buffer under
  everything; the bank scale, the index, the aircraft and the marks in an
  overlay over everything (premultiplied colour, alpha and the span of each
  row). A frame copies the first, fills sky and ground from a table of 2048
  colours along the distance to the horizon (which also draws the horizon
  line, smooth), draws the few things that move, lays the overlay over them
  and shows only the rows that changed (`face_draw.h`'s `fd_show`).
- **Everything in PSRAM**: the scene at half resolution (184x224), four
  buffers of it and the colour table, about 290 KB with `face_common.h`'s
  canvas. The text is masks at full resolution (the time, the date, the
  tape's labels, made each frame from 17 letters rendered once).
- Two IMU reads a frame (gravity, and the gyroscope): about 2 ms.

Frame rate, `face_busy` and the heap are measured on the watch
(`/api/status`), not in the simulator.

## Its page

<img src="../../docs/img/face-horizonte-pagina.png" width="560" alt="Its page in the portal">

The style; the colours (six ready-made sets: Classic, Glass, Night, Dusk,
Ocean, Grey, or any sky, ground, aircraft and time); the reading angle; the
turn indicator's direction; whether the date shows; and *more fluid*. The
preview draws the face as the watch does, and the mouse or a finger over it
tilts it.

It writes `face_horizonte.cfg` beside the face in the flash, `key=value`
lines:

```
estilo=analogico        analogico | glass
cielo=#2f86d9           the sky
tierra=#8b5a2b          the ground
simbolo=#ff9a1f         the aircraft and the index
hora=#ffffff            the time
fecha=1                 1 | 0
cero=35                 the reading angle, 0..80 degrees
viraje=normal           normal | invertido
fluida=0                1: 25 frames a second instead of 12
```

The face reads it when it is made, when the screen lights, and every 10 s
while it is lit.

## Trying it in the simulator

```bash
cd sim && cmake --build build -j8
AOS_SIM_FACE=face.horizonte AOS_SIM_KEYS="pose:3,tilt:8x19" ./build/amoledos_sim
```

`pose:3` is the watch in the hand; then the mouse is the wrist (across: bank,
up and down: the face tipping). `tilt:8x19` is 14 degrees of bank at the
reading angle. The simulator's gyroscope is a slow made-up wobble, so the
turn indicator barely moves there. `HORIZONTE_DEMO="bank,pitch,rate,heading"`
fixes the attitude, for screenshots:

```bash
HORIZONTE_DEMO=10,4,12,30 AOS_SIM_FACE=face.horizonte ./build/amoledos_sim
```

## For the general README

The paragraph:

> **Horizon** (`face.horizonte`): the attitude indicator of a cockpit with
> the time in the middle. Sky and ground lean with the watch, a turn
> indicator reads the gyroscope, and a tap levels it wherever it is held:
> made for the hand as much as for the wrist. Analog (the round instrument,
> with a turn coordinator) or glass cockpit (a flight display with a heading
> tape), and its colours, from its page `/face_horizonte`.

The row of the faces' table:

```
| **Horizon** (`face.horizonte`) | the attitude indicator of a cockpit, the time in the middle | Sky and ground lean with the watch, the turn indicator reads the gyroscope; a tap levels it where it is held. Analog or glass cockpit, colours and reading angle on its page, `/face_horizonte` ([its README](faces/face_horizonte/README.md)). |
```
