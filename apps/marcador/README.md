# MARCADOR

A scorekeeper for the wrist (`aos.marcador`): the matches of truco, beans
on a mat, tennis and padel with their rules, and a hand tally counter.
Each is drawn like the real object, by the app, when it opens: no packs.
A dynamic app: it builds `marcador.so`, which goes to `/sdcard/apps/`.

```bash
./tools/build_apps.sh marcador
cp apps/marcador/build/marcador.so /Volumes/<sd>/apps/
```

Ported from `P4OS/apps/marcador`: the rules came along (padel scoring,
the undo of whole snapshots, the stroke digits, the match drawing), and the
scenes were made again for 368 x 448 and a finger on the glass. Of P4OS's
seven scorekeepers the ones that fit a wrist are here; the stadium board,
the abacus and the chalkboard stayed behind.

<img src="../../docs/img/app-marcador-lista.png" width="200"> <img src="../../docs/img/app-marcador.png" width="200"> <img src="../../docs/img/app-marcador-porotos.png" width="200">

<img src="../../docs/img/app-marcador-tenis.png" width="200"> <img src="../../docs/img/app-marcador-padel.png" width="200"> <img src="../../docs/img/app-marcador-contador.png" width="200">

<img src="../../docs/img/app-marcador-menu.png" width="200"> <img src="../../docs/img/app-marcador-ganador.png" width="200">

## The five scorekeepers

| | What it is | Options (the ••• menu) |
|---|---|---|
| **Truco** | Green felt, a side per team (Nosotros, Ellos). A point is a match that drops onto its place in a square of five: left, top, right, bottom, the one across. At 30 the malas fill the left column and the buenas the right one. | to 15 or to 30 |
| **Porotos** | A wooden table and a woven mat per player; a point is a bean dropped on your mat, each turned its own way, and past the mat's room they go on top. | 2, 3 or 4 players; to 15, 30, 40 or none |
| **Tenis** / **Pádel** | The court from above, the net down the middle, a side each. A flip card with the points (0, 15, 30, 40, AD, or the tie-break's count), the games of the set, a dot per set needed, the ball by whoever serves, and the finished sets along the bottom. Sets to six by two or seven, a tie-break at six all, serve across every game and by two in the tie-break. The two differ in the court and the names (Yo/Rival, Nosotros/Ellos). | best of 1, 3 or 5 sets; advantage or golden point at deuce; switch serve |
| **Contador** | The chrome tally counter on a leather pad: the plunger goes down and the four number wheels roll, the units first and every carry a moment later, as the springs kick the next wheel. Up to 9999. | reset to zero (undoable) |

Every scorekeeper keeps its own score, and the menu has a new game (the
games won are kept), clear all (the games won too), sound on or off and
the way back to the list. Reaching the target (or the last set) brings up
the winner with **Rematch** and **Undo**; the games won are counted.

## Hard to get wrong, on the wrist or in the hand

- **A point is a tap anywhere on your side.** The whole column is the
  target and it lights while the finger is down, so the eye has the answer
  before the match lands.
- **Taking one off is its own button** at the foot of each column, never a
  hold or a gesture a careless finger can make. Tennis and padel have none:
  a point there is undone, not subtracted.
- **Undo is always in the top left corner** and goes back 80 changes, the
  point that won a game or a match included (the win comes off the count
  too). It is in the file, so it survives closing the app.
- **The side button counts on the tally counter** (a click; a long press is
  still the watch face). With the screen dimmed, the button only wakes it,
  as the system does with the first touch on the glass.
- Every number is also written in digits (the score above each column, the
  flip cards), so nobody has to count matches or beans.

## The score survives

All five scores, their options and their undo stacks are one file,
`<data>/marcador.sav` (14 KB): a header, the size of the book and the
book, written to a `.tmp` and renamed a second after the last change and
when the app closes or goes to the background. A file of another size (an
older build) is ignored. The scorekeeper that was open opens again
(`mr_open`); `mr_sound` is the sound. Both preferences go to
`<card>/data/marcador.prefs` by themselves (v0.20.0).

## How it is put together

| File | What |
|---|---|
| `marcador.c` | life cycle, the list, the bar (undo, title, menu), the menu, the winner, the side button |
| `mr_model.c` | the rules: points, the target and the winner, tennis and padel, undo of whole snapshots, the file |
| `mr_px.c` | pixels: ARGB sprites, the RGB565 canvas with its bare backdrop, value noise, the stroke digits |
| `mr_pieces.c` | pieces that land on the canvas (matches, beans): written in when down, flown as images, rubbed out when they go |
| `mr_fosforos.c` · `mr_porotos.c` · `mr_tenis.c` · `mr_contador.c` | one scene each: build, sync (follow the model), frame |

A scene never changes a score: it asks the model, and the model's state is
then the truth the scene's `sync()` follows, so undo, a new game and a
score loaded from the card look the same to it.

The screen is one RGB565 canvas the size of the root (300 KB, PSRAM) and a
second plane with the bare backdrop (felt, table, court, leather), drawn
when a scene opens. A match or a bean that lands is written into the
canvas and only its box is invalidated; one in the air is an lv_image from
a pool of ten. A flip card is two halves: the old top folds towards the
hinge (`lv_image_set_scale_y` with the pivot on its bottom edge) and the
new bottom falls open from it. A counter wheel is a clipping box with two
digit images that slide. Everything allocated is PSRAM; the timer runs at
16 ms only while something moves or a save is pending, and pauses itself.

## In the simulator

```bash
cd sim && cmake --build build -j8
AOS_SIM_VIEW=aos.marcador ./build/amoledos_sim
```

Development switches (`getenv()` is NULL on the board):

| | |
|---|---|
| `MR_MODE=<0-4>` | opens truco, porotos, tenis, pádel or the counter (-1 the list) |
| `MR_PLAY="0*17,1*12,m0,u,n"` | taps for player 0-3 (`*n` times), `m<p>` one off, `u` undo, `n` new game, played before it shows |
| `MR_NP`, `MR_TARGET`, `MR_BEST`, `MR_GOLDEN` | the options |
| `MR_MENU=1`, `MR_WIN=1` | opens on the menu or the winner |
| `MR_FRESH=1` | ignores the file |
| `MR_SLOW=<n>` | animations n times slower, to look at a flip or a roll half way |

The rules were checked with a bench outside the app (deuce, advantage,
golden point, the tie-break's serve, 7-6 and 7-5, the match and undoing it,
truco capped at its target, the counter at 9999, the 80 undos), and the app
ran once under AddressSanitizer through every scene, the menu, undo, the
side button and out of the app, clean.

## Not measured yet on the board

- The time to open each scene (logged: `marcador: <kind> built in N ms`;
  6 to 10 ms in the simulator, so maybe 150-300 ms on the S3, the felt's
  noise and the ten match sprites being the most of it), and the internal
  heap with it open.
- The frame rate while a match flies, a card flips (a scaled image) or the
  wheels roll.
- That a tap on a column near the bottom (row 300) lands; the "-" buttons
  end at 356 and the bottom strip is text only.
- The side button on the counter with the watch in its pocket case.
- How the clicks sound (`aos_hal_beep`).

## Row for the general README

| <img src="docs/img/app-marcador.png" width="200"><br>**Marcador** — a scorekeeper for the wrist: truco's matches dropping into squares of five in malas and buenas, beans on straw mats for two to four, tennis and padel on a court with flip cards and their rules (deuce or golden point, tie-break, serve, sets), and a chrome tally counter the side button clicks. | <img src="docs/img/app-marcador-tenis.png" width="200"><br>A tap anywhere on your side is your point; taking one off is its own button; undo goes back 80 changes, the winning point included. | <img src="docs/img/app-marcador-contador.png" width="200"><br>The five scores and their undo live in one file on the card and survive closing the app. Ported from P4OS; more in [apps/marcador/README.md](apps/marcador/README.md). |
