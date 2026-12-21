# Ritmo

A rhythm game in neon on black. Notes come down the four lanes of a highway
to the beat of the music and are tapped as they cross the line: Perfect,
Good, Early or Late, or a miss. Long notes are held to their end, doubles
take two fingers at once, and every hit in a row raises the combo and its
multiplier. Five songs of our own, synthesised on the watch, each in easy,
normal and hard, with records per song and difficulty. A dynamic app:
`ritmo.so` goes to `/sdcard/apps/`.

```bash
./tools/build_apps.sh ritmo
cp apps/ritmo/build/ritmo.so /Volumes/<sd>/apps/
```

<p>
<img src="../../docs/img/app-ritmo.png" width="220">
<img src="../../docs/img/app-ritmo-juego.png" width="220">
<img src="../../docs/img/app-ritmo-cancion.png" width="220">
</p>
<p>
<img src="../../docs/img/app-ritmo-largas.png" width="220">
<img src="../../docs/img/app-ritmo-final.png" width="220">
<img src="../../docs/img/app-ritmo-calibrar.png" width="220">
</p>

## Playing

- **The songs**: tap one, then a difficulty. The three squares on each row
  are your best rank in easy, normal and hard (S, A, B, C, D; `-` not
  played). The difficulty card shows the record and how many notes it has.
- **The lanes**: a tap anywhere in a lane's column below the score counts,
  not only on the line, so the finger does not have to aim. Four lanes of
  92 px at the line.
- **The notes**: a plain note is tapped; a note with a tail is held until
  the tail reaches the line (letting go early breaks the combo); two notes
  joined by a white bar come at the same moment and want two fingers. A
  board that cannot see a second finger (`aos_hal_touch_multi()`) gets no
  doubles.
- **The judgement**, either side of the note: Perfect within 55 / 45 / 40
  ms (easy / normal / hard), Good within 100 / 90 / 80, Early or Late
  within 150 / 140 / 130; later is a miss. A tap with nothing to hit costs
  nothing.
- **The score**: 300, 200 or 100 a note times the multiplier, x1 to x4,
  one step every ten in a row; a hold held to its end adds 150 times it.
  The accuracy (a Perfect 100 %, Good 70, Early/Late 40, a hold's end 100)
  gives the rank: S from 95 %, A from 88, B 78, C 65.
- **Pause**: the side button, or the two bars at the top right. Resume goes
  back two seconds, so you come in on the beat. Leaving the app pauses.
- **Calibrar**: the speaker is late and so is the ear; this measures by how
  much. Four high clicks count in, then tap along to sixteen more. Each
  tap is a mark on the scale (left early, right late) and the result is the
  median of the middle half, which you can move 5 ms at a time before
  saving it. It is taken off every tap and every frame.

## The songs

All five composed for this app, melody, bass and drums: no tune or
version of anyone else's.

| Song | Tempo | Scale | Length | Notes: easy / normal / hard |
| --- | --- | --- | --- | --- |
| Brillo | 96 | C major | 1:15 | 111 / 159 / 199 |
| Marea | 110 | D dorian | 1:09 | 84 / 139 / 183 |
| Cometa | 128 | A minor | 1:16 | 131 / 217 / 294 |
| Latido | 140 | E minor | 1:10 | 146 / 239 / 306 |
| Vértigo | 160 | F# phrygian | 1:01 | 87 / 164 / 321 |

They are written like a tracker module (`main/rt_songs.c`): one-bar
patterns of sixteen steps for the lead, the bass and the drums, in scale
degrees, and an arrangement that says, bar by bar, which pattern plays
over which chord, with an arpeggio or a held chord on top.

**The note maps come out of the song**, so a note is always on its sound
(`main/rt_song.c`, `chart()`):

- the lead's notes that start on the difficulty's grid (beats in easy,
  eighths in normal, sixteenths in hard), no closer than 400 / 200 / 120
  ms to the one before;
- where the lead rests, the kick and the snare; in hard also the bass line,
  and the drums may fill a long note after its first eighth;
- a lead note of two beats (easy) or a beat and a half becomes a hold,
  shortened so that the next note still has its gap;
- the lane follows the pitch: low notes left, high notes right, against
  the melody's range around it, and a new pitch never repeats the lane;
- doubles on the downbeat of every section, and in normal every fourth bar,
  in hard every second, on the far side of the note.

## The sound, and keeping time with it

The synthesiser (`main/rt_synth.c`) keeps no state between samples: each
event (a note of the lead, the bass, the arpeggio, a drum) is computed from
its own start, so playback can start or jump anywhere (the restart, the
two-second rewind after a pause) and sound the same; the harness checks
that a seek gives the same samples as playing through. The lead is a
pulse over a triangle with a late vibrato, the bass a saw (bright enough
for a small speaker to give its pitch), the arpeggio a square pluck or a
slow pad; the drums are one-shot tables made when the app opens. 16 kHz
mono, into the streaming speaker. A second of music costs 0.15 ms of the
Mac's time; the songs peak at about 27 000 and never clip.

**The clock is the sound's**, as in the Metronomo (`apps/metronomo`,
`heard_pos()`): the music is written about 150 ms ahead into the HAL's
ring, and the song's time now is what was written less what is still
queued (`aos_hal_spk_queued()`) less 30 ms for the codec's own buffers.
The queue empties in 20 ms blocks, so that lag is followed by a clock that
runs by itself and is nudged a little toward each reading. Notes are drawn
and judged on that clock, never on a timer, so a frame that comes late is
only a later picture, never a shifted note.

**A touch is judged when it happened**, not when the frame got to it: the
HAL's touch samples carry the uptime they were read at
(`aos_hal_touch_frames()`), and each is turned into song time from the
clock's last reading. A lane is down while a finger is in its column; a
press is a lane going from up to down.

**What the clock cannot know** (the speaker's delay past the ring, the
touch chip's, the ear's) is the calibration. The HAL has no
`aos_hal_spk_latency_ms()`; the 30 ms constant is the Metronomo's, and the
calibration absorbs whatever is left. Its offset is taken off every press,
and the frame is drawn that much later too, so that a note crosses the
line when you hear it.

## Drawing, and what it costs

The frame does not go through LVGL (APP-GUIDE 6.8): `rt_draw.c` fills a
368x448 RGB565 buffer in the panel's byte order and
`aos_hal_display_blit()` pushes it, 30 frames a second at most, from the
same 5 ms LVGL timer that feeds the speaker and reads the touches. Two
buffers in PSRAM, so one is drawn while the other goes out. There is no
worker: drawing is cheap (a clear and solid fills, a glow being a dim
rectangle under a bright one; only the text blends) and the blit waits for
the SPI anyway. The text (judgements, digits, "combo") is rendered by LVGL
into alpha masks once, when the app opens.

The highway is in perspective: the lane edges are a table per row made
once, and a note's depth is 1 / (1 + c z), z going from 0 at the line to 1
at the horizon over 1.9 / 1.5 / 1.2 s (easy / normal / hard). Beat lines
slide down with the music, brighter on the bar.

Measured in the simulator (it logs this every five seconds while playing):
30 fps over all fifteen runs, the frame drawn in 15-50 µs on the Mac. On the board expect the
blit's 16.5 ms plus some milliseconds of drawing; the log line says
`render` and `push` in microseconds (the CPU's cycle counter), the lag and
the free memory.

Memory: about 700 KB of PSRAM on the board (two frames, the song's events
and maps, the masks, the drum tables) and a third frame in the simulator,
whose canvas is only made when the blit fails; nothing large in internal
RAM.

## Records

In the app's preferences: `rit_s<song><diff>` the best score,
`rit_a<song><diff>` the best accuracy in tenths of a percent (the rank comes
from it), `rit_cal` the calibration in ms, `rit_song` and `rit_diff` the
last ones chosen.

## Files

| File | What |
| --- | --- |
| `main/ritmo.c` | the screens, the clock, the touches, the judging, the calibration |
| `main/rt_songs.c` | the five songs |
| `main/rt_song.c/.h` | from the written song to events and note maps; no LVGL |
| `main/rt_synth.c` | the synthesiser and the drum tables; no LVGL |
| `main/rt_draw.c/.h` | the frame; no LVGL |
| `tools/rt_harness.c` | checks the patterns, prints every map, times the synthesis, checks seeking, writes the songs as WAV |

```bash
cd apps/ritmo/tools
cc -O2 -DRT_HARNESS -I../main rt_harness.c ../main/rt_song.c ../main/rt_songs.c ../main/rt_synth.c -lm -o rt_harness
./rt_harness /tmp/ritmo-wav
```

## Development switches

`getenv()` returns NULL on the board, so these only act in the simulator.

| Variable | Does |
| --- | --- |
| `RITMO_AUTO=1` | plays by itself, up to 30 ms off; in the calibration it taps 45 ms late (the result should say +45) |
| `RITMO_AUTO=2` | plays like a person: up to 120 ms off and a miss now and then |
| `RITMO_START=<song>,<diff>` | straight into a song: 0-4, and 0 easy, 1 normal, 2 hard |
| `RITMO_START=all` | with `RITMO_AUTO`, every song in every difficulty, one after another |
| `RITMO_START=cal` | straight into the calibration |
| `RITMO_FREEZE=<ms>` | the song stops at that time, for pictures |
| `RITMO_CAL=<ms>` | a calibration for this run, not saved |

## What to try on the watch

- **The sync, first of all.** Calibrate, then play Brillo in easy: a note
  should cross the line on its sound, and tapping on the sound should give
  Perfects. If they come Early or Late most of the time, the log's
  `cal` and a second calibration say which way; what the calibration ends
  up at on the real speaker is the number worth knowing (the 30 ms
  constant could move toward it).
- The log line every five seconds: fps, `render` and `push` in µs, `lag`
  (should sit near 180 ms: 150 of ring and 30 of codec) and the internal
  heap. A song that stutters means the ring ran dry: `lag` would jump.
- That the sound is clean at the volume Charlie uses: no clicks between
  notes, the bass audible, the drums not too loud for the melody.
- Two fingers: doubles in normal and hard, side by side (the chip has
  trouble only on the ↗↙ diagonal).
- In the hand, in the pocket-watch case: the four lanes wide enough for a
  thumb, and a hold not lost to a finger sliding into the next lane.
- Pause with the side button and with the two bars, resume, restart; leave
  the app mid-song.

## For the general README

A row for the table of games:

```
| <img src="docs/img/app-ritmo.png" width="200"><br>**Ritmo** — a rhythm game in neon: notes come down four lanes to the beat and are tapped as they cross the line, Perfect, Good, Early or Late. Long notes to hold, doubles for two fingers, combos and records. | <img src="docs/img/app-ritmo-juego.png" width="200"><br>Five songs of its own, from 96 to 160 BPM, synthesised on the watch, each in easy, normal and hard; the note maps come out of the songs themselves, so a note is always on its sound. | <img src="docs/img/app-ritmo-calibrar.png" width="200"><br>The notes keep the sound's time, not a timer's, and a calibration (tap along to clicks) takes off the speaker's delay. More in [apps/ritmo/README.md](apps/ritmo/README.md). |
```

And in the app's name catalogue: `Ritmo` is `Rhythm` / `Rhythmus`.
