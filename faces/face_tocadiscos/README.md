# Turntable (`face.tocadiscos`)

<img src="../../docs/img/face-tocadiscos.png" width="200" align="right" alt="Turntable: a black record on a walnut turntable, the time and the date on its cream label, the tonearm a third of the way in at twenty past">

A turntable seen from above, with a record that turns. **The time and the
date are on the label**, and **the tonearm is the minute hand**: across the
hour the stylus travels from the edge of the record to the run-out, and
when the next hour begins it glides back to the edge, like a side that
ends. If the watch's music is playing, the label shows the song and the arm
follows it instead; **a tap on the label** pauses it. **Drag a finger on
the record** and it scratches: the record stops under the finger and turns
with it, either way, and with the player stopped the speaker plays what the
groove holds, at the finger's speed.

<br clear="right">

<img src="../../docs/img/face-tocadiscos-variantes.png" width="760" alt="Red translucent on brushed aluminium, a picture disc of a sunset over a neon sea on matte black, and dimmed: two faint rings, the arm as a line and the time in grey">

## What is on it

- **The record**: black vinyl, red translucent or a picture disc (a sunset
  over a neon sea, under clear vinyl). Five tracks with smooth gaps
  between them, the lead-in, the run-out with its lock groove and an etched
  matrix number, a rounded edge. A record's sheen is the light's, not the
  record's: the bright bow tie stays where it is (towards the light, top
  left, and away from it) and the grooves' shimmer slides through it as the
  record turns.
- **The label**: the ring printed round it (`AMOLEDOS RECORDS · 33 1/3 RPM
  · STEREO`) turns with the record; its middle, with the time and the date
  (`MON 21 DEC`), stays still so they can be read.
- **The platter**: aluminium, with the two rows of strobe dots on its rim.
  They stand still, as they do under a turntable's strobe lamp at the right
  speed (and at 8 frames a second turning dots would only alias).
- **The tonearm**: a counterweight, a chrome tube, the headshell lying
  along the groove under the stylus, its cartridge and finger lift, all
  with their shadow on the record and the plinth. Its base, its rest, a
  pitch fader, START·STOP and the two speed buttons are on the plinth; the
  33's lamp is lit while the music plays.
- **The plinth**: walnut, brushed aluminium or matte black.

## How it turns

| | The record | The tonearm | The label |
| --- | --- | --- | --- |
| No music | 4 rpm for 20 s after the screen lights or a touch, then it coasts to a stop | the minutes | the time and the date |
| Music playing | 10 rpm | the song's position (or the minutes, from the page) | the time and the song's title, in two lines |
| Music paused | slows to a stop | stays where the song was | the title and *Paused* |
| A finger on it | held, turned by the finger | | |

Not 33 1/3: at the few frames a second the record is drawn, faster only
strobes, and slow is calmer on the wrist. Starting, stopping and letting
go of a scratch, the motor takes it up or down to speed in about half a
second. A live radio has no length: with it the arm stays on the minutes.

## The finger

- **A tap on the label** pauses the music, plays it on, or, with nothing
  playing, plays the last song heard (`aos_hal_player_resume_last`).
- **A drag on the record** is a scratch. As on Touch glow: a stroke that
  sets off sideways is the face's after 6 px; one that sets off up or down
  waits 120 ms, so a quick flick is still the system's (up the launcher,
  down the control centre). Once it is the face's, the system's swipes are
  held off until the finger lifts. The record follows the finger's angle
  round the spindle (closer than 22 px to it the angle means nothing and is
  ignored); held still under it, it stops; let go, it is spun up again from
  the speed the finger left it at.
- **The sound of the scratch**, when it is on, the player is stopped (not
  with a song playing or paused: opening the speaker would get in the
  music's way) and nothing else holds the speaker: the speaker is opened at
  16 kHz when the scratch begins and played what the groove has under the
  stylus, at the speed the finger moves the record, forwards or backwards.
  A turn of the record is 1.8 s of "groove", as at 33 1/3: an open voice's
  "ahh", a "sh", a kick and a snare, plus the stylus's hiss with the speed.
  Everything in it is a function of the position (the noises hashed from it,
  not drawn), so going back over a sound plays it backwards. Stopped under
  the finger it says nothing; let go, it fades in 80 ms and the speaker is
  let go 1.5 s later.
- **A finger held still** is the long press and opens the picker, as on
  every face; so does the double tap. The touch reports nothing below
  y = 395.

## Its page

<img src="../../docs/img/face-tocadiscos-pagina.png" width="560" alt="Its page in the portal: a turning sketch of the face, the three records, the three turntables, what the arm does with music, and the sound">

`<watch>.local/face_tocadiscos`, under Watchfaces, with a turning sketch of
the face. It writes `face_tocadiscos.cfg` beside the face in the flash:

| Key | Values | |
| --- | --- | --- |
| `vinilo=` | `negro` (default), `rojo`, `picture` | the record, and its label's colours |
| `plato=` | `madera` (default), `aluminio`, `negro` | the plinth. Aluminium lights far more pixels: more battery. |
| `brazo=` | `cancion` (default), `minutos` | with music, the arm follows the song or keeps to the minutes |
| `sonido=` | `1` (default), `0` | the scratch's sound |

The face reads it when it is made, when the screen lights and every 10 s
while it is lit. It keeps nothing else: no card is needed, and the NVS is
not touched.

## How it is drawn

At full resolution, into the canvas' own buffer, and pushed straight to the
panel when nothing is over the face (through LVGL otherwise). Nothing is an
LVGL image, and **nothing is rotated as an image**: LVGL's rotation costs
tens of milliseconds a frame on the S3.

- **The plinth** and all that does not move on it are drawn once into a
  buffer of their own (again when the settings change).
- **The record is a polar texture**: 204 rows (half a pixel each, from the
  label's still middle to the platter's edge) by 512 angles, one byte a
  texel, an index into a 256-colour palette that also carries how glossy
  each one is. Every pixel of the platter has, worked out once when the
  face is made, its row, its angle, the sheen there and how much of the
  pixel is inside the platter, packed in 32 bits. **Turning the record is
  reading each pixel's texel at its angle minus the turn**: one table read,
  one texture read and at most two blends a pixel. The table is built for
  one eighth of the circle and mirrored.
- **The label's middle** (the time, the date or the song, the spindle) is a
  small picture of its own, made again when the minute or the song changes.
- **The tonearm and its shadow** are a layer of their own (alpha, shadow,
  colour), rasterised as shaded capsules and drawn again only when the arm
  moves a pixel at the stylus, and every frame while it glides back at the
  hour.
- **Only what the turn changes is drawn.** Most of the platter looks the
  same at any turn: the grooves outside the sheen's narrow core (their
  modulation is in their gloss, not their colour), the label's paper, the
  dead wax, the rim. When the texture or the palette changes, the face
  finds the pixels that do change: a row whose colours differ round the
  turn (the label's printed ring, the etching, every row of the picture
  disc), or one that differs only in gloss where the sheen's core makes
  that visible. About **18 000 of the platter's 80 000 pixels** with black
  or red vinyl; all 57 000 of the record on the picture disc. Each turn
  draws only those, and pushes only their windows: per strip of 20 rows,
  from the first to the last column that changed, at even columns.
- **8 frames a second** (`frame_ms` is 125), the picture disc 4 (8 under
  the finger). Without music the record turns for 20 s after the screen
  lights or a touch and then coasts to a stop; stopped or paused nothing is
  drawn and `frame()` returns at once. The arm is drawn again when it has
  moved a pixel at the stylus (every 27 s as a minute hand, every second or
  two on a song), with the rows under it.
- Everything in PSRAM: the canvas and the plinth 330 KB each, the pixel
  table 417 KB, the texture 104 KB, the arm's layer 250 KB, the list of the
  turning pixels 70 KB (220 KB on the picture disc), the label 27 KB, the
  strips 29 KB: about 1.6 MB.

The first version composed and pushed the whole platter, about 320 rows,
every frame at up to 15 frames a second: on the watch 12-13 fps with
`face_busy` at 51-53 %.

**Dimmed**: black, the record's and the label's edges as two faint rings,
the arm as a faint line where the minutes put it, and the time and the date
(or the title) in grey, where they are on the label. Drawn once a minute.

## In the simulator

```bash
cd sim && AOS_SIM_FACE=face.tocadiscos ./build/amoledos_sim
AOS_SIM_PLAY=sim_fs/music/Lullaby.wav AOS_SIM_FACE=face.tocadiscos ./build/amoledos_sim
```

Development switches, read only in the simulator (`getenv` answers NULL on
the board):

- `TOCA_HORA=HH:MM[:SS]` fixes the clock;
- `TOCA_ROT=<0..511>` freezes the record at that turn;
- `TOCA_VINILO`, `TOCA_PLATO`, `TOCA_BRAZO`, `TOCA_SONIDO` override the file;
- `TOCA_SCRATCH=1` scratches by itself after a second (two seconds back and
  forth, then lets go);
- `TOCA_PCM=<file>` writes what went to the speaker (16 kHz mono, raw;
  `tools/pcm2wav.py <file> x.wav 16000`), to hear it without the Mac's
  speakers;
- `TOCA_BENCH=1` prints what making the face and the frames cost.

Checked there:

- the three records on the three plinths, and dimmed;
- the arm at several minutes, and at 10:59:57 gliding back from the
  run-out to the edge as 11:00 begins;
- with music (`AOS_SIM_PLAY`): the title on the label, the 33's lamp, the
  arm on the song; a tap on the label (`AOS_SIM_KEYS` `tap:168x236`)
  pausing it (*Paused*, the lamp off, the record slowing to a stop);
- the page's file (red, aluminium, the arm on the minutes) taken by the
  face: with music the arm stayed on the minutes;
- a drag through the real touch path (`drag:250x130:310x250:500`) taken as
  a scratch, with no system gesture, and a swipe up from the bottom still
  opening the launcher;
- `TOCA_SCRATCH` with `TOCA_PCM`: the record going back and forth under
  the finger, the sound in bursts where it moves and silent where it turns
  round, fading when let go;
- four mounts and unmounts through the picker without errors;
- Spanish, English (`MON 21 DEC`, *Paused*) and German (`MO 21 DEZ`,
  *Pausiert*);
- the page against `tools/portal_dev_server.py`: it reads the file, saves
  it, and its sketch follows the choices.

On the Mac (its times say nothing about the board): `create()` 2 to 7 ms,
a turn (the 18 000 turning pixels) about 80 µs.

## On the watch

Not installed yet: the frame rate, `face_busy`, the internal heap and how
long `create()` takes (it builds the pixel table, the texture and the
plinth: about 5 ms on the Mac) are for the firmware session to measure on
the watch, with and without music and while scratching. Also to hear there:
the scratch through the real speaker, and how long `aos_hal_spk_open()`
takes the first time.

## For the general README

A sentence for the paragraph of the release's faces, and its cell for the
table of pictures under it:

```
**Tocadiscos**, a record turning on a turntable seen from above: the time
and the date on the label, the tonearm as the minute hand (or on the song
the watch is playing, whose title the label then shows), a tap on the label
to pause, and a scratch under the finger, with its sound.
```

```
| <img src="docs/img/face-tocadiscos.png" width="110"> |
| [tocadiscos](faces/face_tocadiscos/README.md) |
```
