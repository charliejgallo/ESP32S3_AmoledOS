# Basketball (`face.basquet`)

<img src="../../docs/img/face-basquet.png" width="200" align="right" alt="Basketball: a hoop seen from the front under the arena's scoreboard reading HOME 12 - 11 AWAY, the stands behind, and the ball resting on the parquet">

A basketball hoop seen from the front, the ball resting on the court's
floor, and the time on the arena's scoreboard: **the hours are the home
side's points and the minutes the visitors'** ("LOCAL 10 - 25 VISITA" at
10:25, "HOME" and "AWAY" in English), the date small under them. **Swipe up
from the ball to shoot**: the swipe's speed and length are the power, its
slant the aim. In a basket the scoreboard shouts it, the net swings and the
crowd cheers.

<br clear="right">

<img src="../../docs/img/face-basquet-tiro.png" width="760" alt="A throw: the ball rising in front of the backboard, over the scoreboard at the top of its arc, coming down onto the rim, inside it, and through the net under BASKET! on the scoreboard">

<img src="../../docs/img/face-basquet-variantes.png" width="760" alt="The street court at dusk on hard with a streak of four, BASKET! in English with green and white, KORB! in German with black and orange on easy, and dimmed">

## The scene

A camera stands on the court a few metres behind the ball and looks at the
basket, and everything is drawn through its projection: the ball lives in
three dimensions (x to the right, y up, z away from you, in metres), so it
shrinks as it flies to the basket and its shadow slides up the floor.

- **In the arena**: the stands behind, the crowd in the home side's colour
  on the left and the visitors' on the right, LED boards along the court, a
  glass backboard on a padded stanchion, and a varnished parquet with the
  key painted in the home side's colour, the free-throw circle and the
  three-point arc.
- **On the street**: a dusk sky over the city, a chain-link fence, a steel
  pole and a painted steel backboard, a chain net, and asphalt with worn
  white lines.
- **The scoreboard** hangs at the top: an LED board, the two teams' names
  in their colours over their scores, the date under them, and the streak.

## The throw

- **A swipe up that starts on the ball throws it.** The power is half the
  finger's speed over its last 80 ms and half the swipe's length, so a
  long, fast swipe goes higher and further; a short or slow one falls short.
  The swipe's slant is the aim (a slant of a few degrees counts as
  straight).
- **It flies under gravity** (7.5 m/s²: a little slow, so the eye follows
  it on a watch) at 64 degrees, **spinning backwards**, and bounces off the
  backboard, the rim and the floor. The rim is a torus: the ball bounces off
  the nearest point of its circle, so it can roll round it and drop in or
  out. Over the backboard or beside it, the ball comes back as if off the
  stanchion's padding.
- **Then it rolls back** to where it was thrown from, turning as it rolls.
  A ball wedged between the back of the rim and the board, as real ones
  get, is knocked free after six seconds in the air.
- **A tap on the ball** bounces it once, a dribble.
- **Tilting the watch rolls it sideways** along the floor before a throw
  (as far as the lane's edges). Level is however the watch is held when the
  screen lights, followed slowly (6 s), so on the wrist, in the hand or on a
  table it rests until tipped from there; under about 5 degrees it stays.
  From the side, aim towards the basket.

### The difficulty

| | The rim | How far | The help |
| --- | --- | --- | --- |
| Easy | 0.26 m (the ball is 0.12) | 2.70 m | an error near the ideal throw is cut to 12 %, and the help reaches 26 % off it |
| Normal | 0.23 m | 2.95 m | to 25 %, reaching 20 % |
| Hard | 0.205 m | 3.35 m | to 45 %, reaching 15 % |

**The help**: the face works out the throw that would drop through the rim
(a little past its middle: one that comes down on the middle still catches
the front of the rim) and pulls the speed and the sideways speed towards it,
much near it and less and less further off, none from the reach on. Measured
in the simulator without the help, the ideal throw goes in clean, one 2 %
short hits the front of the rim, and long ones bank in off the board up to
about 13 % over; with the help on normal, a swipe from about 6 % short to
18 % long goes in.

## The basket

When the ball goes down through the rim's plane inside the rim:

- **"¡CANASTA!" in the watch's language** blinks large on the scoreboard for
  three seconds ("BASKET!", "KORB!", "PANIER !", "CANESTRO!", "CESTA!"), the
  board's border in the home side's colour.
- **The net swings**: it stretches as the ball goes through and sways back,
  slowing the ball and keeping it in until it drops out.
- **The crowd cheers** on the speaker: noise made on the watch (two
  band-passes, a quick swell and a fade, a surge), streamed for 2.4 s. No
  file.
- **The commentator** (v0.25.0): the watch says "¡Canasta!" with its own
  voice after the cheer (`aos_hal_say`, in the system's language). Without a
  voice on the card it says nothing.
- **Baskets in a row** are counted on the scoreboard from the second one, a
  small ball and the number in its bottom right corner; a throw that misses
  starts the count again. The count is kept in the NVS (`basquet_racha`),
  written when the face goes away or the screen dims.

With the sound on, the floor thuds, the rim clangs and the board knocks
(`aos_hal_beep`).

## The finger

A face gets the touch as the host gives it
([FACE-GUIDE.md](../../docs/FACE-GUIDE.md)), and on the bare face **a quick
swipe up is the launcher's**: the face cannot have it. So:

- **The stroke is the face's only if it lands on the resting ball**: 48 px
  each side of it and from its bottom edge up to 90 px over its centre (a
  quick flick is often first seen already on its way up). From that moment
  the system's swipes are held off (`aos_ui_block_gestures`) until the
  finger lifts, and on the release a swipe up throws.
- **Everything else stays the system's**: a swipe up anywhere else opens the
  launcher, one from the bottom edge too (the zone stops at the ball's
  bottom); a swipe down opens the control centre; **a finger held still**,
  on the ball too, opens the picker; the double tap too. A slow swipe on the
  ball that lasts past the long press is still a throw.
- A stroke the face held that never ended (the picker took the release)
  gives the swipes back after 4 s.

**Dimmed**: black, the scoreboard alone in the middle of the screen, in
grey. A throw in the air ends (a miss), and the ball waits on its spot.

## Its page

<img src="../../docs/img/face-basquet-pagina.png" width="760" alt="Its page: a preview of the court, the hoop and the scoreboard, the two teams' colours with twelve to pick from, the arena or the street, the difficulty, sound and commentator">

`/face_basquet` in the portal writes `face_basquet.cfg` beside the face in
the flash; the face reads it when it is made, when the screen lights and
every 10 s while lit.

| Key | Values | |
| --- | --- | --- |
| `local=` | `#rrggbb` (default `#1d4e9e`) | the home side: its name on the scoreboard, the key, the crowd on the left, the boards, the stanchion's pad |
| `visita=` | `#rrggbb` (default `#c8102e`) | the visitors: their name, the crowd on the right, the boards |
| `cancha=` | `interior` (default), `calle` | the arena with its parquet, or a street court at dusk |
| `dificultad=` | `facil`, `normal` (default), `dificil` | the rim's size and distance, and the help |
| `sonido=` | `1` (default), `0` | the bounces, the rim and the crowd |
| `relator=` | `1` (default), `0` | the commentator's call |

A team's colour too dark to read on the black scoreboard is lightened there
(towards white as much as it lacks).

## How it is drawn

- **At the screen's resolution**, into two buffers in PSRAM: `bg`, the
  stands (or the street), the floor, the stanchion, the backboard and the
  scoreboard, drawn once (and again when the settings change, the
  scoreboard alone when the minute turns or the streak changes); and `big`,
  the canvas.
- **The floor is worked out a pixel at a time** from the camera: each row
  is a depth, each pixel a point of the court, and the planks, the paint and
  the lines are where that point falls, antialiased by how much court a
  pixel covers there.
- **A frame draws only what moved**: the rectangles of the ball and its
  shadow where they were and where they are, the hoop while its net swings,
  the scoreboard when it blinks. Each is copied from `bg`, and the back of
  the rim and the net, the ball, and the front of the net and the rim are
  drawn over the copy, the ball between them when it is in the hoop; then
  only those rows are sent, straight to the panel when nothing is over the
  face (`aos_watchface_can_blit`), through LVGL otherwise. Rectangles that
  meet go as one.
- **With the ball resting** `frame()` reads the IMU five times a second and
  draws nothing. `frame_ms` is 33.
- **The ball** is a sphere with an orientation that turns with its spin
  (backspin in the air, rolling on the floor); each pixel looks up whether
  its point on the sphere falls on a seam (two great circles and the two
  curved seams), lit from the top left.
- **The rim is drawn as a ring a little from above** (not the camera's
  exact view, which is nearly edge-on), its back half under the ball and
  its front half over it; the net is twelve strands knotted in diamonds
  that stretch and sway after a basket.
- Everything in PSRAM: the canvas 330 KB, `bg` 330 KB, the two strips
  29 KB: about 690 KB.

In the simulator: `BASQUET_BALL="x,y,z"` puts the ball there (metres) and
holds it; `BASQUET_THROW="k,vx,ms"` throws at `k` times the ideal speed (and
`vx` m/s sideways) and shows the scene `ms` later, still; `BASQUET_CANASTA=1`
shows the scoreboard's basket, `BASQUET_RACHA=n` the streak and
`BASQUET_NET=s` the net that long after a basket; `BASQUET_SWEEP=1` prints,
for each difficulty, which throws go in at speeds from 15 % short to 15 %
long and sideways speeds of ±15 cm/s, without the help; `BASQUET_BENCH=1`
prints each throw, each press (on the ball or not), the gravity and the ball
now and then, and every two seconds the frames drawn and their rows.
`getenv()` answers NULL on the board.

## Measured

In the simulator only (its times say nothing about the board):

- Thrown through the real touch path (`AOS_SIM_KEYS` drags from the ball): a
  swipe of 220 px in 234 ms goes in clean, "¡CANASTA!" blinks, the net
  swings and the ball rolls back to its spot and rests; shorter and slower
  swipes fall short and roll back. A 60 ms flick from the ball throws and
  does not open the launcher; the same flick beside the ball, and the
  simulator's `swipe:up` from the bottom edge, open it.
- A tap on the ball dribbles; a finger held still on it opens the picker.
- Tilted (`tilt:0.25x0`) it rolls to the lane's edge and rests there; with
  no tilt it stays put and nothing is drawn.
- The sweep without the help (`BASQUET_SWEEP=1`), each character a throw
  from 15 % short to 15 % long (`O` clean, `o` off the rim or the board):

  ```
  easy    .............oOOOooo.oooooooOOO
  normal  .............ooOooo.ooooooOOooo
  hard    .............ooOo...ooooooooo..
  ```
- Its page against `tools/portal_dev_server.py`: saving writes the file and
  the face comes up on the street court, on hard, in the new colours.
- The scoreboard and the basket fit in Spanish, English, German, French,
  Italian, Portuguese and `xx`.
- `tools/build_apps.sh face_basquet`: ok, 32 KB, face ABI 1, 68 symbols.

**Still to measure on the watch:** `face_fps` and `face_busy` while the
ball flies and rolls back and while the net swings, and that both drop to 0
with it resting; the internal heap beside them; how long `create()` takes
(it draws the whole court: every app that closes mounts it again); **whether
a quick flick from the ball opens the launcher anyway**: on the board the
touch chip reports swipes itself, and in this firmware that path
(`aos_ui_tick`, `aos_hal_touch_gesture`) does not look at
`aos_ui_block_gestures`, only LVGL's does; how the power feels with a real
finger (the chip's sample rate decides the release speed), on the wrist and
in the hand; whether 5 degrees and 6 s are right for the tilt; the crowd's
loudness and the commentator's voice.

## For the general README

A row for the faces' table:

| **Basketball** (`face.basquet`) | A hoop seen from the front and the time on the arena's scoreboard, the hours the home side's points and the minutes the visitors'. Swipe up from the ball to shoot: it flies, bounces off the board and the rim, and in a basket the scoreboard shouts it with the crowd and the commentator. The teams' colours, an arena or a street court, the difficulty, sound and commentator on its page. |
