# Flipper

A 2D pinball, upright like the screen. The table is a screen and a half tall
(368 x 720) and the camera follows the ball up and down it; everything is
neon on black, painted once when the app opens.

<p align="center">
  <img src="../../docs/img/app-flipper.png" width="200" alt="The lower table: the flippers, the slings and the lit lanes">
  <img src="../../docs/img/app-flipper-arriba.png" width="200" alt="The top of the table: the bumpers, the ramp with a ball on it">
  <img src="../../docs/img/app-flipper-multibola.png" width="200" alt="Multiball: three balls on the table">
  <img src="../../docs/img/app-flipper-menu.png" width="200" alt="The menu">
</p>

## Playing

- **Flippers:** a touch on the left half of the screen is the left flipper,
  on the right half the right one, for as long as the finger stays down.
  Two fingers work both (`aos_touch_points`); a chip without the second
  finger falls back to one through LVGL.
- **Plunger:** with a ball waiting in the lane, put a finger on the right
  edge (x >= 300) and drag down: 90 px is full power, letting go launches.
  If nobody touches it for two seconds, the table says how.
- **Nudge:** shove the watch and the table moves under the ball (the IMU,
  high-passed: how the watch is held does not count, only the shove). Three
  sensitivities and off, on the menu and in the pause (`flip_shake`). Every
  shove fills a meter that drains in a few seconds: too many or too hard
  and it warns, then it is **TILT**: the flippers die, the bumpers and
  slings go dead and the ball's bonus is lost.
- **The button** (or back) pauses; the pause can start over or leave.

## The rules

One table, the bones of the machines of the eighties:

- **Top lanes**: rolling through lights them; every flipper press moves the
  lit ones round (lane change). All three raise the bonus **multiplier**,
  x2 to x5. At each launch one blinks: rolling through it first is the
  **skill shot** (25,000).
- **Inlanes and outlanes** light as the ball rolls down them; all four
  relight the **kickback** in the left outlane (lit at the start of a game),
  which kicks a draining ball back up.
- **Drop targets**: all three down light the **lock** at the saucer. A locked
  ball is held and a new one waits on the plunger; the second lock starts
  **multiball** (three balls), and every ramp in multiball is the
  **jackpot**, 50,000 and rising.
- **The ramp**: up past the bumpers, over the top lanes, down the left and
  into the left inlane (straight back to the left flipper). Three ramps
  light the **extra ball** at the saucer.
- **Orbits**: either side, round the arch and down the other; right after a
  ramp it is a combo, worth double.
- A **ball saver** for the first eight seconds of each ball (twelve in
  multiball), and the **bonus**, times the multiplier, counted at the end of
  each ball. Three balls; the best score is kept (`flip_best`).

## How it works

| File | What |
| --- | --- |
| `main/fp_table.c` | the layout: walls, posts, bumpers, slings, targets, lamps, triggers and the ramp's path, in table pixels |
| `main/fp_phys.c` | the ball: 1 ms substeps, a grid of 32 px cells for the contacts, the flippers, the ramp |
| `main/fp_game.c` | the rules, the sounds' queue and the bot |
| `main/fp_draw.c` | the picture: the table painted once, the frame composed |
| `main/flipper.c` | the app: worker, timer, fingers, IMU, panels |
| `tools/fp_harness.c` | the bench: the bot plays N games without LVGL |
| `tools/fp_preview.c` | the table and two frames to PPM, without LVGL |

**Physics.** Gravity 900 px/s² down the table, a little rolling drag, the
ball 8 px in radius. Each millisecond the ball moves (at most 2.6 px, a third
of its radius, so nothing is crossed without being met) and is checked twice
against the shapes in its cell and against both flippers. A contact pushes
it out along the normal and bounces it with the material's restitution
(rubber 0.80, posts 0.62, walls 0.45, flipper 0.55, metal 0.38) **relative to
the surface's own speed**: a flipper's surface moves at omega x r, and that
is the whole transfer of its speed to the ball. A slow contact does not
bounce, which is what lets a ball rest on a raised flipper. The coil does
not start at full speed either: the flipper accelerates over the first
~10 ms of its stroke, so where the ball sits on it sets the angle it leaves
at — from the left flipper the ramp is a ~30 ms window of the ball rolling
down it, the right orbit the next. Bumpers and slings add a kick along the
normal; drop targets fall to a hit over 80 px/s. The ramp is a path with a
height: on it the ball's speed changes with the slope and the table's tilt,
and one that does not make it rolls back out of the mouth.

**The bench** (`tools/fp_harness.c`, comment at the top for the command)
plays games with a bot that has a human's reaction time, checks after every
frame that no ball is more than 2 px into anything and that none got into the
plunger lane from the table, and prints where balls sat still. 400 games:
no penetration, no intrusion, no stuck ball. That is how the layout was
tuned: the inlane guides end tangent to the flippers' pivots (a notch kept
the ball there), the ramp's mouth has a sloping roof (a flat one held balls),
a drop target does not come back up under a ball.

**Picture.** The Turbo recipe (APP-GUIDE 6.8): the frame does not go through
LVGL. A worker on core 0 (priority 3) steps the game and draws into three
PSRAM buffers in the panel's byte order; an 8 ms LVGL timer pushes the
newest with `aos_hal_display_blit()`. The table is painted once into a
368 x 720 background (518 KB, PSRAM): every wall a neon tube from a field of
the nearest wall's distance (so a polyline's joints do not glow twice), the
bumpers, slings, saucer, the ramp's smoked plastic and rails, every lamp
switched off. A frame is one `memcpy` of the 448 rows under the camera, then
the lit lamps, flashes and standing targets (small additive sprites baked
with the table), the flippers and the balls drawn from their shapes (a
chrome ball that mirrors the neon), the plunger, and the score, the ball,
the multiplier and the messages on top, their words rendered once from
`_()` into masks. A ball under the ramp goes under its rails (a bit mask of
the rails' pixels). LVGL only draws the panels, over a copy of the last
frame in a canvas.

**Memory**, all PSRAM: three frames (330 KB each), the canvas (330 KB), the
table (518 KB), sprites and masks (~60 KB), the game. The worker's stack is
6 KB of internal RAM.

## Development switches

In the simulator (`getenv`), and on the board through `apps/flipper_dev.txt`:

| | |
| --- | --- |
| `FLIP_AUTO=1` / `auto` in the file | the bot plays, and starts a new game when one ends (measuring fps) |
| `FLIP_TEST=1` | the game starts in multiball |
| `FLIP_TEST=2` | lanes and lamps lit |
| `FLIP_TEST=3` | the game ends at once (the end panel) |
| `FLIP_TEST=4` | three seconds in, the ball goes up the ramp |
| `FLIP_IMU=1` | the simulator's IMU nudges (off by default: there the mouse is the tilt) |

The log says every five seconds how many frames were drawn and shown, the
milliseconds a frame took and the free internal and PSRAM heap.

## Numbers

In the simulator (M-series Mac): the worker draws ~230 fps and the timer
shows ~120 (the simulator goes through the canvas); under AddressSanitizer
~65. The table is painted in 20-30 ms there. **Not measured on the board
yet**: see below.

## To measure on the board

- **fps and the internal heap** with `auto` in `apps/flipper_dev.txt`: the
  log line every five seconds. A frame is one 330 KB `memcpy` from PSRAM plus
  the moving parts; Turbo, which draws every pixel, runs 25-31 fps.
- **How long the table takes to paint** (`table painted in N ms`): on the
  Mac 20-30 ms, on the board perhaps a second; "Preparando la mesa..." shows
  meanwhile.
- **The nudge thresholds** (0.32 / 0.48 / 0.70 g of change), with real
  shoves and with the taps on the glass, which must not nudge.
- **The touch on the plunger** near the bottom edge, and two fingers on the
  flippers at once.
