# Vitral

Pieces of coloured glass fall into a window of lead, and a full row breaks.
A port of P4OS's Vitral (`P4OS/apps/vitral`) to the watch: `demo.vitral`,
a dynamic app, no firmware.

<p align="center">
  <img src="../../docs/img/app-vitral-title.png" width="200" alt="The title: a rose window and the three modes">
  <img src="../../docs/img/app-vitral.png" width="200" alt="A marathon game: the well, the ghost, the next three pieces">
  <img src="../../docs/img/app-vitral-light.png" width="200" alt="A vitral: the row of one colour breaks and beams of light cross the window">
  <img src="../../docs/img/app-vitral-puzzle.png" width="200" alt="A puzzle: the outline of a tree to fill with the pieces given">
</p>

What makes it its own, all of it P4OS's rules unchanged:

- **Pieces of three and of five squares**, never four: the two trominoes and
  the eighteen one-sided pentominoes, in a well **twelve** wide and 22 rows
  tall. The marathon brings the awkward pentominoes in by level (P, L, I, T
  first; U, Y, N, V at level 3; Z, F, W at 5; X at 7), with the small ones
  as breathers in every bag.
- **Rows of one colour.** A piece's colour is not tied to its shape. A full
  row whose glass is all one colour is a *vitral*: its share of the points
  counts three times and it takes the row under it with it. Clear glass (one
  piece in sixteen) goes with any colour.
- **The look:** every pixel of glass, lead and stone is drawn by code. The
  lead runs only round each piece, so the stack reads as a real window.
  Breaking rows flash and shatter into shards; a vitral sends beams of
  coloured light across the window. The title is a rose window.

## Modes

| Mode | |
|---|---|
| Maratón | a level every ten rows, faster each time; starts at the level chosen in Options (1, 5, 10, 15) |
| Contrarreloj | three minutes, the best score |
| Rompecabezas | thirty windows (fifteen pictures, then the same turned over with every piece) to fill exactly with the pieces given; undo, a hint, one to three stars by time; each one won opens the next |

P4OS's fourth mode, two players on one board, is not here: two wells and two
pairs of hands do not fit a 1.8" screen. Over the link between two watches
it would be a game of its own (see Pending).

Records: the best marathon and time-attack scores, the puzzles open and the
stars of each (`vt_hi_mar`, `vt_hi_time`, `vt_pz_open`, `vt_pz_s1/s2`), and
the options (`vt_opts`).

## Controls

One finger, anywhere on the screen:

| | |
|---|---|
| drag sideways | the piece follows the finger, a column every 20 px |
| drag down | it comes down with the finger, a row every 23 px |
| flick down | drops it |
| flick up | puts it on hold (the box top left); the held one comes out next time |
| tap | turns it: clockwise on the right half, the other way on the left |
| tap on the held box | swaps with the held piece |
| the button | pause; on a panel, back |
| swipe right | on the title, leave; on the levels, Options and Help, back |

Options: **Mover: inclinando** moves the piece by tilting the watch
sideways instead (past 0.16 g it steps a column, and keeps stepping, from
every 260 ms to every 70 ms as it leans to 0.45 g; the level is how the
watch was held when the game started or came back from the pause). Turning,
dropping and holding stay on the finger, and dragging still works. Also the
ghost of where the piece will land, the sound (beeps, so the user's music is
never paused) and the starting level.

The touch goes through `aos_gesture` (every sample of the touch task, ~73 a
second). A fast swipe on the v2 board may never reach it, because the CST816
detects it itself and stops sending points, so the chip's own gesture counts
too: down drops, up holds. A slow swipe reaches both paths, so the chip's
gesture is ignored when the recogniser was following that same finger and
had already moved or lowered the piece with it; between two flicks, the
second one within 400 ms is ignored.

P4OS's other controls (on-screen keys, USB gamepads, keyboard) are not here.

## The screen

```
  0        77 82                         286 291      368
  | RESERVA |  arch: the score            |   SIGUE    |   y 11..56
  |  [held] |                             |   [next]   |
  |  NIVEL  |  the well: 12 x 22 cells    |   [next]   |   y 56..430
  |  FILAS  |  of 17 px                   |   [next]   |
  |VITRALES |                             |  RÉCORD    |   (QUEDA in time attack)
  |         |                             |  [pause]   |   y 344..396
```

In a puzzle the left column has the pieces left, the time, and the undo and
hint buttons; the arch has the picture's name. Everything that is touched is
inside the touch's reach (y 24..410, x 16..352).

## Drawing, and the art from P4OS

P4OS has no art files for Vitral: its `tools/` holds only the bench for the
rules, and every pixel of glass, lead, stone and the rose window is computed
by `vt_gfx.c` from the size of a cell or a box. So nothing is rescaled: the
same functions are called with this screen's sizes (17-pixel cells, 46-pixel
boxes, a rose of radius 96) and draw it again at full resolution, on a canvas
shown 1:1. The changes to `vt_gfx.c`: the lead is two pixels from cells of 16
(it was 18), the tile table is this screen's size, the on-screen keys are
gone and there is a star for the levels. P4OS's launcher icon is a Blender
render (`P4OS/tools/icons`); AmoledOS icons are AIC shapes, so this one is
new: a lancet window with an oculus, two panes of different colours and a
bottom row of one colour.

Two buffers of the whole screen in PSRAM (330 KB each): the background, with
the wall, the frame, the boxes and the settled glass, and the canvas's own
buffer. The settled glass is drawn into the background cell by cell, only
where a cell's glass, lead or neighbours changed; what moves (the piece, its
ghost, flashes, shards, beams) is drawn over a copy, and only the 8x8 tiles
it touched are invalidated, gathered into at most two rectangles per band of
48 rows (at most 20, under LVGL's 32). Words are LVGL labels over the canvas,
written only when their number changes; the panels are built once and shown.

In the simulator the bot plays at 39 fps (the period asked is 25 ms and
relaxes by itself if the board cannot keep it) and pushes 5 % of the screen
a frame at level 1, 15-20 % at level 12. A vitral's beams light the whole
well for a second: 46 % of the screen a frame while they last.

## Simulator switches

| | |
|---|---|
| `VT_MODE=0..2` | starts marathon, time attack or puzzle |
| `VT_LEVEL=n` | its level (the puzzle's, from 0) |
| `VT_DEMO=n` | a bot places n pieces at once: a board to look at |
| `VT_AUTO=1` | the bot plays every piece, live, and starts again when it loses |
| `VT_SCENE=1` | a stack with a vitral one drop away (`2`: without the falling bar) |
| `VT_PZ_PLACE=n` | places the first n pieces of a puzzle where they go |
| `VT_SCREEN=pause\|over\|won\|stuck\|options\|help\|levels` | straight into that panel |
| `VT_TILT=1` | moving by tilt |
| `VT_REC=n` | fake records, to see them on the title and the levels |
| `VT_CHECK=1` | every frame against a full redraw (below) |
| `VT_INPUT=1` | the gestures test (below) |

With any of them on, nothing is saved: the fake records stay out of
`prefs.txt`. The finger can be scripted too, through the real touch path:
`AOS_SIM_KEYS="ms:800,tap:184x286,ms:1200,drag:150x200:230x205:400"` opens a
marathon and drags the piece four columns; each gesture logs what it did.

## Checks

- **The rules**, P4OS's bench unchanged: every puzzle is won by its own
  solution, and bots play marathons, time attacks and matches to the end.

  ```
  cc -O2 -I apps/vitral/main apps/vitral/tools/vt_harness.c apps/vitral/main/vt_game.c -o /tmp/vt && /tmp/vt
  ```

- **The drawing**, `VT_CHECK=1` (Arkanos's bench, inside the simulator):
  every frame the board is drawn again from nothing and must equal the
  background drawn by cells, and the background plus what moves must equal
  the screen. A rectangle that was not marked shows up the frame it happens,
  with where. `VT_AUTO=1 VT_LEVEL=12 VT_CHECK=1`: 1500 frames, none with
  differences; the same with the vitral scene.
- **The gestures**, `VT_INPUT=1 VT_MODE=0`: twelve gestures fed to the same
  handler the recogniser calls, with made-up times (drags of 60 and 40 px,
  taps on each half, a slow drag down, flicks up and down, a slow drag the
  whole screen down that must not drop, a tap on the held box, the chip's
  gesture after our own drag and alone). All twelve pass.

## Files

| File | |
|---|---|
| `main/vt_game.c` | the rules and the puzzle generator, P4OS's file as it was (no LVGL) |
| `main/vt_gfx.c` | glass, lead, stone, the rose window, the star; the dirty tiles |
| `main/vt_view.c` | the layout, the well, the effects and particles, the labels; `VT_CHECK` |
| `main/vt_input.c` | the finger, the chip's flicks, the tilt; `VT_INPUT` |
| `main/vt_menu.c` | the panels, built once |
| `main/vitral.c` | life cycle, the frame, records, sound, the bot, the icon, the switches |
| `tools/vt_harness.c` | the bench for the rules (P4OS's) |

## To measure on the board

- **fps and the share of the screen** a frame, from the log every 5 s
  (`vitral: NN fps | draw X ms avg, Y max | Z% of the screen a frame`), at
  level 1, at a high level, and **during a vitral** (the beams repaint the
  whole well for a second) and a game-over shower; with the internal heap
  (`/api/status` "heap") alongside.
- **The title's rose window** (`title drawn in N ms`): ~90 000 pixels with
  `atan2f`, `sqrtf`, `cosf` per pixel; 3 ms on the Mac, maybe a second on
  the S3. Only the first time: its square (209x209, 87 KB in PSRAM) is kept,
  and coming back to the title redraws just the wall and pastes it (the log
  says `the rose from its copy`; in the simulator the result is identical to
  the pixel).
- **Building a puzzle** (`puzzle N built in N ms`): the generator's search
  takes up to 36 ms on the Mac (level 26, Árbol), so possibly half a second
  or more on the S3, with nothing on screen meanwhile.
- **The feel of the controls**: 20 px a column, the flick thresholds (1.1
  px/ms during the drag, 900 px/s at the release), whether the chip's own
  gestures double a slow swipe, the tilt's 0.16 g.

## Pending

- Two players over the link between two watches (P4OS's "De a dos": rows
  broken send rubble to the other; the rules for it are already in
  `vt_game.c`).
- P4OS's synthesised sounds (it mixes them on the streaming speaker); here
  they are beeps, which never pause the user's music.
