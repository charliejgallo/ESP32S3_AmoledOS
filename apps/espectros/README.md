# Espectros

A space shooter you play by looking around. Neon ghosts float on a sphere
around the player, at different angles and distances, and the screen is a
window onto it: whatever the watch points at is what it shows. Turn your
body and move the watch to look around, find them, and catch them with the
sight in the middle. Made for the watch held in the hand (the pocket-watch
case), and it works on the wrist too.

<p align="center">
  <img src="../../docs/img/app-espectros.png" width="200" alt="The sight swallowing a ghost">
  <img src="../../docs/img/app-espectros-timido.png" width="200" alt="A shy ghost moving away from the sight">
  <img src="../../docs/img/app-espectros-normal.png" width="200" alt="Normal: the sight charging on a blinking ghost">
  <img src="../../docs/img/app-espectros-grande.png" width="200" alt="The big one at the end of a level, locked on">
</p>
<p align="center">
  <img src="../../docs/img/app-espectros-menu.png" width="200" alt="The menu: game, mode, difficulty, hum">
  <img src="../../docs/img/app-espectros-fin.png" width="200" alt="The end of a game and its record">
</p>

## Playing

- **Forward is how you hold it when you start.** Every round (and every wave
  in the endless game) recentres the view: wherever the screen looks then is
  ahead, and the ghosts are placed in a band around that height, so holding
  the watch tilted down at chest height works as well as up in front of the
  eyes.
- **Modes**, chosen in the menu: **Standing**, ghosts all the way round, 360
  degrees; **Seated**, only ahead and to the sides (about 100 degrees each
  way), for the sofa.
- **Difficulties**: **Easy**: a ghost that enters the sight locks on (four
  corners around it) and a tap anywhere on the screen catches it. The lock
  stretches to three times the sight and survives 0.7 s outside that, so the
  watch may move a little with the tap. **Normal**: no touching; hold the
  ghost in the sight for a second while a ring charges, like a vacuum
  cleaner. If it slips out, the charge drains.
- **Games**: **Levels**: catch N ghosts before the time runs out (60 s and
  5 ghosts in the first, up to 90 s and 10), then the big one; each level
  brings a new kind, and later ones move faster. **Endless**: ghosts arrive
  in waves, each faster than the last, and each one that is not caught in
  time escapes; five escapes and it is over. One record for every
  combination of game, mode and difficulty.
- **The ghosts**:
  - the common one, cyan, floats slowly;
  - the shy one, pink, moves away when you aim at it, as fast as it can,
    until it tires (about two seconds) and lets you have it;
  - the blinking one, lime, comes and goes: catch it while it shows;
  - the violet one only shows if you keep still (under 10 degrees a second);
  - the big one, orange and cross, at the end of every level (every third
    wave in the endless game): in normal it takes three seconds in the sight,
    in easy a finger left on the glass for a second and a half.
- **Finding them**: an arrow on the rim points to the ghost nearest to the
  sight, behind you too, and pulses faster as you get closer; a hum rises in
  pitch the closer the sight gets to it, and trembles while one sits in the
  sight (it can be switched off in the menu: "Silencio"); a gulp when one is
  caught.
- **The button**: a click recentres the view (when the drift has turned the
  world, or you moved to another chair); a long press pauses. The two bars at
  the top pause too.

## Where the watch points

The QMI8658 has an accelerometer and a gyroscope and no compass. `es_orient.c`
is a Mahony filter on a quaternion: the gyroscope turns it at 125 Hz (read
by an 8 ms LVGL timer, more often than the frames), and the accelerometer
pulls its "up" back to gravity, with less trust while the watch is being
shaken. That is the complementary filter for pitch and roll. Nothing
corrects the heading, which is the gyroscope integrated: it drifts, and that
is what the recentring is for.

The sensor's axes are the ones measured on the board in 2026-08 (held
upright it reads +x, face up -z, the right edge down -y): the screen's up is
+x, its right +y, and the view, into the screen and away from the eye, +z.
The camera is those three axes in the world.

To keep the drift small between recentrings, the gyroscope's bias is
estimated whenever the watch is still (under 2.5 degrees a second, the
accelerometer steady, for a second): fast in the first six seconds after the
app opens, while the menu is up, and slowly after that (8 s), so that a
slow, deliberate turn - which the accelerometer cannot tell from a bias - is
not learnt away. The bias is logged at the start of every game.

`tools/es_test.c` checks it on the Mac against a synthetic watch: a gyroscope
with a bias of almost a degree a second and noise, ten seconds still, twenty
around the room, a minute of hand tremor, a minute of wide turns. The view
stays within 2 degrees of the truth for the 150 s; without the bias
estimate it is 33 degrees off by the end.

## The picture

Everything is light added onto black, as neon on an AMOLED: the frame is
cleared and the nebulae, the stars, the ghosts, the sight and the arrow are
added with saturation, channel by channel. Only the words are laid over.

- **Stars**: 700 fixed directions in the world, projected; a few twinkle.
  Five **nebulae**, soft clouds baked when the app opens, are fixed in the
  world too and do not scale (they are at infinity). Turning the watch, the
  sky turns.
- **Ghosts**: sprites that always face the camera and shrink with distance,
  no real 3D. Each kind is baked once from a signed distance field (a round
  head, a body with a waving hem, its own face cut out as holes): a
  translucent body, a brighter neon line along the outline, and a halo. Four
  frames of the hem's wave, five kinds, 128x128 intensities each; a table per
  kind turns intensity into colour, going white at the hottest.
- **Catching**: the sight swallows the ghost: it spirals into the middle,
  shrinking, with sparks pulled along, and the sight flashes and widens.
- The frame does not go through LVGL (the Turbo recipe, APP-GUIDE 6.8): a
  worker on core 0, priority 3, steps the game and draws into three PSRAM
  frames in the panel's byte order, at most 30 a second; the LVGL timer
  pushes the newest with `aos_hal_display_blit()`. The menus are LVGL panels
  over a canvas holding a still frame.
- Memory: the three frames and the canvas (330 KB each), the sprites
  (330 KB), the nebulae (155 KB) and the text masks, all in PSRAM.
- The words of the picture are rendered by LVGL once, when the app opens,
  into masks in the language of the watch.

## The sound

The streaming speaker at 16 kHz, from the LVGL timer: the hum is a sine with
its octave, a slow vibrato and, with a ghost in the sight, a fast tremolo;
its pitch goes from 85 Hz (the nearest ghost behind you) to 645 Hz (in the
sight). The effects are gliding tones and a little noise: the gulp, the lock,
a miss, the escape, the big one's arrival, the level's arpeggio, the last ten
seconds' ticks.

## Files

| File | What |
| --- | --- |
| `espectros.c` | life cycle, the IMU, the worker and the frames, panels, records, the simulator's keys |
| `es_orient.c` | the orientation filter and the recentring |
| `es_game.c` | ghosts, rounds and waves, aiming and catching |
| `es_draw.c` | sprites, sky and the frame |
| `es_audio.c` | the hum and the effects |
| `tools/es_test.c` | the filter and the game on the Mac |

Records and settings are the app's preferences: `esp_best_<game><mode><diff>`
(`l`/`e`, `p`/`s`, `f`/`n`), `esp_kind`, `esp_mode`, `esp_diff`, `esp_hum`.

## In the simulator

The simulator has no gyroscope. While playing, the **arrow keys** turn the
view (left and right 80 degrees a second, up and down 50): the app sets an
SDL event filter of its own, only while a game is on, so the arrows do not
reach the simulator's own shortcuts (left = back, up = launcher). The view
is made into accelerometer and gyroscope readings and goes through the same
filter as on the watch.

Development switches (`getenv`, nothing on the board):

| Variable | Does |
| --- | --- |
| `ESPECTROS_START=levels,stand,easy` | no menu: that game straight away (`endless`, `seat`, `normal`) |
| `ESPECTROS_AUTO=1` | an autopilot aims at the nearest ghost (and taps, in easy); `=25` gives up after 25 s of play, to see the end |
| `ESPECTROS_LEVEL=4` | start at level (or wave) 4 |
| `ESPECTROS_FREEZE=5.2` | the game stops after 5.2 s of play, with a fixed seed: for pictures |
| `ESPECTROS_LOOK=90,20` | where the simulated watch starts looking (degrees) |
| `ESPECTROS_DRIFT=2` | a gyroscope bias, in degrees a second |

```bash
ESPECTROS_START=levels,seat,normal ESPECTROS_AUTO=1 AOS_SIM_VIEW=demo.espectros ./build/amoledos_sim
```

When the simulator's window is behind others, macOS slows it down to about
5 frames a second and the game runs in slow motion; `caffeinate -i
./build/amoledos_sim` keeps it at 30.

```bash
cd apps/espectros/tools
cc -O2 -I../main es_test.c ../main/es_orient.c ../main/es_game.c -lm -o /tmp/es_test && /tmp/es_test
```

## To check on the watch

- The **orientation** with the real gyroscope: turning right turns the sky
  left, tilting up looks up, in the hand and on the wrist. If a direction is
  mirrored, the axes in the header of `es_orient.h` are the place.
- The **drift**: the bias the log prints at the start of a game, and how far
  "forward" has wandered after a minute of play (the button recentres). Fast
  turns over 256 degrees a second clip the gyroscope (`qmi8658.c`).
- **Easy's tap**: that the tolerance (three sight radii, 0.7 s) is enough
  for the watch moving under the finger.
- **Fps, internal heap and battery**: the app logs `fps drawn, shown, ms a
  frame | internal, psram` every five seconds while playing.

## For the general README

**Espectros** — a space shooter played by looking around: neon ghosts float
all around you and the screen is a window onto them, turned by the gyroscope
and the accelerometer. Catch them in the sight (a tap once it locks on, or
holding them centred), with an arrow to the nearest and a hum that rises as
you close in. Standing or seated, easy or normal, by levels or endless.

| <img src="docs/img/app-espectros.png" width="200"><br>**Espectros** — the screen is a window onto the space around you: turn and move the watch, in the hand or on the wrist, to find the neon ghosts floating on a sphere around you, and catch them with the sight; it swallows them. An arrow on the rim points to the nearest, even behind you, and a hum rises as you close in. | <img src="docs/img/app-espectros-timido.png" width="200"><br>Five kinds that come level by level: the common one, the shy one that flees the sight until it tires, the one that blinks, the violet one that only shows if you keep still, and the big one that ends each level. Standing (360 degrees) or seated (ahead and to the sides); easy (tap once it locks on) or normal (hold it centred while the sight charges). | <img src="docs/img/app-espectros-grande.png" width="200"><br>Where the watch points comes from a Mahony filter: the gyroscope turns it, gravity keeps it level, and the heading is recentred every round and with the button, since there is no compass. Sprites that face the camera, stars and nebulae fixed in the world, all light added onto black at 30 fps. More in [apps/espectros/README.md](apps/espectros/README.md). |
