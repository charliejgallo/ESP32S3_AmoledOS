# Skeleton (`face.esqueleto`)

<img src="../../docs/img/face-esqueleto.png" width="200" align="right" alt="Skeleton">

A skeletonised mechanical watch with a one-minute flying tourbillon at 6, the
partner of [Crono](../face_crono/README.md). Through the open dial the whole
going train turns at its real ratios, and in the tourbillon's aperture the
balance swings at 4 Hz, the hairspring breathes, the pallet fork flips and the
escape wheel steps at every beat, while the cage carries them round once a
minute: it is the seconds hand. Bridges with polished chamfers and Geneva
stripes, a perlage plate, rubies in gold chatons, blued screws. The metal and
the background are chosen on its page in the portal,
`<watch>.local/face_esqueleto`.

<img src="../../docs/img/face-esqueleto-metales.png" width="760" alt="The four metals">

<img src="../../docs/img/face-esqueleto-tourbillon.png" width="760" alt="The tourbillon, six frames in a row">

## The movement

A 28 800 vibrations-an-hour movement (4 Hz), and the train a watchmaker
would count:

| | teeth | turns | in the face |
| --- | --- | --- | --- |
| barrel | 96 | once in 8 hours, anticlockwise | at 12, its mainspring's coils through the cover's five arms; a step of 0.75 degree a minute |
| centre wheel | 80, on a pinion of 12 | once an hour, clockwise: the minute hand's | under the hands; a degree every 10 s |
| third wheel | 60, on a pinion of 10 | 8 times an hour, anticlockwise | between the centre and the tourbillon, on the right; 0.75 degree about every second |
| tourbillon cage | on a pinion of 8 | once a minute, clockwise | 0.75 degree a beat, 8 beats a second: the seconds, against the scale round the aperture, read by its blued pointer |
| fixed seconds wheel | 96 | still | round the cage, under it |
| escape wheel | 15, on a pinion of 6 | rolled round the fixed wheel: 96 / 6 x 0.75 = 12 degrees a beat in the cage | a club-tooth wheel of five spokes, under its cock |
| pallet fork | | flips at every beat | its two ruby stones on the escape wheel, its fork at the balance's roller |
| balance | | 4 Hz, a swing of 250 degrees each way | a screwed rim with sixteen gold screws, two arms, its hairspring of 6 coils |

The balance is the clock of all of it: theta = A sin(pi t / 125 ms), its
sign changing every beat, so it passes its centre exactly when the
escapement releases, which is when the escape wheel, the pallet, the cage
and the seconds step. The hairspring's inner end turns with the balance and
its outer end stays at its stud on the cage, so its coils open and close.

The beat is the wall clock's: the cage at 0 points at 60 when the minute
starts, as Crono's small seconds does.

## How it draws

Everything at the screen's full resolution, as Crono: at half of it a
movement is a smudge.

- **The still part is drawn once**, when the face is made or the metal or
  the background changes, into three 368x448 layers in PSRAM: `under` (the
  background seen through the movement, the plate with its perlage, the
  chapter ring with its indices), `over` and its alpha (the bridges, the
  ratchet and crown wheels, the aperture's ring with the seconds, the jewels
  and screws, and the bridges' shadows: everything above the wheels), and
  `still`, which is `under` with the slow wheels drawn in. The bridges are
  signed distances (arcs, capsules, discs and rings, the union kept in 16ths of a pixel):
  the chamfer is lit by the distance's slope, the surface striped, the
  shadow is the distance looked up 3 px up and to the left.
- **The slow wheels are drawn by formula** (teeth, rim, curved spokes, the
  pinion under them, circular graining lit by the screen's angle, so the
  light stays where it is as they turn), and only again in their own box
  when their state changes: the third wheel about once a second, the centre
  wheel every 10 s, the barrel once a minute. Pixels under an opaque bridge
  are not worked out at all.
- **The tourbillon is polar textures.** Everything in the aperture turns
  about the same point, so each part is drawn once into a table whose rows
  are radii and whose columns are 1024 angles a turn: turning it is adding
  to the column. A table gives each pixel of the aperture its radius (in
  16ths) and angle (in 4096ths), so a frame is, per pixel, the cage's lower
  frame (or the escapement's patch, 6 states: 5 spokes, 15 teeth, 12 degrees a
  beat, the pallet on either side), the balance at its blur, the hairspring
  (a formula on the same radius and angle), and the cage's upper bridge:
  four lookups and a few multiplications, no trigonometry; where the cage's
  bridge is opaque, one. Only the texels some part may reach are worked
  out when the face is made (a row of marks per radius), and the
  escapement's six states are drawn as the beats first come to them.
- **The balance's blur.** At 4 Hz and 250 degrees it is far faster than any
  frame rate the watch can keep: drawn sharp at every frame it would only
  jitter. So each frame shows it as a camera at 1/160 s would, blurred along
  its swing by where it went in those 6 ms: forty degrees of smear through the
  middle, sharp at the ends, where it stops to turn back (the frames above,
  in a row). The frames fall at different points of the swing (80 ms against
  a 250 ms period), so it reads as a fast, live thing. Its texture is
  180-degree symmetric (two arms, sixteen screws), drawn sharp and in five
  blurs (a box along the angle, worked out with running sums when the face
  is made); the hairspring widens its line by the same motion.
- **A frame recomposes only what moved since the last one.** On a beat
  (the cage, the escapement and the seconds step) the aperture, 120x120;
  between beats only the balance's disc, 60x60, since nothing else in the
  cage moves then. Straight from `still` to the canvas, pixel by pixel, no
  copy of the box first; where a hand or its shadow reaches into it, that
  bit is recomposed the full way, hands and all (`ESQ_CHECK=1` in the
  simulator compares every such frame with the box redrawn whole: 0 pixels
  differ, at 10:09, 10:28 with the minute hand over the aperture and 5:32
  with both). Only those columns go to the panel
  (`aos_hal_display_blit` with its x and width, as Asteroids does; two
  strips in PSRAM), when nothing is over the face; through LVGL otherwise.
- **12.5 frames a second**, or 25 with `fluida=1`. The host's timer is set
  to it: the module reads the file when it is opened, which is when the face
  is mounted (`frame_ms` 80 or 40), so `face_fps` reads the frames drawn; a
  change of the page while the face is up is followed by `frame()` until the
  next mount.

PSRAM: the four screens (330 KB each) and `over`'s alpha (165 KB); the cage's
two textures (238 KB each), the escapement's six patches (257 KB), the
balance (119 KB sharp and lightly blurred, 59 KB the rest), the aperture's
table (58 KB), the context with its colour tables (7 KB). About 2.4 MB, of
the 7.7 MB free; nothing asked of internal RAM.

<img src="../../docs/img/face-esqueleto-variantes.png" width="400" alt="On green, and dimmed">

Dimmed: black, twelve faint marks, the aperture as a faint ring, the hands
in grey. Once a minute.

## Its page

<img src="../../docs/img/face-esqueleto-pagina.png" width="560" alt="Its page in the portal">

The metal (steel: rhodium bridges and gilt wheels; gold; rose gold; black:
ruthenium bridges with steel chamfers and gilt wheels), the background seen
through the movement (black, blue, smoked, green, burgundy) and the frame
rate. It writes `face_esqueleto.cfg` beside the face in the flash:
`metal=acero|oro|rosa|negro`, `fondo=negro|azul|gris|verde|burdeos`,
`fluida=0|1`. The face reads it when it is made, when the screen lights and
every 10 s while it is lit. The preview is a sketch of the movement in its
colours, its cage turning with the seconds.

## Measured

### On the watch

First measured on 2026-12-10, the watch still, before the changes below:
`face_fps` 22-23 (the calls: the timer was at 40 ms and drew every other
one, 12.5 a second), `face_busy` 34-36 %, internal heap 138-153 KB,
`movement drawn in 670 ms` (dial 93, plate 60, bridges 96, wheels 75, cage
252), twice Crono's. A frame was then some 28 ms: the 120x120 box copied,
recomposed and sent as 120 whole rows of 368.

Then, for half the `face_busy` with nothing to see: the timer at 80 ms (the
frames it draws); between beats only the balance's 60x60 disc; the box's
columns alone to the panel (14 400 pixels on a beat, 3 600 between, against
44 000); the cage straight from `still`, no copy and no pass of `over` over
the whole box; the polar textures in tiles of 4 radii by 8 angles (fewer
cache misses in PSRAM); the third wheel in steps of 1.5 degrees (about every
2 s). For the drawing at the start: the cage's rings and centre once a row
instead of once a texel, its arms worked out per row, the black background
not drawn at all. To be measured again.

### In the simulator

The parts of the drawing when the face is made (`ESQ_PROF=1`), on the Mac,
in microseconds:

| dial | plate | bridges | wheels | cage | escapement (one state) | balance | all |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 360 | 290 | 490 | 430 | 590 | 140 | 165 | 2 470 |
| 340 | 275 | 495 | 440 | 515 | 145 | 170 | 2 370 (after the changes above) |

The first version took 7 100: the polar textures worked out every texel of
every radius, and all six states of the escapement at once. Now only the
texels a part may reach, the escapement's states as the beats need them, the
rings by their span on each row, and square roots only near an edge.

Crono's dial, 1 400 us on the Mac, takes 342 ms on the watch; by that
measure this would be some 600 ms, so it is likely to come in over Crono when
the face comes back from an app. The watch's log says it:

    movement drawn in N ms (dial a, plate b, bridges c, wheels d, cage e, escapement f, balance g)

A frame (`ESQ_BENCH=1`): 140-170 us on the Mac before, 84-86 after (65-72
with `fluida=1`, which has more frames between beats). The third wheel's box (about 100x100) is drawn again about
once a second, the centre wheel's every 10 s, the barrel's once a minute. The
simulator's frame rate says nothing (in the background it is throttled to a
few frames a second): the watch's does.

Checked in the simulator: the movement at 10:09:30 and at the real time, the
four metals and five backgrounds, the frames one by one (the balance sharp and
blurred, the pallet on either side, the escape wheel and the cage stepping
with the beat), the dimmed look (after the simulator's 20 s). Its page,
against `tools/portal_dev_server.py`: choosing gold, blue and "smoother" and
saving writes the file, and the face, lit, took it within 10 s and drew
itself again; the page in German and English.

`face_esqueleto.so`: 40 KB, face ABI 1, 41 symbols; `build_apps.sh` gives
it `ok`.

### Still to measure on the watch

- `face_busy` and `face_fps` again, at 12.5 (the aim: about half of 35 %)
  and at 25, with the internal heap.
- `movement drawn in N ms` again: the cage's part (252 ms) should come down,
  the rest little; the escapement's states are drawn in the first six beats
  after a mount, so `face_busy` is higher for that second.
- Whether the balance reads as a balance at the watch's real frame rate on
  the AMOLED, and the battery lit against Crono.

## For trying it

| | |
| --- | --- |
| `ESQ_METAL=oro` | that metal, over the file's |
| `ESQ_FONDO=azul` | that background, over the file's |
| `ESQ_FLUIDA=1` | 25 frames a second |
| `ESQ_HORA=10:09:30` | that time, going on from there |
| `ESQ_BENCH=1` | every 5 s: the draws a second, the rows sent and what a draw took |
| `ESQ_PROF=1` | the parts of the drawing at the start, in microseconds |
| `ESQ_DUMP=<dir>[,first,count]` | the aperture's box of each frame as a PPM, to look at the movement frame by frame |

Only in the simulator: `getenv()` answers NULL on the board.

## For the general README

**Esqueleto, a mechanical watch you can see through.** Crono's partner: a
skeletonised movement with a one-minute flying tourbillon at 6, its whole
going train turning at its real ratios behind the hands. In the tourbillon's
aperture the balance swings at 4 Hz, the hairspring breathes, the pallet
fork flips and the escape wheel steps at every beat, while the cage goes
round once a minute as the seconds hand, in eight small steps a second.
Bridges with polished chamfers and Geneva stripes, perlage, rubies and blued
screws; steel, gold, rose gold or black, over five backgrounds, on its page.

| | |
|---|---|
| <img src="docs/img/face-esqueleto.png" width="110"> | <img src="docs/img/face-esqueleto-metales.png" width="420" alt="Esqueleto's four metals"> |
| [esqueleto](faces/face_esqueleto/README.md) | steel, gold, rose gold, black |
