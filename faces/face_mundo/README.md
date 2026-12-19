# World (`face.mundo`)

<img src="../../docs/img/face-mundo.png" width="200" align="right" alt="World">

A map of the world with the day and the night on it, the time here large
above it and the time in two other cities under it.

- **The line between day and night is where it really is**: the Sun's
  position is worked out on the watch from the clock, with no network
  (`faces/face_luna/main/luna_astro.h`, the Moon face's code: Paul
  Schlyter's theory, better than a minute for sunrise and sunset), and every
  pixel of the map gets the Sun's height over its own horizon. So the night
  is a curve that follows the season: in December the Arctic is dark all
  day and Antarctica lit, at the equinoxes the line runs straight down the
  meridians.
- **The twilight is soft**: full day above 1 degree, full night below 10
  degrees under the horizon, a smooth step between. In the realistic style
  the dusk is a touch warm, in neon a faint line of the lights' colour.
- **The city lights come on at night**, and fade in through the dusk.
- **A small sun** marks the point it is overhead; **your city**, the place
  chosen in the Clima app (`clima_lat`, `clima_lon`, read from the NVS as
  the Moon face does), is a ring, and the map is centred on it. Without a
  place there is no ring and the map is centred on Greenwich.
- **The two cities** are dots in their colours (light blue and amber), and
  under the map each has its name in that colour, its time and how far it is
  from yours: `+4 h`, `-3 h`, `+5:30 h`, `same time`, and `tomorrow` or
  `yesterday` when its date is another.
- **Dimmed:** no map; the time, the date and the two cities' times in grey.

Nothing is touched: it has no touch of its own, so a tap only wakes the
watch and the long press opens the picker.

<img src="../../docs/img/face-mundo-estilos.png" width="760" alt="The three styles: realistic, minimal and neon">

<img src="../../docs/img/face-mundo-variantes.png" width="760" alt="The June solstice with New York and Sydney; the March equinox in neon with no place, centred on Greenwich; dimmed">

## The other cities' time

The watch has one time zone, the system's (`aos_hal_timezone_get()`, a POSIX
TZ string), and this face **never changes it**, nor the C library's `TZ`.
Each city carries its own POSIX TZ string, written by the page:

    CET-1CEST,M3.5.0,M10.5.0/3          Madrid
    AEST-10AEDT,M10.1.0,M4.1.0/3        Sydney (the southern summer)
    <-04>4<-03>,M9.1.6/24,M4.1.6/24     Santiago de Chile (a change at 24:00)
    <+0545>-5:45                        Kathmandu

`main/mundo_tz.h` reads it and works the offset out for any moment: the
standard offset, the summer one (an hour more unless it says), the start and
the end as `Mm.w.d`, `Jn` or `n` with their local time (negative or past
24 h too), a southern summer that straddles the new year. The days are
counted by hand (Howard Hinnant's `days_from_civil`), so nothing depends on
the C library's time zone. Your own offset is the system's, read from
`localtime_r()` and never set.

The page's 70 cities carry the strings of the IANA database itself (the
last line of each zone's file in `/usr/share/zoneinfo`, tzdata 2026d).
`test/tz_check.c` checks the face's code against macOS's C library reading
that database, for every city of the page, every hour of 2027 to 2030 and a
second either side of every change:

```bash
cc -O2 -o /tmp/tz_check faces/face_mundo/test/tz_check.c
python3 faces/face_mundo/test/tz_check.py /tmp/tz_check
# 64 zones, 2244560 moments, 0 wrong
```

(Python's own `zoneinfo` is not the reference: 3.9 reads Chile's `/24`
three hours early.) The list is the rules of the tzdata of the Mac that
wrote it (2026d): a city whose country changes its rule later needs to be
chosen again on the page, or its new string written under "Other...".

## The map: where it comes from

Every layer is **[Natural Earth](https://www.naturalearthdata.com)**'s, which
is in the **public domain** ("no permission is needed to use Natural Earth",
their terms of use):

| Layer | Natural Earth data |
| --- | --- |
| the land and the coastlines | `ne_50m_land` (1:50m physical), less the largest lakes of `ne_50m_lakes` (scalerank 0 and 1) |
| the land's colours (realistic) | `NE1_50M_SR_W`, Natural Earth I with shaded relief and water (1:50m raster) |
| the city lights | `ne_10m_urban_areas` (1:10m cultural), and `ne_10m_populated_places_simple`, each town of 50 000 people or more a glow by its population |

`tools/gen_map.py` rasterises them on the Mac (the polygons at 8x and boxed
down, so the coasts are antialiased) into an equirectangular map of the
screen's width, 368 x 184, a pixel a little under a degree, and writes
`main/mundo_map.h`: three layers of a byte a pixel (the land's coverage in
16 steps, an index into 48 land colours, the lights in 16 steps),
run-length coded. **45 KB in the `.so`** (68 KB in all):

```bash
python3 faces/face_mundo/tools/gen_map.py <a folder with the four unzipped>
```

## How it is drawn

When the face is mounted the land's layer is decoded (66 KB) and, for the
style and the colours of the page, two pictures are made from the three
layers: **the day** and **the night** (132 KB each). The realistic night is
the land at a tenth with a navy tint and the lights added; the minimal style
is a grid of dots every 4 pixels, a dot where its cell is mostly land, lit
in the lights' colour on the night side where a town is big enough; neon
is the edge of the land's coverage and a 5x5 blur of it in the land's
colour, faint at night. They are made again only when the page or your
place changes.

**Once a minute** the two are blended into the canvas (132 KB): for each
column the cosine of the hour angle, for each row the sine and the cosine
of the latitude, so a pixel is one multiply and add, a lookup and one mix
of two RGB565 colours. Then the sun, the cities and your ring on top, and
one invalidation of the map's 184 rows. Between minutes nothing is drawn:
there is no `frame()`, and the labels (the time, the date, the cities) are
LVGL labels set only when their text changes.

Everything is in PSRAM (`malloc` over 1 KB): ~460 KB kept (canvas, day,
night, land), and while the pictures are made, 130 KB more for a moment
(260 KB in neon).
Nothing internal.

## Its page

`<watch>.local/face_mundo`:

- **The map**: realistic, minimal or neon, each drawn as a small sample.
- **The colours**: the sea, the land (not in the realistic, which has Natural
  Earth's), the lights and the ring of your city; "the style's own" puts
  back the style's.
- **The city lights at night**, on or off.
- **The map's centre**: your place (the Clima app's) or Greenwich.
- **The two cities**: from a list of 70 (in the page's language), or
  "Other..." with a name, the latitude, the longitude and the POSIX TZ rule.
  Under each, the time there now, worked out with the same rules in
  JavaScript, and its offset from UTC and whether it is summer time; a rule
  that does not parse is shown in red and is not saved.

The page writes `face_mundo.cfg` beside the face in the flash, `key=value`
lines; the face reads it when it is made, when the screen lights and every
10 s while lit. It keeps no preference and works without a card.

| Key | Values |
| --- | --- |
| `estilo` | `realista`, `minimalista`, `neon` |
| `mar` | the sea, `#rrggbb` |
| `tierra` | the land (minimal and neon), `#rrggbb` |
| `luces` | the city lights, `#rrggbb` |
| `marca` | the ring on your city, `#rrggbb` |
| `ver_luces` | `1` the lights on, `0` off |
| `centro` | `tu` (your place) or `greenwich` |
| `c1`, `c2` | `Name\|lat\|lon\|POSIX TZ`, e.g. `Tokio\|35.68\|139.69\|JST-9` |

With no file: realistic, Madrid and Tokyo.

## What was checked, and what is left

**In the simulator** (2026-12-19): the night at 20:00 UTC on 19 December
(the Sun over the Pacific at 23.4 degrees south, the Arctic dark), at the
June solstice and the March equinox; Buenos Aires on the terminator at
20:05, its sunset that day; the Sun's point against the declination and the
equation of time (0.46 E at noon UTC on 21 June, 120.69 W at 20:00 on 19
December); Madrid +4 h in December and +5 h in June, Tokyo, Sydney and
New York with their summers, Kathmandu at +8:45 and the Chatham Islands at
+16:45 (a custom city from "Other...", across the date line); the three
styles, no place, dimmed; the page saving and the face picking it up lit
within 10 s; English and German.

**To measure on the watch:**

- `face_busy` and `face_fps` should read 0 between minutes (no `frame()`);
  how long the minute's blend and its redraw of 184 rows take.
- How long `create()` takes (it decodes and builds the two pictures every
  time an app closes), in each style: neon is the heaviest (the blur).
- The internal heap with the face (all its buffers are PSRAM).
- Whether the realistic style's bright Antarctica and the minimal style's
  dots read well on the panel, and the lights at night.

**Development switches** (simulator only; `getenv()` is NULL on the board):
`MUNDO_FECHA="2026-06-21 12:00"` shows that moment (UTC), and
`MUNDO_POS="lat,lon"` stands for the Clima's place (`MUNDO_POS=no`: none).

## For the general README

**Mundo**, a map of the world with the night drawn where it really is right
now, worked out on the watch with no network: a soft twilight, the city
lights on the night side, a small sun where it is overhead and a ring on
your city. Under it, the time in two other cities with their own summer
time, chosen on its page, without touching the watch's time zone.
Realistic, minimal or neon.

| | |
|---|---|
| <img src="docs/img/face-mundo.png" width="110"> | |
| [mundo](faces/face_mundo/README.md) | |
