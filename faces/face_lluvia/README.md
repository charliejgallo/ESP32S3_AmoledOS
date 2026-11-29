# Rain (`face.lluvia`)

<img src="../../docs/img/face-lluvia.png" width="200" align="right" alt="Rain">

The time, large, amid falling code. Columns of characters (the ten digits and
a score of shapes after the films' katakana, half of them mirrored) fall at
their own speed, two drops to a column, with a pale head. Where they cross the
digits the characters light up, and the digits themselves are half
see-through, so the time is made of the same characters as the rain around it.

**A tap** changes the colour: green, amber, cyan (the preference
`lluvia_color`). Dimmed: the time in grey and the heads of the drops, still
and faint.

It has two siblings made the same way, one background each:
[Fire](../face_fuego) and [Plasma](../face_plasma). The three were one face
with a tap to go from one background to the next, until they were tried on
the watch (2026-11-29) and split.

<br clear="right">

<img src="../../docs/img/face-fondos-colores.png" width="600" alt="Rain, Fire and Plasma in their three colours">

<img src="../../docs/img/face-fondos-tenue.png" width="600" alt="The three, dimmed">

## How the three draw

`faces/common/face_clock.h` is what they share, on top of `face_common.h` and
`face_draw.h`: the time and the date as masks, the digits again at the
scene's half resolution (for the rain to light and the fire to burn), a
buffer for the next frame and `fk_show()`, which sends the panel only the
rows that changed. The plasma changes every pixel and draws straight into the
scene, presented whole.

Every buffer is in PSRAM (`calloc`/`malloc` over 1 KB): the scene and the
canvas of `face_common.h` (82 + 330 KB), the next frame (82 KB), the digits
(41 KB); the fire adds its heat (41 KB) and its cooling map (47 KB), the
plasma a table of distances (165 KB).

Each asks for its own pace in `frame_ms`: the rain 66 ms (15 steps a second),
the fire 40 (25), the plasma 50 (20, like the Kaleidoscope).

## The rain and the strips: what the simulator measured

The idea in the old list (#36) was "independent columns, invalidated by
strips". Measured with `FK_BENCH=1` in the simulator, which prints every two
seconds how many of the scene's 224 rows changed a frame:

| face | pace | rows changed a frame | rows to the panel a second |
|---|---|---|---|
| rain | 15 a second (66 ms) | 167 of 224, 75 % | ~2500 |
| rain | 20 a second (50 ms) | 167, 75 % | ~3350 |
| rain | 30 a second (33 ms) | 167, 75 % | ~5000 |
| fire | 25 a second (40 ms) | 187-200, 84-89 % | ~4900 |
| plasma | 20 a second (50 ms) | 224, 100 % | ~4500 |

What it says:

- **The columns being independent saves nothing.** The panel takes whole
  rows (`aos_hal_display_blit` of full width, as `face_common.h` sends it),
  and a column is vertical: a drop that moves one cell changes the brightness
  of its whole trail, 6 to 20 cells down the column. With 52 drops in 26
  columns, three quarters of the rows change at every step, whatever the
  pace. Invalidating column by column would only help through LVGL, which is
  the slow way (95 ms a frame for the whole screen).
- **So the knob is the pace.** The rows a step changes are the same at 15 and
  at 30 steps a second, so the cost is proportional to the steps. A rain of
  whole characters moves by cells anyway: at 15 it looks like the films and
  sends half what 30 would.
- Drawing is cheap next to sending: 0.1-0.25 ms a frame in the simulator for
  any of the three. On the board the push of the rows is what costs.

On the watch, as one face (2026-11-29): the rain at 27 `face_fps` (the
33 ms timer, a step every other call), `face_busy` 54 %, 141-156 KB of
internal heap. Split, the rain's timer is its own 66 ms.

What to look at on the watch, for each of the three:

```bash
curl -s http://<watch>.local/api/status | grep -o '"heap[^,]*\|"face[^,]*,"face_fps[^}]*'
```

- `face_fps`: the asks are 15, 25 and 20. The Kaleidoscope (every pixel,
  20 asked) gets 19 at 85 % busy.
- `face_busy`: the fire and the plasma are nearly full-screen, expect them
  near the Kaleidoscope's. If the fire cannot hold 25 or is over ~90 %, ask
  for 50 ms (`STEP_MS`).
- `heap` (internal) before and after choosing each: it should not move.
- Mounting the plasma builds 165 K distances, and the fire its cooling map:
  coming back from an app should not feel slower than on other faces.

## Development switches

| | |
|---|---|
| `FK_BENCH=1` | the rows changed and the time a frame, every two seconds (simulator only) |

```bash
cd sim && FK_BENCH=1 AOS_SIM_FACE=face.lluvia ./build/amoledos_sim
```
