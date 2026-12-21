# RELOJ DE AJEDREZ

A chess clock for two players across a table (`aos.chessclock`). The
watch lies between them, on its strap or in its pocket-watch case, and
each half of the screen is one player's: the bottom half reads from the
bottom edge, the top half is turned round to read from the other side.
Tapping your half says "I am done" and starts the other one's clock. It
serves any turn-based game, not only chess. A dynamic app: it builds
`reloj_ajedrez.so`, which goes to `/sdcard/apps/`.

```bash
./tools/build_apps.sh reloj_ajedrez
cp apps/reloj_ajedrez/build/reloj_ajedrez.so /Volumes/<sd>/apps/
```

<img src="../../docs/img/app-reloj-ajedrez.png" width="200"> <img src="../../docs/img/app-reloj-ajedrez-poco.png" width="200"> <img src="../../docs/img/app-reloj-ajedrez-fin.png" width="200">

<img src="../../docs/img/app-reloj-ajedrez-turno.png" width="200"> <img src="../../docs/img/app-reloj-ajedrez-pausa.png" width="200"> <img src="../../docs/img/app-reloj-ajedrez-ritmos.png" width="200">

<img src="../../docs/img/app-reloj-ajedrez-editar.png" width="200">

## Playing

- It opens on the clock with the last time control, both clocks set.
  **Either player taps their half and the OTHER clock starts**, as on a
  real chess clock (the one with black presses). Each half says so.
- The half on turn is green with white digits; the other is dark with grey
  ones. Under ten seconds the digits turn red and show tenths.
- Under each clock, the moves that player has made.
- **The button in the middle**: before the start it opens the list of time
  controls; while the clock runs, **holding it pauses** (a short tap only
  says to hold it). The pause card has Resume, Restart, Time controls and
  sound on or off.
- When a clock reaches zero its half turns red ("Out of time"), the other
  says "You win on time", and the middle button brings Rematch.

## The modes

| | What happens | Extra |
|---|---|---|
| **Increment** (Fischer) | after each move the extra is added | 0-60 s |
| **Bronstein** | the move's time comes back, up to the extra | 0-60 s |
| **Delay** (simple, US) | the clock waits the extra before it counts down; a bar under the digits drains while it waits | 0-60 s |
| **Per turn** | each turn has its own time; at zero it beeps, the half flashes "Turn over" and the turn passes to the other player (for board games: the game goes on) | - |
| **Hourglass** | what one spends, the other gains | - |

Eleven ready-made ones (bullet 1+0 and 2+1, blitz 3+2 and 5+0, rapid
10+5 and 15+10, classical 90+30, 5 min with a 5 s delay, Bronstein 5|3, a
board game at a minute per turn and the one-minute hourglass) and **three
of your own**, edited with the pencil: mode, time (5 s to 3 h, in steps
that grow with the time) and extra. They and the last one used are the
app's preferences, in `<card>/data/reloj_ajedrez.prefs` (keys `ra_*`).

## Hard to touch by mistake

- **Only the half on turn listens.** A tap on the other half, a second
  slap, a palm resting on the far side: nothing. The clock reacts on the
  press, not the release, so a quick slap counts at once.
- Pausing is a **long press** on the middle button.
- The back gesture is off (`NO_SWIPE`): a slap that slides is not "back".
  The side button pauses a running game and opens the pause card; it never
  ends a game. To leave: Time controls, then the side button. The long
  press of the side button is the watch face, as always, and a running
  game pauses on the way out.

## Sound

The watch has a speaker and no vibration motor, so the warnings are
beeps (`aos_hal_beep`, queued, never blocking): a click on each press, one
beep when the player on turn crosses ten seconds (if the control is longer
than twenty), a tick for each of the last five, and three falling tones at
the flag (two in per-turn mode, when a turn is lost). Sound on or off in
the list and in the pause card.

## The screen stays on

`AOS_APP_FLAG_KEEP_AWAKE` while the clock is on screen (running, paused or
waiting to start); the app drops it in the list and the editor
(`self->desc.flags`), so the watch dims there as usual. `FULLSCREEN`: no
status bar, the two halves are 200 px each with a 48 px strip between.

## How the top half is upside down

No LVGL transform: a transformed object is a layer, an ARGB buffer the size
of the object drawn on every change. Instead:

- the big digits are **seven segments of plain rounded rectangles**, and
  every shape of a half goes through `place()`, which for the top player
  mirrors x and y inside the half. A seven-segment digit turned half a
  revolution is the same rectangles mirrored, so it costs nothing. Unlit
  segments stay at 8 % opacity, like an LCD clock.
- the one line of text under each clock is drawn into a 336 x 30 ARGB8888
  canvas (40 KB, in PSRAM) and, for the top player, its pixels are
  **reversed**: reversing a bitmap is turning it 180 degrees. It is drawn
  again only when the text changes.

About 100 LVGL objects for the clock screen; the list and the editor are
built when shown and deleted when left. The clock is counted from the start
of each turn in `ra_clock.c` (no LVGL), never tick by tick, so a late frame
costs nobody a millisecond; `bench/bench.c` runs every mode with a fake
clock:

```bash
cc -I apps/reloj_ajedrez/main apps/reloj_ajedrez/bench/bench.c \
   apps/reloj_ajedrez/main/ra_clock.c -o /tmp/ra_bench && /tmp/ra_bench
```

## For development

| Variable | What it does |
|---|---|
| `RELOJ_SECS=<n>` | every clock starts with n seconds, to see the end quickly |
| `RELOJ_SCREEN=list` / `edit` | opens straight on the list or the editor of your first rhythm |
| `RELOJ_SCREEN=icon` | the app's icon, twice the menu's three sizes |

## Not measured yet on the board

- The internal heap with the app open, and the frame cost of a running
  clock (a digit change invalidates a few small rectangles; the half's
  colour change on each press repaints 368 x 200).
- How the beeps sound, and whether the tick of the last five seconds is
  too much in a board game.
- That a slap near the far edge of the bottom half (row 400-410) lands,
  and that the long press on the middle button is easy enough on the table
  and in the pocket-watch case.
- That the screen really stays on through a long game.

## For the general README

A chess clock for the table, the AA of the November batch: each half of the
screen is one player's, the top one turned round, and tapping yours starts
the other's. Increment, Bronstein, delay, a time per turn for any board game
and the hourglass; eleven ready-made controls and three of your own. The row
goes after Sorteos:

| <img src="docs/img/app-reloj-ajedrez.png" width="200"><br>**Reloj de ajedrez** — a chess clock for two across a table: each half of the screen is one player's, the top one turned round to read from the other side, and tapping yours starts the other's. Increment, Bronstein, delay, a time per turn for any board game, and the hourglass. | <img src="docs/img/app-reloj-ajedrez-poco.png" width="200"><br>Only the half on turn listens, pausing is a long press and the side button never ends a game. Under ten seconds, red digits with tenths and a beep; the flag falls with three tones. | <img src="docs/img/app-reloj-ajedrez-ritmos.png" width="200"><br>Eleven ready-made controls and three of your own. The digits are seven segments of plain rectangles mirrored for the far player: no transform, no layer. More in [apps/reloj_ajedrez/README.md](apps/reloj_ajedrez/README.md). |
