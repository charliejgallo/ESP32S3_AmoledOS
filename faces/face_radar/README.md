# Network radar (`face.radar`)

<img src="../../docs/img/face-radar.png" width="200" align="right" alt="Network radar">

The time at the centre of a sonar screen. A line sweeps round once every
five seconds with a fading trail behind it, and the WiFi networks and the
Bluetooth devices around show as blips that light up as the line crosses
them and dim to a glow over the turn.

- **The distance from the centre is the signal:** a strong one (-35 dBm)
  near the time, a faint one (-90 dBm) at the rim. Neither radio says where
  a thing is, so the angle is the hash of the device's address (or of the
  network's name): a device keeps its place from one scan to the next. A
  blip that would land under the time is turned round until it clears it,
  at the same distance.
- **The shape is what it is:** a diamond a WiFi network, a dot a phone, a
  square a computer, keyboard or mouse, a triangle headphones or a speaker,
  a ring a watch, a band or a heart-rate strap, a small dot a tag or a
  beacon, a small square a sensor (a thermometer...), a middling dot
  anything else. What a Bluetooth device is comes from its advertisement:
  its appearance, the services it announces (Fast Pair, Eddystone, Tile,
  BTHome, Xiaomi...) or its maker's data (Apple's Continuity messages say
  phone, AirPods, iBeacon or Find My; Microsoft, Samsung, Garmin, Ruuvi...).
- **A new blip appears when the line first reaches it, and one that the
  last scan no longer heard goes out as the line passes it**, as on a real
  screen.
- Above the radar, how many of each it shows (`WiFi 14    BT 21`, a dash for
  a radio that is off); below it, `Scanning...`, how long ago it last
  looked, or that the WiFi or the Bluetooth is off.
- **A tap** looks again now (15 s apart at least).

Its colours, what it shows and how often it looks are chosen on its page in
the portal, `<watch>.local/face_radar`.

<img src="../../docs/img/face-radar-colores.png" width="760" alt="The six colour sets: sonar green, amber screen, ice blue, night red, WiFi blue and Bluetooth pink, phosphor white">

<img src="../../docs/img/face-radar-variantes.png" width="760" alt="WiFi only, Bluetooth only, while scanning, dimmed">

## The scans: the battery, the WiFi and the phone

Scanning is the expensive part, and the S3 has one 2.4 GHz radio for the
WiFi, the Bluetooth link with the phone and the scans. So the face never
scans continuously:

- **Only with the screen lit and the face in view.** Once on waking, if the
  last scan is more than a minute old; then every 1, 2, 5 or 10 minutes while
  the screen stays lit (2 by default), or never ("only on waking"). Between
  scans the sweep animates the last results.
- **First the WiFi, then the Bluetooth, never both at once.** The WiFi is
  `aos_hal_net_scan_start()`, which runs in a task of the firmware's own
  (born for the scan, gone when it ends) while the face asks
  `aos_hal_net_scan_result()` five times a second: -1 until the networks are
  there, about a second and a half. It does not take the apps' one worker,
  and the face may be unloaded at any moment. Then six seconds of Bluetooth, **passive** (no scan
  requests: names are not needed) at a **quarter of the radio's time**
  (`aos_hal_ble_scan_start(false, 25)`), each device at the average of what
  it was heard at.
- **Only with a radio that is already on**: the face never turns the WiFi or
  the Bluetooth on (`aos_hal_net_enabled()`, `aos_hal_bt_enabled()`). The
  WiFi scan, connected, looks while staying associated, the way the
  portal's `/wifi` page does.
- **Dimmed, under an app, the launcher or the control centre, a scan under
  way is cut short**: a timer of the face's own, alive only while it scans,
  checks `aos_watchface_live()` five times a second and stops the
  Bluetooth. A WiFi scan under way is left to the firmware's task, which ends
  it by itself; the face only stops waiting, and throws away what it left
  before starting the next one. Dimmed nothing is ever scanned.
- `destroy()` stops the Bluetooth and the timer, and waits for nothing.
- **It needs the firmware of v0.23.0 or later**, the first that lends
  `aos_hal_net_scan_start()` and `aos_hal_net_scan_result()`.

## How it is drawn

Half resolution through `faces/common/face_clock.h`, like Lava and the
Seismograph. The grid (the glass's glow, rings at 40, 60, 80 % and the rim,
spokes every 30 degrees, ticks every 10) is drawn once into a buffer in
PSRAM, with each pixel's angle beside it; both are 82 KB. A frame rebuilds
only:

- the rows the trail covered last frame and covers now (the bounding box of
  its 100-degree sector with the centre), the trail mixed over the grid by
  how far behind the line each pixel is, with a 4x4 ordered dither so the
  gradient does not show as rays in RGB565;
- the rows of the blips whose brightness changed a step (16 steps), or that
  appeared, moved or went out.

Then `fk_show` sends only the rows that differ from the screen. The text is
`face_common.h`'s masks (the time, the date, the counts, the status), made
again only when they change. 12 frames a second (`frame_ms` 84), 25 with
"smoother" (40, read when the face is mounted). Everything is PSRAM: the two
buffers above, `face_clock.h`'s scene, work and canvas (~580 KB), about 750
KB in all, nothing internal.

**Dimmed:** black, the rim faint, the blips last seen as still grey shapes,
the time in grey. No trail, no frames, no scans.

## Its page

<img src="../../docs/img/face-radar-pagina.png" width="420" align="right" alt="The face's page in the portal">

- **The colours:** six sets, sonar green (the default), an amber screen, ice
  blue, night red, WiFi blue and Bluetooth pink on a green sweep, and
  phosphor white; or any three with the colour pickers: the sweep and the
  grid, the WiFi blips, the Bluetooth blips.
- **What it shows:** WiFi networks and Bluetooth devices, only one or only
  the other. A source turned on from the page is looked for at once.
- **How often it looks:** only on waking, or on waking and every 1, 2, 5 or
  10 minutes while lit.
- **Smoother:** 25 frames a second instead of 12.

A legend of the shapes is under them, and the preview beside them draws the
same grid, trail and shapes as the watch over a made-up street.

The page writes `face_radar.cfg` beside the face in the flash, `key=value`
lines; the face reads it when it is made, when the screen lights and every
10 s while lit. It keeps no preference and works without a card.

| Key | Values |
| --- | --- |
| `barrido` | the sweep and the grid, `#rrggbb` |
| `wifi` | the WiFi blips, `#rrggbb` |
| `bt` | the Bluetooth blips, `#rrggbb` |
| `mostrar` | `ambos`, `wifi`, `bt` |
| `intervalo` | minutes between scans while lit: `0` (only on waking), `1`, `2`, `5`, `10` |
| `fluida` | `1` for 25 frames a second, `0` for 12 |

## What the simulator showed, and what to measure on the watch

Tried only in the simulator, whose scans are its own: nine test networks
for the WiFi (`sim/hal_sim.c`, 1.5 s, the signals a little different every
time), and for the Bluetooth `sim/ble_sim.c`'s neighbourhood (phones,
AirPods, a Mac, a mouse, a watch, thermometers, beacons). Seen there: the sweep and its trail, the blips
appearing as the line reaches them, the six colour sets, WiFi only and
Bluetooth only, the page saving and the face picking it up lit within 10 s,
dimming in the middle of the Bluetooth window (the scan stopped, what was
heard kept), English, German and the pseudo-language.

To measure on the watch, with `/api/status`:

- `face_fps` and `face_busy` at 12 fps and with "smoother": the trail's rows
  are up to the whole height when the line is near vertical and about a
  third when it is horizontal.
- `heap` (internal) with the face on, and **during a WiFi scan** (the
  firmware's scan task and whatever the scan itself takes).
- **The battery:** `%/h` lit with the face on and scans every 2 minutes,
  against the same with "only on waking", and against Lava or Digital lit.
- **Coexistence:** the WiFi and the link with the iPhone (notifications, the
  music) during and after a scan; that the WiFi stays connected through it.
- That opening an app or changing faces in the middle of a WiFi scan is
  instant, and that the next scan does not show the last one's networks.
- That real devices are classified sensibly (iPhones, AirPods, a Mac, a
  Garmin or a Mi Band...), and that the RSSI range (-35 to -90 dBm) fills the
  radar in a real house.

**Development switches** (simulator only; `getenv()` is NULL on the board):
`RADAR_SWEEP=<deg>` sets where the line starts (0 = up, clockwise).

## For the general README

A paragraph:

> **Network radar** (`face.radar`): the time at the centre of a sonar screen
> whose sweep shows the WiFi networks and Bluetooth devices around as blips,
> nearer the centre the stronger the signal, shaped by what they are
> (network, phone, computer, headphones, watch, tag, sensor). It scans only
> with the screen lit and the face in view, once on waking and then every
> few minutes, never continuously and never dimmed. Colours, what it shows
> and how often it looks on its page, `/face_radar`.

The row of the faces' table:

| **Network radar** (`face.radar`) | the time in a sonar that shows the WiFi networks and Bluetooth devices around | Distance is the signal, the shape what the device is; scans only lit, on waking and every few minutes. Colours, sources and interval on its page, `/face_radar`. |
