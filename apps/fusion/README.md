# Fusión

Numbered tiles that slide and add up: a swipe moves every tile that way, two
equal tiles that meet fuse into one of double the value, and a new tile
appears after each move. Reach the goal, keep some room, and do not run out
of moves.

<p align="center">
  <img src="../../docs/img/app-fusion-menu.png" width="220" alt="The menu: the title in tiles, the board size, the mode and the record">
  <img src="../../docs/img/app-fusion.png" width="220" alt="A 4x4 game in the Candy theme">
  <img src="../../docs/img/app-fusion-neon.png" width="220" alt="A 5x5 game with stones in the Neon theme">
</p>

A port of P4OS's Fusión (`apps/sumar` there): its rules, its modes and its
ideas of play. The screen is this watch's own — 368x448, one finger, a touch
window that ends at y = 390 — so the layout, the drawing and the sizes were
made again rather than shrunk.

| | |
| --- | --- |
| Boards | 3×3, 4×4 and 5×5, all on the same 336 px square: only the cells change. P4OS's 6×6 is left out: four digits on a 48 px tile do not read on a wrist |
| Clásico | a goal per level (64, 256 or 512 to start, by size); each goal reached brings the next one up and one more undo, up to five |
| Contra reloj | two minutes; each goal adds 20 s, an undo costs 10 s |
| Bloques | n − 2 stones that never move and cut the lines, never two side by side; the first goal is one lower |
| Undo | up to four moves back: two to start in Clásico and Bloques |
| Records | the score and the highest tile, per size and mode |
| Achievements | eleven (128, 512, 1024, 2048, 256 on the 3×3, a goal without undoing, three merges in one move, 3000 points against the clock, 512 among stones, 500 moves, both themes) |
| Themes | **Caramelo**, solid candy tiles lit from above, dusky for the small values so the screen stays dark and glowing from 128 up; **Neón**, dark glass with a bright rim, a halo and a lit number |
| Saved | the game in course, in `fusion.sav` in the data folder: closing the app, or the Store updating it, does not cost the board |

P4OS's two-player mode (passing the board around) is left out: on a wrist it
means taking the watch off at every move.

## Controls

- **A swipe anywhere** moves the tiles: 30 px of drag decide it, or the
  CST816's own gesture for the fast ones it swallows. One touch is one move,
  whichever of the two paths sees it first. A swipe while the last move is
  still animating finishes that one at once and plays.
- **Top left** pauses (go on, start over, menu); **top right** undoes, with
  what is left on its badge. Both are at the top because nothing below
  y = 390 can be tapped, and the board is only swiped.
- **The watch's button** pauses, then goes to the menu, then leaves. In the
  menu a swipe right leaves too, and in the achievements it goes back.

## How it is drawn

One `lv_canvas` covers the screen, 1:1, and the app paints it by hand
(`fu_draw.c`): a background buffer holds what stands still — the board, its
slots, the HUD's buttons, the menu's title — and every tile is a sprite
(RGB565 plus an alpha plane) placed each frame. A frame compares each tile
with what was drawn the last time, marks the box it had and the box it has,
gathers those boxes into a few rectangles, restores them from the background
and blits back every tile that touches them, in layer order (still, moving,
popping). Only those rectangles go to LVGL. A board at rest costs nothing;
a move costs the rows or columns that moved: about 9 % of the screen per
moving frame in the simulator. Text is LVGL labels on top: the score, the
goal line, a "+8" floating off a merge, the goal's banner.

The tiles are drawn by code the first time each value is needed, at the cell
size of the board in play (`fu_art.c`): the shape from a distance field, the
number from the firmware's 48 px font written once into a scratch canvas,
cut to its ink and resampled to the size the tile wants, so every size of
board gets crisp numbers from the same glyphs. From 1024 the 5×5 says 1K,
2K..., and every board does from 16384.

The animation runs on the clock: 100 ms of slide (ease out), then 150 ms in
which the merged tiles bounce and the new one grows from nothing. A move
that goes nowhere leans the tiles that way and back.

## Files

| File | What |
| --- | --- |
| `fusion.c` | the entry, the life cycle and the icon (AIC) |
| `fu_ui.c` | the menu, the game, the panels, the input and the frame timer |
| `fu_core.c` | the rules: a move as a list of slides and merges, spawning, stones (no LVGL) |
| `fu_draw.c` | the compositor and the painting of the background (no LVGL) |
| `fu_art.c` | the two themes and the tile sprites |
| `fu_save.c` | preferences (`fus_*`), records, achievements, the saved game |
| `fu_snd.c` | the beeps, queued |
| `tools/fu_harness.c` | the bench, below |

## The bench

```bash
cc -O2 -I apps/fusion/main apps/fusion/tools/fu_harness.c \
   apps/fusion/main/fu_core.c apps/fusion/main/fu_draw.c -lm -o /tmp/fu_harness
/tmp/fu_harness 20000
```

Lines with known answers (2 2 4 to the left is 4 4, a stone cuts the line),
3000 random games checking that a move keeps the sum and reports what it
did, the RGB565 blend against the exact one, and 20 000 frames of the
compositor with visuals appearing, sliding, scaling and changing layer over
a background that changes too, each compared pixel for pixel with a full
repaint.

## Simulator switches

    FUSION_TEST="4 0 7412 1 2 3 ..."   a game of size 4, mode 0, score 7412, then
                                       the cells row by row as exponents (0 empty,
                                       255 a stone); a board with no move shows
                                       the end panel
    FUSION_TIME=5000                   with FUSION_TEST in mode 1: that many ms left
    FUSION_SLOW=8                      the animation eight times slower
    FUSION_AUTO=1                      plays by itself and starts again when it loses

## On the watch

It logs `fusion: N fps moving (M frames), P px a frame` every five seconds in
which something moved. In the simulator it holds 60 with about 13 000 px a
frame; on the board the numbers to look at are that line, the internal heap
beside it, and how long the first appearance of each new value takes (its
sprite is drawn then: the values up to 64 are drawn when the game starts).
