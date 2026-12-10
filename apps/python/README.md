# Python

MicroPython 1.29 in one `.so`. The watch **runs** scripts; they are
**written in the portal**, on the app's own page, `/python`. A script that
prints shows its output on the watch as a terminal would; one that reaches
for the `aos` module draws on the whole screen with Lua's module
(`docs/LUA.md`), so a script goes from one language to the other with little
more than its syntax. Every `.py` in `/sdcard/python/apps` is in the app's
list and, after a restart, an app of its own in the launcher. A mistake is a
traceback, never a reboot.

| | | |
|---|---|---|
| <img src="../../docs/img/app-python.png" width="200"><br>The app: the scripts on the card, read every time the list is shown, and where to write them. | <img src="../../docs/img/app-python-salida.png" width="200"><br>A script that prints: its output in JetBrains Mono, and when it ends ↻ (again) and ✕ (back to the list). While it runs the bar is one red ■. | <img src="../../docs/img/app-python-error.png" width="200"><br>A mistake is the traceback in red, with the file and the line, under what the script printed before it. |
| <img src="../../docs/img/app-python-pelotas.png" width="200"><br>A script that draws: `pelotas.py` is Lua's `pelota.lua` line for line, the same `init`, `tick`, `draw`, `touch` and the same `aos` calls. 84 of 224 rows go to the panel. | <img src="../../docs/img/app-python-reloj.png" width="200"><br>`reloj.py`, a loop of its own around `aos.frame()`, run from its own entry in the launcher. | <img src="../../docs/img/portal-python.png" width="200"><br>The portal's page: the scripts, an editor that indents as Python wants, *Save and run on the watch*, and what the watch printed. |

```bash
# in the simulator (sim_fs is the fake card; the samples are written to
# sim_fs/python/apps the first time)
cd sim && cmake -B build && cmake --build build -j8
AOS_SIM_VIEW=aos.python ./build/amoledos_sim                    # the list
PY_RUN=primos.py AOS_SIM_VIEW=aos.python ./build/amoledos_sim   # straight into a script
AOS_SIM_VIEW=py.pelotas ./build/amoledos_sim                    # a script's own app

# the page, against the same sim_fs
python3 tools/portal_dev_server.py --port 8093                  # http://localhost:8093/python

# the .so for the card, and its page
tools/build_apps.sh python                    # apps/python/build/python.so
```

`PY_RUN` is a switch for the simulator, as Lua's `LUA_RUN`: on the watch
`getenv` is NULL, so it travels in the same binary and costs nothing.

MicroPython itself is in `main/upy/`, written by `tools/gen_upy.sh` from the
release tarball (checked by its hash) with this app's `main/mpconfigport.h`;
`main/upy/VENDOR.md` says what the script changes. It is committed, like
Lua's tree: the CI needs no download. Run the script again after changing
`mpconfigport.h` or a `main/mod_*.c` with new names. The output's font is
JetBrains Mono (SIL OFL 1.1), written into `main/py_mono_16.c` by
`tools/gen_font.py`; the samples are carried as `main/py_samples.c`, written
by `tools/gen_samples.py`.

## Where it comes from

P4OS's `apps/python` (MicroPython 1.29 on the ESP32-P4), with what the S3,
this screen and this watch change:

- **No console and no keyboard on the watch**: writing code with a finger
  on 368 px is not how anyone wants to write it. The watch lists and runs;
  the portal edits (Charlie's decision, 2026-12-09).
- **Floats are single precision** (`MICROPY_FLOAT_IMPL_FLOAT`, as
  MicroPython's own ESP32 port). The S3's FPU has no doubles: every double
  operation is a libgcc call the firmware does not lend, and slow. The maths
  is MicroPython's float libm, inside the `.so`. `math.pi` is `3.1415928`.
- **Files are `FILE*`**: the firmware lends `fopen()` and its family, not
  `open()`/`read()`, so `main/mod_card.c` has a file type of its own instead
  of VfsPosix's, with an 8 KB buffer per open file (newlib's `FILE` has none
  on this build: a `readline()` would be one card access per byte).
- **The interpreter runs on the HAL's worker** (`aos_hal_worker_start_on`),
  not a thread of its own: core 0, priority 3, below LVGL's 4, with a
  millisecond off the core every 50 ms. `docs/APP-GUIDE.md` says why (the
  Cameras app froze the interface from core 0 at priority 5).
- **The canvas is Lua's**, 184x224 at x2, pushed to the panel in bands of
  rows with `aos_hal_display_blit()` as Lua's app does, instead of P4OS's
  retro canvas.
- **Not here** (P4OS has them): the network (`socket`, `requests`, `mip`:
  the watch's TCP is for a worker and has no TLS, and it is a branch of its
  own), `input()` (no keyboard: it raises `EOFError`), `os.statvfs()`, a USB
  gamepad in `aos`.

## On the watch

**The list** (`aos.python`) shows every `.py` of `python/apps`, by its
`# @name` and its file, read from the card each time it is shown: a script
saved from the portal is there at once. A tap runs it.

**Running a script** opens one view, the same from the list and from a
script's own entry in the launcher (`py.<name>`):

- While the script only prints, the view is its **output**: 35 columns of
  JetBrains Mono 16, the last 600 lines kept, a traceback in red. Below it,
  above y 390 where the touch stops reading, one bar: **■** stops the script
  while it runs (`KeyboardInterrupt`, also inside `time.sleep()`), and when
  it has ended **↻** runs it again and **✕** goes back to the list (or out
  of a launcher entry). The strip below says the file, how long it ran and
  its heap, in numbers.
- From the moment the script reaches for `aos`, the view is its **canvas**,
  the whole screen. An error shows over the last picture with the traceback
  (a tap runs it again). The side button or the back swipe go back; a script
  that defines `gesture()` takes every drag, so the swipe is off and the
  side button is the way out, as in Lua.

The buttons are signs and not words: a script's own app is `py.<name>`, and
the runtime loads no catalogue for that id. The messages of the view's own
are MicroPython's English, like the tracebacks (`OSError: no card`,
`MemoryError`...).

`sys.exit()` ends a script as ✕ does. While the view is open it watches the
script's file and runs it again when it changes, so saving in the portal is
the whole step.

## The portal's page (`web/python.html`)

Served by the watch at `/python` once `python.html` is next to `python.so`
in `/sdcard/apps` (`install_apps.sh` puts it there). It needs no firmware:
the generic file API with `dir=sd/python/apps` is all of it.

- **The scripts**, each with *Edit* and *▶ Run*; *New script*; *Upload .py*
  (several at once).
- **The editor**: Tab and Shift+Tab indent four spaces, Enter keeps the
  indentation and adds four after a colon, ⌘S / Ctrl+S saves, ⌘↩ / Ctrl+Enter
  saves and runs. The name field renames (save under the new name, delete
  the old: the API has no rename). Names are letters, digits, `-` and `_`,
  up to 33 before `.py`, so `py.<name>` fits the loader's 40-byte id.
- **Run on the watch**: the page writes the script's name to
  `python/apps/_correr.txt` and opens `aos.python` (`/api/accion`, the
  portal's own "open on the watch"). The app looks for that file when it
  opens and once a second while it is in front, deletes it and runs the
  script, so it works for a script saved a moment ago, which has no
  launcher entry until a restart.
- **What the watch said**: the app writes `python/apps/_estado.txt` when a
  script starts, every two seconds while its output grows, and when it ends:
  the file on the first line, `running`, `ended` or `error` on the second,
  then the last 2 KB it printed with the traceback between the bytes 0x01
  and 0x02. The page reads it every three seconds while it is in view and
  paints the traceback red.
- Texts in es/en/de, in the page (`TR`), following the watch's language.

## Files

The card is `/` (a VFS of the app's own, `main/mod_card.c`) and the current
directory starts at `/python`: `open()`, `os.listdir()`, `os.mkdir()`,
`os.remove()`, `os.rename()`, `os.stat()`, `os.chdir()` and `import` work as
on any MicroPython board. `sys.path` is `['', '/python/lib']`. Precompiled
`.mpy` files load (bytecode, made with `mpy-cross` 1.29).

The card's FAT commits what was written when the file closes. `with
open(...)` closes it; a file left to the collector (`open('f',
'w').write(...)`) is closed after the line that opened it. `f.flush()`
commits too.

Also there: `json`, `re`, `math`/`cmath`, `random`, `time` (with the
system's clock: `time.time()`, `localtime()`), `binascii`, `struct`,
`array`, `collections`, `heapq`, `framebuf`, `gc`, `os.urandom()` (from a
generator seeded by the clocks: not for keys, the firmware lends the app no
hardware generator).

## Scripts that draw

A `.py` in `python/apps` may name itself in its head:

```python
# @name Pelotas Py              the list's and the launcher's name (else the file's)
```

An `.aic` beside it is its icon in the launcher (`python3 tools/aic.py
asm`). One whose name starts with `_` is a module for the others, not a
script. The first time the app finds no `/python/apps` it makes it with the
samples (`scripts/`, carried inside the `.so`); a folder that is there, even
empty, is left alone. The same files go to the card from the release's zip
of scripts.

Two ways to write one that draws, mixed if you like:

```python
import aos                          # functions the view calls, as in Lua
def init(): ...
def tick(dt): ...                   # dt in ms
def draw(): ...
def touch(x, y, ev): ...            # "down", "move", "up"
def gesture(ev, x, y, *a): ...      # "tap", "double", "long", "drag" (dx, dy),
                                    # "release" (vx, vy), "pinchstart",
                                    # "pinch" (scale, dx, dy), "pinchend"
```

```python
import aos                          # a loop of its own
while True:
    aos.clear(0x101820)
    x, y, down = aos.touch()
    aos.disc(x, y, 10, 0xFFD43B)
    aos.frame()                     # shows it, waits for the next frame
```

`touch()` and `gesture()` are called from `aos.frame()` in either style. A
script that draws once and ends leaves its picture on screen.

### The `aos` module

Lua's names, Lua's canvas (184x224, x2 to the screen) and Lua's return
values:

| | |
|---|---|
| `aos.W`, `aos.H` | 184 and 224 |
| `aos.clear(c)` | colours are `0xRRGGBB` |
| `aos.pixel(x, y, c)` | |
| `aos.rect(x, y, w, h, c)` | filled |
| `aos.frame(x, y, w, h, c)` | outline (`aos.box` too) |
| `aos.line(x0, y0, x1, y1, c)` | |
| `aos.disc(cx, cy, r, c)` / `aos.ring(...)` | filled / outline |
| `aos.text(x, y, s, c, scale=1)` | 5x7, upper case, digits and signs (Spanish letters lose their accent); returns the width |
| `aos.shade(x, y, w, h, f)` | darker (f < 0) or lighter, in sixteenths |
| `aos.touch()` | `x, y, down` |
| `aos.fingers()` | `n, id1, x1, y1, id2, x2, y2`: as Lua's, a flat tuple |
| `aos.ms()` | since the script started |
| `aos.beep(hz, ms)` | |
| `aos.background()` | what is drawn becomes the world: each frame starts with it restored where the last one drew |
| `aos.stats()` | `script_ms, screen_ms, frame_ms, rows` of the last frame |

and what Python has besides (from P4OS's module):

| | |
|---|---|
| `aos.round(x, y, w, h, c, cut=2)`, `aos.ellipse(cx, cy, rx, ry, c)` | |
| `aos.textw(s, scale=1)` | the width `aos.text` would take |
| `aos.blit(x, y, w, h, data, key=None)` | RGB565 pixels, 2 bytes each; `key` (0xRRGGBB) is not drawn |
| `aos.frame()` | with no arguments: shows what was drawn, waits for the next frame, calls `touch()`/`gesture()`; returns the ms since the last |
| `aos.events()` | what came with that frame, as tuples (`("down", x, y)`, `("drag", x, y, dx, dy)`...) |
| `aos.fb` | MicroPython's `framebuf.FrameBuffer` over the same canvas; what it draws is not marked, so from then on every frame goes out whole |
| `aos.rgb565(c)` | `0xRRGGBB` as framebuf's colour |

Coordinates may be floats (floored). Only what changed goes to the panel:
every primitive marks its box, the boxes become bands of rows, and the bands
go out with `aos_hal_display_blit()`, Lua's way.

### From Lua to Python

| Lua | Python |
|---|---|
| `function draw() ... end` | `def draw(): ...` |
| `local n = 0` then `n = n + 1` in a function | `n = 0` then `global n; n += 1` |
| `aos.disc(b.x // 1, b.y // 1, ...)` | `aos.disc(b[0], b[1], ...)`: floats are floored |
| `local n, id, x, y = aos.fingers()` | `n, id, x, y = aos.fingers()[:4]` |
| `string.format("%d", n)` | `"%d" % n` |

`scripts/pelotas.py` and `apps/lua/scripts/pelota.lua` are the same program;
read them side by side.

## The samples (`scripts/`, to `/sdcard/python/apps/`)

| File | Shows |
|---|---|
| `primos.py` | A script that only prints: the first 120 primes and how long they took. |
| `hola.py` | The smallest one that draws, Lua's `hola.lua`: only `draw()`, and a disc that breathes. Its `.aic` is its icon. |
| `pelotas.py` | Lua's `pelota.lua` in Python: `init`, `tick`, `draw`, `touch`, a grid frozen with `aos.background()`, and `aos.stats()` on screen. |
| `reloj.py` | A loop of its own with `aos.frame()`: `time.localtime()` in big digits, redrawn when the second changes. |
| `estrellas.py` | `gesture()`: drag to steer the stars, pinch for their speed, double tap to stop. |

## How it runs

- **One interpreter on the HAL's worker** (`main/py_rt.c`): core 0, priority
  3. Every 64 jumps of the bytecode it checks for Stop and every 50 ms gives
  the core away for a millisecond, so a `while True: pass` does not starve
  app_main (which holds the LVGL lock) or the idle task (which feeds the
  watchdog). Tried in the simulator: leaving with that loop running stops it
  and the view closes cleanly.
- **The C stack is the worker's: 20 KB of internal RAM** (the HAL puts a
  worker's stack there). MicroPython checks it 4 KB before the end, so
  infinite recursion is `RuntimeError: maximum recursion depth exceeded`
  and 150 nested parentheses parse.
- **Everything else is PSRAM**: the heap starts at 1 MB and grows in areas as
  a program asks (to 4 MB, leaving the system 1.5 MB of PSRAM); emptied areas
  go back, and all of it when the script's view closes. The output ring
  (32 KB), the output's lines, the canvas and its 368x448 copy, and every
  allocation the app makes go through `heap_caps_malloc(MALLOC_CAP_SPIRAM)`
  (`main/py_mem.h`): plain `malloc` below 1 KB lands in internal RAM on this
  build.
- **The garbage collector spills the register windows** before it scans
  (`main/py_embed.c`): on the S3's windowed ABI the callers' frames live in
  the register file until they overflow, and `setjmp()` saves only the
  current one.
- **One interpreter per script run**: a new one each time a script starts
  (↻, a change of its file, another script), stopped when it ends or the
  view closes. All the apps of `python.so` share the module's copy.
- **A frame** (`main/py_script.c`, `main/mod_aos.c`): the script draws into a
  buffer of its own on the worker; `aos.frame()` hands it to the LVGL task's
  20 ms timer, which pushes what changed to the panel and hands back the
  finger and the events. One word, with acquire and release, says who owns
  what.

Under AddressSanitizer (`docs/internal/HANDOFF-APPS.md`, section 10) the
simulator builds MicroPython itself without it (`aos_upy` in
`sim/CMakeLists.txt`): its collector reads the whole stack on purpose, which
ASan reports as an overflow. The app's own files stay instrumented. Run it
with `ASAN_OPTIONS=use_sigaltstack=0`: macOS's ASan fails its own
`sigaltstack` check when the worker's thread ends.

## Size and symbols

`python.so` is **320 KB**; its code runs from PSRAM through the MMU like
every `.so`'s, so its size costs no internal RAM. `tools/build_apps.sh
python` gives `ok`, **ABI 3, 128 undefined symbols, all of them already in
the firmware's table**: nothing had to be added. `setjmp`/`longjmp` (the
exceptions), `heap_caps_*`, the file calls and the 64-bit helpers were lent
for Lua already; the maths is inside the `.so`.

## What to try on the watch

- **The internal heap** (`/api/status` "heap") with the list open, with a
  script printing, and with one drawing. The estimate is the worker's 20 KB
  stack and its task while a script runs, plus ~100 bytes per open file
  (newlib's `FILE`); nothing with the list alone. Compare with the app
  closed.
- **The page**: `PAGES=1 ./tools/install_apps.sh charlie.local python`, then
  new script, save, *Save and run on the watch* with the app closed, with
  the list open and with another script running; rename; delete; upload.
- **Stop**: ■ and the side button on `while True: pass` and on
  `time.sleep(100)`. The watch must keep answering meanwhile (the worker's
  1 ms every 50 ms), and the watchdog must not fire in a long loop.
- **Speed**: `pelotas.py` and `estrellas.py` (it clears every frame), with
  `aos.stats()` and the internal heap beside the fps; `primos.py`'s time
  against P4OS.
- **Files**: `open('/python/x.txt', 'w')`, a `readline()` loop over a long
  file, `import` of a module in `/python/lib`.
- **Going back and forth**: list → script → ✕ → another script → back, and
  a script's own launcher entry, several times.

Python® is a registered trademark of the Python Software Foundation; this
app uses the name to say what it runs, and is not affiliated with or
endorsed by the PSF. Its icon is the REPL's prompt, `>>>`, and not the
Python logo. MicroPython is Damien George's project, MIT-licensed
(`main/upy/LICENSE`); JetBrains Mono is under the SIL Open Font License 1.1.

## Row for the general README

For the section "Written in Lua, on the watch", after Lua's two rows, or as
a section of its own:

```markdown
| <img src="docs/img/app-python-salida.png" width="200"><br>**Python** — MicroPython 1.29: the watch runs scripts and shows what they print, a traceback in red and never a reboot; ■ stops one, ↻ runs it again. | <img src="docs/img/portal-python.png" width="200"><br>They are written in the portal's own page, `/python`: an editor that indents as Python wants, *Save and run on the watch*, and what the watch printed below it. | <img src="docs/img/app-python-pelotas.png" width="200"><br>A script that uses the `aos` module draws on the whole screen with Lua's module: this is `pelota.lua` line for line. More in [apps/python/README.md](apps/python/README.md). |
```
