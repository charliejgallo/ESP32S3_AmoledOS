# Bolos

Ten-pin bowling, thrown with a swing of the arm. Aim with the finger, hold
the ball with the thumb, swing, and let go at the bottom the way a ball is
let go: the IMU reads how fast the arm came through (the ball's speed), how
straight (its line) and how the wrist turned (the hook). Ten pins with
physics, the lane seen from behind the ball, and the ten-frame sheet.

<p align="center">
  <img src="../../docs/img/app-bolos.png" width="200" alt="Aiming: the ball held, the mark on the arrows, the dotted line">
  <img src="../../docs/img/app-bolos-pinos.png" width="200" alt="The ball in the rack, pins flying">
  <img src="../../docs/img/app-bolos-strike.png" width="200" alt="A strike">
  <img src="../../docs/img/app-bolos-planilla.png" width="200" alt="The end of a game and its sheet">
</p>

## Playing

- **Aim** with the finger: dragging low on the screen moves the ball across
  the lane, dragging high moves the orange mark on the arrows (the line the
  ball starts on). A tap does the same without dragging. The spot and the
  mark are remembered.
- **In the hand** (the watch loose in the palm, the pocket-watch way):
  touch and hold the screen with the thumb. After a still quarter of a second
  a green ring says the ball is held. Swing, back and forward, and lift the
  thumb at the bottom.
- **On the wrist**, where the thumb of the swinging arm cannot reach the
  screen: tap the ball with the other hand. An amber ring counts six
  seconds; swing back and forward and the ball goes at the bottom of the
  forward swing by itself. Another tap cancels.
- **Hook**: turn the wrist as you let go, and the ball curves that way on the
  dry back end of the lane (clockwise seen from above curves right). The
  first few degrees do not count, so a wrist that only wobbles throws
  straight.
- **With the finger** (Lanzar: con el dedo, in the menu and the pause): drag
  the ball up and let go. How fast is the speed, the angle of the flick is
  the line, and a stroke that bends hooks.
- The button (or back) pauses; the pause starts over or leaves. Settings:
  how to throw, the ball (blue, ruby, emerald, onyx) and the sound.

A swing that is too slow, too short or not there throws nothing and says so
("Faltó envión", "Eso no fue un envión", "No hubo envión"): a thumb resting
on the screen, a twitch or a tap cannot throw a ball by accident.

## How the swing is read

The watch is played two ways: worn on the wrist, or loose in the hand in its
TPU case, like a pocket watch. The axes of the sensor point somewhere else in
each case, and in the hand they change with every grip. So the reading does
not use any axis of the watch. It uses three directions found in the swing
itself, in the sensor's own frame:

- **u, the swing axis**: where the gyro points while the arm swings. An arm
  turning about the shoulder turns everything fixed to it about the same
  axis, and that axis stays put in the sensor's frame whatever the mount.
- **d, the arm**: near the bottom the watch feels gravity and the centripetal
  pull, both along the arm. The accelerometer averaged over a fifth of a
  second either side of the bottom (where the pull along the path and the
  tilt of gravity cancel out) is minus the arm.
- **f = u x d, forward**: where the hand is going at the bottom.

At release the gyro is split along those three: along u is the swing's rate
(the ball's speed), along f is the hand moving sideways (its line off the
swing's own plane), along d is the wrist turning (the hook). Dot and cross
products between vectors measured in one frame do not change when the whole
frame is turned, which is the point: **wrist and hand go through the same
arithmetic**, and the only difference between them is how the throw is
armed and let go (the thumb, or a tap and the bottom of the swing). Nothing
to choose in the settings, nothing to detect.

Details that came out of the bench:

- "Straight" is the swing's own plane: the backswing and the start of the
  forward swing, sample by sample, each turned back by the wrist's twist
  measured since (a wrist that turns while swinging turns the sensor about
  d, and the old samples with it).
- The bottom is the fastest *swing*, not the fastest *turn*: a hard twist
  right before release turns the watch faster than the arm, so the twist
  about d is taken out first. In the hand the thumb's lift also marks it.
- **This board's gyro clips at 256 dps** per axis (the firmware sets it so)
  and a brisk swing passes that. The speed then also comes from the
  centripetal pull (the accelerometer clips at 4 g, much later), the line
  and the twist from the clean samples nearest the bottom. The game asks for
  calm swings anyway: 220 dps is already the fastest ball.
- **The gyro's sign is checked, not assumed.** From the last moment the
  arm hung straight (the backswing's bottom, or the still moment before it)
  "up" is carried along by the gyro to the release and compared with the
  "up" the accelerometer feels there; if the opposite sign fits better, the
  swing is read again with it. A gyro of the other handedness would
  otherwise mirror every line and every hook.
- **Not a throw**: under 60 dps, a forward swing under 20°, or (on the wrist)
  no backswing then forward swing within six seconds.

`tools/bo_bench.c swing` feeds the reader a synthetic arm (`main/bo_synth.c`:
a shoulder, an arm that swings, sweeps sideways and twists, a watch fixed
to it, and what a QMI8658 would feel, with its noise, bias, rate and
range), on the wrist and in the hand, as worn and turned at random:

| | swings | speed | line | twist |
| --- | --- | --- | --- | --- |
| wrist, as worn | 36 | 1.9 dps | 2.1° | 2.1° |
| wrist, any angle | 432 | 2.1 dps | 4.3° | 3.7° |
| hand, as worn | 36 | 1.8 dps | 1.4° | 1.9° |
| hand, any angle | 432 | 1.9 dps | 2.5° | 2.9° |

(rms errors; swings of 90-300 dps, sideways ±25 dps, twists ±45°. Without
noise the answer is the same to the last bit at any angle of the watch.)

## The lane and the pins

The real measures: 18.29 m to the head pin, 1.05 m of lane, gutters,
kickback walls, the pit. The ball rolls on oil for the first 12 m and on dry
wood after: friction pulls its sideways speed towards its side roll and the
roll the other way, 5/2 as fast (a solid sphere), which is the hook. The
pins are rigid bodies in 3D, symmetric about their axis: five spheres along
it touch the ball and each other, six points of the base's rim and the same
spheres touch the floor, the walls and the pit, all as impulses with
restitution and friction at the contact point. Standing pins sleep until
something touches them.

`bo_bench pins`: a straight ball meeting the head pin 5 cm to its right (the
1-3 pocket) strikes 90 % of the time, head on 3 % (splits), and a hooking
ball strikes 70-100 % across a pocket some 6 cm wide. `bo_bench game`: a bot
with a human's spread averages 178.

## The picture

The Turbo recipe (APP-GUIDE 6.8): a worker on core 0 steps the game and
draws into three PSRAM frames in the panel's byte order, an 8 ms LVGL timer
pushes the newest. The camera looks straight down the lane, so every row of
the screen is one distance: the floor is a row of a texture baked once
(maple boards with grain and joints, arrows, dots, the oil's sheen, the
gutters, the deck) stretched across, at one of three widths so the far rows
do not shimmer; the kickback walls, the pit, the curtain and the masking
unit's lamps are planes done the same way. While the camera stands still
the empty lane comes from a cache. On it: the reflections on the oil, soft
shadows, the pins as stacks of slices along their axis (shaded as a
cylinder, so they lie, tumble and fly at any angle) and the ball, every pixel
a normal turned into the ball's frame for its swirl and its three holes. The
camera rides behind the ball and settles on the rack; the pinsetter's bar
comes down, the standing pins go up, the rest is swept into the pit.

**Memory**, all PSRAM: three frames and the canvas (330 KB each), the
background cache (330 KB), the texture (1.1 MB in three widths). The
worker's stack is 6 KB of internal RAM. One small file, `bolos.txt` in the
data folder, keeps the best score, the settings and the thresholds; no NVS
keys.

## The sound

A synthesiser on the streaming speaker (as in Golf): the rumble of the ball
following its speed (hollow in the gutter), the crack of the ball into the
rack, the clatter of pins on pins, the deck and the walls (three detuned
partials, maple), the pit, the pinsetter, and the alley's cheer for a
strike. Without the speaker, a few beeps.

## Files

| File | What |
| --- | --- |
| `main/bo_swing.c` | the swing's reading (pure C) |
| `main/bo_synth.c` | the synthetic arm: the simulator's IMU and the bench's |
| `main/bo_phys.c` | the ball and the pins |
| `main/bo_game.c` | the sheet: strikes, spares, splits, the tenth |
| `main/bo_play.c` | a game: the throw, the camera, the result, the pinsetter |
| `main/bo_draw.c` | the picture |
| `main/bo_audio.c` | the sound |
| `main/bolos.c` | the app: panels, the finger, the IMU, the worker |
| `tools/bo_bench.c` | the reader against the arm, pinfall, whole games, replays |
| `tools/bo_preview.c` | frames to PPM without LVGL, and their time |

## In the simulator

The simulator has no IMU worth the name, so a held ball swings a synthetic
arm instead (`SRC_LIVE`): with the button down, the mouse down is the
backswing, up the forward swing, across the wrist's twist; let go of the
button to throw. The same samples go through the same reader.

| | |
| --- | --- |
| `BOLOS_SWING="v=170,lat=10,tw=-25"` | a scripted swing every ball: rate at the bottom (dps), sideways (dps), twist (°); add `wrist` for the wrist's throw, `rot=90` to turn the watch, `back=`, `lift=` |
| `BOLOS_AUTO=1` | a bot plays games with synthetic swings (also `auto` on the board) |
| `BOLOS_REPLAY=file.csv` | a recorded swing, every ball |
| `BOLOS_RECORD=1` | every swing to `bolos_swing_NNN.csv` in the data folder (also `record` on the board) |
| `BOLOS_TEST=1` / `3` | the tenth frame / a finished game |
| `BOLOS_FREEZE=pins:0.25` / `msg:0.6` | stop at that moment, for pictures |

On the board the switches are words in `apps/bolos_dev.txt`: `auto`,
`record`.

## To calibrate on the watch

The thresholds live in `bolos.txt` in the data folder, written on the
first save, and can be edited on the card:

| key | default | what |
| --- | --- | --- |
| `min_dps` | 60 | slower than this at the bottom is not a throw |
| `full_dps` | 220 | this fast is the fastest ball (34 km/h); 60 is 15 km/h |
| `dir_gain` | 200 (×1000) | the line off the swing's plane → the ball's angle |
| `spin_gain` | 40 (×1000) | m/s of hook per degree of twist, past 6° |
| `lift_lag` | 100 ms | how late the touch reports a lifted thumb |
| `gyro_sign` | 0 | 0 decided by the data each swing, 1 / -1 forced |

What to measure, with `record` in `apps/bolos_dev.txt` and the log:

- **The rate at the bottom** of a comfortable swing in the hand and on the
  wrist (the log line `hand swing: ... N dps`): `min_dps` and `full_dps`
  should bracket what people do.
- **How many samples a second** the timer gets during a swing (`... at N
  Hz`); 100 or more is good, the reader copes with less.
- **`gyro +N%`**: positive means the gyro's sign was right. If it is
  negative every time, set `gyro_sign=-1`.
- **`clipped N`**: if most swings clip, the gyro's 256 dps range is short;
  raising it in the firmware (`qmi8658.c`, QMI8658_GYRO_RANGE_256DPS) would
  help, and that is a firmware change for another session.
- **`lift_lag`**: release at the bottom and look at `dir`/`twist`; a thumb
  read too late moves the bottom.
- The recordings replay on the Mac with `bo_bench replay file.csv` and in
  the simulator with `BOLOS_REPLAY`.
- **fps and the internal heap** with `auto`: the log line every five
  seconds. On the Mac a frame takes 0.5 ms (1.4 with the background); not
  measured on the board.
