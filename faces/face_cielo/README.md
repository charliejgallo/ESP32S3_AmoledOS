# Sky tonight (`face.cielo`)

<img src="../../docs/img/face-cielo.png" width="200" align="right" alt="Sky tonight: Buenos Aires at 22:30 on 19 December, looking north">

The real sky over the watch's place right now, with the time: the stars with
their brightness and colour, the constellations' lines and names, the planets
the eye sees and the Moon in its phase, each where it really is. Tilt the
watch to look at another part of the sky. All of it is worked out on the
watch from the clock and the Clima app's place, with no network.

- **The stars:** the 518 brighter than magnitude 4 and the fainter ones the
  figures need, 840 in all, from the Yale Bright Star Catalogue. Each is a
  point of light sized and lit by its magnitude, coloured by its B-V index
  (blue-white Rigel, orange Betelgeuse and Aldebaran); those brighter than
  magnitude 1 have a faint glow, and the twenty-two brightest their names.
- **The constellations:** their lines, which stop short of the stars, and
  their names, in Spanish, English or German as the watch is.
- **The planets:** Mercury, Venus, Mars, Jupiter and Saturn in their colours,
  sized by their magnitude, with their names; Saturn with a hint of its ring.
- **The Moon** in its phase: a sphere lit from where the Sun is, so its lit
  side points at the Sun across the sky and its terminator curves as it
  should, with the dark side faintly there.
- **By day** the sky is blue, the stars are out and the Sun is a disc with a
  glow; the Moon shows if it is up. At dusk the sky darkens through blue and
  the stars come out by brightness, the brightest first, the figures after.
- **The ground** hides what is below the horizon; the cardinal points (N, NE,
  E...) are written on it, in the watch's language.
- At the top the time and the date, at the bottom where the view looks and
  how high (`N 45°`, or `Zenith`).
- With no place chosen in Clima it says so: `Elegí tu ciudad en Clima`.

## Where it looks

<img src="../../docs/img/face-cielo-vistas.png" width="760" alt="The eastern horizon with Orion rising, the zenith, the north-east with the watch's right edge lowered, and the wide field looking north">

The watch has an accelerometer and no compass: it knows how it is tilted,
not which way it points. So:

- **The way you face** is taken to be the equator's: north in the southern
  hemisphere, south in the northern, where the Moon and the planets go. **A
  tap on the left or the right half** of the screen turns it 45 degrees that
  way; it is kept in the NVS (`cielo_rumbo`), so it survives a restart and
  works without a card.
- **The tilt is the view.** Upright in front of you, the screen facing you,
  it shows the horizon ahead; tipped back towards flat it climbs, and flat,
  face up, it shows the zenith (the sky over your head, the way you see it
  lying on your back with your head away from where you face); tipped
  further, the sky behind you. Lowering the right or the left edge turns the
  view that way, up to 75 degrees. Lower an edge, see further that way. It
  works on the wrist (the usual glance, the screen tilted towards you, is the
  sky 40-60 degrees up ahead) and in the hand, in the pocket-watch case.

Inside, the gravity (smoothed) gives a pitch (`atan2(gz, gy)`) and a turn
(`asin(gx)`); the camera is the way you face pitched up by the first and
turned about its own top by the second, which keeps it steady through the
zenith, the pose a watch lies in on a table.

## How it is worked out

- **The place** is Clima's, `clima_lat` and `clima_lon` (ten-thousandths of a
  degree, `aos_hal_pref_get_i32`), the same the Landscape and the Moon read.
- **The Sun and the Moon** are the Moon face's: `luna_astro.h`, Paul
  Schlyter's low-precision theory, included as it is from
  `faces/face_luna/main`. The Moon is moved from the Earth's centre to the
  place (its parallax, up to a degree).
- **The planets** (`main/cielo_astro.h`): Schlyter's Kepler orbits with the
  elements of the date and the largest perturbations of Jupiter and Saturn,
  then geocentric; their magnitude from the distances and the phase angle.
- **The stars** are J2000; a precession matrix (IAU 1976) and the horizon's
  matrix (the local sidereal time and the latitude) are multiplied once a
  minute into one 3x3, and a star is then nine multiplications.
- Single precision only, like the Moon's: the S3's FPU has no doubles.

Against JPL Horizons (Buenos Aires, 2026-12-20 01:30 UT, airless apparent
azimuth and altitude), `test/sky_check.c` prints the Sun, the Moon from the
place and the five planets: every one within 0.03 degree, a tenth of a pixel
at the normal field. The stars have no Horizons; they share the sidereal time
and the horizon with the bodies and add only the precession (Sirius comes out
at 6h46m21s -16.75 for the end of 2026, as the almanac).

```bash
cc -O2 -Wdouble-promotion -I faces/face_cielo/main \
   faces/face_cielo/test/sky_check.c -o /tmp/sky_check && /tmp/sky_check
```

## How it is drawn

At the screen's full resolution, not half (a star at half of it is a 2x2
square): one 368x448 RGB565 buffer in PSRAM, its rows sent straight to the
panel (`aos_hal_display_blit`, two strips of 20 rows in PSRAM) when nothing
is over the face, through LVGL as a canvas otherwise, as Crono does.

- **A stereographic projection** centred on the view: it keeps the
  constellations' shapes, and it draws every circle of the sky as a circle,
  so the horizon is one and the ground is solved per row (a quadratic) and
  filled as a span. The normal field is 100 degrees across, the wide one 150.
- **The order:** the sky's colour (black at night, through the twilights'
  blues to the day's), the figures (antialiased one-pixel lines), the stars
  (added light: under a pixel a star is spread over the four round it, so it
  moves smoothly; over a pixel, a soft disc with a whiter core), the planets,
  the Moon, the Sun, the ground, the horizon, the cardinal points, the names,
  and the time.
- **The names** are LVGL text rendered once each into an alpha mask
  (`face_common.h`'s `fc_mask_text`) the first time it is needed, at most ten
  a frame, and kept while the face is up. A name is placed only where it
  covers no other and not the text; a star's goes to its right, or its left.
- **Only when something changed:** the view moved more than a third of a
  degree (the gravity smoothed), the minute turned (the sky turns a quarter
  of a degree a minute: the Sun, the Moon, the planets and the matrices are
  worked out again then), a tap, or a new setting. Held still it draws once a
  minute. Moving, at most 12 frames a second (`frame_ms` 80). Every frame
  draws the whole screen: there is no smaller part of the sky that moves.
- **Memory:** the buffer (330 KB), the two strips (29 KB), the stars' vectors
  and radii (11 KB) and the names' masks (a few KB each, the short ones moved
  there too), all PSRAM; nothing internal.
  The `.so` is 40 KB, the catalogue about 10 KB of it.

**Dimmed:** black, the time and the date in grey, and the stars brighter than
magnitude 1.5 of the last view as single grey points. Once a minute.

<img src="../../docs/img/face-cielo-variantes.png" width="760" alt="Dusk looking south-west, the afternoon with the Sun, the red colours, and dimmed">

## Its page

<img src="../../docs/img/face-cielo-pagina.png" width="420" align="right" alt="The face's page in the portal">

`<watch>.local/face_cielo`:

- **What it shows:** the constellations' lines, their names, the brightest
  stars' names, the planets; each on or off.
- **The colours:** each star's own, white stars, or **everything in red**,
  for looking at it outdoors at night without losing your dark sight.
- **How much sky fits:** normal (100 degrees across) or wide (150).

A preview beside them draws a made-up corner of the sky round Orion the way
the watch does, and follows the choices.

The page writes `face_cielo.cfg` beside the face in the flash, `key=value`
lines; the face reads it when it is made, when the screen lights and every
10 s while lit.

| Key | Values |
| --- | --- |
| `lineas` | `1` the constellations' lines, `0` none |
| `nombres` | `1` the constellations' names, `0` none |
| `estrellas` | `1` the bright stars' names, `0` none |
| `planetas` | `1` the planets and their names, `0` none |
| `colores` | `reales`, `blancos`, `rojo` |
| `campo` | `normal` (100 degrees), `amplio` (150) |

## The catalogue, and where it comes from

`main/cielo_sky.inc` is written by `tools/gen_sky.py` from two sources, kept
out of git and downloaded by hand (the script's header has the addresses):

- **The stars: the Yale Bright Star Catalogue, 5th revised edition**
  (Hoffleit & Warren, 1991), as the Harvard-Smithsonian Telescope Data
  Center and NASA's Astronomical Data Center distribute it (CDS V/50).
  **Public domain.** Each star is 6 bytes: the J2000 right ascension and
  declination, the V magnitude and the B-V index.
- **The constellation figures and names: d3-celestial** by Olaf Frohn,
  `data/constellations.lines.json` and `data/constellations.json`,
  **BSD 3-Clause**. The figures' vertices are matched to the nearest
  catalogue star (all 743 segments within half a degree), and the names
  (Spanish, German; the IAU's Latin for English) give the catalogues. Its
  licence, as the BSD asks of a binary:

> Copyright (c) 2015, Olaf Frohn. All rights reserved.
>
> Redistribution and use in source and binary forms, with or without
> modification, are permitted provided that the following conditions are met:
> 1. Redistributions of source code must retain the above copyright notice,
> this list of conditions and the following disclaimer. 2. Redistributions in
> binary form must reproduce the above copyright notice, this list of
> conditions and the following disclaimer in the documentation and/or other
> materials provided with the distribution. 3. Neither the name of the
> copyright holder nor the names of its contributors may be used to endorse
> or promote products derived from this software without specific prior
> written permission.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
> AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
> IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
> ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
> LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
> CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
> SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
> INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
> CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
> ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
> POSSIBILITY OF SUCH DAMAGE.

The twenty-two star names (Sirius, Canopus... Polaris) are written in the
script by their HR numbers, and checked against the catalogue's magnitudes.
`tools/names.tsv` is the script's list of every name in the three languages,
what the `en` and `de` catalogues were filled from.

## What was measured, and what is left

**In the simulator** (Buenos Aires, 19 December 2026): the sky at 22:30
looking north (the Moon, Saturn, Taurus and Orion upside down as the south
sees it), east (Orion, Sirius and Procyon rising), the zenith, turned and
tilted by script (`tilt:`) and by taps; dusk, the afternoon with the Sun, the
red colours, the wide field, dimmed, no place; the page saving and the face
picking it up lit within 10 s; English, German and the pseudo-language. The
positions against JPL Horizons as above. `tools/build_apps.sh face_cielo`:
`ok`, 40 KB, ABI 1, 66 symbols.

**Not measured yet, on the watch:**

- `face_fps` and `face_busy` while the watch moves (every moving frame draws
  and sends the whole screen; at most 12 a second), and that held still on
  the table it is 0 (no redraw from the IMU's noise: the threshold is a third
  of a degree of the smoothed gravity).
- The internal heap with the face up (everything is PSRAM).
- How the mount feels: the first frame renders up to ten names with LVGL, the
  rest come over the next frames.
- Whether the tilt feels right on the wrist and in the hand, and the 45-degree
  taps in practice.
- The sky against the real one, outside, at night.

**Development switches** (simulator only; `getenv()` is NULL on the board):
`CIELO_POS="lat,lon"` (or `none`), `CIELO_FECHA="2026-12-19 22:30"` (local
time), `CIELO_VISTA="pitch,turn"` (degrees: `90,0` the zenith, `0,0` the
horizon ahead), `CIELO_RUMBO=<deg>` (the way you face, 0 north).

## For the general README

**Cielo de hoy**, the real sky over your city right now with the time: 840
stars with their brightness and colour, the constellations' lines and names,
the planets and the Moon in its phase, each where it is, worked out on the
watch with no network for the Clima app's place. Tilt the watch to look
elsewhere (upright the horizon ahead, flat the zenith), tap a side to turn
45 degrees; by day a blue sky with the Sun. Lines, names, planets, the
colours (all red, for the dark) and the field on its page.

| |
|---|
| <img src="docs/img/face-cielo.png" width="110"> |
| [cielo de hoy](faces/face_cielo/README.md) |
