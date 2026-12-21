# Generala

The five-dice game, with the rules it is played by in Argentina. Up to three
rolls a turn, the dice you keep set aside in a tray, and the sheet with the
six numbers, the straight, the full house, the four of a kind, the generala
and the double. Alone against your record, against the watch, or two to four
people passing the watch from hand to hand.

<p>
<img src="../../docs/img/app-generala.png" width="220">
<img src="../../docs/img/app-generala-planilla.png" width="220">
<img src="../../docs/img/app-generala-final.png" width="220">
</p>

## The rules (Argentine)

- Five dice and up to three rolls a turn. Between rolls you tap the dice you
  want to keep; they go to the tray and the rest are rolled again. A kept die
  can be let go again before the next roll.
- **1 to 6:** the sum of the dice showing that number.
- **Escalera** (straight): 1-2-3-4-5, 2-3-4-5-6 or 3-4-5-6-1, the one going
  after the six. 20 points, 25 served.
- **Full** (three of a kind and a pair): 30, 35 served.
- **Póker** (four of a kind): 40, 45 served. Five of a kind counts as one.
- **Generala** (five of a kind): 50.
- **Doble generala**: 100, and only once the generala box holds its 50; with
  the generala crossed out it can only be crossed out too.
- **Servido** (served) means on the first roll of the turn. A **served
  generala wins the game on the spot**, whatever the sheet says.
- If nothing fits you cross a box out: it stays at 0.
- When every sheet is full, the highest total wins.

These are the rules most Argentine tables play by. House rules vary - the
3-4-5-6-1 straight is not played everywhere - and the game shows the ones it
uses on its *Reglas* screen.

<p>
<img src="../../docs/img/app-generala-reglas.png" width="220">
<img src="../../docs/img/app-generala-servida.png" width="220">
</p>

The *Reglas* screen fits on one screen in all three languages; a served
generala ends the game at once and says so on the final sheet.

## Playing

<p>
<img src="../../docs/img/app-generala-menu.png" width="220">
<img src="../../docs/img/app-generala-reloj.png" width="220">
<img src="../../docs/img/app-generala-pase.png" width="220">
</p>

- **Rolling.** Shake the watch, press the side button, or tap **TIRAR**. The
  shake is Dados's: the jump between two accelerometer readings 100 ms apart
  past 0.9 g, with 900 ms between rolls. It does not care which way the watch
  faces, so it works the same on the wrist and held in the hand (Charlie's
  pocket-watch case). The three dots on the button are the rolls left.
- **Keeping.** Tap a die on the cloth and it slides into the tray; tap it in
  the tray and it goes back. A tap within 44 px of a die's centre counts.
- **Writing it down.** **Anotar** (or **ANOTAR** after the third roll, when
  the sheet also opens by itself) shows your sheet with what these dice would
  score in every open box, in green when it scores and grey when it would be
  a cross. Tap a box, then **Anotar 25** / **Tachar** - or tap the same box
  again. **Mesa** goes back to the dice if you still have rolls.
- **Solo** is a game of eleven turns against your record.
- **Contra el reloj** alternates with the watch, which plays its turn on the
  same table: you see it roll, keep dice into the tray and roll again, and a
  banner says what it wrote down.
- **2 a 4 jugadores** shows a "le toca a..." screen between turns, so the
  watch can be passed from hand to hand without anyone seeing the dice of the
  one before. The side button there means *ready*, as does **Listo**.
- The game in progress is saved after every roll, every die kept and every
  box written, and on leaving. **Continuar partida** in the menu takes it up
  where it was; a turn of the watch's starts over from where its dice were.
- At the end, the whole sheet with every player's column, the totals and the
  winner, a short tune, and **Otra partida** to play again with the same
  people.
- Back (the swipe, or the side button where it does not roll) goes from the
  sheet to the table, from the table to the menu, and from the menu out.

## The machine

`gn_rules.c`. It values writing a hand in a box as *the points it gives now
minus what that box is worth while it stays open* (three sixes in the sixes
gain 18 - 12.6; crossing the generala out costs 15; crossing the double out
costs almost nothing, and nothing once the generala is crossed). With that
value it looks ahead exactly: for each of the 32 ways to keep dice it adds up
every way the others can fall - one roll deep with one roll left, two deep
with two - and keeps what gives the most, or stops when keeping all five
does. Rolls are enumerated as multisets with their weight (252 outcomes for
five dice instead of 7776) and the expectation of every kept multiset is
memoised in a 16807-entry table (7^5, a sorted hand as a number), so two
rolls deep is a few thousand evaluations.

`tools/gn_harness.c` checks the scoring against hands worked out by hand and
plays whole solo games: **161 points on average over 1500 games** (best 317),
0.8 ms a decision on the Mac. The box values were tuned with it:

| straight, full, four, generala worth | average |
| --- | --- |
| 13, 17, 13, 14 | 157.2 |
| **16, 22, 22, 15** | **161.0** |
| 16, 25, 28, 15 | 158.6 |
| 18, 20, 20, 18 | 157.4 |
| 20, 25, 25, 12 | 158.3 |

It plays to its expectation and never bluffs or adapts to the score; it is
"simple but reasonable", and it does beat a careless player.

```bash
cc -O2 -I apps/generala/main apps/generala/tools/gn_harness.c apps/generala/main/gn_rules.c -o /tmp/gn_harness
/tmp/gn_harness 1500
```

## Drawing, and what it costs

- **The cloth** is one RGB565 canvas over the whole screen (330 KB, PSRAM),
  painted once per screen by `gn_felt_draw()`: green with a fine grain and a
  coarser weave as noise, a light falling off from the top left, and on the
  table the tray sunk into it with its rim's shadow inside and a lit lip
  below. It is repainted only when going between the menu (no tray) and the
  table.
- **Each die** is its own 120x140 ARGB8888 canvas (67 KB, PSRAM) that LVGL
  blends over the cloth (APP-GUIDE 6.4), so moving a die is `lv_obj_set_pos()`
  and its soft shadow comes with it. `gn_dice.c` draws the cube in any
  orientation: the camera leans 25 degrees, so a die at rest shows its top
  and a strip of its front - that strip is the relief. Each visible face is
  an affine patch on the screen; a pixel finds its face by inverting a 2x2,
  the last 22 % towards each edge bends the normal towards the next face so
  the edges read as rounded, corners on the outline are cut round, the pips
  are dimples whose normal points at their centre (lit from inside, the one
  bigger and red), and the light is a key from the top left, a fill from the
  camera and a Blinn highlight. The shadow is a soft rounded square on the
  cloth, displaced and blurred with the die's height.
- **The throw draws nothing while it moves.** A die in the air is an
  `lv_image` showing one of 18 frames of a die tumbling about a slanted axis
  (100x100 ARGB8888, 40 KB each), drawn once - while the menu is up, one a
  frame - over its own `lv_image` shadow, a soft square drawn once and faded
  with the height. Each die starts at its own frame and turns its own way
  through 9 to 26 of them, slowing with the flight. It comes out of the hand
  fast and brakes at the end (a cubic ease-out over 640-800 ms), falls,
  bounces once and lands at 58 % of the flight; from there it is the
  picture of the face it was given, drawn while it flew (one die a frame,
  one sample a pixel), sliding to a stop. Once everything is still, each die
  is drawn again with four samples, one a frame. Kept dice slide into the
  tray as they are, with a little hop, and are drawn straight once there.
- **Everything else** is plain LVGL, built once and refilled: the sheet's
  twelve boxes (with six small dice drawn by the same code), the final
  sheet's 13x5 labels, the menu.

**Why.** The first version drew every die in the air with `gn_die_draw()`
every frame and the throw looked slow on the watch. Measured in the
simulator with `GENERALA_PROF=1`, a throw of five dice, averages of eight
throws:

| | frames a throw | app work a frame (Mac) | px painted a frame | px handed to LVGL |
| --- | --- | --- | --- | --- |
| drawn every frame, 1.1 s | 36-42 | 300-710 us | 36 000-75 000 | 72 000-155 000 |
| tumbling frames, 0.7 s | 26-30 | 47-113 us | 7 000-19 000 | 72 000-159 000 |

The app's own work drops six to seven times; what is left is one landing
picture a frame and LVGL's blending of the moving images, about the same as
before (the blended count is an upper bound: old and new place of every
moving image, before LVGL merges what overlaps). The board is some 20-30
times slower than the Mac at this, so it went from roughly 15-25 ms of
drawing a frame to 2-3 - **to be measured on the watch**, with
`/api/status`'s heap. `tools/gn_preview.c` times one die: 0.8 ms on the Mac
with four samples a pixel.

**Memory, all PSRAM** (`malloc`): the cloth 330 KB, five dice 336 KB, the
18 tumbling frames 720 KB, the machine's tables 168 KB, six small dice
33 KB, the shadow 18 KB - some 1.6 MB while it is open,
nothing while it is closed. No internal RAM beyond LVGL's objects.

## Saving

The app's own preferences file on the card (`<card>/data/generala.prefs`,
through `aos_hal_pref_*`):

| key | what |
| --- | --- |
| `gn_game` | the game in progress: `G1;mode;players;turn;rolls;served;kept;dice;` then 11 boxes a player (-1 empty, 0 crossed). Emptied when a game ends |
| `gn_best` | the best solo total |
| `gn_solo` | solo games finished |
| `gn_aiw`, `gn_ail`, `gn_aid` | games against the watch won, lost, tied |
| `gn_serv` | served generalas, yours |

## Files

| File | What |
| --- | --- |
| `main/generala.c` | the screens, the game's flow, the roll's animation, saving |
| `main/gn_rules.c/.h` | the scoring and the machine's player; no LVGL |
| `main/gn_dice.c/.h` | the dice and the cloth, drawn by code; no LVGL |
| `tools/gn_harness.c` | checks the scoring, plays solo games, times the machine |
| `tools/gn_preview.c` | draws dice and cloth to a PPM, times a die |

## Development switches

`getenv()` returns NULL on the board, so these only act in the simulator.

| Variable | Does |
| --- | --- |
| `GENERALA_DEMO=1/2/3/4` | opens straight on a solo game, one against the watch, or one of three or four players |
| `GENERALA_SEED=n` | the same dice every run |
| `GENERALA_AUTO=n` | the machine plays every seat, n times faster, and the screen stays on: whole games in a minute |
| `GENERALA_RIG=n` | every first roll comes out all n: a served generala on demand |
| `GENERALA_PROF=1` | prints, after every throw, its frames, the app's microseconds a frame and the pixels it paints and hands LVGL |
| `GENERALA_FREEZE=ms` | every throw stops that far into its flight, to look at a die in the air |
| `GENERALA_NOSHAKE=1` | ignores the shake. In the simulator the tilt follows the mouse, and a scripted `tap:` makes it jump far enough to roll the dice |

A scripted shake that rolls: `AOS_SIM_KEYS="ms:4000,tilt:50x0,ms:150,tilt:-50x0"`.

## What to try on the watch

- That the throw now looks quick and smooth: frames per second during it,
  and the heap from `/api/status` with the game open (some 1.6 MB of PSRAM).
  The first throw after opening may have to finish drawing the tumbling
  frames if the menu was left before they were done (18 dice at four
  samples, a few hundred ms on the board, once).
- The shake: on the wrist and in the pocket-watch case, that a firm shake
  rolls and that tapping the dice or the buttons does not.
- That the dice and the sheet's boxes are easy to hit with a finger, and the
  hint line at the bottom reads whole past the corners.
- A game against the watch: its turn should keep the screen on (it calls
  `aos_hal_activity()` while it plays), and the side button should roll.
- Leave in the middle of a turn, open again, **Continuar partida**.

## For the general README

**Generala** — the five-dice game with Argentine rules: three rolls a turn,
the kept dice in a tray, and the sheet with numbers, straight, full, four of a
kind, generala and double. Alone against your record, against the watch, or
2 to 4 passing it around; shake the watch to roll. The dice are cubes drawn by
code, with relief, rolling in 3D onto a cloth.

| <img src="docs/img/app-generala.png" width="200"><br>**Generala** — the five-dice game with Argentine rules, solo, against the watch or 2 to 4 passing it around. Shake the watch to roll; tap the dice to keep them in the tray. | <img src="docs/img/app-generala-planilla.png" width="200"><br>The sheet shows what the dice would score in every open box; a served generala wins on the spot. | <img src="docs/img/app-generala-final.png" width="200"><br>The dice are cubes drawn by code in any orientation, so they tumble and bounce onto the cloth. More in [apps/generala/README.md](apps/generala/README.md). |
