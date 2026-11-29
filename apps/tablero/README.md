# Tablero

Three board games in one app, drawn flat for 368x448: **four in a row**,
**reversi** and **draughts** (ours: the flying king, taking compulsory and
the most). Against the watch, a machine with five levels, or against the
paired watch over the link, a move each. The rules and the engines come
from P4OS's *mesa* (which is 3D); the board, the pieces and the screen were
made again. On the menu it is **Tablero** ("Board games", "Brettspiele").

<p align="center">
  <img src="../../docs/img/app-tablero-menu.png" width="220" alt="The menu">
  <img src="../../docs/img/app-tablero-reversi.png" width="220" alt="Reversi: your turn, the places you may play marked">
  <img src="../../docs/img/app-tablero-damas.png" width="220" alt="Draughts: a man lifted, it must take">
</p>
<p align="center">
  <img src="../../docs/img/app-tablero-cuatro.png" width="220" alt="Four in a row: the watch won">
  <img src="../../docs/img/app-tablero-link.png" width="220" alt="Draughts against the other watch, black at the bottom">
</p>

```bash
# in the simulator
cd sim && AOS_SIM_VIEW=demo.tablero ./build/amoledos_sim

# the .so for the card (nothing else: every piece and board is painted by the app)
./tools/build_apps.sh tablero            # apps/tablero/build/tablero.so

# the rules' bench, on the Mac
cc -O2 -I apps/tablero/main -o /tmp/tbh apps/tablero/tools/tab_harness.c \
   apps/tablero/main/tab_game.c apps/tablero/main/tab_c4.c \
   apps/tablero/main/tab_rv.c apps/tablero/main/tab_dm.c
/tmp/tbh random 3000      # random games to the end: legal, finished, the same hash on two copies
/tmp/tbh time 1           # how long each level thinks
/tmp/tbh duel 20          # each level against the one below
```

## How it plays

- **The menu:** the three games, each with its little board; against the
  watch or two watches; the level (◀ ▶, with how long it may think); who
  starts. Under it the record for the game: won, drawn, lost, and the
  highest level you have beaten.
- **Four in a row:** 7×6 at 48 px a cell. Touch a column: while the finger
  is down the disc hangs above it, and it falls when you lift it, behind the
  frame, with a little bounce. The four that win pulse; the rest dim.
- **Reversi:** 8×8 at 44 px. Where you may play is marked with a dot of your
  colour; the disc you place pops in and the ones it closes turn over one
  after another, outwards from it. With no move you pass by yourself (the
  line under the board says so first).
- **Draughts:** 8×8 at 44 px, white moves first. Touch a piece to lift it
  (green): where it may land next is marked. A capture of several is its
  landings in turn, or straight the last one when there is only one way
  there. When you must take, the pieces that can are tinted orange, and a
  touch on another says *Tenés que comer*. Playing black, the board is
  turned so your pieces are at the bottom. The piece slides along its path,
  the ones it takes shrink away as it passes over them, a man that reaches
  the end gets a gold crown.
- **Everywhere:** the last move is marked (a dot on the disc, the two
  squares tinted in draughts); the top shows each side's piece and count
  (discs in hand for four in a row, on the board otherwise) with whose turn
  it is lit. Back (the gesture or the button) opens the pause: resume,
  resign, menu, sound. After a game the results sit over the bottom of the
  board; a tap outside them puts them away to look at the board, and the
  pause brings them back.

## The machine

Negamax with alpha-beta, iterative deepening, on a worker (core 0,
priority 3, below LVGL's 4) so the screen never waits; the poll every 256
nodes checks the level's time and sleeps a millisecond every 20 ms for the
idle task. Each level has a depth and a time cap; the low ones also blur
their root values with noise, so they play a plausible move a bit worse,
not a random one. It never answers in under 0.55 s.

| Level | Four in a row | Reversi | Draughts | Cap |
| --- | --- | --- | --- | --- |
| Principiante | depth 1, noise 30 | 1, noise 40 | 1, noise 90 | 0.4 s |
| Fácil | 3, noise 12 | 2, noise 16 | 2, noise 40 | 0.7 s |
| Medio | 6, noise 4 | 4, exact from 8 empties | 4, noise 12 | 1.5 s |
| Difícil | 9 | 6, exact from 10 | 7 | 3 s |
| Maestro | 14 | 8, exact from 12 | 10 | 6 s |

Four in a row searches two bitboards with a transposition table (32 K
entries, 256 KB) and leaves out moves that lose at once; reversi values the
squares (corners much, their neighbours little) and mobility; draughts goes
on searching captures past the horizon. The scratch memory (the table, each
ply's board or move list) is one 256 KB block in PSRAM, so the worker's
stack (8 KB) holds no lists.

How long it thinks, **measured on the Mac** (M-series, `tbh time 1`, a game
of the level against itself): every level up to Difícil answers in under
0.1 s on average (worst 0.34 s, draughts at Difícil). Maestro: four in a
row 0.08 s average (worst 0.6 s, depth 11 on average), reversi 1.1 s (worst:
the 6 s cap), draughts 2.1 s (worst: the cap). **On the watch** the S3 is
much slower than a Mac core and the table lives in PSRAM, so expect the
higher levels to reach their cap often and stop a ply or two shallower:
the cap is what bounds it. Each move logs `[tablero] ai <game> level <n>:
<ms> ms, depth <d>, <nodes> nodes`, which is the number to read off the
watch.

## Two watches

*De a dos* on the menu, with the watches paired in Link. The radio comes up
when you press Jugar and goes down when you leave the waiting room or the
game; the app polls for the partner after it, so the simulator needs no
development flag.

Lockstep on the reliable channel (`main/tab_link.h`), Truco's and Parejas's
pattern cut to what a board game needs. The lower MAC is the host and deals:
its menu's game, and who has which colour (drawn for the first game, then
swapped every rematch). After that the two are equals, because only the
side to move may send: it plays on its own watch, applies the move and sends
it as a MOVE with the ply and `tab_hash()` of the game before it. The other
checks that it is the mover's turn, that ply and hash are its own and that
the move is legal, and plays it once its board is quiet. A reversi pass is
a MOVE with no steps, sent by the side that passes.

- HELLO twice a second in the waiting room (fast channel, with a nonce per
  visit); START (game, the host's colour, the match number), READY.
- RESIGN gives the game to the other; AGAIN from both and the host deals the
  next game with the colours swapped.
- Leaving: BYE three times on the fast channel; under it, the partner's
  beacon stops offering `tablero` (6 s), which is what tells the side that
  is waiting with nothing pending (HANDOFF-LINK 5 bis), and the reliable
  channel's lost flag (3.2 s) for the side with a move unanswered. Each says
  *Se cortó* with who left. A move that does not match says *Se
  desincronizó*.

**Tried with two simulators** (UDP on ports 47002/47003, both playing by
themselves with `TB_AUTO`): reversi, draughts and four in a row, each two
whole games in a row with the rematch, the colours swapping, both sides
ending every game with the same hash (`[tablero] over: ... hash 46438f52`
on both logs); the host's game chosen over the guest's menu; passes in
reversi going over as moves; draughts with the guest's board turned. And
two cuts in the middle of a game, the simulator killed: the side with a
move unanswered said *Sin señal de amoledos*, the side waiting with nothing
pending *amoledos salió del juego* six seconds later. Not tried on two
watches (there is one).

```bash
cd sim
TB_MODE=1 TB_GAME=2 TB_PLAY=1 TB_AUTO=3 TB_FAST=1 TB_AGAIN=1 \
  AOS_SIM_LINK_PORT=47002 AOS_SIM_LINK_PARTNER=47003 AOS_SIM_POS=0,40 \
  AOS_SIM_VIEW=demo.tablero ./build/amoledos_sim &
TB_MODE=1 TB_PLAY=1 TB_AUTO=2 TB_FAST=1 TB_AGAIN=1 \
  AOS_SIM_LINK_PORT=47003 AOS_SIM_LINK_PARTNER=47002 AOS_SIM_POS=420,40 \
  AOS_SIM_VIEW=demo.tablero ./build/amoledos_sim &
```

## How it is drawn

The board is one RGB565 canvas of 352×352 at (8, 38): it ends at y = 390,
exactly where the touch stops reaching. Under it, per game, a still
background painted once (green felt with its lines and points, wood with
grain on each square, or the night behind four in a row's frame); the
frame itself is a sprite with the holes transparent, so a falling disc
passes behind it. The pieces are sprites painted once with floats and
supersampling (`main/tab_draw.c`): body lit from the top left, a darker
rim, the shine, a soft shadow; draughtsmen with two grooves and the kings
with a crown. A sprite is RGB565A8, which is also what LVGL takes, so the
same buffer is the HUD's icon.

`main/tab_view.c` is a compositor of dirty rectangles. A change marks a
rectangle; each frame every dirty one is rebuilt from the background with
everything that touches it, in order (marks under the pieces, the still
pieces, the moving ones, the frame, marks over the pieces) and handed to
`lv_obj_invalidate_area()`. An animation marks the union of where it was
and where it is each frame. The view holds the game after the move and
hides the cells an animation is busy with; what moved is worked out by
comparing the board before and after the move, so the rules know nothing
of the screen. `TB_CHECK=1` repaints the whole board every frame and
compares: 0 pixels different in 325 animated moves of the three games, and
in the games of two with the board turned.

**Memory**, all in PSRAM: the canvas and the background 248 KB each, the
four in a row frame 372 KB (only while that game is up), the pieces 6–8 KB
each, the menu's three pictures 17 KB each, the machine's scratch 256 KB,
the app's state a few KB. Internal RAM: the worker's stack, 8 KB.

## Preferences

`tb_game`, `tb_mode`, `tb_level`, `tb_first`, `tb_snd` (what was chosen
last), and per game `tb_w<n>`, `tb_d<n>`, `tb_l<n>` (won, drawn, lost
against the watch) and `tb_b<n>` (the highest level beaten).

## Development switches

Simulator only (`getenv()` is NULL on the watch); with any of them the app
saves no preferences (`prefs.txt` is shared by every simulator):

| | |
| --- | --- |
| `TB_GAME=0..2` | four in a row, reversi, draughts |
| `TB_MODE=0..1` | against the watch, two watches |
| `TB_LEVEL=1..5` | the machine's level |
| `TB_FIRST=0..1` | you start, the watch starts |
| `TB_PLAY=1` | straight into a game (or the waiting room) |
| `TB_AUTO=<l>` | your moves too are the machine's, at level l |
| `TB_STOP=<ply>` | ... until the game reaches this ply |
| `TB_FAST=1` | the machine answers without its pause |
| `TB_AGAIN=1` | presses Otra / Revancha by itself |
| `TB_RESIGN=<ply>` | resigns at this ply |
| `TB_TAP=<cell>` | taps this cell on your turn (99: lifts the first piece that may move) |
| `TB_SEED=<n>` | the machine's noise from this seed: the same game every run |
| `TB_SLOW=<n>` | the animations n times slower |
| `TB_CHECK=1` | every frame against a whole repaint |

## Files

| File | What |
| --- | --- |
| `main/tablero.c` | the app: menu, HUD, the finger, the machine's worker, panels, the link |
| `main/tab_game.c`, `tab_game.h` | the three games behind one contract, no LVGL |
| `main/tab_c4.c`, `tab_rv.c`, `tab_dm.c` | each game's rules and engine (from P4OS's mesa) |
| `main/tab_view.c` | the board on the screen: marks, animations, the compositor |
| `main/tab_draw.c` | the painter: pieces, boards, the frame, the blends |
| `main/tab_link.h` | what goes over the link |
| `tools/tab_harness.c` | the rules' bench: random games, timing by level, level against level |

## Pending

- On the watch: how long each level really thinks (the log line above) and
  whether Maestro's 6 s cap should come down; the frame rate of a flip of
  many discs and of a long king's slide; the heap (`/api/status` "heap")
  with the app open and thinking.
- Two watches: only tried with two simulators.
- No undo, no clock, no draughts options (men taking backwards, the
  international board), which P4OS's mesa has.
