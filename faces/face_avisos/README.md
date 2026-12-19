# Notification orbit (`face.avisos`)

<img src="../../docs/img/face-avisos.png" width="200" align="right" alt="Notification orbit">

The time is a sun, and every notification from the iPhone still on the
watch's list is a planet going round it, in its app's colour: WhatsApp
green, Mail blue, Calendar red. An app with more than one is a bigger planet
with the rest as moons of its own. The phone's battery is a moon on the
outer track, lit as much as the battery is full. With nothing waiting it is
a quiet, nearly empty system: the sun, the stars and that moon. The style
and the colours are chosen on its page in the portal,
`<watch>.local/face_avisos`.

<img src="../../docs/img/face-avisos-estilos.png" width="760" alt="The three styles: solar system, neon and minimal">

## What it shows

- **The planets** are the notification centre's list (`aos_hal_notif_count`
  and `aos_hal_notif_at`), grouped by app: one planet an app, up to twelve
  (three orbits of four). The face **only reads the list**: it never takes a
  notification off it. Reading or deleting them is still the notification
  centre's, and a planet goes away when its last notification does.
- **A planet's size and moons**: the first notification is the planet, each
  one after it a small moon round it (up to five; the planet grows up to the
  fifth). The newest app goes on the emptiest orbit, the inner one first,
  and an app keeps its place while it has something waiting, so nothing
  jumps when another one arrives.
- **The colour** is the app's own for some thirty known apps (WhatsApp,
  Messages, Mail, Gmail, Outlook, Phone, Calendar, Telegram, Instagram,
  Signal, Slack...). The phone sends the end of the app's bundle id
  (`com.apple.mobilemail` arrives as `mobilemail`, `aos_ancs.c`), and both
  that and the plain names of the simulator are known. Another app takes the
  colour of its category, as the notification centre draws it; one of no
  particular category a colour of its own from its name, so two unknown apps
  are told apart. The page can also put every planet in one colour.
- **The phone's moon** (`aos_hal_bt_phone_battery`): lit from the right,
  with a curved terminator as the real Moon's, as much as the battery is
  full: full at 100 %, half at 50 %, new at 0. Under 20 % its light turns
  red; with the phone away it is a dark disc with a grey rim.
- **The planets turn slowly**, the inner ones faster as in a real system:
  110 s a lap on the inner orbit, 170 and 250 s on the others, 7 minutes
  for the phone's moon, 24 s for a planet's moons.

## Touching it

<img src="../../docs/img/face-avisos-variantes.png" width="760" alt="A tap on a planet, on the moon and on the sun; no notifications; dimmed">

- **A tap on a planet** says what it is for five seconds, under the system:
  the app, how many it has, and the latest one's title; a ring marks the
  planet meanwhile.
- **A tap on the moon**: the phone's battery, or that the phone is not
  connected.
- **A tap on the sun**: how many notifications are waiting.

A finger is wider than a planet: anything within 22 px of one is a tap on
it. A tap elsewhere is the system's, and the long press opens the picker as
on every face.

## The three styles

- **Solar system** (`realista`, the default): a sky with a faint Milky Way,
  a glowing sun with the time dark on it, the planets as spheres lit from
  the sun, the orbits faint lines.
- **Neon** (`neon`): black, a few tinted stars, the sun a glowing ring with
  the time in its colour, the planets glowing outlines.
- **Minimal** (`minimal`): black, no stars, a thin ring for the sun, the time
  in white, flat planets.

The page chooses the sun's colour (the time's too) and the orbits'; "The
style's own" puts back the style's.

## Settings

`face_avisos.cfg` beside the face in the flash, `key=value` lines written by
its page:

| Key | Values | |
| --- | --- | --- |
| `estilo` | `realista`, `neon`, `minimal` | the style |
| `sol` | `#RRGGBB` | the sun and the time (none: the style's) |
| `orbitas` | `#RRGGBB` | the orbits (none: the style's) |
| `planetas` | `app`, `uno` | each in its app's colour, or all in one |
| `uno` | `#RRGGBB` | that one colour |
| `luna` | `1`, `0` | the phone's battery as a moon |
| `fecha` | `1`, `0` | the date under the time |
| `fluida` | `1`, `0` | 24 frames a second instead of 12 |

The face reads it when it is made, when the screen lights and every 10 s
while it is lit. "Smoother" sets the host's frame timer, which is made when
the face is mounted: turned on with the face up, it counts from the next
time the face is put on (turned off, the face draws one frame of every two at
once). It keeps no preference and needs no card.

## How it draws

- **Half resolution** through `faces/common/face_common.h` (184x224, doubled
  when shown), the time and the date as masks at the screen's resolution
  (`fc_mask_text`) made once a minute.
- **The still part is drawn once** into a buffer of its own in PSRAM: the
  stars, the sun with its corona, and the orbits that have planets on them
  (the moon's track dashed). It is drawn again only when the style or the
  colours change, or an orbit fills or empties.
- **A frame draws only what moved**: where each body is is worked out from
  the clock, rounded to half a scene pixel (a planet's moons to three
  degrees), and a body whose place, size, colour and marks are the same as
  on the screen is left alone. For one that moved, its old box and its new
  box are copied back from the still buffer, every body that reaches into
  them is drawn again clipped to them, and those rows are shown. Boxes that
  share rows are joined into one band first, so nothing is blended twice.
  A planet moves about a third of a scene pixel a frame, so most frames
  redraw a few small bands, and a still system draws nothing.
- **The list is read once a second** while lit (sixteen entries at most, a
  hash of their uids), the battery every second too; once a minute dimmed.
- 12 frames a second (`frame_ms` 84), 24 with "smoother" (42).

Everything it keeps is in PSRAM: the canvas (330 KB), the still buffer and
the scene (82 KB each), the two strips (29 KB) and its own state (~3 KB).

**Dimmed**: black, the time and the date in grey, and a small dim dot where
each planet is (no stars, no sun, no orbits, no moon), moved once a minute.

`AVISOS_BENCH=1` in the simulator prints, every two seconds, the frames, the
rows shown a frame and the time a frame takes, and each tap;
`AVISOS_ESTILO=neon` picks a style without the file. `getenv()` answers NULL
on the board. In the simulator the imaginary phone's notifications come with
`N` (four that were already on the phone), `r` (a burst of five from
WhatsApp) and `n` (one more, with its alert), and its battery drops one per
cent a minute.

## Measured

In the simulator (a Mac: the times say nothing about the board, only the
proportions): with four apps and nine notifications, 12 frames a second and
14-48 of the scene's 224 rows shown a frame.

**Still to measure on the watch:** `face_fps` and `face_busy`
(`/api/status`) with no notifications, with a few, and with a full list
(twelve planets, the largest bands), at 12 and 24 frames a second; the
internal heap beside them; and that the app names the real iPhone sends
(the end of each bundle id) get their colours.

## For the general README

**Notification orbit** (`face.avisos`): the time is a sun and every iPhone
notification still on the watch's list a planet going round it, in its app's
colour, the ones of the same app as its moons; the phone's battery is a moon
with its phase. A tap on a planet says what it is. Solar system, neon or
minimal, and the colours, on its page.

| <img src="docs/img/face-avisos.png" width="120"> | **Notification orbit** | the unread notifications as planets round the time, the phone's battery as a moon | `face_avisos.so` |
