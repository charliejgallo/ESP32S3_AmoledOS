# METRÓNOMO

A metronome for AmoledOS: tempo from 30 to 250 BPM, set with a thumbwheel,
the − and + buttons or by tapping it in; nine time signatures with the
first beat accented; subdivisions; three sounds; and a wooden pendulum
that swings in time with what you hear. A dynamic app: it builds
`metronomo.so`, which goes to `/sdcard/apps/`.

```bash
./tools/build_apps.sh metronomo
cp apps/metronomo/build/metronomo.so /Volumes/<sd>/apps/
```

<img src="../../docs/img/app-metronomo.png" width="220"> <img src="../../docs/img/app-metronomo-12-8.png" width="220"> <img src="../../docs/img/app-metronomo-tap.png" width="220">

## How it works

- **The hub** of the pendulum (▶ / ■), or anywhere on the wooden body,
  starts and stops it.
- **The tempo**: drag the thumbwheel under the metronome sideways (6 px a
  BPM, right is faster), or tap − / + (hold them for steps of 5). The
  Italian name of the tempo (Largo, Andante, Allegro...) is under the
  number. The weight slides up the arm for slow tempos and down for fast
  ones, as on a real one.
- **Toque** is tap tempo: tap it at the beat. From the second tap on, the
  average of the last five intervals is the tempo, and while it runs the
  next beat is moved onto your next tap. Two seconds without a tap start a
  new count.
- **Compás** cycles 4/4, 3/4, 2/4, 6/8, 5/4 (3+2), 7/8 (2+2+3), 9/8, 12/8
  and 1/4 (no bar, no accent). The first beat is accented, and the compound
  and odd meters have a secondary accent where each group starts. In x/8 a
  click is an eighth and the BPM counts eighths. A change while it plays
  waits for the next beat, so a bar never gets a stray half beat.
- **Subdiv.** ×1 to ×4: eighths, triplets, sixteenths, as softer clicks
  between the beats.
- **Sonido**: Clic, Madera (a woodblock) or Bip. Changing it while stopped
  plays it once.
- A dot per beat of the bar, the current one lit (orange the accent,
  yellow a secondary one) and swelling for a moment on the beat. The hub
  glows on each beat as well.
- Swipe right outside the wheel, or the side button, to leave. The
  settings are kept (`mt_bpm`, `mt_meter`, `mt_sub`, `mt_snd`).

The app keeps the screen on (`KEEP_AWAKE`); it stops when it closes.

## How precise: the beat is counted in samples

The brief was a metronome that does not drift over minutes, and to measure
the ways to get one. Three were measured in the simulator, at 120 BPM for
five minutes each, with and without a synthetic load of 20 ms of busy CPU
every 33 ms on LVGL's thread (roughly a board's frame):

| Mechanism | Drift after 5 min (heard) | Beat-to-beat jitter (heard) |
|---|---|---|
| periodic `lv_timer` of 500 ms + `aos_hal_beep()` | **+305 ms** (+61 ms/min); **+1421 ms** (+285 ms/min) with load | sd 12 ms, worst 36 ms; with load sd 14 ms, worst 105 ms |
| 5 ms `lv_timer` against the clock + `aos_hal_beep()` | calls on the grid (+0.3 ms); heard −20 ms¹ | sd 14 ms, worst 105 ms, load or not |
| **the streaming speaker, every sample written** (this app) | **0.00 ms**; 3 underruns (+60 ms) with six simulators at once, before the underrun guard² | **0.000 ms** |

How it was measured: the simulator's speaker can now be tapped
(`AOS_SIM_SPK_TAP`, `AOS_SIM_TONE_TAP`, see below): every sample the
audio device was handed goes to a file, so the file's index is the time
the listener hears. Between clicks the stream is exactly zero, so a click
starts at its first non-zero sample, with no threshold.
`bench/onsets.py` finds them and compares them with the ideal grid;
`bench/calls.py` does the same for the timer modes' calls.

- **The periodic timer drifts by design.** LVGL restarts a timer's period
  from when it ran, not from when it was due (`lv_timer.c`:
  `last_run = lv_tick_get()`), so every late run is lost for good: 0.5 ms
  a beat idle, 2.4 ms a beat with load.
- **Scheduling against the clock fixes the drift, not the jitter.** The
  call lands within a few ms of the grid, but a beep can only start where
  the tone task's next buffer does: in the simulator a block of 23 ms, and
  bursts of the audio thread did the rest.
- **The stream fixes both.** The app opens `aos_hal_spk_open(16000)` and
  writes the whole sound, clicks and the silence between them, keeping the
  HAL's ring 100 ms ahead (`MT_LEAD_MS`). A tick is a sample position:
  960000 / (BPM × subdivision) samples, kept as a quotient and a remainder
  (Bresenham), so after any number of beats the position is the exact one
  and nothing accumulates. The tempo is the codec's clock; an LVGL stall
  cannot move a click, it can only run the ring dry.

¹ The tone device's timeline against the wall clock: the Mac's audio clock
ran 56 ppm fast (16000.9 Hz measured over 5 min). On the board the codec's
I2S clock and the CPU's come from the same crystal.

² The one way the stream loses time: an **underrun**. If the ring runs dry
the HAL plays a block of silence of its own and every later click comes
that much later (a step, not a drift: it does not grow by itself). With six
simulators, six audio devices and three busy-waiting processes at once on
the Mac, the stream run with load had three. Run alone, two minutes each with 20 ms and with **40 ms** of
busy CPU every 33 ms (LVGL's thread saturated): **0 underruns, drift 0.00
ms, jitter 0.000 ms** in both. On the board the ring is emptied by the
I2S DMA, as regular as a clock, and not by a Mac's audio thread in bursts.

**The underrun guard puts that time back.** The speaker has consumed
`pos - queued()` samples; the system clock says it should have consumed
`(now - t0) × 16`. Their difference is a sawtooth (the HAL takes the ring
a block at a time) whose lowest reading only moves when silence was
inserted. The guard acts only on proof, a ring found **empty** at a refill
(an underrun always leaves it empty until the next one, so none is
missed): the time lost is that reading less the lowest one less half a
block, 10 ms either way. From 8 ms on, the grid is moved that much
earlier, and a tick that fell inside the gap is skipped (a real metronome
would have played it into the silence). The beat stays on the clock's grid
instead of sliding after it. On the board both clocks are the same
crystal.

A first version acted on the sawtooth alone, through the lowest reading of
the last 32 refills, and fired six times in a clean minute on the Mac,
whose audio thread takes blocks irregularly: −49 ms of false corrections.
Acting only on an empty ring removed them.

One minute each at 120 BPM, one simulator at a time; "starved" is 150 ms
of busy CPU every 33 ms on LVGL's thread, more than the 100 ms lead, so
the ring was empty about a third of the time:

| Run | Underruns | Clicks heard | Against the grid |
|---|---|---|---|
| clean, with the guard | 0 | 120 of 120 | **0.00 ms**, jitter 0.000 ms; 0 corrections |
| starved, **with the guard** | 396 | 81 of 119 (38 fell in gaps) | **last +4 ms, worst −17 ms** |
| starved, without it | 395 | 79 | **+19.8 s** late after one minute |

(Earlier, with the Mac itself starved by other sessions at a load average
of ~100, the simulator's thread went missing for whole seconds; without the
guard the clicks ended 15 s late in a minute.)

Every 30 s the log says how it is going: `metronomo: N beats, U underruns,
F put back (M ms), ring Q`, and each correction as it happens: `the speaker
ran dry: M ms put back`.

**The pendulum** follows what is heard, not what was written: the ring's
fill (`aos_hal_spk_queued()`) plus ~30 ms of codec buffers says how far
behind the speaker is, and a clock that advances by itself and is nudged
toward each reading (the fill moves in 20 ms blocks) gives the position
between two beats. The arm is at the end of its swing on the beat.

### What to measure on the watch

1. **The drift, with a recorder or a tuner app on a phone.** Set 120 BPM,
   1/4, Clic; record five or ten minutes next to the watch; count the clicks
   against the recording's clock (Audacity: Analyze → Label Sounds, or a
   beat detector). 600 clicks in 300.0 s is the expectation; a phone's own
   clock is good to ~20 ppm (6 ms in 5 min). Or, with a metronome app on the
   phone at 120 BPM started together with the watch's, any drift is heard
   as the two clicks pulling apart.
2. **Underruns**: the log (`/api/log`, tag `metronomo`) every 30 s while it
   plays. 0 expected. If there are some, the guard has put the time back
   (`put back`), but a beat may have been skipped: raise `MT_LEAD_MS` (the
   cost: a stop can let one more click out, and a tempo change takes that
   long to be heard). Worth trying with the portal open and the WiFi busy.
3. **The internal heap** (`/api/status` "heap") with it playing, against
   the launcher: it should not move; every buffer is in PSRAM.
4. **The pendulum against the sound** by eye: if the arm reaches the end
   late or early, `MT_VIS_LAT_MS` is the codec's latency to adjust.
5. **Mix music and apps** on, with music playing: the clicks ride the
   player's writer instead of pausing it; the tempo should hold the same.

## Sounds

Synthesised once when it opens, at 16 kHz, 50 ms each, three voices by four
levels (accent, secondary accent, beat, subdivision) = 19 KB in PSRAM
inside the app's context:

- **Clic**: a decaying 2.4–3.2 kHz tone with a burst of noise on top.
- **Madera**: three inharmonic partials (×1, ×2.61, ×4.23) of 0.9–1.25 kHz
  with fast decays and a knock of noise: a woodblock, pitched where the
  watch's small speaker is loud (nothing under ~600 Hz comes out of it).
- **Bip**: a sine with a little third harmonic.

## Memory

Everything is in PSRAM: the context (19 KB of sounds, the line points, the
state), the body's canvas (240×164 RGB565, 77 KB, drawn once), the wheel's
(320×40, 25 KB, redrawn only when the tempo changes) and the HAL's 1 s ring.
A frame moves two `lv_line`s (the arm and the weight) whose boxes follow
them, so it redraws a strip of the body, not all of it. About 40 LVGL
objects.

## The simulator's speaker (`sim/hal_sim.c`)

Until this app the simulator swallowed `aos_hal_spk_write()` and said
`queued() == 0`, which hid both the sound and any pacing built on the ring.
It now plays it, shaped like the board's: a ring of one second, emptied by
SDL 20 ms at a time, silence when it runs dry, `queued()` what is still in
it. So every app on the streaming speaker is heard in the simulator now,
and paced by `queued()` as on the board: Walkie, Golf, Mila, Monster Hop,
Turbo, Chatarra, Doom (not checked one by one here).

- `AOS_SIM_SPK_MUTE=1`: the same pacing, in silence.

- `AOS_SIM_SPK_TAP=<file>`: the speaker's output, raw 16-bit mono.
- `AOS_SIM_TONE_TAP=<file>`: the tone device's (`aos_hal_beep`), raw
  16-bit mono at 22050 Hz.
- On close: `[hal] spk close: N samples in T s of wall clock (R Hz), U underruns`.

## Development switches (simulator only)

```bash
METRO_BENCH=stream METRO_BPM=120 METRO_BENCH_S=300 METRO_VOL=8 \
  AOS_SIM_SPK_TAP=/tmp/s.raw AOS_SIM_VIEW=aos.metronome ./build/amoledos_sim
python3 ../apps/metronomo/bench/onsets.py /tmp/s.raw 16000 120

METRO_BENCH=timer METRO_CSV=/tmp/t.csv AOS_SIM_TONE_TAP=/tmp/t.raw ...
python3 ../apps/metronomo/bench/calls.py /tmp/t.csv
python3 ../apps/metronomo/bench/onsets.py /tmp/t.raw 22050 120
```

- `METRO_BENCH=timer|sched|stream`: the three mechanisms above; it starts
  by itself, runs `METRO_BENCH_S` seconds (60), prints and exits.
- `METRO_LOAD_MS`: busy-wait that long every 33 ms on LVGL's thread.
- `METRO_VOL`: the simulator's volume for the run, to keep the Mac quiet.
- `METRO_NOGUARD`: without the underrun guard.
- `METRO_CSV`: each beep call's distance from the grid (timer modes).
