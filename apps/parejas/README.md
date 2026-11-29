# Parejas

The memory game: the cards lie face down, you turn two over at a time, and
when they show the same picture they stay up. A port of P4OS's memotest:
the rules and the four ways to play came along, and the cards, their
pictures, the flip and the screen were made again for 368x448 and one
finger. On the menu it is **Parejas** ("Pairs", "Paare").

<p align="center">
  <img src="../../docs/img/app-parejas-menu.png" width="220" alt="The menu">
  <img src="../../docs/img/app-parejas-game.png" width="220" alt="4x3, fruit, a card turning">
  <img src="../../docs/img/app-parejas-link.png" width="220" alt="Two watches on the same table">
</p>
<p align="center">
  <img src="../../docs/img/app-parejas-bot.png" width="220" alt="Against the machine: its orange frame">
  <img src="../../docs/img/app-parejas-end.png" width="220" alt="The results, with the stars">
</p>

```bash
# in the simulator
cd sim && AOS_SIM_VIEW=demo.parejas ./build/amoledos_sim

# the .so for the card (nothing else: every picture is painted by the game)
./tools/build_apps.sh parejas            # apps/parejas/build/parejas.so
```

## How it plays

- **Boards:** 4×3, 4×4, 5×4 and 6×5 (6 to 15 pairs), columns by rows. The
  cards are as big as the board allows inside the touch window: 80×106 px on
  4×3, 51×61 px on 6×5. Every game draws a random handful of the theme's
  sixteen pictures and shuffles them.
- **Themes**, each with its back and its felt: *Formas* (eight shapes in two
  colours each, the hard one: the same shape comes in two colours and the
  same colour in three shapes; purple back with diamonds), *Frutas* (fruit and
  food on a red gingham back) and *Animales* (sixteen faces on a green back
  with paw prints).
- **Contra reloj** and **Intentos**: alone, with a record per board (best time,
  fewest tries) and up to three stars. A try is two cards turned over.
- **Máquina**: turns against the machine, four levels. It sees every card
  that is turned over, its own and yours, keeps it with a chance (35, 60, 85
  or 100 %) and at the end of each turn may lose each card it remembers (22,
  9, 3 or 0 %). On its turn it takes a pair it remembers; if it has none it
  turns a card it has never seen and then looks for the other in its memory.
  An orange frame shows where it is going before each card. Whoever finds a
  pair plays again.
- **De a dos**: the same turns against the other watch, over the link
  (below). The pairs each one took carry a dot of their colour: blue is you,
  orange the other, on both screens.

**Stars.** Against the clock: three up to 3 s a pair plus 6, two up to 5 s a
pair plus 12. Tries: three up to 1.5 a pair plus 1, two up to 2 a pair plus 2.
Against the machine, only if you win: three with three quarters of the pairs,
two with 60 %. The menu shows each board's stars for the mode chosen.

The clock starts when the last card lands and stops while the pause is up.
Back (the gesture or the button) opens the pause: resume, start over, menu,
sound on/off.

What the bench says about the machine, against the infallible one on 4×4
(`tools/pj_harness.c`, 4000 games a level):

| Level | Wins | Its share of the pairs |
| --- | --- | --- |
| Distraída | 0.4 % | 7 % |
| Atenta | 4 % | 18 % |
| Memoriosa | 22 % | 34 % |
| Infalible | 45 % | 50 % |

## Two watches

*De a dos* on the menu, with the watches paired in Link. The radio comes up
when you press Play, not before (and goes down when you leave the waiting
room or the game), and the app polls for the partner afterwards, so the
simulator needs no development flag.

It is Truco's **host-ordered lockstep**. The lower MAC is the host. Both
watches run the same `pj_game.c` from the same seed, so the table is the
same card for card; only the touches travel, all on the reliable channel
(`pj_link.h`):

- HELLO twice a second in the waiting room (fast channel, with a nonce per
  visit). The host answers a new nonce with a START: seed, board, theme
  (the host's menu choice), who plays first, game number. The guest answers
  READY and both deal.
- A touch on the host is applied there and sent as a FLIP. A touch on the
  guest is sent as a PICK (the card gets a white frame) and the card turns
  over only when the host's FLIP comes back; the host refuses a PICK that is
  not the guest's turn or is not a card face down.
- FLIPs wait in an inbox until the table is quiet (the last try settled), so
  each screen keeps its own pace and no animation is cut.
- Each FLIP carries the host's `pj_hash()` of the game before it, the
  sequence number and the card's pair; a guest that disagrees says *Se
  desincronizó* instead of playing a different game.
- At the end, *Revancha* sends AGAIN; when both asked, the host deals a new
  game and the other player starts it.
- Leaving: BYE three times on the fast channel; under it, the partner's
  beacon stops offering `parejas` (6 s) and the reliable channel's lost flag
  (3.2 s). Each says *Se cortó* with who left. The START carries the host's
  nonce and the partner's MAC comes from Link, not from a HELLO that a START
  may have overtaken (Neon Snakes learnt that on the boards).

Tried with two simulators: four games in a row with rematches, both sides
ending with the same hash each time (`[parejas] over: ... hash 69a17c8d` in
both logs), and one simulator killed in the middle of a game (the other says
*amoledos salió del juego* six seconds later). Not yet tried on two watches.

```bash
cd sim
AOS_SIM_VIEW=demo.parejas PJ_MODE=3 PJ_PLAY=1 PJ_AUTO=99 PJ_MISS=40 PJ_AGAIN=1 \
  AOS_SIM_LINK_PORT=47000 AOS_SIM_LINK_PARTNER=47001 AOS_SIM_POS=0,40 ./build/amoledos_sim &
AOS_SIM_VIEW=demo.parejas PJ_MODE=3 PJ_PLAY=1 PJ_AUTO=99 PJ_MISS=40 PJ_AGAIN=1 \
  AOS_SIM_LINK_PORT=47001 AOS_SIM_LINK_PARTNER=47000 AOS_SIM_POS=420,40 ./build/amoledos_sim &
```

## How it is drawn

`pj_draw.c` is a small painter: circles, ellipses, rounded rectangles,
lines, arcs, polygons (any, by signed distance), stars, a heart and a
crescent on an RGBA canvas in PSRAM, each pixel covered by its distance to
the edge. `pj_art.c` describes the 48 pictures and the three backs in units
of a square box that the card centres and sizes, so one description serves
every board; they are bold on purpose, because at 51 px a two-pixel detail
is noise. `tools/pj_sheet.c` paints them all at the four card sizes into one
picture, without the simulator.

A card is an `lv_image` with its picture in RGB565A8 (three bytes a pixel,
the format LVGL blends without converting). The pictures of a game are
painted one per frame before the deal, so the deal itself stays smooth. The
table under everything is one RGB565 image of the whole screen with a soft
shadow where each card lies, painted once per game.

The flip is done by hand (`pj_warp`): for each column of a "slot" a little
bigger than the card it solves which column of the card lands there, turned
around its vertical axis and seen from three card widths away, how tall it
is at that depth, and copies it, with the top and bottom edges anti-aliased
and the side darkened as it turns; the card also lifts 8 % at the half turn.
No LVGL transform and no layer. A found pair hops (the same warp, no turn);
two cards that are not a pair shake before going down. On a win the cards
hop in a wave from the top left.

One 30 ms timer runs everything: the deal, the flips, the shake, the wave,
the machine, the link, the clock and the sound (a queue of `aos_hal_beep()`
notes on a pentatonic scale).

**Memory**, all in PSRAM: the table 330 KB, the pictures of a game and the
back (3 bytes a pixel: 25 KB each on 4×3, 9 KB on 6×5), eight slots (42 KB
each on 4×3, 16 KB on 6×5) and the painting canvas: about 550 KB on 4×3 and
300 KB on 6×5, besides the table. All of it is
freed when the game goes back to the menu.

## Preferences

`pj_mode`, `pj_size`, `pj_theme`, `pj_level`, `pj_snd` (what was chosen last),
and per board `pj_bt<n>` (best time, ms), `pj_bm<n>` (fewest tries) and
`pj_st<n>` (stars, two bits each for the clock, the tries and the machine).

## Development switches

Simulator only (`getenv()` is NULL on the watch):

| | |
| --- | --- |
| `PJ_MODE=0..3` | clock, tries, machine, two watches |
| `PJ_SIZE=0..3` | 4×3, 4×4, 5×4, 6×5 |
| `PJ_THEME=0..2` | shapes, food, animals |
| `PJ_LEVEL=0..3` | the machine's memory |
| `PJ_PLAY=1` | straight into a game (or the waiting room) |
| `PJ_AUTO=<n>` | finds n pairs by itself in my turns (all of them in a duel) |
| `PJ_MISS=<pct>` | ... and misses this often |
| `PJ_AGAIN=1` | presses Otra / Revancha by itself |
| `PJ_SEED=<n>` | the board's seed (the host's, in a duel) |

## Files

| File | What |
| --- | --- |
| `main/parejas.c` | the app: menu, table, modes, the machine, panels, the link |
| `main/pj_game.c` | the rules and the machine's memory, no LVGL |
| `main/pj_draw.c` | the painter, the images and the flip |
| `main/pj_art.c` | the three themes, their backs, the table, the stars |
| `main/pj_link.h` | what goes over the link |
| `tools/pj_harness.c` | the rules' bench: random games, the machine by level, two engines in lockstep |
| `tools/pj_sheet.c` | every picture at every card size, in one PPM |
