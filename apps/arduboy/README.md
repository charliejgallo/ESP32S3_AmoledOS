# Arduboy

The little 8-bit console's games from the card, as an app of the card
(`arduboy.so`, id `demo.arduboy`). P4OS's emulator, with its interpreter
rewritten for the ESP32-S3 and its screens made anew for this one: the
128x64 picture two and a half times its size at the top, a cross and A and B
below it for two thumbs.

| A game | The menu | The games | At 2x, with a palette |
|---|---|---|---|
| <img src="../../docs/img/app-arduboy.png" width="160"> | <img src="../../docs/img/app-arduboy-menu.png" width="160"> | <img src="../../docs/img/app-arduboy-lista.png" width="160"> | <img src="../../docs/img/app-arduboy-lasers.png" width="160"> |

*The simulator, with free games: CastleBoy by jlauener (MIT) and Lasers by
OBONO (MIT).*

## The games

**The app brings no games and downloads none.** They are yours, on the card:

```
<card>/arduboy/                       *.hex, *.arduboy: loose, or a folder per game
<card>/arduboy/saves/<game>.eep       its EEPROM (1 KB, as the Arduboy's)
<card>/arduboy/saves/<game>.fxs       its save area in the FX flash
<card>/arduboy/states/<game>.st0      where the game was left, written on the way out
<card>/arduboy/states/<game>.st1      the menu's quick save
```

The folders are made the first time the app opens. Games go in with the
portal's file explorer (`sd/arduboy`), the watch's USB disk mode, or by hand:

```bash
curl -X POST "http://<watch>/api/upload?dir=sd/arduboy&name=game.hex" --data-binary @game.hex
```

- **`.hex`**: the Intel HEX file the Arduino IDE makes. Alone in a folder of
  its own, the folder's name is the game's.
- **`.arduboy`**: the community's package, a zip with an `info.json`; the
  first program in it is played.
- **FX games**: the package's `flashdata` and `flashsave`, or beside a `.hex`
  a `<name>.bin` / `<name>-data.bin` / `fxdata.bin` with `<name>-save.bin` /
  `fxsave.bin`. The data is held in PSRAM while the game is open, so a very
  large one does not fit beside the watch, and the app says so.

On a real Arduboy every game shares one EEPROM; here each has its own.

## Playing

- **The pad.** The cross gives eight directions from the thumb's angle (the
  plain ones are wider than the diagonals; `main/ab_cross.h` undoes the
  panel's mix of two thumbs' heights), and
  the thumb keeps it wherever it slides. A low and B high, as on the Arduboy;
  they are told apart by column only, so a thumb on the seam presses both and
  one that rolls from A to B changes button without lifting. Each finger owns
  what it landed on (`docs/GESTURES.md` has why the column decides). The dot
  between them is the console's RGB LED.
- **The menu**: the side button, the pill under the picture, or a tap on the
  picture. *Seguir*; the quick save (*Guardar*, *Cargar*); the sound; the
  size; the palette; *Reiniciar* (tap twice); *Salir*. The game waits behind.
- **Leaving keeps your place**: *Salir*, or anything else that closes the
  app, writes the EEPROM and where the game was, and opening it again goes on
  from there. The EEPROM is also written every 10 s if the game changed it,
  and loading a state does not bring an old one back: a record stays.
- **The size**: *Grande* is 2.5x (320x160), *Nítido* 2x (256x128). At 2.5x two
  of the game's pixels are five of the watch's: two each and one between them
  that is half of both. Every pixel comes out as wide as the next, so text
  and dithers stay even; seen close, the edges are a little softer.
- **The palette**: OLED, black/white, amber, green, Game Boy, blue,
  paper. Games that draw grey by flickering come out grey.
- **Sound** through the watch's speaker, 16 kHz mono. When the speaker is
  taken the game plays silent.

## How it is put together

| File | What |
|---|---|
| `main/ab_avr.c`, `.h` | the machine: the ATmega32U4 and what the Arduboy hangs on it. Plain C, no watch in it |
| `main/ab_run.c` | the machine in the worker: pacing, sound, saves, picture slots |
| `main/ab_pad.c` | the game's screen: the picture, the pad, the blit |
| `main/ab_files.c`, `main/ab_zip.c` | the card, the packages |
| `main/arduboy.c` | the app: the list, the menu, settings, life cycle |
| `third/tinfl.*` | miniz's inflate, for the packages |
| `tools/` | the machine's tests, on the Mac (below) |

**Two tasks, two cores.** The machine runs in the app's worker on core 0 and
never touches LVGL or the SPI. After each sixtieth of a second it copies the
display's RAM (1 KB, one bit a pixel) into one of three slots; LVGL's task,
on core 1, turns the newest into pixels and blits it. A picture equal to the
one before is not drawn. With the sound on the speaker's ring is the clock,
with it off the millisecond clock is. A machine that cannot keep up runs
slow: nothing of an Arduboy's step can be skipped.

**The interpreter** is the hard part. An Arduboy runs up to 16 million
instructions a second; the S3 has 240 million cycles, no fast indirect call,
and one 16 KB instruction cache for both cores, with the app's code in PSRAM.
What P4OS had already (the program decoded once, lazy flags, peripherals
that only wake at their next event) stays. What is new:

- **four bytes an entry** in the decoded table, not eight: the 32 KB program
  takes 64 KB of PSRAM, and a data cache line holds eight instructions;
- **the hot loop is one function without calls or constants to load**, so it
  can be copied: about 6.5 KB that run from internal RAM, out of the cache's
  way. Everything rare leaves it for a slow path that stays in PSRAM.
  `tools/check_exec.sh` reads the compiled object and says whether the copy
  is still possible;
- **pairs of instructions** that games repeat (16-bit loads, stores, sums,
  pushes, shifts, compare and branch) are one step;
- the wait for the display's SPI passes at once, as in P4OS.

**Memory.** About 130 KB of PSRAM for the machine, its program and the
decoded table, 200 KB for the picture's two buffers, plus the FX data.
Internal RAM: the worker's 10 KB stack, the screen's LVGL objects, and, only
when at least 40 KB would still be free, the machine's state (3.3 KB, read
and written by every instruction) and the loop's copy (6.5 KB). With less
room both stay in PSRAM and the game is slower. The log says which.

## Checked on the Mac

```bash
apps/arduboy/tools/test.sh [game.hex ...]
./tools/build_apps.sh arduboy && apps/arduboy/tools/check_exec.sh
```

- **Against P4OS's machine** (`tools/ref/`, its copy): random programs of
  valid instructions, registers, flags, memory and clock compared after each
  one and after slices, 4000 of them in a run; and whole games with buttons
  pressed at random, comparing every picture, every sound sample and the
  EEPROM. Five free games, 1500 frames each: equal.
- **Against the Mac**: `tools/testcard.c`, a program of ours, not a game, does
  a few hundred multiplications, divisions, shifts and floats; the emulated
  processor and the Mac print the same. It needs an avr-gcc (Arduino's will
  do); without one that part is skipped, and the script says so.

One difference with P4OS is on purpose: a program that lets the watchdog
reset it left P4OS's `ab_run()` chasing a clock that had gone back to zero,
and it hung. Here it returns; `tools/ref/` carries the same line, marked.

In the simulator: the empty list, the list, five games and a package, every
menu entry, the EEPROM kept after closing (the test card counts its starts),
the quick save, a 1000 Hz tone that comes out at 1000 Hz, the menu and the
empty list in other languages. AddressSanitizer is clean over a package,
every menu entry, leaving, opening another game, closing the app with a game
running, made-up FX data, and a damaged `.hex` and package.

## Not measured on the watch yet

**The simulator says nothing about speed.** Counting the compiled
instructions, and with no cache misses, the hungriest games tried (Ardu-Racer
and Dark & Under) need some 70% of core 0, the others 30 to 40%. The real
figure will be higher. While a game plays, every 5 s (`/api/log`):

```
speed 100%, 39.2 pictures/s drawn, core 0 busy 71%, game asleep 3%, 0 speaker underruns | internal ... B, psram ... B
```

Under 100% the game, and its sound, run slow. When a game opens another line
says where the machine and the interpreter went. To see what the copy in
internal RAM gains, write `i<TAB>ab_fast<TAB>0` in `data/arduboy.prefs` and
open the same game again.

Not tried on the watch either: both thumbs at once, the speaker's loudness,
and how 2.5x looks on the panel. FX games were not tried with a real one:
none of the free games at hand has flash data.

## Left out against P4OS

Pictures and titles in the list (it is the files' names, so it opens at
once), the LCD grid, scanlines, ghosting and brightness, custom colours for
the picture and the console, the sizes of the controls, playing lying down,
settings per game, the volume (the watch has its own), the gamepad and the
keyboard. `Serial` over USB goes nowhere, as there. Games made to be played
upright show sideways, as on the real console.

New here: the quick save.

## Development switches

Simulator only (`getenv()` is NULL on the watch):

- `ARDUBOY_GAME=<file>` opens that game of `<card>/arduboy/` straight away.
- `ARDUBOY_PAD="ms:buttons,..."`: buttons held from that many ms after the
  game opens (`u d l r a b`, `-` nothing).
- `ARDUBOY_WAV=<file>`: what goes to the speaker, raw 16 kHz mono.

```bash
ARDUBOY_GAME=game.hex ARDUBOY_PAD="3000:a,3300:-" AOS_SIM_VIEW=demo.arduboy ./build/amoledos_sim
```

Preferences, in `data/arduboy.prefs` on the card: `ab_sound`, `ab_pal`,
`ab_big`, `ab_last`, `ab_fast`. Translations:
`sim/sim_fs/lang/{en,de,fr,it,pt}/demo.arduboy.lang` (38 strings) and the
name in `_sistema.lang`.

## Licences

- The app, its machine included, is AmoledOS's and P4OS's (MIT, the
  repository's licence); no other emulator's code is in it.
- `third/tinfl.*`: **miniz**'s inflate (Rich Geldreich, RAD Game Tools,
  Valve; MIT), its notice kept in the files.
- **No game is included.** The ones in the pictures, and those used for the
  tests (Ardu-Racer by tonym128, Hollow Seeker by OBONO, both MIT; Dark &
  Under by Garage Collective, BSD-3-Clause), are free and are not in the
  repository.
