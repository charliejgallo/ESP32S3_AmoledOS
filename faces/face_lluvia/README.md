# Rain (`face.lluvia`)

The time, large, over one of three backgrounds from the old screens; **a tap**
goes to the next one and says its name.

| | | |
|---|---|---|
| <img src="../../docs/img/face-lluvia-codigo.png" width="200"> | <img src="../../docs/img/face-lluvia-fuego.png" width="200"> | <img src="../../docs/img/face-lluvia-plasma.png" width="200"> |
| code rain | fire | plasma |

<img src="../../docs/img/face-lluvia-tenue.png" width="600" alt="The three, dimmed">

- **Code rain.** Columns of characters (the ten digits and a score of shapes
  after the films' katakana, half of them mirrored) fall at their own speed,
  green with a pale head, two drops to a column. Where they cross the digits
  the characters light up, and the digits themselves are half see-through,
  so the time is made of the same characters as the rain around it.
- **Fire**, the demoscene's: every cell is the mean of the cells under it, a
  little cooler. The cooling is a map of smooth noise that scrolls up with
  the flames, which is what makes tongues. The embers are two hidden rows
  under the screen, and the digits burn too, so small flames lick up off
  them. Tilting the watch leans the flames away from gravity.
- **Plasma**: four sines (across, down, diagonal, and rings round a centre)
  summed into a palette that goes round, indigo to gold to teal. Tilting the
  watch moves the centre of the rings and turns the colours.

Dimmed, all three are nearly black: the time in grey and a still trace of the
background (the heads of the drops, the embers along the bottom, a thin band
of plasma).

The background chosen is the preference `lluvia_modo` (0, 1, 2).

## How it draws

The scene is half resolution, through `faces/common/face_common.h`; the time
and the date are masks over it at full resolution. The rain and the fire are
drawn whole into a buffer of their own and `fd_show()` (`face_draw.h`)
presents only the rows that differ from the screen. The plasma changes
every pixel, so it is drawn straight into the scene and presented whole.

Every buffer is in PSRAM (`calloc`/`malloc` of more than 1 KB): the scene and
the canvas of `face_common.h` (82 + 330 KB), the next frame (82 KB), the
digits at half resolution (41 KB), the fire's heat (41 KB) and cooling map
(47 KB), the plasma's table of distances (165 KB). The fire's map and the
plasma's table are made the first time their background is shown, not when
the face is mounted.

Each background keeps its own pace inside a 33 ms `frame()`: the rain 15 steps
a second, the fire 25, the plasma 20.

## The rain and the strips: what the simulator measured

The idea in the old list (#36) was "independent columns, invalidated by
strips". Measured with `LLUVIA_BENCH=1` in the simulator (it prints, every two
seconds, how many of the scene's 224 rows changed a frame):

| background | pace | rows changed a frame | rows to the panel a second |
|---|---|---|---|
| code rain | 15 a second (66 ms) | 167 of 224, 75 % | ~2500 |
| code rain | 20 a second (50 ms) | 167, 75 % | ~3350 |
| code rain | 30 a second (33 ms) | 167, 75 % | ~5000 |
| fire | 25 a second (40 ms) | 190-200, 85-89 % | ~4900 |
| plasma | 20 a second (50 ms) | 224, 100 % | ~4500 |

`LLUVIA_PASO=33` (or 50) runs the rain at another pace to repeat this.

What it says:

- **The columns being independent saves nothing.** The panel takes whole
  rows (`aos_hal_display_blit` of full width, as `face_common.h` sends it),
  and a column is vertical: a drop that moves one cell changes the
  brightness of its whole trail, 6 to 20 cells down the column. With 52 drops
  in 26 columns, three quarters of the rows change at every step, whatever
  the pace. Invalidating column by column would only help through LVGL,
  which is the slow way (95 ms a frame for the whole screen).
- **So the knob is the pace.** The rows a step changes are the same at 15 and
  at 30 steps a second, so the cost is proportional to the steps. A rain of
  whole characters moves by cells anyway: at 15 steps it looks like the
  films and sends half what 30 would.
- The rendering itself is cheap next to the sending: 0.1-0.25 ms a frame in
  the simulator for any of the three (glyphs, the heat average, four table
  reads a pixel). On the board, the push of the rows is what costs.

The simulator draws through LVGL and has no panel: frame rates and busy time
are measured on the watch. What to look at there:

```bash
curl -s http://<watch>.local/api/status | grep -o '"heap[^,]*\|"face[^,]*,"face_fps[^}]*'
```

- `face_fps` for each background (tap to change): the asks are 15, 25 and 20.
  For reference, the Kaleidoscope (every pixel, 20 asked) gets 19 at 85 %
  busy; Water and Sand 29.
- `face_busy`: the plasma and the fire are full-screen, expect them up with
  the Kaleidoscope's; the rain lower. If the fire cannot hold 25 or is over
  ~90 %, lower it to 20 (`MODE_MS`).
- `heap` (internal) before and after choosing the face: it should not move,
  everything is in PSRAM.
- The first tap onto fire and onto plasma makes their tables (a cooling map
  of noise, 165 K distances): it should not be felt.

## Development switches

`getenv()` answers NULL on the watch, so these cost nothing there:

| | |
|---|---|
| `LLUVIA_MODO=0\|1\|2` | starts on that background (rain, fire, plasma) |
| `LLUVIA_BENCH=1` | prints the rows changed and the time a frame (simulator only) |
| `LLUVIA_PASO=<ms>` | the rain at another pace (simulator only) |

```bash
cd sim && LLUVIA_MODO=1 AOS_SIM_FACE=face.lluvia ./build/amoledos_sim
```
