# Blocks (`face.bloques`)

<img src="../../docs/img/face-bloques.png" width="200" align="right" alt="Blocks">

The time built of pieces of four squares. When the minute turns, the digits
that change come apart: their blocks are pushed softly out, fall away and
fade. Then the new digit's pieces fall in from above the screen one after
another, each turned and to one side; it turns and slides into line above
the digit, drops into its place and glows a moment as it locks. Between
changes the time stands still and nothing is drawn.

- **A tap** builds the whole time again, each digit of other pieces.
- **Tilt the watch a lot** and the blocks falling away go to the low side.

The palette, how fast the pieces fall and a small row of seconds are chosen
on its page in the portal, `<watch>.local/face_bloques`.

<img src="../../docs/img/face-bloques-armado.png" width="760" alt="09:59 turning into 10:00: the old digits come apart, the new pieces fall, turn and lock">

## Its page

<img src="../../docs/img/face-bloques-pagina.png" width="420" align="right" alt="The face's page in the portal">

- **The colours:** neon (the default), pastel, monochrome or retro. Each of
  the seven kinds of piece has its own colour in each, none the colour the
  genre's games give that shape.
- **How fast they fall:** slow, normal or fast (0.65, 1 and 1.5 times; a
  change takes about five, four and three seconds).
- **The seconds:** two small digits of blocks under the date, changing once
  a second. Off by default: then a minute draws only its change.

The preview builds the time with the face's own pieces and motion; a tap on
it builds it again, as on the watch.

The page writes `face_bloques.cfg` beside the face in the flash, `key=value`
lines:

| Key | Values |
| --- | --- |
| `paleta` | `neon`, `pastel`, `mono`, `retro` |
| `velocidad` | `lenta`, `normal`, `rapida` |
| `segundos` | `1` for the seconds, `0` without |

The face reads it when it is made, when the screen lights and every 10 s
while it is lit, so a save shows within 10 s. Without the file it is neon,
normal, without seconds. It needs no card.

<br clear="right">

<img src="../../docs/img/face-bloques-paletas.png" width="760" alt="Neon, pastel with the seconds, monochrome, retro, and dimmed">

## The digits and their pieces

Each digit is a 3x5 font whose every dot is 2x2 cells: a grid of 6x10
cells, so every digit has a multiple of four cells (28 for a 7, 52 for an 8)
and two cells' thickness everywhere, which is what lets the seven pieces fit
round its corners. `tools/gen_tilings.py` tiles each digit offline:

1. A randomised exact-cover search (the first empty cell in reading order,
   the 19 orientations of the seven pieces in random order) samples 4 000
   tilings of each digit; 400 to 3 900 of them are different.
2. A tiling is kept only if it can be **built by dropping**: each piece falls
   straight down into its place through empty columns. Piece A must land
   before piece B when, in a column both use, A has a cell below one of B's;
   a tiling whose pieces need each other first (two steps interlocked) is
   dropped. The order is then bottom up: of the pieces that may land, the
   lowest goes next.
3. Each tiling is scored for variety (many kinds of piece, few squares, no
   two pieces of a kind side by side, which would read as one blob of
   colour), and the best four of each digit are kept.

<img src="../../docs/img/face-bloques-digitos.png" width="760" alt="The ten digits, each built by the face from its falling pieces, every position with a tiling of its own">

The result is `main/bloques_tilings.h` (10 digits x 4 tilings x up to 13
pieces, 2.6 KB) and the same table in the page's preview. The script is
deterministic: the same seed writes the same files.

## How it moves

All in the scene's half-resolution pixels (a cell is 6 there, 12 on the
screen), at normal speed:

- **Falling away.** Every block of a digit that changes is loose at once,
  the bottom row first (0.18 s from bottom to top, plus a little at random):
  a push out from the digit's centre of 18 to 44 px/s and up of 40 to 70,
  a spin of up to 4.5 radians a second, a gravity of 520 px/s², and it fades
  over its last 60 % of 1.1 s. The gravity is the watch's in the screen's
  plane when the screen is turned more than 30 degrees from lying flat
  (standing in the hand, or the wrist turned), straight down the screen
  otherwise.
- **Falling in.** 0.35 s later the new digit's pieces leave from above the
  screen, one every 0.18 s, at 190 px/s, slowing over the last 8 px into
  their place. Each starts turned a quarter or a half either way and up to
  five cells to one side, over its own digit (at most one cell beyond it); it
  turns and slides into line as it falls (a smoothstep) and is in line two
  cells above the digit, so from there it only drops, through columns its
  order keeps empty. As it locks it glows white and fades back in 0.35 s.
- **The ripple.** When several digits change, the minute's units start
  first and each digit to the left 0.25 s later. 09:59 to 10:00 takes about
  four seconds.
- A piece still falling when its digit changes again (a tap in the middle of
  a change) breaks apart where it is, with the rest.

Each piece is drawn as one shape: its cells joined, lit along its top and
left edges, shaded along its bottom and right, a glint in its top left
corner and a gap of one pixel (two on the screen) round it. Turned, every
pixel is taken back into its cell, with the piece's outer edges soft by half
a pixel.

## How it draws, and what it costs

The scene is `face_common.h`'s 184x224 RGB565, drawn whole into a buffer of
its own each frame (a clear and some 250 blocks of 6x6) and shown through
`face_draw.h`'s `fd_show()`, which sends the panel only the rows that
differ. The date is a mask at the screen's resolution.

- **Still, nothing is drawn.** `frame()` returns at once unless something
  moves, so outside a change the face costs the host's call and nothing
  more. The host calls it every 40 ms (`frame_ms`): up to 25 frames a
  second for the three to five seconds a change takes, once a minute.
- **The seconds**, when on, draw once a second from `refresh()`: the scene
  again, of which only the seconds' 15 rows go to the panel.
- Memory, all PSRAM: the scene, canvas and strips of `face_common.h`
  (~440 KB) and the next frame (82 KB); its state is ~9 KB. Nothing internal.

**Dimmed:** an animation under way is finished at once, and the time stands
in its blocks at 45 % of their colour, flat (no edges), the date in grey,
no seconds. It is drawn once a minute, when the time changes; a change while
dimmed just puts the new digit there.

## What the simulator showed, and what to measure on the watch

In the simulator (2026-12-20), with the development switches below: each of
the ten digits built in all four positions from the digit before it, every
position on a tiling of its own, each build done (nothing left falling)
3.5 s after its change; 09:59 turning into 10:00, done 4 s after the
change; a tap rebuilding all four; the debris going to the right with the
watch held in the hand and turned (gravity 0.84 g along the screen's x);
the four palettes, the seconds and the dimmed look; and the page writing
the file the face reads. The Mac was loaded (a load average of 65, other
sessions' simulators) and the frames came in bursts a second apart at
times: that is why the motion runs on the clock (`aos_hal_uptime_ms`, a
step of at most 200 ms), not on the host's `dt`, which is capped at 100 ms
and made a change last three times as long.

To measure on the watch, with `/api/status`:

- `face_busy` during a change (a tap starts one at will), and that it falls
  to about nothing the rest of the minute. `face_fps` counts the host's
  calls, which go on every 40 ms whether the face draws or not: it reads
  about 25 either way.
- The heap with the face on, against another face: everything is PSRAM, so
  it should not move.
- With the seconds on, `face_busy` the rest of the minute.
- That a strong tilt in the TPU pocket-watch case sends the falling blocks to
  the low side.

**Development switches** (simulator only; `getenv()` is NULL on the board):
`BLOQUES_STEP=<ms>` runs a clock of its own that moves on every `<ms>`, from
`BLOQUES_START=<HHMM>` (0959) by `BLOQUES_INC=<minutes>` (1);
`BLOQUES_INC=0` shows every digit at once, 00:00, 11:11 ... 99:99, from
`BLOQUES_K0=<d>`; `BLOQUES_STEPS=<n>` stops after n steps; `BLOQUES_LOG=1`
prints every frame drawn.

## For the general README

A row for the watchfaces' table:

> **Blocks** (`face.bloques`): the time built of pieces of four squares;
> when the minute turns, the digits that change fall apart and new pieces
> drop in, turning, until they fit. A tap builds it all again. Neon, pastel,
> monochrome or retro, the speed and the seconds on its page.
