# Gecko, the watchface

The gecko of the Gecko game ([apps/gecko](../../apps/gecko/README.md)) lives
on the watch's glass, around the time. Row S of the November 2026 batch.

<img src="../../docs/img/face-gecko.png" width="220" alt="The gecko going for a fly, over the time">
<img src="../../docs/img/face-gecko-noche.png" width="220" alt="Asleep at night">
<img src="../../docs/img/face-gecko-tenue.png" width="220" alt="Dimmed: a faint silhouette and the time">

<img src="../../docs/img/face-gecko-poses.png" width="760" alt="Walking, still, blinking, licking its eye, catching the fly, happy, asleep, clinging">

<img src="../../docs/img/face-gecko-pieles.png" width="760" alt="The four skins: day gecko, crested, tokay, leopard">

## What it does

| | |
| --- | --- |
| **It walks** | about the screen, to a place it picks, turned in real time to where it goes, with its shadow offset on the dial under the glass (the light is the renders': from the top left). It does not settle on the time: the places it picks are off it, and if it stands on it for 3 s it walks off. |
| **Still** | it breathes, blinks every 2.5 to 6 s, and now and then (three times in ten) licks its eye before walking on. |
| **Tilt the watch** | past ~46 degrees for half a second and it walks down to the low edge; past ~64 it slides there, its head turning up the glass. At the edge it clings, flattened, toes spread, and stays while the watch is tilted; under ~33 degrees it lets go. Tilted sideways it goes to the side or the corner that is low. |
| **A tap** | lets a fly go where the finger was. It buzzes about for a second or two and lands; the gecko goes for it (faster than its walk), waits facing it while it is still in the air, turns to it, and catches it with its tongue (the fly is gone at the tongue's longest). Then it is happy for 2.6 s. A fly nobody comes for leaves after 15 s. One fly at a time. |
| **At night** | (23:00 to 07:00, like the Pet) it walks to its corner under the date and sleeps curled up. A fly wakes it; after the catch it goes back to bed. |
| **Dimmed** | black, the time and the date in grey, and the gecko as a faint silhouette with a brighter edge, made from the frames' alpha. Nothing moves. At night it is the sleeping one, in its corner; by day, if it was on the time, it is put in its corner too. |
| **A tap on the time** | goes to the next skin (leopard, day gecko, crested, tokay), whose name shows above the time for 2.5 s. The skin is kept in `face_gecko.cfg` beside the face. |
| **Its page** | `<watch>.local/face_gecko` chooses the skin too and writes the same file; the face reads it again when the screen lights. |

**Not the long press**, which the batch's brief suggested for the skin:
[FACE-GUIDE.md](../../docs/FACE-GUIDE.md) asks every face to leave it alone,
because it is what opens the picker, and a face that took it (the
Kaleidoscope did once) was hard to leave. The skin goes on a tap on the time,
as the Pet's animal and the Landscape's place do.

No sound: the fly's buzz is its wings and its zig-zag. `aos_hal_beep()` is
there, but a watchface that makes noise on a tap is a surprise no other face
makes; it is one line if Charlie wants it.

## The pack, inside the module

The frames are renders made in Blender by the Gecko game's session
(`apps/gecko/tools/blender/face_renders.py`), packed into
`apps/gecko/assets/face_gecko.pak`, 147 KB: 30 frames of the gecko in 7 poses
on a 128 x 128 canvas with the pivot at its centre, and 4 of the fly at 24 x
24. Its format is in [apps/gecko/README.md](../../apps/gecko/README.md), "The
watchface's pack". A gecko pixel is a region id and a light, not a colour, so
a skin is a row of 16 colours: the four of the pack cost nothing.

A face is installed as `face_<x>.so` and `face_<x>.html` and nothing else:
the card's `/faces` copies only those into the flash, and so does the Store.
So the pack rides **inside the .so**, as a constant array:

```bash
python3 faces/face_gecko/tools/gen_pack.py          # main/gecko_pack.h from the .pak
python3 faces/face_gecko/tools/gen_pack.py --check  # says if the header is stale
./tools/build_apps.sh face_gecko
```

The header is generated but committed: the build needs nothing but the
compiler. If the game's session renders the pack again, run `gen_pack.py`.

What this costs, and why it is still the way:

- **The .so is 168 KB** (the other faces are 10 to 25 KB). Of it, 15.7 KB is
  `.text`, the only part that goes to the scarce executable memory; the
  pack is 151 KB of `.rodata`, which the loader puts in PSRAM with the rest
  of the data (`aos_dynapp.c`, `__wrap_esp_elf_malloc`). In the flash it
  is 168 KB of the shared 5 MB, and the watch installs no face that would
  leave less than 512 KB free.
- **Mounting reads 168 KB from SPIFFS** every time the face comes up (after
  every app, the face is suspended and mounted again), and decompresses 34
  frames (387 KB out of LZ4, not measured on the board). SPIFFS is slow: this
  is the number to look at on the watch (the log's `face face.gecko opened
  from ... in N ms`).
- The ways round it all touch the firmware: a face's own folder of files, or
  the card's `/faces` copying a `face_<x>.pak` too. Neither was asked for. If
  the mount turns out slow, the cheap step inside the module is to
  decompress a pose only when it is first used.

## How it draws

Not with `face_common.h`'s half resolution: the gecko is a 128 px sprite and
halving it would blur the spots and the toes. Everything is at 368 x 448:

- `bg` is the dial: a dark green glass, lighter in the middle and dithered so
  RGB565 does not band, twelve marks, the time (`aos_font_huge` x 2.05) and the
  date. It is made again only when the text changes.
- `big` is the canvas' buffer, always current. A frame copies from `bg` the
  rectangles the gecko and the fly were in and are going to, draws the shadow
  (the frame's alpha, offset 7, 9 px, darkening up to 59 %), the fly's shadow,
  the gecko and the fly there, and shows those rows.
- The gecko is turned by sampling: every pixel of its box asks the frame
  where it falls (the inverse turn, 16.16 fixed point) and mixes the four
  texels round it by their alpha, premultiplied. The frames are decompressed
  with a transparent border of one texel, so the four never need a bounds
  check. The colour comes from a 16 x 256 table (region, light) to RGB565,
  rebuilt when the skin changes.
- The rows go straight to the panel when nothing is over the face, a strip
  of 20 whole rows at a time in two PSRAM buffers; otherwise LVGL draws them
  from `big`.
- **What draws when**: walking, chasing, sliding, every frame (20 a second,
  `frame_ms` 50); standing, only when its breath changes frame (every 260
  ms); asleep, every 1.4 s; a fly, its own small box. A frame where nothing
  changed draws nothing.

PSRAM while it is up: 330 KB `bg`, 330 KB `big`, 396 KB of frames, 29 KB of
strips, 8 KB of table, plus the module's 151 KB of pack: about 1.25 MB. No
internal RAM is asked for.

## Trying it in the simulator

```bash
cd sim && cmake --build build -j8
AOS_SIM_FACE=face.gecko ./build/amoledos_sim
```

| To try | How |
| --- | --- |
| the fly | a click anywhere off the time |
| a skin | a click on the time |
| the tilt | `i` three times (in the hand), then the mouse; or `AOS_SIM_KEYS="pose:3,tilt:0x0"` (standing: it slides down), `tilt:0x-0.22` (~40 degrees: it walks down) |
| dimmed | `a` |
| night | `GECKO_HORA=2` |
| what it is doing | `GECKO_LOG=1` prints every change of state: `[gecko] 4.6 s: chase -> catch at 242,126 tilt 0.07` |
| a pose, held | `GECKO_DEMO=lick:2` (any pose, any frame: `walk`, `idle`, `catch`, `happy`, `sleep`, `cling`, `lick`); `GECKO_DEMO=lick`, `happy`, `catch`, `sleep`, `walk` start it doing that |
| a place | `GECKO_AT=268,370,15` (x, y, degrees) |

`getenv()` is always NULL on the watch: these cost nothing there.

What was checked in the simulator (2026-11-29): the walk, the idle with its
blink, the lick, the fly from the tap to the catch and the happy dance, the
walk down at ~40 degrees, the slide when standing, the cling at the bottom
edge and in the bottom-left corner and letting go when flat, the night (bed,
woken by a fly, back to bed), the dimmed look by day and by night, the four
skins and their names in Spanish and German, the page saving the skin, and
the picker going in and out of the face eight times. All of it again under
AddressSanitizer, clean.

## To measure on the watch

Not installed by this session: the watch is one, and installing is asked for.

```bash
./tools/install_apps.sh <watch>.local face_gecko
curl -s http://<watch>.local/api/status | grep -o '"face[^,]*,"face_fps[^}]*'
```

- `face_fps` and `face_busy`: walking (the worst: a ~160 x 160 box turned and
  shaded every frame, then ~160 whole rows pushed), standing, asleep, and
  with a fly. 20 fps is the ask; if walking is busy over ~60 %, `frame_ms`
  can go to 66.
- The internal heap (`/api/status` "heap") with the face up, against another
  face: it should be the same, nothing here is internal.
- How long the mount takes (`/registro`: `face face.gecko opened from
  /spiffs/faces/face_gecko.so in N ms`), and coming back from an app.
- The tilt thresholds on the wrist: looking at the watch must not send the
  gecko to the edge. They are `TILT_WALK`, `TILT_SLIDE` and `TILT_FREE`.
- That the gecko's size reads well on the wrist (1:1 with the renders,
  115 px nose to tail).

## Files

```
faces/face_gecko/
  main/face_gecko.c      the face
  main/gecko_pack.h      the pack as an array (generated, committed)
  tools/gen_pack.py      makes it from apps/gecko/assets/face_gecko.pak
  web/face_gecko.html    its page: the skin
```

Its strings (the four skins' names) are in `sim/sim_fs/lang/{en,de}/face.gecko.lang`,
written by hand; its name, Gecko, is the same in the three languages.
