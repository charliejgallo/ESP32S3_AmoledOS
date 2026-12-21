# Retro LCD (`face.lcd`)

<img src="../../docs/img/face-lcd.png" width="200" align="right" alt="Retro LCD">

A liquid-crystal digital watch of the eighties, of its own design: a
grey-green glass in a black resin case, the time in big slanted
seven-segment digits, and every segment that is off still faintly there,
its "ghost", which is what makes an LCD look like one. The lit segments are
dark and cast a small shadow on the reflector behind the glass. A tap
lights the glass for three seconds, an even blue-green like an
electroluminescent panel; four zones of the screen are the buttons, and
one of them goes through the time, the date and a stopwatch.

No brand and no logo but the watch's own: the case says AMOLED-OS,
DIGITAL LCD-80 and WATER RESIST, and names its four buttons LIGHT, MODE,
ADJUST and START/STOP. The print is part of the drawing, in English in
every language, like the print on a real case.

<img src="../../docs/img/face-lcd-modos.png" width="760" alt="The time, the light, the date, the stopwatch, without the case, and dimmed">

## What is on the glass

| Where | What |
| --- | --- |
| the top row | the indicators: an alarm clock (any alarm of the Alarm app on), a bell (the hourly chime on), the Bluetooth rune (the phone connected) and the battery in three bars (two thirds, a third, a tenth) |
| the second row | the day of the week in two fourteen-segment letters (LU MA MI..., MO TU WE..., MO DI MI...: the catalogue's) and the date in small digits, day-month in Spanish, month-day in English, `20.12` in German |
| the time | HH:MM in digits 124 px tall, the seconds in small ones beside them (they can be turned off) |
| above the seconds | AM and PM, printed shapes, lit in 12-hour mode |

## The buttons

The case has no buttons, so four zones of the screen are its buttons, each
next to its printed name (taps only: the long press still opens the
picker, swipes still open the launcher and the control centre):

| Zone | Name | Does |
| --- | --- | --- |
| bottom left (x < 150, y >= 290) | MODE | time, then date, then stopwatch, then time again. Kept in the NVS. |
| bottom right (x >= 218, y >= 290) | START/STOP | in the stopwatch: runs it and stops it |
| top right (x >= 218, y < 140) | ADJUST | in the stopwatch, stopped: back to zero. In the time: the hourly chime on or off (kept in the NVS) |
| anywhere else | LIGHT | the light for three seconds; another tap while it is on starts the three seconds again |

A START/STOP or an ADJUST tap in a mode where it does nothing lights the
glass, as LIGHT does.

**The modes.** *Time*: as above. *Date*: the day and the month in the big
digits with a dash (a dot in German) between them, the year's last two
digits in the small ones, and the time in the second row. *Stopwatch*:
`ST` in the second row with the time beside it; minutes and seconds in the
big digits and the hundredths in the small ones, and from the first hour
hours and minutes in the big ones and the seconds in the small ones. It
goes up to 24 hours and starts again. It keeps running in the other modes,
under an app and across a restart (`lcd_st` in the NVS, by the uptime and
by the clock, as Crono does it).

**The hourly chime.** With the bell on, one short beep (2.7 kHz, 70 ms)
on the hour, from 7:00 to 22:00, lit or dimmed; the night stays quiet.

## Its page

<img src="../../docs/img/face-lcd-pagina.png" width="560" alt="Its page in the portal: a preview, the four glasses, 12 or 24 hours, the seconds and the case">

`<watch>.local/face_lcd` writes `face_lcd.cfg` beside the face in the
flash, `key=value` lines:

| key | values | |
|---|---|---|
| `color` | `clasico`, `negativo`, `ambar`, `azul` | the glass: grey-green with dark segments (default), black with light ones, amber, blue |
| `h24` | `1`, `0` | 24 hours, or 12 with AM and PM |
| `segundos` | `1`, `0` | the small seconds beside the time |
| `bisel` | `1`, `0` | the printed case round the glass, or the glass over the whole screen (with the buttons' names printed on its corners) |

Its preview draws the same layout, with the light and dimmed at a click.
The face reads the file when it is made, when the screen lights and every
10 s while it is lit. The mode, the chime and the stopwatch are the
watch's, in the NVS: they are changed on the face. Nothing needs the card.

<img src="../../docs/img/face-lcd-colores.png" width="760" alt="The four glasses, classic, negative, amber and blue, each by day and with its light">

The light of each glass: classic and the case's blue-green, negative's
segments glow cyan, amber goes a pale warm yellow, blue an icy blue.

## Dimmed

Black, no glass and no case: only the hour and the minutes, in grey
segments, centred on the screen (the seconds are not there to balance
them) and moved by up to 4 px every minute, so no segment stays lit on
the same pixels all night. Drawn once a minute. The chime still sounds.

## How it draws

At full resolution, in PSRAM, with one LVGL canvas and nothing else:

- Every segment is a convex polygon (the digits' outer segments trapezoids
  meeting at 45 degrees, the middle one and the fourteen-segment letters'
  inner strokes pointed bars), laid out once in a design space of the
  window's size and leaned 5 degrees. A pixel's coverage is its distance
  to the polygon's nearest edge, so every edge is soft.
- The background (`bg`, 330 KB) holds the case with its print, the glass
  with its gradient, the frame's shadow and a faint diagonal sheen,
  dithered to RGB565 so the gradients do not band, and every segment's
  ghost. It is drawn when the face is made and when the settings change;
  the glass alone again when the light goes on or off.
- Each element (a digit, the colon, an indicator, AM, PM) has its box.
  When what it shows changes, its box is copied from `bg` into the canvas
  (`big`, 330 KB) and every lit segment crossing it is drawn over it, the
  shadows first; only those rows are presented, straight to the panel in
  strips of 20 rows when nothing is over the face, through LVGL otherwise.
- `frame()` runs every 40 ms while the face is lit and draws only when
  something changed. A second is the two seconds' boxes (about 70 rows);
  a minute adds the minutes' boxes; the stopwatch running is its two
  hundredths' boxes 25 times a second. Between seconds nothing is drawn.
- The text (the print, AM, PM) is drawn by LVGL once into a scratch
  ARGB8888 buffer and copied, scaled and, for the name, leaned.

About 700 KB of PSRAM in all (the two screens, the segments' table, the
masks, the two strips), nothing internal.

## In the simulator

```bash
cd sim && AOS_SIM_FACE=face.lcd ./build/amoledos_sim
```

Development switches, read with `getenv()` (NULL on the board, so they cost
nothing there):

| | |
|---|---|
| `LCD_HORA=10:08:42` | show that time, then run from it |
| `LCD_MODO=fecha` | start in a mode: `hora`, `fecha`, `crono` |
| `LCD_CRONO=754320+` | the stopwatch at that many ms, running with `+` |
| `LCD_LUZ=1` | the light always on |
| `LCD_DEMO=1` | the alarm and Bluetooth indicators on |
| `LCD_CHIME=1` | the chime's bell on |
| `LCD_COLOR=ambar`, `LCD_H24=0`, `LCD_SEGUNDOS=0`, `LCD_BISEL=0` | a setting, over the file |

Checked there: the three modes, the light, the four glasses with and
without the light, 12 and 24 hours, with and without the seconds and the
case, dimmed (`AOS_SIM_SHOT_MS=22000`: the simulator dims by itself); the
taps through `AOS_SIM_KEYS` (MODE twice and START/STOP: the stopwatch runs;
a tap in the middle: the light; ADJUST in the time: the bell); the
languages (`t`: the day's letters and the date's order); its page against
`tools/portal_dev_server.py`.

**Still to measure on the watch:** `face_fps` and `face_busy` with only the
seconds changing and with the stopwatch running, the internal heap beside
them; how long the face takes to be made (the case, the glass and the
ghosts are drawn at every mount, after every app) and to light (the glass
is drawn again); that the beep of the chime sounds and is short enough;
whether the ghosts read on the panel as faint as they should (their share
is `ghost` in `PALS`); and the battery lit, the whole screen being glass
without the case.

`face_lcd.so`: 24 KB, face ABI 1, 66 symbols.

## For the general README

**Retro LCD, a watchface.** A liquid-crystal digital watch of the eighties,
of its own design: big slanted seven-segment digits with the ghosts of the
segments that are off, the day and the date, alarm, chime, Bluetooth and
battery indicators. A tap lights the glass blue-green for three seconds;
MODE goes to the date and a stopwatch that keeps running. Four glasses
(classic, negative, amber, blue), 12 or 24 hours, the seconds and the case
from its page in the portal.

| | |
|---|---|
| <img src="docs/img/face-lcd.png" width="110"> | <img src="docs/img/face-lcd-colores.png" width="420" alt="The four glasses, by day and lit"> |
| [lcd](faces/face_lcd/README.md) | the four glasses, by day and with the light |
