# Vuelos

The aircraft passing near, live, on a wrist radar: where each one is and
where it is going, its altitude and speed, and, picked with a finger, its
route. A port of P4OS's Vuelos (`P4OS/apps/vuelos`): its logic (the reading
of readsb's JSON, the tracks, the movement between readings, the routes, the
alerts) and none of its drawing. P4OS lays the aircraft over a vector map on
a 720x1280 panel; here the map is what fits a 368x448 screen read on the
wrist or in the hand.

<img src="../../docs/img/app-vuelos.png" width="240"> <img src="../../docs/img/app-vuelos-tarjeta.png" width="240"> <img src="../../docs/img/app-vuelos-lista.png" width="240">

## Using it

| | |
| --- | --- |
| a finger on an aircraft | its card: callsign, type and registration, route, altitude and climb, ground speed, distance and direction |
| a finger anywhere else, or on the card, or back | lets it go |
| − / + | the range: 4, 10, 20, 50, 100 or 200 km (4, 10, 20, 40, 80 or 160 NM) |
| the middle of the bar | the list, nearest first; a row picks that aircraft on the radar |
| the button at the top of the list | the units: aviation (ft, kt, NM) or metric (m, km/h, km) |

The range and the units are kept (`vl_range`, `vl_units`, in the app's
preferences file on the card).

What the radar draws, north up:

- **The place** in the middle, Clima's city, with two rings (the range and
  half of it), ticks every 10 degrees and the four cardinal points.
- **The airports** of the pack: the large ones always, with their IATA code;
  the medium ones up to 100 km, coded up to 50 km; the small ones up to
  20 km, coded up to 10 km. A code goes only where it runs into no other
  text and no other airport.
- **The aircraft**: a shape by kind (airliner, wide-body, regional or
  business, light aircraft, helicopter, glider, balloon, drone, ground
  vehicle), from the emitter category the source sends or, without one, from
  the type designator; turned to the track; coloured by altitude (orange low,
  through yellow and green, to blue and violet at cruise; grey on the
  ground). In front of each one, a line to where it will be in as many
  seconds as the range has kilometres; behind it, a dot for each of its last
  ten readings.
- **A label** with the callsign (or the registration) and the altitude (FL350,
  4500 ft, 3200 m) where labels do not run into each other or into the
  radar's own text: the picked one and any emergency first, then from the
  middle out, fourteen at most.
- **A red ring** around an aircraft squawking 7500, 7600 or 7700, and a white
  one around the picked one.

Between two readings each aircraft goes on by its ground speed and track
from the time of its fix. When the next reading comes, the difference
between where it was drawn and where the new fix puts it fades out over a
second: it glides, it never jumps.

**Alerts**, a toast once per aircraft: an emergency squawk, and an aircraft
passing overhead (within 3 km and below 10 000 ft; again once it has gone
6 km away and comes back).

## The data, and why adsb.fi

The aircraft come from **adsb.fi**'s open data
(<https://adsb.fi>, <https://github.com/adsbfi/opendata>):

    https://opendata.adsb.fi/api/v3/lat/<lat>/lon/<lon>/dist/<NM>

Its terms: one request a second at most, 250 NM at most, for **personal and
non-commercial use**, citing adsb.fi with a link to its home page; refused
requests (400, 401, 403, 404, 429) count towards a temporary block of the
address. The app asks once every 15 s while the screen is on, for the range
plus a tenth; after a 429 it waits two minutes, after another 4xx one. The
bar names adsb.fi under every reading.

The task said **adsb.lol**, and P4OS uses it, but adsb.lol answers
`426 Upgrade Required` to HTTP/1.0, and the firmware's HTTP client
(`components/aos_hal/aos_http.c`) asks in HTTP/1.0 on purpose. Checked with
curl on 2026-12-09: adsb.lol 426 to 1.0 and 200 to 1.1; airplanes.live 403
("Missing or invalid API key"); adsb.fi 200 to 1.0, in readsb's shape (`ac`),
the same as adsb.lol's v2. The day the client speaks HTTP/1.1, adsb.lol is
`FEED_HOST` and `FEED_PATH` in `main/vl_feed.c` and nothing else.

**Origin and destination** come from adsbdb
(`https://api.adsbdb.com/v0/callsign/<callsign>`, free, no key): one request
when an airline's callsign (three letters and a number) is picked, kept in
RAM while the app is open, never written to the card. A route by callsign
can be stale or unknown; the card then says "Ruta desconocida".

**The place** is Clima's city: `clima_lat` and `clima_lon` (degrees x 10 000)
and `clima_city`, in the system's table of the NVS, written by Clima and by
the portal. The app reads them again every 5 s, so a city changed in the
portal moves the radar while it is open. Without them the bar says "Sin
ubicación — Elegí tu ciudad en Clima".

## Battery, and what it shows without the network

- **Requests:** one every 15 s while the screen is on (an HTTPS GET of 2 to
  20 KB around a city; the TLS session is resumed after the first), none with
  the screen off, none with the app closed: it is not a background app.
- **Frames:** as often as the fastest aircraft on screen moves a pixel, five a
  second at most (only in the second after a reading, while the corrections
  glide), one every two seconds at least, none with the screen off. At 40 NM
  an airliner takes some 1.7 s to move a pixel: that is the pace.
- **Without the network:** the radar, the rings and the airports are there
  from the card; the bar says "Sin wifi — Los aviones llegan con la red".
  With a reading already on screen and the network gone, the aircraft go on
  by their speed for 40 s past their fix and disappear 50 s after the last
  reading that had them; the bar says "sin red · hace N s".
- **When adsb.fi fails:** "adsb.fi no responde" and the HTTP code or
  "Reintentando…"; "Esperando la hora" while the clock has not synchronised
  (no certificate can be checked without it), retried every 3 s.

## Memory

All in PSRAM: the frame and its background (368x448 and 368x366 RGB565,
322 + 263 KB), the aircraft (80 tracks, 18 KB), the airports around the
place (400 at most, 6 KB), the masks of the shapes as they are needed (a
dozen for a screen, 86 KB for every kind at every turn), a reading's
body (128 KB up to 15 NM, 256 KB up to 30, 512 KB up to 60, 1 MB beyond,
halved when that piece is not there). Internal RAM: the TLS handshake inside
the HAL and the LVGL objects of the bar, the card and the list.

`vuelos: 40 frames in N s: M ms each drawing, K on screen; heap X KB
internal, Y KB PSRAM` in the log every 40 frames gives both numbers on the
board.

## The airports pack

`assets/vuelos.pak` (306 KB) goes next to the `.so` on the card
(`/apps/vuelos.pak`). It is made from OurAirports' data
(<https://ourairports.com/data/>, public domain) by `tools/gen_airports.py`:
every large and medium airport and the small ones with a four-letter
ICAO-style code, 19 575 in all, 16 bytes each, sorted by latitude. The app
finds the band of latitude around the place with a binary search on the card
and reads only that (around Madrid, 1 536 records for 82 airports within
311 km). Without the pack there are no airports and nothing else changes.

The pack in git was made from P4OS's `vuelos_p4.pak` (the same CSV, of
2026-11-21):

    python3 apps/vuelos/tools/gen_airports.py --from-p4 vuelos_p4.pak -o apps/vuelos/assets/vuelos.pak

or from OurAirports' `airports.csv` directly:

    python3 apps/vuelos/tools/gen_airports.py airports.csv -o apps/vuelos/assets/vuelos.pak

## Testing

Against the fake server, not the real services:

    python3 apps/vuelos/tools/fake_adsb.py --port 8946 --lat 40.4168 --lon -3.7038 --emergency
    cd sim && VUELOS_FAKE=http://127.0.0.1:8946 VUELOS_PLACE=40.4168,-3.7038,Madrid \
        AOS_SIM_VIEW=aos.vuelos ./build/amoledos_sim

The fake server (adapted from P4OS's) invents forty aircraft around a point:
straight lines across the area, arrivals and departures through the centre,
one passing overhead low, a helicopter going round, a glider in a thermal, a
balloon, a military transport and, with `--emergency`, one squawking 7700.
It answers adsb.fi's path, adsb.lol's (426 to HTTP/1.0, as the real one) and
adsbdb's, and 429 to adsb.fi faster than one a second. Its callsigns,
registrations and routes are made up.

Development switches (simulator; `getenv()` is NULL on the board):

| | |
| --- | --- |
| `VUELOS_FAKE=http://127.0.0.1:<port>` | adsb.fi and adsbdb go to the fake server |
| `VUELOS_PLACE=lat,lon[,name]` | the place, instead of Clima's; without a comma, no place |
| `VUELOS_PICK=<callsign>` | picks that aircraft when it shows up |
| `VUELOS_SCREEN=list` | opens the list after the first reading |
| `VUELOS_RANGE=<0..5>` | the range step |
| `VUELOS_AUDIT=1` | logs every text of the bar and the card that does not fit its box in the language in use (the bar's states cannot all be seen at once) |

`tools/vl_harness.c` builds the parts that do not need LVGL with `cc` and
checks them against a saved answer: what is read, that each aircraft is
carried by its speed, that a repeated reading makes nothing jump, the
airports' band, and every shape at every turn into a PPM:

    cc -O2 -I apps/vuelos/tools -I apps/vuelos/main -o /tmp/vl_harness apps/vuelos/tools/vl_harness.c \
       apps/vuelos/main/vl_feed.c apps/vuelos/main/vl_air.c apps/vuelos/main/vl_draw.c -lm
    /tmp/vl_harness reading.json 40.47 -3.56 apps/vuelos/assets/vuelos.pak /tmp/shapes.ppm

## On the watch, still to try

- The frame's cost and the heap: the log line above, at 20 and 40 NM, and
  the internal heap of `/api/status` with the app open and closed.
- A real reading from adsb.fi through the board's client (HTTP/1.0 over TLS):
  checked with curl only.
- Read on the wrist and in the hand: the labels' 14 px font, the touch radius
  (34 px around a shape), the − and + keys.

## Files

| | |
| --- | --- |
| `main/vuelos.c` | the life cycle, the frame (background, aircraft, labels), the bar, the card, the list, the touch, the alerts |
| `main/vl_feed.c` | the request, the JSON scanner, the tracks, the movement between readings, the routes |
| `main/vl_air.c` | the airports' band from the pack |
| `main/vl_draw.c` | the pixels: blends, Wu lines, rings, the shapes as rotated masks, the altitude's colour |
| `main/vuelos.h` | what they share |
| `assets/vuelos.pak` | the airports |
| `tools/gen_airports.py` | the pack, from OurAirports' CSV or P4OS's pack |
| `tools/fake_adsb.py` | the fake services |
| `tools/vl_harness.c`, `tools/aos_hal.h` | the bench without LVGL |

Aircraft from adsb.fi (personal, non-commercial use); routes from adsbdb;
airports from OurAirports (public domain).

## Row for the general README

A cell for the "Casa y red" table, after Escáner / BLE:

```
| <img src="docs/img/app-vuelos.png" width="200"><br>**Vuelos** — the aircraft passing near, live on a wrist radar: altitude, speed and route, from adsb.fi's open data. |
```
