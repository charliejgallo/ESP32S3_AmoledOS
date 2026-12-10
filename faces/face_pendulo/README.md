# Pendulum (`face.pendulo`)

<img src="../../docs/img/face-pendulo.png" width="200" align="right" alt="Pendulum">

A pendulum clock: the time on its dial at the top, and below it, behind the
glass of the case's door, a pendulum that really swings. Its gravity is the
accelerometer's, so it always hangs towards the real ground: **turn the watch
in your hand and the case turns round a pendulum that stays plumb**. A small
push each time it passes the bottom keeps it going, as the escapement of a
real clock does. **Shake the watch** and it is thrown about, knocks against
the sides of the case, and calms down again over ten seconds or so; **a tap
on the glass door** gives it a push away from the finger. Its style and
colours are chosen on its page in the portal, `<watch>.local/face_pendulo`.

It was made for the hand as much as for the wrist: held the way one reads a
pocket watch, tipped back, there is less gravity in the watch's plane and
the pendulum beats a little slower, as a real one would; lying flat on the
table there is none, and the clock stops.

<img src="../../docs/img/face-pendulo-estilos.png" width="760" alt="Antique wood in walnut and ebony, bronze, and modern">

## The three styles

- **Antique wood** (`madera`, the default): a walnut case with its grain, a
  gilt bezel, a cream enamel dial with Roman numerals (the old clockmakers'
  IIII) turned along the radius, a minute track, and black spade hands with
  their eyes. Behind the door, a darker back board, a gilt bead round the
  glass, a brass suspension plate, a brass rod and a domed brass bob with an
  engraved ring, and a beat scale under it.
- **Bronze** (`bronce`): a case of brushed bronze, a champagne sunburst dial
  with Arabic numerals upright, leaf hands, a lyre rod of two bars and a
  domed bob with two rings, on a dark velvet back.
- **Modern** (`moderno`): black. A thin ring with twelve bars, white baton
  hands, and a pendulum that is a line and a flat disc in one colour (the
  seconds hand and the pivot too), in a door that is only a hairline.

The colours are four: the case (in modern, its thin lines), the dial, the
hands and numerals, and the pendulum with the metal of the bezel and the
door's bead. Each style has its own, and its page has four sets for each:
walnut, mahogany, oak and ebony; bronze, brass, copper and pewter; orange,
blue, green and white. The seconds hand can be hidden.

Dimmed, it is black: twelve faint dots, the hour and minute hands in grey,
and the pendulum's outline in grey, hanging still.

<img src="../../docs/img/face-pendulo-variantes.png" width="760" alt="Turned in the hand, shaken, lying flat, and dimmed">

## The physics

A damped pendulum, worked out every frame in steps of 4 ms, in the screen's
frame (x to the right, y down), its angle measured from the screen's down:

- **Gravity** is `aos_watchface_gravity()`: what pulls the bob along its
  path is K (g<sub>x</sub> cos θ - g<sub>y</sub> sin θ), with K = π² a g,
  so standing up it beats once a second (a period of two). Only the part of
  gravity in the watch's plane counts: tipped back 40 degrees the beat is
  12 % slower; flat, there is no beat, and under 0.14 g in the plane (a
  table's tilt, the sensor's error) the pivot's friction holds the pendulum
  where it was, as a clock laid down, instead of rolling it to one side.
- **The accelerometer reads gravity plus the watch's own acceleration**, and
  that is exactly what a pendulum in a moving case feels. Its slow part (a
  low-pass of 0.12 s) is the posture; what moves faster is a shake, made
  2.5 times stronger, and its size also feeds the swing the pendulum already
  has (7 rad/s² a g past 0.1 g of noise): a hand shakes a watch at a few
  times a second, far above the pendulum's own beat, and without that a
  hard shake would barely move it.
- **Turning the watch in its plane does not turn the pendulum**: it hangs
  from a pivot. 85 % of the turn of the posture is taken off its angle, the
  rest is what the suspension spring passes on, so a quick turn sets it
  swinging a little.
- **Damping** of 0.45 /s, and **the escapement's push**: each time it passes
  the bottom it gets the push that balances the damping at a swing of 14
  degrees, so it settles there whatever it was doing. Stopped dead at the
  bottom with gravity to drive it, it is started, as a hand starts a clock.
- **The case**: at 80 degrees from the case's down the bob meets the door's
  frame and bounces back with a third of its speed. Turned further than that
  (upside down) it lies against the side.

**Tick-tock** (`tictac=1` on its page, off by default): at every beat a
click of 6 ms on the speaker, a little higher then lower
(`aos_hal_beep`, 1900 and 1500 Hz), only while the face is lit and on the
screen, never over music.

## What it costs

- **20 frames a second** (`frame_ms` 50), 30 with *more fluid* on its page;
  the frame rate is read when the face is mounted. A pendulum swings all the
  time, so it draws every frame; lying flat and stopped it draws nothing.
- **Everything at the screen's full resolution, the way Crono does it.** The
  case, the dial with its numerals, the door and the beat scale are drawn
  **once**, into `bg` (368x448 RGB565, PSRAM), when the face is made or its
  style or colours change. A frame copies back from `bg` only the box the
  pendulum covered and the box it covers now, draws there its shadow, rod,
  bob and the glass's sheen, and sends those rows to the panel
  (`aos_hal_display_blit`, through LVGL when something is over the face). The
  hands do the same when they move: the hour and minute hands every ten
  seconds, the seconds hand once a second.
- In the simulator (`PENDULO_BENCH=1`) a frame sends 110 to 170 rows of the
  448, a quarter to a third of the screen: the rod is long and spans them.
- **Everything in PSRAM**: `bg` and the canvas, 330 KB each, and the two
  strips of 20 rows for the panel, 29 KB.
- One IMU read a frame.

Frame rate, `face_busy` and the heap are measured on the watch
(`/api/status`), not in the simulator.

## Its page

The style; the colours (four sets for each style, or any case, dial, hands
and metal); the seconds hand; the tick-tock; and *more fluid*. The preview
draws the face and swings its pendulum with the same physics, and the mouse
or a finger over it turns the watch; a click gives it a push. Choosing
another style starts from that style's colours.

It writes `face_pendulo.cfg` beside the face in the flash, `key=value`
lines:

```
estilo=madera           madera | bronce | moderno
caja=#6b3a1e            the case (in modern, its thin lines)
esfera=#efe5cf          the dial
agujas=#1a1410          the hands and the numerals
pendulo=#d4a84a         the pendulum and the metal
segundero=1             1 | 0
tictac=0                1: a tick on the speaker at every beat
fluida=0                1: 30 frames a second instead of 20
```

A colour the file does not have is the style's own. The face reads it when it
is made, when the screen lights, and every 10 s while it is lit. It keeps
nothing in the NVS: with no file (or no card) it is antique wood.

## Trying it in the simulator

```bash
cd sim && cmake --build build -j8
AOS_SIM_FACE=face.pendulo AOS_SIM_KEYS="pose:3" ./build/amoledos_sim
```

`pose:3` is the watch in the hand; then the mouse is the wrist: across turns
it in its plane (the pendulum stays plumb), up and down tips it back (the
beat slows; at the edge it is flat and stops). `tilt:0.2,0` turns it 36
degrees. The simulator's accelerometer has no shake, so these help:

| | |
| --- | --- |
| `PENDULO_SACUDIDA=<ms>` | a hard shake from side to side, 1.4 s long, that many ms after the face is made |
| `PENDULO_ANG=<degrees>` | the pendulum held at that angle, for screenshots |
| `PENDULO_HORA=HH:MM:SS` | the dial shows that time, going on from it |
| `PENDULO_ESTILO=<style>` | the style, over the file's |
| `PENDULO_BENCH=1` | every 5 s: draws a second, rows a draw, the swing, beats a second, the gravity in the plane |

```bash
PENDULO_SACUDIDA=2000 PENDULO_BENCH=1 AOS_SIM_FACE=face.pendulo AOS_SIM_KEYS="pose:3" ./build/amoledos_sim
```

## For the general README

**Péndulo**, a pendulum clock: the time on its dial and, behind the glass
of the case's door, a pendulum that really swings, with the accelerometer's
gravity, so it always hangs towards the ground however the watch is turned
in the hand. An escapement's push keeps it beating; shake the watch and it
knocks against the case and calms down again. Antique wood, bronze or
modern, and the colours, from its page in the portal; a tick-tock on the
speaker if you want it.

| <img src="docs/img/face-pendulo.png" width="110"> |
|---|
| [péndulo](faces/face_pendulo/README.md) |
