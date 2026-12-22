# Marejada

Jet ski races in real 3D: an ocean that moves the skis, islands, a harbour and
a fjord, boats, docks, ramps, wakes and spray. Everything on the screen is
polygons drawn by the watch, with a depth buffer, textures, light and fog; the
ESP32-S3 has no 3D hardware, so the engine is this app's own and it runs on
both cores.

| | | |
|---|---|---|
| <img src="../../docs/img/app-marejada-race.png" width="200"><br>The Reef: shallow water over sand, palms, huts. | <img src="../../docs/img/app-marejada-fjord.png" width="200"><br>The Fjord: snow, pines and ice in the water. | <img src="../../docs/img/app-marejada-harbour.png" width="200"><br>The Harbour: cranes, containers, a freighter. |
| <img src="../../docs/img/app-marejada-sunset.png" width="200"><br>Sunset, with the sea picking up. | <img src="../../docs/img/app-marejada-board.png" width="200"><br>On board. | <img src="../../docs/img/app-marejada-boat.png" width="200"><br>The speedboat. |
| <img src="../../docs/img/app-marejada-menu.png" width="200"><br>The menu, with a race going on behind it. | <img src="../../docs/img/app-marejada-garage.png" width="200"><br>The garage. | <img src="../../docs/img/app-marejada-night.png" width="200"><br>The Reef at night. |

## Playing

- **Tilt** the watch to steer, held upright, flat or anything in between: the
  centre is taken during the countdown from the way you hold it, and
  **Centre** in the pause takes it again. Three responses in Settings. With
  *Steering: Touch* a finger on the lower left does it instead: where it
  lands is the centre.
- **The throttle** is open by itself; Settings gives it a button, bottom
  right. **Brake** is bottom left: braking before a bend tightens it.
- **Turbo**: a tap opens it, another shuts it. Buoys and jumps fill it.
- **Buoys**: keep the red ones on your left and the yellow ones on your
  right. The arrow over the next one points to the side it is passed by. A
  missed buoy leaves the engine weak for a moment.
- A tap on the **map** changes the camera (near, far, on board); the **top
  left** pauses, and so does the side button.

| Mode | |
| --- | --- |
| Race | six skis, one to three laps |
| Relay | four teams of two riders and three legs of a lap: when you cross the line your team mate leaves and you go with them, on another ski |
| Checkpoints | alone against a clock that every buoy winds up; the record is how many buoys |
| Time trial | alone; your best time comes back as a ghost |
| Free ride | no clock and no rivals |
| Two watches | against the paired watch |

Three places, each also in reverse, under four skies (day, sunset, overcast,
night) and on four seas, from calm to wild. Three skis and a speedboat with
their own speed, pull and grip; twelve colours for the ski, its trim, the suit
and the helmet, and a number. Records, colours and settings are kept.

## Two watches

**It has not been tried on two watches**: there was only one at hand. What has
been tried is everything but the radio: `tools/net_test.c` runs both ends of
the protocol through a channel that loses, delays, repeats and shuffles (1200
sessions, up to 60 % lost and 300 ms late, with one side leaving, going silent
or coming late), and `tools/link_sim.sh` runs two whole games against each
other. With half the messages lost and 200 ms of delay each one sees the other
1.2 m from where it is on average.

Pair the watches first in Settings → Link; then open *Two watches* on both.
The lower MAC is the host and its place, sky, sea and laps are the ones raced.
Each watch moves its own ski and hears of the other's 15 times a second; in
between it carries on along its last speed. The two skis bump.

## How it is built

| File | What |
| --- | --- |
| `mj_ras.c` | the rasteriser: bands of 16 rows, 16-bit depth, shaded, textured and water triangles, sprites and puffs |
| `mj_sea.c` | the ocean: the waves, the square of simulated water, the mesh, its light |
| `mj_view.c` | the sky, the sun and the camera |
| `mj_world.c` | a place: its land by squares with four levels of detail, plants, things, shadows of the horizon on the water |
| `mj_model.c` | the models: loading, posing the rider, light |
| `mj_game.c` | the physics, the course, the rivals, the modes, the ghost |
| `mj_scene.c`, `mj_fx.c` | the cameras, a frame's list of things; the spray |
| `mj_hud.c` | what is written over the race, inside the frame |
| `mj_net.c`, `mj_link.c` | the protocol, and the protocol on the HAL's link |
| `mj_audio.c` | the engine, the water, the wind and the effects, synthesised |
| `mj_pak.c`, `mj_mem.c` | the pack of art; memory |
| `marejada.c`, `mj_ui.c` | the app: the two cores, the states; the panels |

### Two cores, one frame

LVGL lives on core 1 and only LVGL's core may talk to the panel. The app's
worker, on core 0, moves the race and builds frames: vertices already on the
screen and triangles sorted into bands of 16 rows, in one of two slots. From
there both cores take bands from one atomic counter and draw them, each with
its own depth strip, into one of three strips of colour in internal RAM. Core
1 sends them in order: it brings each one to the screen's size, writes the
race's numbers over it and gives it to the panel's DMA. There is no frame
buffer. What is under the pause and the results is the last frame drawn once
more.

The race is drawn at half the width and half the height, 184 × 224, and what
is between is the mean of its neighbours; the numbers over it, the menu's
picture in height and all the panels are at full size.

The counter has to be in internal RAM: the S3's compare-and-swap does not work
on PSRAM.

### What it takes

Measured on the watch, ten seconds from the start of each, the pilot riding,
in frames a second:

| | Reef | Harbour | Fjord |
|---|---|---|---|
| Race, six skis | 16.6 | 15.9 | 15.9 |
| Race, in the speedboat | 17.0 | 16.1 | 16.5 |
| Relay | 17.4 | 16.9 | 16.3 |
| Checkpoints | 20.0 | 19.0 | 18.9 |
| Time trial | 20.1 | 19.0 | 18.9 |
| Free ride | 20.5 | 19.2 | 19.0 |

A frame of the race at the Harbour, in milliseconds. Core 0: the race 4.3,
the sea's tables 4.3, the wakes 2.1, the land 3.1, docks, boats and buoys 7.6,
the sea's mesh 6.9, the skis 12.6, drawing bands 11.2, waiting 9.0. Core 1:
drawing bands 28.3, widening 5.5, the numbers 5.0, the panel 17.4, LVGL and
waiting 4.9.

Memory: PSRAM goes from 6.8 MB free to between 1.5 and 2.1 MB, by place.
Internal RAM goes from 139 KB free to 51 KB, and is all back on closing.

What those numbers taught, for the next one: arithmetic is cheap and memory
is not. One read that misses the cache costs 110 to 240 cycles, and the cache
is 32 KB for both cores. The first version drew every pixel into frame buffers
in PSRAM and rode at 8 frames a second; most of what doubled it was reading
fewer places, not computing less. At the full height and with every model
in full, the same version gave 10.8 frames a second where this one gave 14.3.

### The water

- **The waves are a spectrum**, not a sum of a few sines: `tools/gen/sea.py`
  makes a looping ocean with its slopes and its foam, and the watch plays it
  at two scales. The same height moves the mesh, floats the hulls and rocks
  the buoys, so nothing slides over the sea.
- **32 × 32 m around the player are simulated** (the wave equation, cells of
  half a metre; the foam lasts over 64 × 64): a hull pushes the water down,
  and what spreads, crosses and bounces is the wake. Riding across somebody else's wake throws you.
- **One number a pixel**: the angle between the eye's ray and the surface. It
  says how much the water reflects and which part of the sky, so a table per
  distance turns it into a colour, with the sun's path in it, and two scales
  of ripples only add to it. Where the water is shallow the table is another.
- What stands over the horizon is reflected as a dark band, by column.

### The places

`tools/gen/world.py` raises the land, lays the course round it, plants it and
paints it; `tools/blender/` models the skis, the rider, the plants and 26
things from code. `tools/gen/build.py` packs it all into
`assets/marejada.pak` (5.4 MB, LZ4), which goes to `/sdcard/apps/` next to
`marejada.so`; the app does not run without it.

```bash
python3 tools/gen/build.py
```

## Working on it

The engine and the race know nothing of LVGL nor of the watch:

```bash
tools/bench.sh race 0 0 0 0.2 0 0 20 /tmp/a.ppm
```

draws the frame at 20 s of a race (place, mode, sky, sea, camera, reversed,
seconds); `ALL=1 DRAW=1` draws every frame on the way and `ASAN=1` checks them.

```bash
tools/sim.sh 2 0 1 0 0.3
```

runs a whole race without drawing and says how it went. In the simulator
`MJ_GO="mode place sky sea laps reversed"` goes straight into a race and
`MJ_AUTO=1` lets the pilot ride; the rest is over `sim_go()` in `marejada.c`.

On the watch, `apps/marejada_dev.txt` on the card with
`bench [sSECONDS] [nSTAGES] [dDETAIL%] [full]` makes the app ride by itself, 30 s
of each place, first with rivals and then alone (`n18`: every mode and the
speedboat; `full`: at the whole height), and write what every part of a frame
took to `apps/marejada_stats.txt`. Every race writes that line in the log.
