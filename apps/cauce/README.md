# Cauce

A sliding puzzle in a wooden box. The board is 4x4 (5x5 from level 17) and
one square is empty. Every piece carries a stretch of groove: straight, a
quarter bend, a crossing, or nothing. The red entry, where a steel ball waits
in its well, and the blue exit, where it drops, are screwed down; so are the
grey stone blocks and the metal pieces, which have a groove of their own.
Slide the wooden pieces until the groove runs unbroken from the entry to the
exit, and the ball rolls along it into the hole.

Pieces never turn: a bend stays the bend it is, and the puzzle is getting the
right pieces into the right places with one gap to do it in.

## How it is played

- **Drag** a piece next to the gap towards it; let go past a third of the way
  and it goes, short of that and it slides back.
- **Tap** a piece next to the gap and it slides in. Tap one further along the
  same row or column, with only wood in between, and the whole line moves
  (each piece one move).
- A tap on something screwed down gives a dull click and nothing moves.
- The header has the level list, undo and restart. Below the box, out of the
  touch's reach, are the moves made, the least possible, and the stars you
  would get if it were solved now.

24 levels, each with its least number of moves. Three stars at the least,
two up to half as many again (at least two over), one for solving it. A level
opens when the one before it has any star.

| | Board | New | Least |
|---|---|---|---|
| 1-4 | 4x4 | wood only, short ways | 2-5 |
| 5-8 | 4x4 | a stone block (5, 8), a metal bend (7) | 6-9 |
| 9-16 | 4x4 | crossings (9, 11, 13, 15), more metal | 10-20 |
| 17-24 | 5x5 | all of it | 12-26 |

## The rules

`cc_game.c`, with neither LVGL nor the HAL. A cell holds a kind (hole, plain,
straight west-east or north-south, the four bends named by the sides they
join, crossing) and a material (wood, entry, exit, stone, metal). Only wood
moves. The way is followed from the entry's opening: into the next cell
through the side facing it, out through the other end of its groove (straight
on through a crossing), until it reaches the exit through the exit's opening
— solved — or runs into a wall, the hole, or a side with no groove.

A level is a text map, one character a cell (the legend is at the top of
`cc_game.c`), with its least number of moves and one solution of that length
written as the ways the pieces slide:

```c
{ "F<##/|#F#/|#-s/L-J.",  2, "RD" },
```

## Levels with a known least

`tools/cc_harness.c` runs a breadth-first search over the positions of the
movable pieces, from the level until the first position whose groove runs
through. Pieces of the same kind are interchangeable, so a position is just a
kind per cell, four bits each, and the search stays small: the biggest,
level 23, stores under a million positions and takes a third of a second.

The levels were made by the same tool: a random way from the entry to the
exit through wooden cells (sometimes crossing itself, which lays a crossing
there), metal on some of it and stone off it, the other cells filled with
plain wood and decoy grooves, and the hole walked about to scramble it. A
scramble was kept when the search's least was exactly the one wanted.

```bash
cd apps/cauce/tools
cc -O2 -I../main cc_harness.c ../main/cc_game.c ../main/cc_levels.c \
   ../main/cc_art.c -lm -o /tmp/cch
/tmp/cch verify                      # every level: least as written, solution solves it
/tmp/cch solve "F<##/|#F#/|#-s/L-J." # least and a solution for any map
/tmp/cch gen 5 20 20 4 7 1 1 1 35 12 # four 5x5 maps of least 20 with a stone,
                                     # metal and crossings, 35 % plain fillers,
                                     # a way about 12 cells long
/tmp/cch ppm 21 /tmp/l21.ppm         # level 21 drawn with the watch's own art
```

## How it is drawn

**The box is one canvas, painted once** when the app opens: a walnut frame
round a dark tray, RGB565 at 1:1, 340x340 in PSRAM.

**Every piece is a small canvas of its own,** 80x80 (64x64 on 5x5), all 25
in PSRAM and painted when a level opens: the wood with its grain (a sine
table and a hash, each piece seeded differently, so no two look alike and the
same piece looks the same every time), stained red or blue for the entry and
exit, grey granite for stone, brushed steel for metal; the groove carved as a
U lit from the upper left; the bevel; screws in the corners of whatever is
screwed down; the entry's well and arrow and the exit's drop with its brass
ring. The corners outside a piece's rounding are the tray's colour, so a piece
is opaque and sliding it is moving one object: LVGL repaints only where it was
and where it is.

**The ball is an image** over them all, RGB565A8 with its shadow. When the
way is open it rolls along it — the middle of each straight, a quarter circle
round each bend's corner — speeding up as it goes, then shrinks and fades into
the hole.

The log says how long each part took: `[cauce] box painted in N ms` and
`[cauce] level N (4x4): pieces painted in N ms`.

## Development switches

Simulator only (`getenv` is NULL on the watch). With any of them on, no stars
are saved: the simulator's `prefs.txt` is shared.

| Variable | What it does |
|---|---|
| `CAUCE_LEVEL=N` | opens level N straight away |
| `CAUCE_PLAY=k` | ... and plays the first k moves of its solution |
| `CAUCE_WIN=1` | ... and plays all of it, through the same path a finger's move takes, so the ball rolls |
| `CAUCE_ROLL=p` | with `CAUCE_WIN`: the ball frozen p per cent along the way |
| `CAUCE_DRAG=p` | a piece next to the gap shown dragged p per cent of the way |
| `CAUCE_ALL=1` | every level open |
| `CAUCE_TRACE=1` | prints every press and release the board gets |

Stars are kept two bits a level in `cauce_s0` and `cauce_s1`.

## Worth measuring on the watch

- How long the pieces take to paint (the log line above), 16 squares of 80 px
  or 24 of 64: 3-6 ms on the Mac, so expect a tenth to a fifth of a second.
- Frames per second while dragging a piece and while the ball rolls, with the
  internal heap (`/api/status` "heap") next to it.
- Whether a drag feels attached to the finger on the CST816, and whether a
  quick swipe on a piece next to the gap moves it (it should: a press and a
  release with nothing in between count as a tap).
- The bottom row of pieces ends at y=382, inside the touch's reach (390).
