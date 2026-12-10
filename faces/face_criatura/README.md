# Creature (`face.criatura`)

<img src="../../docs/img/face-criatura.png" width="200" align="right" alt="Creature">

A small creature that lives on the watch's battery, under the time. Its
energy is the battery's: charged, it is lively and playful; low, it crawls
and yawns; nearly flat, it sleeps. On the charger it eats lightning bolts,
and once the battery is full it sits content. When the battery, the board or
the chip run warm it sweats, and hot it pants. The creature and its colours
are chosen on its page in the portal, `<watch>.local/face_criatura`.

<img src="../../docs/img/face-criatura-tipos.png" width="760" alt="The three creatures: Chispa, Pila and Oruga">

## The three creatures

Each one shows the charge in its own body, so the creature is the battery's
gauge too.

- **Chispa** (`chispa`, the default), a spark: a round body with a crest of
  three tongues of flame and a glow round it. The glow and the flame grow
  with the charge, and its colour goes grey as the battery runs out.
- **Pila** (`pila`), a battery on legs: its face on the top of the shell, and
  under it a window in its belly that fills with the charge, with the marks
  of a gauge on the glass. Under a quarter the charge turns red; while it
  charges, bubbles rise in it.
- **Oruga** (`oruga`), a caterpillar: five segments that light up one by one
  from the tail with the charge (each is a fifth), and two antennae with
  lights on their tips. It crawls in a wave along its body.

The page chooses two colours: the body (Pila's charge) and the glow (Pila's
shell, Oruga's lights); "The usual ones" puts back the creature's own.

## What it does

<img src="../../docs/img/face-criatura-estados.png" width="760" alt="Full, half, low (a yawn), nearly flat, eating, charged, hot, dimmed">

By the battery, from the watch's own state of charge:

| Battery | Mood | What it does |
| --- | --- | --- |
| 60 % and over | playful | bounds about the floor, hops two or three times in a row, waves |
| 25 to 60 % | calm | mostly sits and looks about; now and then it walks a little or hops once |
| 10 to 25 % | tired | low and squashed, heavy lids, looking down; it crawls a few steps at a time and yawns every 6 to 13 s |
| under 10 % | asleep | flat, eyes shut, Zs rising; a yawn every 14 to 26 s |
| charging | eating | lightning bolts drift down to its mouth's height and wait there; it goes for the nearest, opens its mouth as it gets close and bites: a burst of sparks, a flash of light through its body, a chew. A bolt every 1.6 to 3 s in the charger's constant-current stage, every 3.5 to 6 s in the others (precharge, constant voltage) |
| charged, on the cable | content | sits with half-closed happy eyes; a burp of sparks every 5 to 10 s |

**Warmth** goes over any of these. The face reads three temperatures: the
battery's, the NTC on the board by the PMU, and the chip's own sensor, which
runs hotter than the rest. Each has its own "warm" and "hot", and the one
furthest over its mark counts:

| | warm (it sweats) | hot (it pants) |
| --- | --- | --- |
| the battery | 38 °C | 44 °C |
| the board | 42 °C | 48 °C |
| the chip | 62 °C | 72 °C |

The page's *It sweats* moves all three by four degrees: late (+4), normal,
early (-4). Warm, drops run down its head (more of them the warmer it is) and
its cheeks redden; hot, it pants with its tongue out, its lids droop, it
moves slower and its body takes a red tint. While it sweats the battery's
line at the bottom adds the temperature that set it off ("70 % · 47 °C").
These marks are guesses: what the three read on the wrist and on the charger
is still to be seen on the watch.

**Touch**: a tap on it makes it happy (it waves and hops, with a few sparks);
on a sleeping one it opens its eyes for a moment, yawns and goes back to
sleep. A tap beside it on the floor and it goes there, looking where the
finger was. A tap on the time does nothing. **Tilting** the watch more than
0.4 g sideways sends it walking downhill, unless it is asleep or eating.

Under the time, the date and the battery's percentage (red under 20 %,
yellow with a small bolt while it charges); either can be hidden on the page.

Dimmed: the creature asleep where it was (moved in from the edges), its
eyes shut and three still Zs, at a third of the light; the time and the line
in grey. Drawn once.

## Its page

<img src="../../docs/img/face-criatura-pagina.png" width="560" alt="Its page in the portal">

The creature, its two colours, how early it sweats, and whether the date
and the percentage show. The preview draws the creature with the same shapes
and sizes as the watch (a port of the drawing functions to the canvas), and
its buttons show each state: full, half, low, nearly flat, charging, charged,
hot, dimmed.

It writes `face_criatura.cfg` beside the face in the flash, `key=value` lines:
`criatura` (`chispa`, `pila`, `oruga`), `color1`, `color2` (left out for the
creature's own), `calor` (`baja`, `media`, `alta`), `fecha`, `bateria`. The
face reads it when it is made, when the screen lights, and every 10 s while
it is lit. It keeps nothing else: no preference, no file on the card.

## What it reads, and how often

Every three seconds while lit, and once a minute dimmed, never per frame:
`aos_hal_battery_read()` (the percentage, the battery's temperature, the
cable), `aos_hal_power_info()` (the charger's stage, whether there is a
battery, the board's NTC) and `aos_hal_sys_stats()` (the chip's sensor, which
the firmware samples on its own every second; the face only copies it).
Charging is the PMU's trickle, precharge, constant-current or constant-voltage
stage; charged is its "done", or the cable in, not charging and 99 % or more.

## How it draws

As the Pet does: the creature is a dozen soft shapes of `face_draw.h`
(ellipses, lines, triangles) at half resolution, drawn every frame from a
pose (where it is, its hop, its squash, its lids, its gaze, its mouth), over
a copy of the still floor, and shown with `fd_show()`: only the rows that
changed go to the panel. The time, the date and the battery's line are
masks (`fc_mask_text`) made again only when they change.

- **Frames by what is going on**, out of the host's 15 a second
  (`frame_ms` 66): every one while it walks, hops, eats, sweats or a spark
  flies; at rest, breathing, every second one (7.5); tired, every third (5);
  asleep, every fourth (3.75).
- **Only the stage is drawn**: the rows from under the date to the floor's
  shadow (132 of the 224). The rows round it are put back from the floor every
  frame, so a glow or a spark that strays out of it leaves nothing behind.
- **Everything in PSRAM**: the scene and the canvas of `face_common.h`, the
  floor and the next frame (82 KB each); the face's own state is ~2 KB.

`CRIATURA_DEMO=pct,charge,temp` in the simulator holds a state (charge 0
none, 1 charging, 2 charged; temp is the battery's), `CRIATURA_CICLO=1` goes
through eight states, eight seconds each, `CRIATURA_TIPO=<creature>` picks
one without the file, and `CRIATURA_BENCH=1` prints every four seconds the
frames drawn out of the frames run and the rows each changed. `getenv()`
answers NULL on the board.

## Measured

In the simulator (a Mac: the times say nothing about the board, only the
proportions), going through the eight states: the frames drawn were about
half the frames run at rest and nearly all of them while it moves; a frame
changed 55-75 rows of 224 with Chispa (its glow is wide), 35-70 with Pila
and 27-50 with Oruga. Every state in turn with taps on it and beside it, for
a minute per creature, with no fault. Its page, against
`tools/portal_dev_server.py`: saving writes the file, and the face takes it
within 10 s (Chispa turned into Oruga without its date while lit; a copper
Pila with *early* sweating at 36 °C).

**Still to measure on the watch:** `face_fps` and `face_busy`
(`/api/status`) for each creature at rest, walking and eating (Chispa has
the largest box); the internal heap beside them; and what the three
temperatures really read lit, on the wrist and on the charger, to set the
warm and hot marks.

`face_criatura.so`: 32 KB, face ABI 1, 63 symbols.

## For the general README

**Criatura**, a small creature that lives on the watch's battery, under the
time: charged it bounds about and hops, low it crawls and yawns, nearly flat
it sleeps; on the charger it eats lightning bolts, and when the battery, the
board or the chip run warm it sweats, hot it pants. Chispa (a spark), Pila (a
battery on legs) or Oruga (a caterpillar), each showing the charge in its own
body; the creature and its colours on its page.

| <img src="docs/img/face-criatura.png" width="110"> |
|---|
| [criatura](faces/face_criatura/README.md) |
