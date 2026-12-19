# Step garden (`face.jardin`)

<img src="../../docs/img/face-jardin.png" width="200" align="right" alt="Step garden">

A plant in a pot that grows with the day's steps, under the time. At
midnight the pot holds a seed; the first steps of the morning make it
sprout, and as you walk it adds height and leaves, one by one up the stem. At
the goal it flowers, and past half again the goal a second flower opens. Sit
still for long and it wilts a little; walk and it comes back. At night it
sleeps, and at the day's end it goes on the shelf under it: a row of small
pots with the last six days, each grown as far as that day's steps took it.
The plant, its colours, the goal and how soon it wilts are chosen on its page
in the portal, `<watch>.local/face_jardin`.

<img src="../../docs/img/face-jardin-dia.png" width="760" alt="A day of the sunflower: the seed at 7:05, a sprout, growing, wilted after three hours still, a bud, the flower at the goal, a second flower past 1.5 times the goal, asleep at night">

## The three plants

<img src="../../docs/img/face-jardin-plantas.png" width="760" alt="The bonsai growing, in blossom and asleep; the cactus growing, in flower and asleep">

- **Sunflower** (`girasol`, the default): a stem with two seed leaves that
  wither as it grows, then eight true leaves, alternating, each appearing at
  a tenth of the goal and growing over the next fifth. From 72 % a green bud
  swells, yellow at the tips from 90 %; at the goal a big head opens, its
  seeds on a sunflower's spiral, and from 135 % a second, smaller one on a
  side shoot.
- **Bonsai** (`bonsai`): a twisting trunk that puts out three branches with
  pads of leaves, and a pad at the top. From 88 % a few buds; at the goal
  every pad is covered in blossom, and more as the steps go on.
- **Cactus** (`cactus`): a ribbed column with spines that grows one arm and
  then another. From 80 % a bud on top; at the goal it flowers, and from 140 %
  a second flower opens on an arm.

The page picks three colours: the flower, the leaves (the cactus' body) and
the pot; "The usual ones" puts back the plant's own.

## What changes it

- **The steps**: today's count from the system (`aos_hal_steps_get`), cut at
  midnight. Shown on the pot.
- **The goal**: the system's, the one the Activity app sets, unless the page
  gives the face one of its own (1000 to 50000). The face only reads the
  system's goal, never changes it; the page says which one is in use and
  shows the watch's.
- **Sitting still** (`quieto`, an hour by default; half an hour, an hour and a
  half, two hours or never): once the plant has sprouted, in the day's hours,
  after that long without a new step it begins to wilt, and is fully wilted
  an hour and a half later: the stem bends, the leaves droop and go dull, a
  flower bows. Only a little: it never dies. A step and it straightens again
  over four minutes. Steps walked while the face was not on the screen count
  as recent when it comes back.
- **The night** (`noche` to `dia`, 22:00 to 07:00 by default): the plant
  sleeps. The flower closes or bows, the leaves fold up, the colours go cool
  and dark, the Moon and a few stars come out, and nothing sways or wilts.
- **The sway** (`vaiven`, on by default): the leaves and the stem rock a
  little, four frames a second. Off, a still plant draws nothing.

**A tap** on the plant shows today's steps against the goal where the date
is, for four seconds; **a tap on a pot of the shelf** shows that day's steps.

## The record

<img src="../../docs/img/face-jardin-registro.png" width="760" alt="Four days in the simulator: 9300 steps, then 2100 with the 9300 on the shelf, then 12800 after a day the watch was off, then a new morning with three days kept">

The record is the face's own preferences in the NVS, nine int32 keys, so it
works without a card:

| Key | What |
| --- | --- |
| `jd_day` | the day being kept, in days since 1970 |
| `jd_st` | the steps last seen that day |
| `jd_mv` | the minute of the day of the last step seen (-1: none yet) |
| `jd_wp` | how wilted the plant got that day, 0..7 |
| `jd_l0`..`jd_l5` | the shelf, `jd_l0` yesterday: bits 0-16 the steps, 17-18 the plant, 19-21 the wilt, 22-29 the goal in 250s, bit 30 set when the day is there |

When the day changes the face waits for the system's count to roll too (at
most a minute), then puts the day it kept on the shelf, its count the larger
of what it saw and the system's history for that day, and also the days in
between when it was not on the screen, from the system's seven days of
history (a day with no steps is an empty pot with a seed). The plant on the
shelf is the one on the screen when the day was shelved. It writes every
five minutes when something changed, at the roll, and when the face goes.

## Its file

`face_jardin.cfg` beside the face in the flash, `key=value` lines written by
the page: `planta` (`girasol`, `bonsai`, `cactus`), `flor`, `hojas`, `maceta`
(`#RRGGBB`, empty for the plant's own), `meta` (`0` for the system's, or
1000-50000), `quieto` (minutes, `0` never), `noche` and `dia` (hours),
`vaiven` (`1`/`0`). Read when the face is made, when the screen lights and
every 10 s while it is lit, so a save shows without touching the watch.

<img src="../../docs/img/face-jardin-variantes.png" width="560" alt="A tap on Tuesday's pot, a tap on the plant, and dimmed">

## How it draws

At the screen's resolution into the canvas' own 368x448 RGB565 buffer in
PSRAM (330 KB, and two 15 KB strips), as Eyes does, in three bands: the time
and the date (masks drawn once a minute), the plant with its pot (rows
136-344), and the shelf. A band is drawn again only when what is in it
changed: the plant when its growth (in 1/400 of the goal), wilt, night or
sway changed; the shelf when a day is shelved or the settings change. Only
the band's rows are shown: straight to the panel when nothing is over the
face, through LVGL otherwise. The shapes are soft-edged ellipses, strokes
and leaves worked out per pixel in the plant's box; the shelf's pots are the
same plants drawn at 0.27.

The steps, the day and the wilt are looked at every two seconds while lit,
and once a minute dimmed. **Dimmed** the time is grey and the plant and its
pot a dim grey silhouette; no shelf, nothing moves.

To measure on the watch: `face_fps` should read about 4 with the sway on and
0 with it off; `face_busy` is the plant band (about 208 rows) drawn and sent
four times a second.

## In the simulator

Development switches, read with `getenv()` (always NULL on the watch):

| | |
| --- | --- |
| `JARDIN_PASOS=5200` or `=200+40` | today's steps, fixed or growing by 40 a second |
| `JARDIN_HORA=18:30` | the hour the face sees |
| `JARDIN_QUIETO=170` | the last step that many minutes ago |
| `JARDIN_PLANTA=cactus` | a plant without writing the file |
| `JARDIN_DIAS=1` | today is that many days later: shelves the kept day |
| `JARDIN_ESTANTE=9100,3000,...` | a made-up shelf, yesterday first, not saved |
| `JARDIN_BENCH=1` | every 4 s, how many plant draws and what they cost |

```bash
AOS_SIM_FACE=face.jardin JARDIN_PASOS=7000+200 ./build/amoledos_sim
```

## For the general README

**Step garden** (`face.jardin`): a plant in a pot that grows with the day's
steps, from a seed at midnight to a flower at the goal, wilting a little if
you sit still for long and sleeping at night; the last six days stay on a
shelf of small pots under it. A sunflower, a bonsai or a cactus, its colours,
the goal (the watch's or its own) and the wilting from its page.

| <img src="docs/img/face-jardin.png" width="120"> | **Step garden** | a plant that grows with the day's steps and flowers at the goal, with a shelf of the last six days |
