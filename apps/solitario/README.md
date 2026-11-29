# Solitario

Four solitaires on a green felt: **TriPeaks**, **Golf**, **FreeCell** and
**Pyramid**. A port of P4OS's solitario: its rules, its solver, its solved
deals, undo, the score and the statistics come from there; the cards, the
layouts and the touch are made again for a 368 x 448 screen.

<p align="center">
  <img src="../../docs/img/app-solitario.png" width="200">
  <img src="../../docs/img/app-solitario-freecell.png" width="200">
  <img src="../../docs/img/app-solitario-piramide.png" width="200">
</p>
<p align="center">
  <img src="../../docs/img/app-solitario-golf.png" width="200">
  <img src="../../docs/img/app-solitario-rebote.png" width="200">
</p>

---

## Which games, and why these

P4OS has eleven. What decides whether one fits a watch is how many cards
sit side by side, because the card has to keep an index you can read at a
glance:

| Game | Across | Card here | |
| --- | --- | --- | --- |
| TriPeaks | a row of 10, overlapping 7 px | 42 x 59 | in |
| Golf | 7 columns | 48 x 67 | in |
| FreeCell | 8 columns | 42 x 59 | in |
| Pyramid | a row of 7 | 46 x 64 | in |
| Klondike, Yukon | 7 columns, plus a stock and waste row | - | out |
| Spider | 10 columns of up to 20 cards | - | out |
| Española (Klondike of forty) | 7 columns | - | out |

Golf and FreeCell also have seven or eight columns, but every card in them is
face up and their columns are short (Golf deals five per column; a FreeCell
column rarely goes past thirteen, and squeezes its fan when it does). Klondike
and Yukon need seven columns that grow to nineteen cards **plus** a row on top
for the stock, the waste and four foundations, all face up and fanned: at
368 px that is a 42 px card with a fan of 12 px, and the index stops being
readable. Spider is worse on both counts. They stay in P4OS.

**The Spanish deck does not come.** In P4OS it is only Klondike's (the
Española, forty cards in seven columns), so it goes with Klondike. The four
games here are built on fifty-two cards and their rules count on them (the
pairs of thirteen in Pyramid, the king next to the ace in TriPeaks).

## Playing

- **Tap** a card and it goes to its best place: in TriPeaks and Golf onto the
  pile; in FreeCell home when that is safe, otherwise a column, otherwise a
  free cell. **Tap it again within 0.4 s** and it goes home. A card with
  nowhere to go shivers.
- **Drag** a card (or a run, in FreeCell): it rises and grows under the
  finger, the places where it may land are ringed in gold, and let go
  anywhere else it springs back.
- **Pyramid:** a king goes away alone. A card that can only pair with one
  other goes with it at once; with a choice, it stays held up (larger) until
  you tap the second. Dragging one onto the other works too.
- Tap the **deck** to turn a card; in Pyramid, when it is empty, to turn the
  pile over (three passes, or no limit, in the menu).
- **Deshacer** (undo), **Pista** (a hint: the move rings in light blue for four
  seconds) and **Nueva** (a new hand) are on the bottom row, under the thumb;
  the menu is the button at its left, or the side button.
- In FreeCell, when every card can walk home in order, the hand finishes by
  itself.

The menu chooses the game, deals **the day's hand** (the same for everyone
on that date, taken from the solved table), restarts the hand, and has the
options: **hands with a solution** (on by default), **scoring** (standard,
Vegas or none), Pyramid's deck (three passes or no limit) and the sound. It
also has the **statistics** and the **rules** of each game.

The hand in progress is kept when the app closes and comes back as it was,
undo included.

## Hands with a solution

As in P4OS: `sl_solve.c` is a depth-first search over the same engine the
player uses, the legal moves ordered by a value per game, the useless ones
left out, a safe card home played without branching, and a table of seen
states. It is not complete and need not be: what it solves is solvable.

With **Con solución** on, a new hand is searched for while the old cards
gather on the deck, a slice of 12 ms per frame (40 000 states per deal); if
1.5 s pass with no win, the hand comes from `sl_seeds.c`: 120 deals per game
that P4OS's bench solved. **The shuffle and the deal are P4OS's to the bit**,
so its seeds deal the same hands here, and the bench checks it: all 480 are
solved again on this engine and every solution replayed move by move. The
**hint** runs the same search from the position on the table (15 000 states),
and falls back to a heuristic; if the search proves the hand lost, it says so.

Measured on the Mac with the board's budget (`sl_harness solve 100 60000`):

| | solved | ms a deal | states a deal |
| --- | --- | --- | --- |
| TriPeaks | 64 % | 11 | 22 000 |
| Golf | 9 % | 15 | 55 000 |
| FreeCell | 61 % | 168 | 28 000 |
| Pyramid | 57 % | 85 | 28 000 |

Golf rarely solves in the time there is and FreeCell is slow per state, so
on the board those two will mostly deal from the table. That is the design,
not a fallback: the table is what guarantees the solution.

## Scoring and statistics

P4OS's scores: TriPeaks and Golf score the streak (each card in a row is
worth one more than the last; a peak 15 more), FreeCell 10 a card home,
Pyramid 5 a card and 25 for the pyramid. Vegas charges 52 for the hand and
pays 5 a card. Statistics per game: played, won and their percentage, the
streak and the best streak, the best time, the best score and the time
played. A hand left unfinished for another counts as lost.

## How it is drawn

**Fifty-two cards on the table are one object.** The felt is an RGB565
buffer drawn once per game, and the table a second one, shown by one canvas,
where every card that is still is *stamped* (blended from its RGB565A8
image). Only a card that moves is an object: a *flyer*, an `lv_image` from a
pool of 24 that shares the card's image. When it lands it is stamped and the
flyer goes back to the pool. A repaint is a rectangle: the felt copied back
and every still card that touches it stamped again, in order (a card lying
exactly on another hides it, so a pile costs one card). A move repaints two
card-sized rectangles; the deal, a card at a time.

This is Truco's "six card objects for the whole game" taken one step
further: there, six objects are dealt and collected again; here the cards
are not objects at all until they move.

**Motion** is the app's, as in Blackjack: the frame timer moves every card
along an eased path that arcs on longer trips, turns it over halfway by
squeezing its width, bumps it when it lands home (the pile in TriPeaks and
Golf, the foundations, Pyramid's discard), and shivers it when it cannot
go. A sync compares where each card is drawn with where the game has it, so
a deal, a move, an undo or a redeal all animate the same way, card by card.

**The cards** (`sl_art.c`) take Blackjack's drawing (the suits as implicit
curves sampled into masks, the indices a stroke font antialiased by
distance), copied, since apps do not share code. The card is new: what a
fanned column or a covered row shows is a strip at its top, so **the rank
and the suit are both there, large and side by side**, at least 14 px tall;
the body has one big pip, the ace of spades its gold ring, and the courts
their letter, large, in a gilt frame, with a crown over the king and the
queen. Each game draws its deck at its own size when it is chosen (about
10 ms on the Mac), and the masks are freed after.

**The ending** is P4OS's bounce: the cards jump off the home piles and
bounce on the felt, stamped onto the table's own buffer as they go, so the
trail stays. A tap ends it.

## The rules engine

`sl_game.c` knows nothing of LVGL. Every game is a set of piles (stock,
waste, foundations, columns, cells, and for Pyramid and TriPeaks the single
positions of the layout, each covered by up to two others). A move writes
primitive operations (move n cards, turn one) to a log, which undo plays
backwards, the solver walks and the hand in progress is saved as (its seed
and the moves, replayed and checked on load).

## The bench

```bash
cc -O2 -I apps/solitario/main apps/solitario/tools/sl_harness.c \
   apps/solitario/main/sl_game.c apps/solitario/main/sl_solve.c \
   apps/solitario/main/sl_seeds.c apps/solitario/main/sl_art.c -lm -o /tmp/slh

/tmp/slh fuzz 300           # random and greedy play: every card in one pile once,
                            # undo restores the hash and the score, all the way back
/tmp/slh verify 1000000     # every seed of sl_seeds.c solved again and replayed
/tmp/slh solve 100 60000    # how many random deals the solver wins, and how fast
/tmp/slh sheet out.ppm      # every face, the back and the rings, at each game's size
```

## Development switches

In the simulator (on the board `getenv()` returns NULL). Any of them keeps
the app from writing preferences or its files, which the simulator's
sessions share.

```bash
SL_MODE=2          # a new hand of that game: 0 TriPeaks, 1 Golf, 2 FreeCell, 3 Pyramid
SL_SEED=0x1234     # with this deal (else the first of the solved table)
SL_PLAY=20         # play that many moves of the solution
SL_WIN=1           # play it all: the ending
SL_HINT=1          # ask for a hint
SL_SEL=1           # Pyramid: hold up a free card
SL_PANEL=menu      # menu stats rules won stuck
```

## What to measure on the watch

- The deal and a move: frames per second while cards fly, and the internal
  heap (`/api/status` "heap") next to it. Everything the app allocates is
  above 1 KB and lands in PSRAM: two screen buffers (330 KB each), the deck
  (55 images of 9 to 12 KB), the solver's table (512 KB) and its frames.
- How long drawing a deck takes (`deck and felt for ... in N ms` in the log)
  and the search for a solved deal (`a deal with a solution after N tries`,
  or `a deal from the table`): if the search mostly gives up, its budget is
  wasted and can be cut.
- A hint in FreeCell: the search runs 10 ms a frame and may take a couple of
  seconds there.
- The lifted card is scaled (`lv_image` scale, a layer): with a run of three
  in FreeCell that is three layers following the finger.

## Files

| File | What |
| --- | --- |
| `main/solitario.c` | life, the frame, touch, the flow of a hand, what is kept, the icon |
| `main/sl_view.c` | layouts, stamping, flyers, motion, rings, hit tests |
| `main/sl_ui.c` | the bars, the menu and the panels |
| `main/sl_game.c` | the rules of the four games, undo, hints, values |
| `main/sl_solve.c` | the solver; `sl_seeds.c` the solved deals |
| `main/sl_art.c` | the cards, the back, the rings, the felt and its marks |
| `tools/sl_harness.c` | the bench |

Data: `solitario.dat` (statistics) and `solitario_mano.dat` (the hand in
progress) in the app's data folder; the settings in preferences (`sol_mode`,
`sol_score`, `sol_limit`, `sol_solv`, `sol_sound`).
