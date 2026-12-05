# Caños

A pipes game: join the plant's tank to its drain before the liquid runs.
Six plants, each with its own liquid that runs and looks its own way, ten
levels each, in two ways of playing and three difficulties.

It is a port of P4OS's Caños (`P4OS/apps/canos`). What came over as it was:
the rules, the level generator, the six worlds, the scoring and the stars
(`cn_game.c`, `cn_world.c`), the drawing of the pipes and the liquid
(`cn_draw.c`) and the synthesised sound (`cn_snd.c`). What was made again
for 368 x 448 and one finger: every screen and control (`canos.c`), and the
sizes of the grids (below).

```bash
# in the simulator
cd sim && AOS_SIM_VIEW=demo.canos ./build/amoledos_sim

# the .so for the card (no pack: everything is drawn in code)
tools/build_apps.sh canos                       # apps/canos/build/canos.so
```

The texts are in `sim/sim_fs/lang/{en,de}/demo.canos.lang`, and the name in
`_sistema.lang`.

## How it plays

| Mode | |
|---|---|
| **Girar** | The board is full of pipes turned any way. A tap turns one a quarter clockwise; the run from the tank to the drain has to close. The tank, the drain, the obstacles and (in Fácil and Normal) a few pipes already right are bolted down on plates. |
| **Completar** | Only part of the run is there, bolted on plates. The tray in the bar offers the missing pieces, each as it comes (a bend that joins north and east is not the one that joins east and south), plus a few that are not needed. Pick one in the tray, tap an empty cell to lay it; tap a laid piece to take it back to the tray. When a kind runs out, the tray picks the next one there is. |

| Difficulty | |
|---|---|
| **Fácil** | No clock: open the valve when the run looks right. |
| **Normal** | A countdown, under the header and in the footer; when it runs out the valve opens by itself. The liquid then runs and you can still turn or lay what it has not reached. |
| **Difícil** | Less time and a faster liquid; in Completar more gaps and more decoys, in Girar no pipe comes right. |

The valve opens with the bar's button or a tap on the tank. Once the liquid
runs, the same button (or the tank again) makes it run six times as fast. It
wins when the liquid goes down the drain and loses if it reaches an open
end: an empty cell, an obstacle, the board's edge or a pipe turned the wrong
way. A cross can be crossed twice (200 points).

**Stars:** one for getting there; one for few moves (turns within the
generator's own count plus a quarter, or pieces laid within one of the
gaps); one for being quick (in Fácil, under a time per pipe; in Normal and
Difícil, opening the valve before the countdown does).

**Unlocking:** level n + 1 opens when level n is done in any difficulty of
that mode; a plant opens with five levels of the one before.

## The screens

- **Menu:** the mode, the difficulty and the six plants, each with a strip
  of its pipe and its liquid running (made one a frame after the menu is up)
  and its stars in this mode and difficulty. A line under them says what the
  last choice means. The speaker button turns the sound off; with it off the
  app does not take the codec.
- **Levels:** ten tiles with their stars and best score.
- **Game:** a header (pause, the plant and level, restart), the board, a bar
  and a footer. The bar holds the valve and, in Girar, the turns made; in
  Completar the valve is a round button and the rest of the bar is the tray,
  seven kinds with how many are left. The footer, out of the touch's reach,
  says what is going on and the score.
- **Panels:** pause (resume, again, levels), won (the stars, the points, the
  best, the moves and the pipes filled; next, again, levels) and leaked
  (the plant's own line about the mess; again, levels). The header stays
  live under them.

Back (the side button or the swipe) pauses a game, resumes a paused one,
and goes from the levels to the menu and from the menu out.

## The grid: smaller than P4OS's, not zoomed

P4OS's grids are 5 x 6 at the first level and 7 x 9 from the seventh, on an
upright screen with room for 116-140 px cells. Here the board has 360 x 310
px between the header and the bar (the bar ends on the touch's last landing
row, 410; the footer below it is only read). A 7 x 9 grid would be 34 px a
cell, too small to read the pipes or to hit one with a finger, and a zoomed,
scrolled board would hide the run you are trying to close.

So the grids shrank, and they lie down a little to use the screen's width:

| Levels | Grid | Cell |
|---|---|---|
| 1-2 | 6 x 5 | 60 px |
| 3-4 | 6 x 6 | 50 px |
| 5-7 | 7 x 6 | 50 px |
| 8-10 | 7 x 7 | 44 px |

That is 30 to 49 cells against P4OS's 30 to 63. The generator is the same
(`COLS` and `ROWS` in `cn_game.c` are the only change): the run is still
30 % of the board long at the start of the first plant and up to 62 % at
the end, so the puzzles keep their shape at two thirds of the area. 44 px
is the size of Mate en dos's squares, the smallest this tanda has played on
the watch.

## The levels

Generated from their numbers (`cn_level_make` in `cn_game.c`), so they are
the same every time and on every watch, and the three difficulties play the
same plant:

- The run is a random self-avoiding walk from the source, by depth-first
  search with a budget: from level 3 it may go straight across a straight
  it laid earlier (that cell becomes a cross).
- Girar: every cell off the run gets a random pipe (or an obstacle), and the
  run's pipes are turned away from their solution; the turns back are the
  par. Completar: 35/50/62 % of the run's pipes become gaps and go to the
  tray, with one to five decoys; off the run, empty cells, obstacles and
  bolted decoy pipes.
- Normal and Difícil give 22 s + 1.6 s or 12 s + 1.0 s per cell of the run
  (Girar) or per three gaps (Completar).

## The six plants

| Plant | Liquid | Speed | What it looks like |
|---|---|---|---|
| Planta de agua | water | 1.0 | clear blue, caustics, bubbles, foam at the front; painted steel on wet concrete |
| Refinería | fuel | 0.85 | amber with a rainbow film; steel with hazard bands on tread plate |
| Laboratorio | acid | 0.95 | glowing green in glass tubes, fizzing; green fumes when it gets out |
| Yacimiento | crude oil | 0.55 | black and glossy, a round front, a few big bubbles; old iron on packed earth |
| Fundición | lava | 0.45 | glowing, a dark crust drifting on it; refractory channels on basalt, sparks and smoke when it leaks |
| Criogenia | liquid nitrogen | 1.25 | nearly clear, boiling all the way; frosted chrome on icy steel, a cold mist when it leaks |

Speed is against water's; the difficulty multiplies it (0.55, 0.70, 0.90
cells a second).

## How it is drawn

As in P4OS (its README has the long version). The board is one RGB565
picture in PSRAM shown by an `lv_canvas`, with two more layers the board's
size under it: the floor (drawn once per level) and the base (floor plus
pipes and their shadows, drawn again per cell when a pipe turns or is laid).
The pipes are sprites with alpha drawn in code at the cell's size: a
cylinder lit from the top left, couplings with bolts, the open gutter, the
plant's material. Each shape and turn has a list of its channel pixels
(across, along, how the tube lights it), and the liquid loop reads only
those, in integers: a front that runs ahead in the middle of the pipe and
wobbles, two layers of streaks carried at the flow's speed, bubbles, fizz,
foam, a fuel's film, lava's crust. A leak throws drops that land in a
height field that spreads, drawn as a puddle lit by its own slope.

Each frame only the cells that move are drawn and handed to LVGL as dirty
areas: the front's, the turning ones, the tank while the valve turns and
the liquid runs, the drain, the spill. Full cells whose streaks only drift
take turns when they cost more than 18 ms a frame together; the log line
every five seconds while the liquid runs says the fps, the drawing time,
the cells a frame, the cost of a cell and the turns. A new plant's pictures
are made two frames after "Armando la planta..." is on screen; the next
level of the same plant and grid keeps them.

What changed against P4OS: the tank is still before the valve opens (P4OS
swirled it every frame), `fmaxf`/`fminf` are the app's own (they are not in
the firmware's table), the tray icons reuse the board's noise, and the
times are measured in milliseconds (the HAL has no microsecond clock).

Memory, all PSRAM: about 650-740 KB for a board (three layers, the puddle
field, sprites, the channel lists, the bubble slots), 7 tray icons and the
six menu strips.

## Progress

One file, `canos.dat` in the data folder: stars and best score per mode,
difficulty, plant and level, the last mode, difficulty and plant, and the
sound. No preferences in the NVS.

## Sound

`cn_snd.c`, as in P4OS: synthesised on the streaming speaker at 16 kHz
(without it, beeps): clicks for the pieces, a squeaky wheel, a gush out of
the tank, the countdown's last seconds, and the liquid itself while it runs,
shaped by the plant (water burbles, fuel glugs, acid crackles, crude and lava
plop low, nitrogen hisses).

## Trying it out

Switches for the simulator (`getenv` gives nothing on the watch); with any
of them on, nothing is saved:

| | |
|---|---|
| `CANOS_PLAY=m,d,w,l` | straight into a level: mode 0/1, difficulty 0-2, plant 0-5, level 0-9 |
| `CANOS_SOLVE=1` | with the solution on the board; `=2` also opens the valve |
| `CANOS_LEAK=1` | opens the valve at once (a scrambled board leaks) |
| `CANOS_UNLOCK=1` | every plant and level open |
| `CANOS_LEVELS=w` | the levels page of plant w |

## To measure on the watch

- The fps and the drawing time while the liquid runs (the log line), on a
  44 px board late in the run, with the internal heap (`/api/status`
  "heap") next to them. P4OS's cells were 4-8 ms each on the P4; here they
  are a seventh of the pixels on a slower chip.
- How long a new plant's board takes (`board ... made in N ms`) and each
  menu strip (`preview N in N ms`).
- The 44 px cells and the bar under the board with a finger: taps that land
  on the neighbouring cell, and whether the bar (364-410) answers at its
  lower edge.
