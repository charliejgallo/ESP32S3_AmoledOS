# Departures (`face.partidas`)

<img src="../../docs/img/face-partidas.png" width="200" align="right" alt="Departures">

The departures board of an airport, or of a train station, in split-flap
letters. At the top, the time in four big flaps; under it, four to six
departures to other cities: the local time there as the departure time,
the city, a made-up flight (or train) number and its status. When something
changes, its letters turn flap by flap until they reach the new one, with
a short click on the speaker for each flap that lands.

The board is of its own design: no airline, airport or rail company, no
logo; the cities are real and their times are right, summer time included.

<img src="../../docs/img/face-partidas-giro.png" width="760" alt="10:59 turning into 11:00: the clock and the cities' minutes turn, then the statuses go through the drum">

## What is on the board

| Where | What |
| --- | --- |
| the header | a plane taking off (or the front of a train) and the board's name (DEPARTURES; ABFLUG or ABFAHRT in German; PARTIDAS or SALIDAS in Spanish), the date on the right |
| the clock | the watch's own time, HH:MM in four flaps 72 x 96 px, 24 hours like a real board |
| each departure, line 1 | the local time of that city, then its name (19 flaps) |
| each departure, line 2 | a code made up from the city's name (`AO 214`, or `IC 512` at a station) and the status: **on time**, **boarding** (green; **at platform** at a station) or **delayed** (red) |

The rows are sorted by their time, like a real board: a city that crosses
midnight goes to the top and every row under it turns.

**The status.** Each city's departures leave on the hour there, every one,
two or three hours (which, comes from its name, so the rows do not all say
the same): more than 20 minutes to go, on time; 6 to 20, boarding; the
last five, delayed. A city at :30 or :45 from Greenwich (Delhi, Adelaide,
Kathmandu) changes at its own moments.

**The other cities' time** is worked out with World's code,
[`face_mundo/main/mundo_tz.h`](../face_mundo/main/mundo_tz.h), included and
not copied: every city has its POSIX TZ string, and the watch's own time
zone (and the `TZ` variable) are never touched. Moving that header breaks
this face too.

## The flaps

Every cell is a flap module with a drum: the 26 letters, Ñ Ä Ö Ü, the ten
digits and `. - : / ' & ( )`, in that order after the blank; the times'
digits have a drum of their own, only `0`-`9`. When its target changes, a
cell turns forward through its drum one flap at a time, two frames a flap
(30 ms each): the old top half falls to the gap squeezed and darker, then
the new bottom half lands over the old one. The cells of a line start one
frame after another, left to right. From one status to another a cell may
go round most of its drum: about two seconds.

Text for the board is upper-cased and keeps Ñ Ä Ö Ü; other accents go
(SÃO PAULO is SAO PAULO, BOGOTÁ is BOGOTA), ß is SS and anything not on the
drum is a blank, as on a real board. The names on the page are saved as
written.

The click is `aos_hal_beep()` at 1.5-2.2 kHz for 4 ms, once per frame in
which a flap lands and no closer than 50 ms: a rattle, not a buzz. It goes
off from the page.

## Drawing

At full resolution, in PSRAM: the canvas (368 x 448 RGB565) is the board.
The empty flaps (one small, one big, with their rounded corners, the gap
and the big ones' axle) are drawn once per style; the glyphs are rasterised
once per character on first use (montserrat 16 for the small flaps, 48 at
1.9x with a firmer edge for the clock) into two slabs of masks. A cell that
turns copies its empty flap and paints its halves over it, and only the
rows it covers are presented: straight to the panel when nothing is over
the face, through LVGL otherwise. When no cell is turning, `frame()` draws
nothing and presents nothing; `refresh()` only compares the targets.

Under an app the board is kept current without turning. Dimmed, it is
black with the time alone in grey, in the clock's glyphs without their
flaps, centred and moved a few pixels every minute.

PSRAM: the canvas 330 KB, two strips for the panel 29 KB, the glyph slabs
(80 small, 20 big) 160 KB, the cells 4 KB, the text scratch 63 KB.

## Settings

Its page in the portal, `/face_partidas`, writes `face_partidas.cfg`
beside the face: the letters (yellow, white or green on black), airport or
train station, the click, and four to six destinations, each from World's
list of 70 cities or "Other..." with a name and a POSIX TZ rule. The page
draws the board as the watch will show it, with the time there under each
city.

| Key | Values |
| --- | --- |
| `estilo` | `amarillo` (the classic), `blanco`, `verde` |
| `modo` | `aeropuerto`, `tren` |
| `sonido` | `1` the click, `0` silent |
| `c1` ... `c6` | `Name\|POSIX TZ`, e.g. `Tokio\|JST-9` |

With no file: yellow, an airport, the click on, and Madrid, London, New
York, Tokyo, Sydney and Dubai, named in the watch's language. With fewer
than four valid cities in it, those fill it up to four. The face reads the
file when it is made, when the screen lights and every 10 s while it is
lit; new cities turn in. It keeps nothing in the NVS.

<img src="../../docs/img/face-partidas-variantes.png" width="760" alt="White letters with five departures, green letters at a train station, in German in July (summer time), and dimmed">

## Try it

```bash
cd sim && AOS_SIM_FACE=face.partidas ./build/amoledos_sim
```

Development switches, read with `getenv()` (NULL on the board, so they cost
nothing there):

| | |
|---|---|
| `PARTIDAS_FECHA="2026-12-21 13:59:56"` | that UTC moment at the start, then running (the watch's own time moves with it) |
| `PARTIDAS_ESTILO=verde`, `PARTIDAS_MODO=tren` | a setting, over the file |
| `PARTIDAS_N=4` | only the first four cities |

## What was checked, and what is left

**In the simulator** (2026-12-21): the minute turning (10:59 to 11:00, the
clock, the cities' minutes and then the statuses through the drum); the
cities' times in December and in July against the IANA rules (New York EST
and EDT, London GMT and BST, Madrid CET and CEST, Sydney AEDT and AEST,
Tokyo, Dubai, Kathmandu at +5:45); the three styles, the station, four,
five and six departures; Spanish, German, English and `xx`; dimmed; the
page against `tools/portal_dev_server.py`, saving a style, the station, a
removed destination and a custom one, and the face picking it up lit
within 10 s with the new names turning in; the clicks
(`AOS_SIM_BEEP_LOG`).

**To measure on the watch:** `face_fps` and `face_busy` still (should be
0) and while the minute turns, the internal heap beside them; how long
`create()` takes (it draws the whole board and rasterises some forty
glyphs at every mount, after every app); whether the click sounds like a
flap and is short enough, and whether many at once (six statuses changing)
are too much; whether the dark flaps read on the panel.

`face_partidas.so`: 24 KB, face ABI 1, 58 symbols.

## For the general README

**Departures**, the departures board of an airport (or a station) in
split-flap letters: the time in four big flaps and four to six departures
to other cities with the time there, a made-up flight and its status; when
the minute changes the flaps turn one by one through their drums, with a
click on the speaker. Cities, yellow, white or green letters, airport or
train station from its page.

| <img src="docs/img/face-partidas.png" width="110"> |
|---|
| [partidas](faces/face_partidas/README.md) |
