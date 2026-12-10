# Python

MicroPython 1.29 in one `.so`: a console with a keyboard of its own made for
a finger on the watch, the card as Python's filesystem, and every `.py` in
`/sdcard/python/apps` an app of its own in the launcher, drawing with an
`aos` module that is Lua's (`docs/LUA.md`), so a script goes from one
language to the other with little more than its syntax. A mistake in a
program is a traceback, never a reboot.

| | | |
|---|---|---|
| <img src="../../docs/img/app-python.png" width="200"><br>The console: what is typed in blue, what comes back in white, a traceback in red. The line being typed sits right above the keys; the strip below y 390, which the touch does not reach, says what the interpreter is doing. | <img src="../../docs/img/app-python-123.png" width="200"><br>The keyboard's second page: digits and every other sign, Tab, and ↑ ↓ for the lines typed before. | <img src="../../docs/img/app-python-palabras.png" width="200"><br>The third: whole words, `print(` `range(` `def` `for` `else:`... one tap each. |
| <img src="../../docs/img/app-python-texto.png" width="200"><br>A tap on the text sends the keyboard away to read with the whole screen; another brings it back. The card is `/`, and `open()`, `os` and `import` work on it. | <img src="../../docs/img/app-python-pelotas.png" width="200"><br>`pelotas.py` is Lua's `pelota.lua` line for line: the same `init`, `tick`, `draw`, `touch` and the same `aos` calls. 85 of 224 rows go to the panel. | <img src="../../docs/img/app-python-reloj.png" width="200"><br>`reloj.py` is a loop of its own around `aos.frame()`, the other way to write an app. |

```bash
# in the simulator (sim_fs is the fake card; the samples are written to
# sim_fs/python/apps the first time)
cd sim && cmake -B build && cmake --build build -j8
AOS_SIM_VIEW=aos.python ./build/amoledos_sim                    # the console
AOS_SIM_VIEW=py.pelotas ./build/amoledos_sim                    # an app
PY_TYPE=$'2**100\nimport math\nmath.pi' AOS_SIM_VIEW=aos.python ./build/amoledos_sim

# the .so for the card
tools/build_apps.sh python                    # apps/python/build/python.so
```

`PY_TYPE` types lines into the console, `PY_KBD_PAGE=123|Py|ABC` opens the
keyboard on that page and `PY_NO_KBD=1` starts with it away: switches for the
simulator's pictures, as Lua's `LUA_RUN`. On the watch `getenv` is NULL, so
they travel in the same binary and cost nothing.

Under AddressSanitizer (`docs/internal/HANDOFF-APPS.md`, section 10) the
simulator builds MicroPython itself without it (`aos_upy` in
`sim/CMakeLists.txt`): its collector reads the whole stack on purpose, which
ASan reports as an overflow. The app's own files stay instrumented. Run it
with `ASAN_OPTIONS=use_sigaltstack=0`: macOS's ASan fails its own
`sigaltstack` check when the worker's thread ends. So, the console with
files, a 1000-entry dict, a traceback and Stop, `pelotas.py` and
`estrellas.py` with taps, drags and a pinch, each closed while running:
clean.

MicroPython itself is in `main/upy/`, written by `tools/gen_upy.sh` from the
release tarball (checked by its hash) with this app's `main/mpconfigport.h`;
`main/upy/VENDOR.md` says what the script changes. It is committed, like
Lua's tree: the CI needs no download. Run the script again after changing
`mpconfigport.h` or a `main/mod_*.c` with new names. The console's font is
JetBrains Mono (SIL OFL 1.1), written into `main/py_mono_{16,20}.c` by
`tools/gen_font.py`; the samples are carried as `main/py_samples.c`, written
by `tools/gen_samples.py`.

## Where it comes from

P4OS's `apps/python` (MicroPython 1.29 on the ESP32-P4), with what the S3
and this screen change:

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
- **The console and its keyboard are new**: P4OS's are for a 720 px screen
  and a keyboard of 12 keys across.
- **The canvas is Lua's**, 184x224 at x2, pushed to the panel in bands of
  rows with `aos_hal_display_blit()` as Lua's app does, instead of P4OS's
  retro canvas.
- **Not here** (P4OS has them): the network (`socket`, `requests`, `mip`:
  the watch's TCP is for a worker and has no TLS, and it is a branch of its
  own), the portal's page, `os.statvfs()`, a USB gamepad in `aos`.

## The console

As on a computer: `def`, `for`, `if`... go on with `...` and an empty line
runs them, the indentation follows (four more after a colon, ⌫ in the
leading spaces takes four), and ↑ ↓ bring back the lines typed before, kept
in `data/python_hist.txt`. `input()` asks the console for a line: while it
waits the keyboard is there whatever was chosen. `help()` and
`help('modules')` speak the interface's language.

The layout, for a finger on 368x448:

| y | | |
|---|---|---|
| 10..118 | the text | JetBrains Mono 16, 35 columns; only the rows in view are drawn, 600 lines kept |
| 122..162 | the line being typed | 20 px; a tap puts the cursor there. Beside it one button: the keyboard (hide/show), ✕ (drop a half-typed block, as Ctrl-C) or ■ (stop what runs) |
| 168..390 | the keyboard | 8 keys across, 42x41 px each, all of it above y 390 |
| 396..440 | the state | text only: the touch does not reach that strip |

**The keyboard** has three pages. *abc* has the signs Python uses most on its
top row, `( ) : . , " ' =`, so a call or a slice needs no page change; the
letters go in alphabetical order (seven columns are not a QWERTY), with ⌫ ↵
and Aa (a capital, one) down the right. *123* has the digits and every other
sign, Tab, ↑ ↓, and the way to *Py*: twenty whole words, one tap each, after
which the keyboard is back on the letters. A key types **when the finger
lifts**, and a bubble above the finger shows which key it is on, so a finger
that landed one key off slides to the right one before lifting. Only ⌫
repeats when held: a finger resting on the glass, in a case held in the hand,
does not type "jjjj".

While a program runs the keyboard steps aside, so what it prints has the
screen, and comes back when it ends. ■ or the side button stops it
(`KeyboardInterrupt`), also inside `time.sleep()` and `input()`.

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

## Apps

Every `.py` in `/sdcard/python/apps` is an entry in the launcher, `py.<name>`
(one whose name starts with `_` is a module for the others, not an app). A
line in its head may name it:

```python
# @name Pelotas Py              the launcher's name (else the file's)
```

An `.aic` beside it is its icon (`python3 tools/aic.py asm`). The first time
the app finds no `/python/apps` it makes it with the samples (`scripts/`,
carried inside the `.so`); a folder that is there, even empty, is left alone,
so deleting a sample is for good. The same files go to the card from the
release's zip of scripts. A new file shows in the launcher after a restart
(the card is scanned at boot, as Lua's).

While an app runs it watches its file and starts again when it changes, so
saving is the whole step. An error shows over the canvas with its line and
the traceback, and goes to `python/apps/_estado.txt` as Lua's goes to
`lua/_estado.txt`; tapping it runs the script again. `sys.exit()` closes the
app. Leaving stops the script, even one that catches `KeyboardInterrupt`.

What an app's view says is a sign (↻) or MicroPython's own English
(`OSError: no card`, `MemoryError`...), like the traceback above it: the
runtime loads a catalogue by app id, and `py.<name>` has none.

Two ways to write one, mixed if you like:

```python
import aos                          # functions the app calls, as in Lua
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
script that defines `gesture()` takes every drag, so the back swipe is off
(the side button still leaves), as in Lua. A script with neither a loop nor
functions draws once and its picture stays.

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
| `hola.py` | The smallest app, Lua's `hola.lua`: only `draw()`, and a disc that breathes. Its `.aic` is its icon. |
| `pelotas.py` | Lua's `pelota.lua` in Python: `init`, `tick`, `draw`, `touch`, a grid frozen with `aos.background()`, and `aos.stats()` on screen. |
| `reloj.py` | A loop of its own with `aos.frame()`: `time.localtime()` in big digits, redrawn when the second changes. |
| `estrellas.py` | `gesture()`: drag to steer the stars, pinch for their speed, double tap to stop. |

## How it runs

- **One interpreter on the HAL's worker** (`main/py_rt.c`): core 0, priority
  3. Every 64 jumps of the bytecode it checks for Stop and every 50 ms gives
  the core away for a millisecond, so a `while True: pass` does not starve
  app_main (which holds the LVGL lock) or the idle task (which feeds the
  watchdog). Tried in the simulator: leaving the console with that loop
  running stops it and the app closes cleanly.
- **The C stack is the worker's: 20 KB of internal RAM** (the HAL puts a
  worker's stack there). MicroPython checks it 4 KB before the end, so
  infinite recursion is `RuntimeError: maximum recursion depth exceeded`
  and 150 nested parentheses parse; the console carries on.
- **Everything else is PSRAM**: the heap starts at 1 MB and grows in areas as
  a program asks (to 4 MB, leaving the system 1.5 MB of PSRAM); emptied areas
  go back, and all of it when the app closes. The output ring (32 KB), the
  console's lines and history, the canvas and its 368x448 copy, and every
  allocation the app makes go through `heap_caps_malloc(MALLOC_CAP_SPIRAM)`
  (`main/py_mem.h`): plain `malloc` below 1 KB lands in internal RAM on this
  build.
- **The garbage collector spills the register windows** before it scans
  (`main/py_embed.c`): on the S3's windowed ABI the callers' frames live in
  the register file until they overflow, and `setjmp()` saves only the
  current one.
- **All the apps of `python.so` share one interpreter** (the loader gives
  them one copy of the module): the app in front has it, and it stops when
  the app closes.
- **An app's frame** (`main/py_script.c`, `main/mod_aos.c`): the script draws
  into a buffer of its own on the worker; `aos.frame()` hands it to the LVGL
  task's 20 ms timer, which pushes what changed to the panel and hands back
  the finger and the events. One word, with acquire and release, says who
  owns what.

## Size and symbols

`python.so` is **344 KB**; its code runs from PSRAM through the MMU like
every `.so`'s, so its size costs no internal RAM. `tools/build_apps.sh
python` gives `ok`, **ABI 3, 149 undefined symbols, all of them already in
the firmware's table**: nothing had to be added. `setjmp`/`longjmp` (the
exceptions), `heap_caps_*`, the file calls and the 64-bit helpers were lent
for Lua already; the maths is inside the `.so`.

## What to try on the watch

- **The internal heap** (`/api/status` "heap") with the console open, idle
  and running a loop, and with an app open. The estimate is the worker's
  20 KB stack and its task, plus ~100 bytes per open file (newlib's `FILE`).
  Nothing else should move: compare with the app closed.
- **Typing**: on the wrist and held in the pocket-watch case. Whether 42x41
  keys are enough with the bubble and the lift-to-type, and whether the top
  row of signs is where the thumb wants it.
- **Stop**: ■ and the side button on `while True: pass`, on
  `time.sleep(100)` and on `input()`. The watch must keep answering
  meanwhile (the worker's 1 ms every 50 ms), and the watchdog must not fire
  in a long loop.
- **Speed**: `pelotas.py` and `estrellas.py` (it clears every frame), with
  `aos.stats()` and the internal heap beside the fps; and `fib(24)` in the
  console against P4OS's 481 ms (single floats do not matter there: it is
  integers).
- **Files**: `open('/python/x.txt', 'w')`, a `readline()` loop over a long
  file, `import` of a module in `/python/lib`.
- **Leaving and coming back** to the console several times, and from the
  console to an app: the interpreter stops and starts again each time.

Python® is a registered trademark of the Python Software Foundation; this
app uses the name to say what it runs, and is not affiliated with or
endorsed by the PSF. Its icon is the REPL's prompt, `>>>`, and not the
Python logo. MicroPython is Damien George's project, MIT-licensed
(`main/upy/LICENSE`); JetBrains Mono is under the SIL Open Font License 1.1.

## Row for the general README

For the section "Written in Lua, on the watch", after Lua's two rows, or as
a section of its own:

```markdown
| <img src="docs/img/app-python.png" width="200"><br>**Python** — MicroPython 1.29 with a console and a keyboard of its own: eight keys across, a bubble over the finger, the signs Python uses most on the top row and a page of whole words. A traceback is red text, never a reboot. | <img src="docs/img/app-python-texto.png" width="200"><br>The card is `/`: `open()`, `os` and `import` as on any MicroPython board. A tap on the text sends the keyboard away to read. | <img src="docs/img/app-python-pelotas.png" width="200"><br>Every `.py` in `python/apps` is an app of the launcher, drawing with Lua's `aos` module: this is `pelota.lua` line for line. More in [apps/python/README.md](apps/python/README.md). |
```
