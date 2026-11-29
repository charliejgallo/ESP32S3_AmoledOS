# Sudoku

Classic 9x9 in five levels measured by the techniques they need, 6x6 to
start with, Diagonal, Killer, and a daily challenge that is the same board
on every watch. Notes, undo and redo, hints that name the technique and draw
it on the board, mistakes marked, coins, and six themes bought with them.

A port of P4OS's Sudoku (`P4OS/apps/sudoku`). What came over is the logic:
the engine (`sd_core.c`: brute force, a solver that works like a person, the
generator), the rules, undo, hints and coins (`sd_game.c`), the files
(`sd_save.c`) and the generator's stock (`sd_gen.c`). The screen was made
again for 368x448 and a finger: `sd_draw.c` and `sd_ui.c` are new.

| | | |
|---|---|---|
| <img src="../../docs/img/app-sudoku.png" width="220"> | <img src="../../docs/img/app-sudoku-notes.png" width="220"> | <img src="../../docs/img/app-sudoku-hint.png" width="220"> |
| A cell chosen: the pad comes up over the other half | Notes (here automatic) at 11 px | A hint: an XY-Wing, its cells and what it rules out |
| <img src="../../docs/img/app-sudoku-killer.png" width="220"> | <img src="../../docs/img/app-sudoku-mini.png" width="220"> | <img src="../../docs/img/app-sudoku-menu.png" width="220"> |
| Killer: dashed cages, the sum in the corner | 6x6, the pad on top | The menu |

## How a number goes in

The layout is decided by the digitiser. It reports nothing below y = 395
and is only accurate between 56 and 390 (`HANDOFF-APPS.md`, "EL TACTIL NO
LLEGA HASTA ABAJO"; `APP-API.md`), which is 334 px. A 9x9 at 37 px a cell is
333, so the board takes exactly that band:

```
  0..56     the bar: menu, notes, undo, hint, and the time
 56..389    the board, 9 x 37 px (the 6x6 is 6 x 55)
394..448    mode, level, mistakes: text that is only read
```

That leaves no touchable room for a row of 1-9 under the board, and a row
of nine keys at 40 px would be as small as the cells anyway. So:

1. **Choosing a cell follows the finger.** While the finger is down, the
   cell under it lights with its row and column, and the choice is made
   where it **lifts**. The row and column stick out past the finger, so a
   finger that landed one cell off sees it and slides over before lifting.
   A slide shorter than ~50 px; a longer one to the right is the system's
   back gesture.
2. **The number pad comes up over the half of the board away from the
   cell**: for a cell in rows 0-4 it covers the bottom three and a half
   rows, for rows 5-8 the top three and a half. The cell, its row and most
   of its column stay in sight. Two
   rows of keys of **63 x 52 px**, four times a cell, each with how many of
   that digit are still to place; the last key erases. A touch anywhere in
   the pad goes to the nearest key.
3. **A digit placed closes the pad**; tapping the chosen cell again also
   closes it, and tapping another visible cell moves the choice there.

Two taps per digit, both on targets that fit a finger, and the second one
on a big key. The alternatives considered: a 3x3 zoom into a box (three taps
per digit), a ring of digits around the cell (keys of ~36 px that cover the
cell's neighbours, exactly what one is looking at), and a strip of 1-9 under
the board (below 390 it is dead, and above it the board does not fit).

## Notes at this size

A note in a 9x9 cell is a slot of 12 px; the firmware's smallest font is 14,
so the board does not use LVGL's text at all. Every digit on it is an 8-bit
mask of Rubik Medium at the size it needs (`tools/gen_digits.py` writes
`main/sd_digits.h`): 25 px for a digit in a 9x9, 34 for the 6x6 and the
keys, **11 px for a note**, 15 for a note in a 6x6, 9 for a note and for a
cage's sum in Killer. They are blended straight into the RGB565 canvas.

Three things help read them:

- the pencil (second button of the bar) turns the pad into a notes pad
  that stays open, and **its keys light up with the notes of the chosen
  cell**, at the size of a key;
- the digit last used, or the chosen cell's, lights up in every note that
  has it (a disc in the accent colour) and in every cell that holds it;
- notes are positional: 1 is always top left, 9 bottom right.

## Levels, variants, the daily challenge

Unchanged from P4OS. The generator never grades a board by its number of
clues: it solves it the way a person would, the simplest technique first,
and the level is the hardest technique it needed.

| Level | Hardest technique |
| --- | --- |
| Fácil | full house, naked and hidden singles |
| Medio | locked candidates, naked and hidden pairs |
| Difícil | triples, X-Wing, XY-Wing, XYZ-Wing, Swordfish |
| Experto | quads, Jellyfish, short chains |
| Maestro | long chains |

Clásico has the five, 6x6 two, Diagonal four, Killer three (cage sizes and
logic). The daily challenge is made from the date, so every watch gets the
same board; the day of the week chooses the mode and level (Monday easy,
Saturday Expert, Killer on Sunday and Friday). It needs the clock to have
been set.

One change to the engine: a 6x6 Medium came out Easy 14 times in 20 (one
board in fifty needs a pair) and now gets 600 tries instead of 60, which
makes it 20 of 20 at ~90 ms on the Mac.

## The generator on the watch

A Master board takes the generator ~80 ms on the Mac (up to ~1.7 s for the
worst Diagonal Expert), and P4OS measured its board about fifteen times
slower; the S3 is slower still. So the app's one worker
(`aos_hal_worker_start_on`, core 0, priority 1, below LVGL and beside
`app_main`) keeps **one board of every mode and level ready** in
`/data/sudoku/reserva.bin`, and makes the next while a game is played.
Only when the stock has none does the screen wait ("Armando el tablero",
with the seconds). The engine yields a millisecond every 20 ms so the idle
task feeds the watchdog. The handshake has no mutex (the HAL lends none):
every field has one writer, a slot is full when `produced != taken`.

**Internal RAM.** The HAL creates a worker's stack in internal RAM and an
app cannot choose otherwise. The first version asked for 16 KB and kept the
worker for as long as the app was open: the watch showed 17 KB less free
internal heap with Sudoku in its menu (156 -> 139 KB, measured 2026-11-29).
Now the worker **exists only while there is a board to make**: the UI's
timer starts it when a slot empties or a board is asked for, and collects it
once it has returned, so with the stock full it holds nothing. It only
computes (`reserva.bin` and the log are handled from the UI's side), the
engine's brute force is no longer recursive (it went ~60 levels deep; its
levels are now in the search's malloc'ed block, and the same seeds give
byte-identical boards), and its stack is **6 KB**: the deepest path,
measured with `-fstack-usage`, is about 2.3 KB. Everything else - the
canvas (330 KB), the stock, the game, the undo - is in PSRAM: the canvas
and the engine's work areas by `malloc`, the statics because `aos_dynapp`
loads a `.so`'s `.data`/`.bss` there.

The first time the app opens, the stock is empty and fills in the order the
boards are most likely wanted (Clásico Fácil, Medio, 6x6, Diagonal...).

## Hints

A hint looks at the board as it is: a wrong digit first; otherwise the
solver's next step from the values on the board. It names the technique,
says it in a sentence, marks the cells, shows the candidates it reasons with
in the cells it is about (with the ones it rules out in red), and draws a
chain with its links. The card goes on the half that hides fewer of those
cells, and a tap on its text moves it to the other half. **Aplicar** does
the step.

## Coins and themes

A base by mode and level, plus half without hints, a quarter without
mistakes, a quarter under par time, half without help (mistakes not marked
and no automatic notes), and two a day of streak. Six themes, palettes only
(P4OS's are pictures, which do not fit): Noche (free), Papel, Océano,
Bosque, Madera and Neón, from 150 to 900 coins.

## Settings and files

Marcar errores, resaltar vecinas, limpiar notas solas, and **pantalla
encendida** (KEEP_AWAKE while the app is in front; off by default, since a
sudoku is mostly thinking). Without it the app closes when the screen times
out, as every app does; the game is on the card and **the app opens straight
on it** the next time.

`/data/sudoku/`: `datos.txt` (coins, themes, settings, statistics),
`partida.bin` (the game in progress, written 1.5 s after a change and when
leaving), `reserva.bin` (the stock).

## Files

| | |
|---|---|
| `sudoku.c` | the entry, the icon, the life cycle |
| `sd_core.c/.h` | the engine, from P4OS |
| `sd_gen.c` | the worker and the stock |
| `sd_game.c` | a game: placing, notes, undo, hints, coins |
| `sd_save.c` | the files |
| `sd_draw.c` | the game screen: one 368x448 RGB565 canvas in PSRAM (330 KB), painted by hand, repainted whole on every change |
| `sd_ui.c` | the screens and the touch |
| `sd_digits.h` | the digit masks (generated) |
| `tools/gen_digits.py`, `tools/fonts/` | the masks, from Rubik Medium (OFL) |
| `tools/sd_harness.c` | the engine on the Mac: speed and spread of the generator |

## Building and trying

```bash
tools/build_apps.sh sudoku                       # apps/sudoku/build/sudoku.so
cd sim && AOS_SIM_VIEW=demo.sudoku ./build/amoledos_sim
cc -O2 -I apps/sudoku/main -o /tmp/sdh apps/sudoku/tools/sd_harness.c apps/sudoku/main/sd_core.c && /tmp/sdh 20
```

Switches for the simulator (`getenv()` is NULL on the watch): `SD_START=m,l`
opens on a new game (mode 0 Clásico, 1 6x6, 2 Diagonal, 3 Killer), `SD_STEPS=n`
lets the solver play n steps first, `SD_FILL=k` leaves only k cells empty,
`SD_SCREEN=n` opens on a screen (4 themes, 5 settings), `SD_COINS=n`,
`SD_SLOW=ms` makes every board take that long (the waiting screen),
`SD_TRACE=1` logs every touch on the board.

## To measure on the watch

- **The finger on a 37 px cell**: how often the first touch lands on the
  wrong cell, and whether sliding before lifting is natural. `SD_TRACE` is
  the simulator's; on the watch the runtime's `APOYA en X,Y` log says where
  the touches land. If it is poor, the next step is to grow the cells of the
  touched area or to bias the choice toward empty cells.
- **The notes at 11 px**: legible at arm's length? (9 px in Killer.)
- **How long the boards take**: the log says `board mode M level L in N ms`.
  The Master and Killer Difícil ones are the ones to watch, and the first
  run, when the stock is empty.
- **The redraw**: the whole canvas is repainted and flushed on every touch;
  if the pad feels slow to follow the finger, the next step is repainting
  only the cells that changed.
- The internal heap with the app open (`/api/status` "heap"): with the stock
  full it should be what it is without the app; while a board is being made
  (the first run, a few seconds after a game starts) the worker's 6 KB stack
  is the only internal RAM it takes.
