# Moon (`face.luna`)

<img src="../../docs/img/face-luna.png" width="184" align="right" alt="The Moon face">

Today's Moon, drawn large, as it looks from where you are, with the time
above it. Under it: the phase's name, how much of the disc is lit, the days
to the next full or new Moon, and today's rising and setting of the Sun and
of the Moon. **A tap** turns it into the month's lunar calendar and back.

Nothing comes from the network. The Sun and the Moon are worked out from the
watch's clock and the place (`main/luna_astro.h`, below).

```bash
./tools/build_apps.sh face_luna        # faces/face_luna/build/face_luna.so
```

The `.so` goes in the card's `/faces` (or into the flash with
`tools/install_apps.sh`); its texts in `/lang/en/face.luna.lang` and
`/lang/de/face.luna.lang`. It has no portal page.

## What it shows

- **The Moon**, 192 px across: the exact phase, the terminator curved as on a
  sphere, the lit side where your hemisphere sees it. North of the equator a
  waxing Moon is lit on the right; south of it the Moon is seen turned half
  round, so a waxing Moon is lit on the left and the seas are upside down.
  The hemisphere is the sign of the place's latitude. The dark part shows
  faintly, as earthshine does. The seas, Tycho and its rays, Copernicus and
  Aristarchus are where they are on the real Moon, drawn from a table of
  their positions and sizes and some noise; no photograph is used.
- **The time**, 1.5 times the 48 px font, and the date.
- **The phase** by its name: on the day of a new Moon, a quarter or a full
  Moon, that event's name ("Luna llena"); between them, the four in between
  ("Gibosa menguante").
- **The lit percentage** now, and **the next new or full Moon**, whichever
  comes first: "nueva en 9 días", "llena mañana", "llena hoy". Days are
  counted in local calendar days.
- **Rising and setting** of the Sun (the yellow disc) and of the Moon (the
  small Moon) today, local time. A Moon that does not rise or set today (it
  happens about once a month each) shows `--:--`, as timeanddate.com shows a
  dash; so does the Sun near the poles.

**The calendar** (a tap): the month with Monday first, each day's Moon at
local noon, the new Moon ringed in grey-blue and the full Moon in gold, today
on a dark blue disc. Under it, the days of the month's new and full Moons, and
the place.

**Dimmed**: only the Moon, at 30 % and without earthshine, and the time in
grey. No stars, no texts; the calendar is left for the Moon.

<img src="../../docs/img/face-luna-calendario.png" width="184" alt="The lunar calendar">
<img src="../../docs/img/face-luna-hemisferios.png" width="560" alt="Berlin, Buenos Aires, dimmed">

*The calendar; the same evening's Moon from Berlin and from Buenos Aires; dimmed.*

## The place

The Clima app's, as the Landscape face's: `clima_lat` and `clima_lon`
(degrees times 10000) and `clima_city`, set from the portal's weather page
or the Clima app. It is read again every minute, so a change in the portal
shows without restarting. Without one it is **Buenos Aires** (-34.6037,
-58.3816), and the calendar names it at the bottom.

The times are local through the watch's own time zone (`localtime_r`, so
summer time counts): a place far from the watch's zone gives its risings in
the watch's hours.

## The sums

`main/luna_astro.h`, header-only, single precision (the S3 has no double FPU
and the firmware lends no double arithmetic):

- **Positions**: Paul Schlyter's low-precision theory, Kepler orbits with the
  elements of the date and, for the Moon, the twelve largest perturbations
  in longitude, five in latitude, two in distance. About 2' for the Moon.
- **Large angles without doubles**: the whole days since 2000 are kept as an
  integer and multiplied as one (`la_ang()`); only the fraction goes through
  a float. A float day count would lose a minute of the Moon by 2030.
- **Rising and setting**: the altitude every half hour over the local day,
  each change of sign halved to 15 s. Upper limb on the horizon with the
  standard refraction (Meeus ch. 15): h0 = -50' for the Sun, 0.7275 times
  the parallax minus 34' for the Moon.
- **Lit fraction** from the elongation; **phases** by Newton's method on the
  Moon's longitude from the Sun's (0, 90, 180, 270 degrees).

### Checked against timeanddate.com (2026-11-29)

`test/astro_check.c` has the references inside and prints each difference:

```bash
cc -O2 -Wdouble-promotion -I faces/face_luna/main faces/face_luna/test/astro_check.c -o /tmp/astro_check && /tmp/astro_check
```

Two places, five dates each (2026-06-21, 11-29, 11-30, 12-05, 12-15):
Buenos Aires (south, UTC-3) and Berlin (north, UTC+1, +2 in June). The lit
fraction is compared at the Moon's transit, which is when timeanddate gives it.

| | Worst error | |
| --- | --- | --- |
| Sunrise, sunset | 0 min | 12 of 12 to the minute |
| Moonrise, moonset | 1 min | 17 of 20 to the minute, 3 one minute early (Berlin's moonsets) |
| Lit fraction | 0.2 % | |
| New Moon | 1 min | October to December 2026, UTC |
| Quarters | 6 min | |
| Full Moon | 9 min | the theory's weak spot; the face shows days, not minutes |

A day without a moonset (Buenos Aires, 2026-12-15) comes out without one, as
on timeanddate.

## How it draws

- One full-screen RGB565 canvas (330 KB) and the Moon's ground map (37 KB),
  both with `malloc` of more than 1 KB, so in **PSRAM**. Internal RAM: only
  LVGL's objects (8 labels; 41 more while the calendar is up).
- **Nothing animates**: there is no `frame()`. The canvas is drawn again when
  the phase has moved half a degree (about an hour), when the day changes,
  on a tap and on dimming; the time label once a minute.
- **The ground map** (`albedo_make()`) takes the most work: the seas, three
  noises and the rays for 30 000 pixels. It is made once and kept in
  `/spiffs/data/face_luna.alb` (37 KB, its first byte the version); every
  later `create()` reads it. South of the equator the same map is read
  turned half round, and the calendar's small Moons average it.

### What to measure on the watch

- **`create()` the first time** (no `face_luna.alb` yet): the map is made
  then. The log's `face face.luna opened ... in N ms` is the loading of the
  `.so`; the first mounting is the one to time (the picker's preview is
  enough to feel it). Every later mounting reads 37 KB from the flash.
- **The tap to the calendar**: 31 small Moons and 40 labels.
- **The heap** (`/api/status` "heap") with the face up, and after going into
  and out of an app ten times: it should not go down.
- There are no fps to measure: `face_fps` should read 0.

## Development switches

`getenv()` answers NULL on the board, so these cost nothing there:

```bash
cd sim
AOS_SIM_FACE=face.luna LUNA_FECHA="2026-12-13 20:30" ./build/amoledos_sim   # another moment, local time
AOS_SIM_FACE=face.luna LUNA_POS=52.52,13.405 TZ=Europe/Berlin ./build/amoledos_sim   # another place
AOS_SIM_FACE=face.luna LUNA_VISTA=1 ./build/amoledos_sim                     # start on the calendar
```

## Not done

- The Moon is drawn with celestial north up (south up in the south), not
  tilted as it really stands over your horizon at that hour: near the
  equator a crescent lies on its back, here it stands.
- No libration: the Moon always shows the same face, without its few degrees
  of nodding.
- Only the current month in the calendar.
