# Infographic (`face.info`)

<img src="../../docs/img/face-info.png" width="200" align="right" alt="Infographic: the time large in the middle, four round gauges in the corners and the weather and the next alarm between them">

Much at a glance round the time, as the "infograph" faces of smartwatches
do, with a design of its own: the time large in the middle with the date
over it, and six places round it for "complications". A round gauge in each
corner (an arc, a small icon, the figure, a short word in the arc's gap) and
a wide place between the two at the top and the two at the bottom (the icon,
the figure large and a line or two under it). Round the edge, sixty ticks
fill with the seconds. What goes in each place, the colours and the
background are chosen on its page, `/face_info`.

<br clear="right">

<img src="../../docs/img/face-info-variantes.png" width="760" alt="Live data in the simulator; the Moon and the seconds in cyan on graphite; a storm in orange on night blue; dimmed">

*Live data in the simulator (the real weather in Buenos Aires, the
simulated iPhone, a notification); the Moon and the seconds in cyan on
graphite, without the ring; a storm in orange on night blue; dimmed.*

## What a place can show

| Kind (`sN=`) | Figure | In a corner: arc, word | In the middle: the line under it |
| --- | --- | --- | --- |
| **Weather** (`clima`) | the temperature | where it is between the day's low and high; the low/high | the sky ("Partly cloudy") and the low and high |
| **Watch battery** (`bateria`) | the percent | the charge; WATCH, or CHARGE on the charger | Watch / Charging |
| **Steps** (`pasos`) | today's steps | against the goal; the goal's percent | "of 8000 steps" |
| **Next alarm** (`alarma`) | its time | fills over the last 24 h before it; "in 6 h" | "in 6 h 12 min", or the day if it is further |
| **iPhone battery** (`iphone`) | the percent, `--` with no phone | the charge; IPHONE | iPhone / No iPhone |
| **Notifications** (`avisos`) | how many are on the list | one tenth each, up to ten; ALERTS | the newest one's app |
| **Moon phase** (`luna`) | the lit percent | the lit fraction; MOON | the phase's name |
| **Seconds** (`segundos`) | the seconds | the minute going round; SEC | "seconds" |
| **Nothing** (`nada`) | | | |

The default is the watch's battery, the weather and the steps at the top,
the iPhone, the next alarm and the notifications at the bottom.

- **The icons** are drawn by the face, not taken from a font: shapes by
  their distance (discs, capsules, rounded boxes, a cloud of three puffs)
  into a small ARGB canvas, 24 px in a corner and 30 in the middle. The
  batteries' fill their outline as they charge and show a bolt on the
  charger; the weather's are eight (clear, a few clouds, cloudy, fog,
  drizzle, rain, snow, a storm), with a crescent for a clear night; the
  Moon's is the real phase, its terminator curved, turned over south of the
  equator as face_luna does.
- **The weather** is the Clima app's place (the preferences `clima_lat` and
  `clima_lon`), asked of Open-Meteo as the Landscape asks it: the current
  temperature, sky and whether it is day, and the day's low and high, under
  1 KB. Asked when the one it has is older than half an hour, only lit, in
  view, with the WiFi connected and a place in a slot; never dimmed, never
  turning the WiFi on. The last one is kept in the NVS (`info_wx`, with the
  place it is for), so the face comes up with it, without a card. With no
  place it says so ("No place").
- **The next alarm** is read with `aos_alarm_get()` (the six alarms, their
  days): the soonest one enabled, today or in the next seven days.
- **The batteries, the steps and the notifications** come from the HAL
  (`aos_hal_battery_read`, `aos_hal_steps_get`, `aos_hal_bt_phone_battery`,
  `aos_hal_notif_count`): the iPhone's only while it is connected.
- **The Moon** is face_luna's own code (`luna_astro.h`), worked out on the
  watch from the clock with no network.
- **The calendar's events are not there**: nothing lends them to a module
  (the calendar keeps them to itself), so "the next event" waits for an API.
- **The colours:** one per kind (green battery, orange steps, sky-blue
  weather, violet alarm, blue iPhone, red notifications, pale Moon, yellow
  seconds), or one for all (cyan, green, orange, pink, violet, white). The
  watch's battery turns red under 20 % in the first.
- **The background:** black (the default, and the cheapest on AMOLED),
  graphite, night blue, forest green or burgundy; the corner gauges sit on a
  disc a little lighter than it.

## Nearly still

Nothing animates: the face has no `frame()`. `refresh()` comes 5 times a
second lit and compares:

| What | How often |
| --- | --- |
| the time and the date | at the minute |
| the seconds ring, a Seconds place | one tick a second (two small areas) |
| the batteries, the steps, the notifications | read every 3 s |
| the alarms (six reads of the NVS) | every 30 s and at the minute |
| the Moon | every 10 minutes |
| the weather | asked every 30 minutes at most |
| its settings file | every 10 s lit, and when the screen lights |

A place is touched only when what it shows changed: its text, its arc or its
icon (whose key is the icon, its colour and its level rounded to tens, so a
battery redraws its icon every 10 %). Setting a label to the same text
still redraws it in LVGL, so nothing is set twice. The time is
`aos_font_huge` scaled 2.34 times (`aos_label_scaled`), redrawn once a
minute; nothing that changes overlaps it.

**Dimmed** it is black with the time in grey and the two middle places in
grey (an icon, the figure, its line), and nothing else: no gauges, no date,
no ring, no background colour. A Seconds place is hidden too, since a still
second is a wrong one. It refreshes once a minute.

To measure on the watch: `face_fps` stays 0 (no frames), and `face_busy` is
what the seconds and the 3 s reads cost; the heap with it.

## Its file

`face_info.cfg` beside the face in the flash, written by its page,
`key=value` lines:

```
s1=bateria      top left        (clima, bateria, pasos, alarma, iphone,
s2=clima        top middle       avisos, luna, segundos, nada)
s3=pasos        top right
s4=iphone       bottom left
s5=alarma       bottom middle
s6=avisos       bottom right
color=multi     multi, cian, verde, naranja, rosa, violeta, blanco
fondo=negro     negro, grafito, azul, verde, burdeos
anillo=segundos segundos, nada
```

The face reads it when it is made, when the screen lights and every 10 s
while it is lit; a change rebuilds it. The page lays the six selects out as
the places are on the watch, with a sketch of the face in the chosen
colours.

## In the simulator

```bash
cd sim && cmake --build build -j8
AOS_SIM_FACE=face.info ./build/amoledos_sim
INFO_DEMO=2,230 INFO_HORA=10:09:42 AOS_SIM_FACE=face.info ./build/amoledos_sim
```

`INFO_DEMO="<weather code>,<tenths of a degree>"` puts made-up figures in
every place (76 %, 6214 steps, an iPhone at 58 %, three WhatsApp
notifications) and that weather; `INFO_HORA="HH:MM[:SS]"` sets the clock.
Both are `getenv()`, which is NULL on the board. Without them the simulator
gives real figures: the weather from Open-Meteo for `clima_lat`/`clima_lon`
in its `prefs.txt`, an alarm set there (`alarm0`), the simulated iPhone,
`n` for a notification.

## For the general README

A row for the watchfaces' table:

| **Infographic** (`face.info`) | the time with six complications round it: the weather, the watch's and the iPhone's batteries, the steps, the next alarm, the notifications, the Moon or the seconds | Four round gauges in the corners and two wide places between them; what goes where, one colour per kind or one for all, the background and a ring of seconds on its page, `/face_info`. Nearly still: the figures are read every few seconds, the weather every half hour, and only what changed is drawn. Dimmed, the time and the two middle places in grey ([its README](faces/face_info/README.md)). |
