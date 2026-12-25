# Mila Kart

Kart races in 3D with Mila the cat and her friends, on four circuits set in
the worlds of our other games. The road, the karts, the land and the drivers
are polygons with textures, drawn by the watch in software; every model,
texture and circuit is made by code when the race starts, so the app is one
file and needs nothing on the card.

It is a port of P4OS's Mila Kart (640 × 360, on another chip), made over for
a tall screen of 368 × 448.

| | | |
|---|---|---|
| <img src="../../docs/img/app-milakart.png" width="200"><br>The Bay: the pirates' bridge. | <img src="../../docs/img/app-milakart-rust.png" width="200"><br>Rust: the red desert, with low gravity. | <img src="../../docs/img/app-milakart-scrapyard.png" width="200"><br>The Scrapyard at sunset, in the middle of a drift. |
| <img src="../../docs/img/app-milakart-garden.png" width="200"><br>Mila's Garden, at night. | <img src="../../docs/img/app-milakart-tunnel.png" width="200"><br>The Bay's tunnel. | <img src="../../docs/img/app-milakart-podium.png" width="200"><br>The podium. |
| <img src="../../docs/img/app-milakart-menu.png" width="200"><br>The menu. | <img src="../../docs/img/app-milakart-drivers.png" width="200"><br>Who drives. | <img src="../../docs/img/app-milakart-result.png" width="200"><br>A race of the cup. |

## Playing

- **Tilt** the watch like a wheel, held upright, flat or in between: the
  centre is taken during the countdown from the way you hold it, and *Centre
  and resume* in the pause takes it again. Three responses in Settings. With
  *Steering: Touch* a finger on the lower left does it: where it lands is the
  centre, and pulling it down brakes.
- **The kart goes by itself.** The orange button, bottom right, **drifts**:
  held through a bend it heats the tyres (the bar at the foot), and on letting
  go it pushes. The small one in the middle **brakes**. Two fingers at once
  work.
- **Capsules** on the road give a thing, used with the button on the left: a
  ball of yarn that tangles whoever is ahead (braking, it goes backwards), a
  tin of tuna that speeds you up, hairballs to leave behind, and a cardboard
  box that takes one blow for you.
- The **pause** is top right, and so is the side button.

| Mode | |
| --- | --- |
| Cup | the four circuits in a row, with points and a podium; easy, normal or hard, each with its own cup |
| Race | one circuit, three rivals |
| Time trial | alone, with no capsules; your best run races beside you |
| Two watches | against the paired watch, and two rivals |
| Watch | the watch drives everybody |

Five drivers with their own speed, pull, turning, grip off the road and
weight: Mila, the gecko, Zyx, Chatarra and Tommy. Records, cups, the best run
of each circuit and the settings are kept.

## Two watches

**It has not been tried on two watches.** What has been tried is everything
but the radio: `tools/net_test.c` runs both ends of the protocol through a
channel that loses, delays, repeats and shuffles (1200 sessions, up to 60 %
lost and 300 ms late, with one side leaving, going silent or coming late),
`tools/link_sim.sh` runs two whole games against each other, and two
simulators have raced. With 10 % lost and 40 ms of delay each one sees the
other 0.1 m from where it is on average; with half lost and 200 ms, 1.8 m.
Both show the same places and times.

Pair the watches first in Settings → Link; then open *Two watches* on both.
The lower MAC is the host: its circuit and difficulty are the ones raced and
it moves the two rivals. Each watch moves its own kart, says so 15 times a
second and is the only one to say it was hit. Pausing stops only your own
kart. If one leaves, the other's watch drives the abandoned kart and the race
goes on. The table waits for the other to arrive, 45 s at the most.

## How it is built

| File | What |
| --- | --- |
| `kt_render.c` | the 3D: a frame's list of things, vertices, triangles by bands, depth, textures, sky, flat things, discs |
| `kt_tex.c`, `kt_theme.c` | the textures and the colours; the four worlds |
| `kt_track.c`, `kt_world.c` | the circuit; the land, its levels of detail, plants, props, tunnels, bridges |
| `kt_seen.c` | what can be seen from each stretch, worked out beforehand by `tools/seen.c` |
| `kt_mesh.c`, `kt_models.c` | building shapes by code; the drivers, the karts, the props |
| `kt_game.c` | the physics, the rivals, the capsules, the places, the ghost, the camera |
| `kt_hud.c`, `kt_text.c` | the instruments and the words over the race |
| `kt_net.c`, `kt_link.c` | the protocol, and the protocol on the HAL's link |
| `kt_snd.c`, `kt_save.c`, `kt_mem.c` | the sound, synthesised; what is kept; memory |
| `milakart.c`, `kt_menu.c` | the app: the two cores, the states, the controls; the panels |

### Two cores, one frame

As in Marejada: the app's worker, on core 0, moves the race and works out the
triangles of a frame into one of two slots; both cores take bands of 16 rows
from one atomic counter and draw them, each with its own depth strip; LVGL's
core brings each band to the screen's size, writes the instruments over it at
full size and gives it to the panel's DMA. There is no frame buffer. The race
is drawn at 184 × 224 and what is between is the mean of its neighbours. The
strips, the depth and the counter are in internal RAM (the S3's
compare-and-swap does not work on PSRAM); everything else is in PSRAM.

A finger is read by the app itself from `aos_touch_points()`, two of them.

### What it takes

Measured on the watch (v2, 2026-12-24), driving by itself for 30 s in each
circuit, with the sound at zero:

| Circuit | Frames a second | Triangles a frame | Least internal RAM free | Least PSRAM free |
| --- | --- | --- | --- | --- |
| 1 | 19.3 | 2449 | 71 KB | 2.55 MB |
| 2 | 20.4 | 2052 | 71 KB | 2.26 MB |
| 3 | 19.0 | 2375 | 71 KB | 1.91 MB |
| 4 | 18.7 | 2358 | 71 KB | 2.25 MB |

No triangle was dropped. With the app closed there are 143 KB of internal RAM
free, and they are all back when it closes. The first circuit takes 4.0 s to
make. The longest part of a frame is its geometry, 17 to 21 ms on core 0;
sending it to the panel takes 16.

Played on the watch too, tilting it, with no errors and never under 70 KB of
internal RAM. **Not tried yet:** the race between two watches.

`apps/milakart_dev.txt` on the card with the word `bench` makes the app drive by itself, 30 s of each circuit, and write to
`apps/milakart_stats.txt`: frames a second, what each part of a frame
took on each core, and the least internal RAM and PSRAM there was. Every race
writes that line in the log when it ends, is paused or is left; the time
paused does not count.

### What stayed in P4OS

The split screen (here it is the other watch), gamepads and keyboards, and
the choice of picture quality.

## Working on it

The engine and the race know nothing of LVGL nor of the watch:

```bash
tools/bench.sh /tmp/pictures
```

drives the four circuits, says how full the engine's lists get against their
caps and leaves pictures. `SAN=address,undefined` checks it, and
`tools/link_sim.sh`, on the way. After any change to the land, the circuits,
the props or the levels of detail, `tools/seen.sh` writes `kt_seen.c` again;
`tools/seen.sh --check` says if it is still good (if it is not, the watch
works it out by itself, and is slower to start).

In the simulator `MK_GO="mode circuit"` goes straight into a race,
`MK_PILOT=1` lets the pilot drive and `MK_SPEED=n` runs it n times faster;
the rest is over `sim_go()` in `milakart.c`.
