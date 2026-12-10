# NES

A NES emulator as an app of its own: nofrendo, the core P4OS's
multi-console Emulador plays the NES with, with the screen made again for
the watch, the way Doom's is. The picture fills the width and the pad sits
below it.

| | | |
|---|---|---|
| <img src="../../docs/img/app-nes-game.png" width="200"><br>Blade Buster, a free homebrew shooter, with A held. The picture is the 256 x 224 a TV showed, at the NES's own pixel shape: 368 x 280. | <img src="../../docs/img/app-nes-menu.png" width="200"><br>The menu, from MENÚ or the side button: the quick save and its load, the sound, reset, and back to the list. | <img src="../../docs/img/app-nes-lib.png" width="200"><br>The games on the card, the last one played on top. |

## The games

The games are **yours**: the app brings none and downloads none. Copy
`.nes` files (iNES dumps) to the card's `nes/` folder, with the portal's
file explorer (`sd/nes`; the folder is also made on the first run), the
watch's USB disk mode or a card reader:

```bash
curl -X POST "http://<watch>/api/upload?dir=sd/nes&name=game.nes" --data-binary @game.nes
```

Free homebrew is the easy way to start; the screenshots above are of Blade
Buster (HLC Project), given away by its authors. What runs and what does
not is in [main/core/README.md](main/core/README.md): nofrendo's mappers
cover most of the library (NROM, MMC1, UxROM, CNROM, MMC3, MMC5 and some
forty more).

```
<card>/nes/
    <game>.nes
    saves/<game>.sav     battery saves: the raw 8 KB other emulators use
    states/<game>.st0    the quick save
```

## Playing

```
 y   0..279   the picture
 y 280..395   the pad:   cross   SELECT   B   A
                                 START
                                 MENÚ
 y 400..447   a line to read (saved, loaded); the glass does not read here
```

- **The cross**, on the left, follows the thumb's angle from its centre:
  eight ways, 45° each, with a small dead centre. The thumb that lands on
  it keeps it until it lifts, wherever it slides.
- **B and A**, on the right, side by side as on the console. A thumb on
  the seam between them presses both; sliding from B to A rolls across.
  They are told apart by X only, which is what the touch chip gets right.
- **SELECT, START and MENÚ** between them.
- Two fingers at once: the cross with one thumb, the buttons with the
  other. Everything sits at one height on purpose: the chip pairs two
  fingers cleanly side by side and can swap their X on the ↗↙ diagonal
  (`docs/GESTURES.md`).
- **The side button** opens and closes the menu; held, it goes back to the
  watch as everywhere. The back swipe is off while playing (the pad drags);
  in the list a swipe right leaves.
- **The menu**: Seguir, Guardar partida (the quick save), Cargar partida,
  Sonido (kept between games), Reiniciar (the power switch: the battery
  save survives it), Salir del juego (back to the list).

Battery saves are written every 30 s if the game changed them, and when
leaving the game.

## How it is put together

```
main/nes.c        the app: life cycle, icon, the list of games
main/na_pad.c     the game screen: the pad, the menu, presenting frames
main/na_run.c     the console in the worker: pacing, frame skip, slots, sound
main/na_port.h    the seam between the two, plain memory
main/na_app.h     what nes.c and na_pad.c share
main/core/        nofrendo and its adapter (main/core/README.md)
```

**Two tasks, two cores**, as in Doom. The console runs in the app's worker
on core 0 and never touches LVGL; LVGL's task on core 1 polls the fingers
every 8 ms, takes the newest finished frame and pushes it straight to the
panel (`aos_hal_display_blit`, 368 x 280: 62 % of the screen Video
measured at 16.5 ms). Frames change hands in three slots with a
compare-and-swap; the worker never waits for the panel.

**The clock.** A frame is 266 samples of sound at 16 kHz, 16.625 ms. The
worker runs one frame, sleeps until the next is due, and with the sound
on the speaker's queue nudges that clock an eighth of a frame either way
(below 50 ms queued, above 120 ms), so picture and sound never drift.

**What gets skipped is drawing.** A frame is drawn only when a slot is
free (the panel took the last one) and the clock is not late; otherwise
nofrendo runs the frame with its PPU timing and paints nothing. At least
every fourth frame is drawn, late or not. So the game keeps its speed and
the screen shows what the panel can take.

**The picture** is drawn in one pass from nofrendo's 8-bit buffer to the
panel's big-endian RGB565: 256 x 224 to 368 x 280, nearest neighbour,
through a 256-entry palette (PVM, Retro-Go's and P4OS's default), every
repeated row a `memcpy`. The width is 1.44 times the console's and the
height 1.25 times: 1.44 x 7/8 = 1.26, so the pixels keep the 8:7 shape they
had on a TV.

**Memory.** The three frame slots (206 KB each), the canvas the simulator
draws through, the ROM (up to 1 MB), nofrendo's buffers and the list of
games are PSRAM. Internal RAM: the worker's 12 KB stack and a few hundred
bytes of nofrendo's (the sound of one frame). The `.so` is 160 KB, 69 KB
of it code; the core is compiled at `-O2` (a `#pragma`, since
`elf_loader.cmake` builds the `.so` at `-Os`).

**Built with what the firmware lends.** `build_apps.sh` found five symbols
outside the table, and none was asked for: `strncat` (written another way),
`strdup` (the shim's own), and three soft-double helpers from one line of
`apu.c`, which is now in integers with the same values.

## On the watch

Not measured yet: the simulator's numbers mean nothing (60 frames emulated
and drawn a second at 1 % of a Mac core). What to expect, from Retro-Go's
nofrendo on the original ESP32 at the same clock:

- **60 frames emulated a second** for most games, maybe less for MMC3 and
  MMC5 games heavy on the PPU, since the code runs from PSRAM through the
  instruction cache (Retro-Go keeps the CPU loop in IRAM).
- **30 to 45 drawn and shown**: the frame skip above decides, by the
  panel's pace.
- **Internal RAM** about 15 KB below what the watch has with the app
  closed (the worker's stack and the speaker's task).

The log says it every 5 s, with the heap:

```
[nes] 60.1 fps emulated, 38.2 drawn, 38.0 shown | worker busy 74% | internal ... B, psram ... B
```

`worker busy` is the share of the time the worker did not sleep. Above
~95 % the console falls behind and the game slows: then the things to try
are drawing only every other frame (a cap in `na_run.c`), `-Os` for the
core (less code through the 16 KB cache) or a lower speaker rate.

## In the simulator

`NES_ROM=<file in sim_fs/nes>` opens that game straight away, for
scripted screenshots; the simulator's `hold:X x Y:ms` steps press the pad.
`AOS_SIM_SPK_TAP=<file>` keeps the sound as raw 16 kHz mono.

## Licence

nofrendo is under the GNU Library GPL v2 (see
[main/core/README.md](main/core/README.md)); this app's own files are MIT
like the rest of AmoledOS, and the `.so`, which links them together, is
distributed under the terms of nofrendo's licence. The games are not part
of any of it.

## Row for the general README

| <img src="docs/img/app-nes-game.png" width="200"><br>**NES** — a NES emulator as an app of its own: nofrendo, from P4OS's Emulador, with the picture across the whole width at the TV's pixel shape (368 x 280) and the pad below it, the cross on the left and B and A on the right, all at one height for two thumbs. | <img src="docs/img/app-nes-menu.png" width="200"><br>Battery saves on the card every 30 s and on leaving, a quick save and its load, reset and the sound in a menu from MENÚ or the side button. The console runs on the second core and skips drawing, not playing, when the watch cannot keep up. | <img src="docs/img/app-nes-lib.png" width="200"><br>Bring your own games: `.nes` files in the card's `nes/` folder, the last one played on top. The app brings and downloads none. More in [apps/nes/README.md](apps/nes/README.md). |
