# Game Boy

A Game Boy and Game Boy Color emulator as an app of the card: gnuboy, the
core of P4OS's multi-console Emulador, on its own, with the picture doubled
to 320x288 at the top of the screen and the Game Boy's buttons below it.

| A Game Boy Color game | A Game Boy game | The menu | The games |
|---|---|---|---|
| <img src="../../docs/img/app-gameboy.png" width="160"> | <img src="../../docs/img/app-gameboy-libbet.png" width="160"> | <img src="../../docs/img/app-gameboy-menu.png" width="160"> | <img src="../../docs/img/app-gameboy-lista.png" width="160"> |

*The simulator, with two free homebrew games: µCity by AntonioND (GPL-3) and
Libbet and the Magic Floor by Damian Yerrick (zlib), the second with the
first Game Boy's green.*

## The games

**The app brings no games and downloads none.** They are yours, on the
card:

```
<card>/gb/                    the games: .gb, .gbc (.cgb too)
<card>/gb/saves/<name>.sav    battery saves
<card>/gb/states/<name>.st0   where the game was left, written on the way out
<card>/gb/states/<name>.st1   the menu's quick save
```

The folders are made the first time the app opens. Games go in with the
portal's file explorer (`sd/gb`), the watch's USB disk mode, or by hand:

```bash
curl -X POST "http://<watch>/api/upload?dir=sd/gb&name=game.gbc" --data-binary @game.gbc
```

The `.sav` is the file VBA-M, mGBA, SameBoy and most emulators write (the
cartridge RAM as it is, then the MBC3 clock), so a save travels both ways;
it has the game's name with `.sav` instead of `.gb`/`.gbc`. The list shows
the games A-Z, the last one played first (*Continuar*); up to 150.

## Playing

- **The pad.** The cross on the left: the direction is the thumb's angle
  from its centre, eight ways, and the thumb keeps the cross wherever it
  slides. **B** and **A** on the right, B low and A high as on the Game Boy;
  they are told apart by column only, so a thumb on the seam between them
  presses both and a thumb rolling from B to A changes button without
  lifting. **SELECT** and **START** in the middle.
- **Two thumbs, the watch in the hand** (or in a pocket-watch case): each
  finger owns what it landed on until it lifts, and the cross and the buttons
  sit level with each other, where the touch chip pairs two fingers cleanly.
  The chip can swap two fingers' X on the ↗↙ diagonal and hand the second one
  the first one's height (docs/GESTURES.md); B and A by column is why that
  does not press the wrong button.
- **The menu**: the side button, a tap on the picture, or SELECT+START held
  for a second. *Seguir*; the quick save (*Guardar*, *Cargar*); sound on or
  off; the palette; *Reiniciar* (tap twice); *Salir*, which saves and goes
  back to the list. The game pauses while the menu is up.
- **Leaving keeps your place**: *Salir*, or anything else that closes the
  app, writes the battery save and where the game was, and opening the game
  again goes on from there. A long press of the side button (to the clock)
  pauses the game behind its menu and writes the battery save. The battery
  save is also written every 30 s while playing if the game changed it.
- **The palette** is for Game Boy games: *Color* is what a Game Boy Color
  does (a game made for both runs in colour, a Game Boy game gets the colours
  the GBC's boot ROM gives it), *Verde*, *Gris* and *Pocket* are the Game
  Boy's own screens, and with them a game made for both runs as a Game Boy.
  A Game Boy game changes at once; one made for both changes the next time it
  is opened; a colour-only game ignores it.
- **Sound** through the watch's speaker, 16 kHz mono. Off in the menu; when
  the speaker is taken (the microphone, say) the game plays silent.

## How it is put together

```
main/gameboy.c        the app: the list, the menu, settings, life cycle
main/gb_pad.c         the game's screen: the pad, the doubling, the blit
main/gb_run.c         the console in the worker: pacing, sound, frame slots
main/gb_app.h         what those three share
main/core/gbx.c/.h    gnuboy behind a few calls; plain C, no watch in it
main/core/gnuboy/     the core, vendored (below)
```

**Two tasks, two cores.** The console runs in the app's worker on core 0 and
never touches LVGL or the SPI. gnuboy draws each picture straight into one of
three 160x144 slots; LVGL's task on core 1 takes the newest, doubles it into
one of two 320x288 buffers (taken in turn: a blit only queues the transfer)
and blits that straight to the panel, as Doom does. The doubling (184 KB
written a frame) is on LVGL's core on purpose: the emulator's core is the one
that runs out of time. A frame nobody took yet is replaced by a newer one, so
the console never waits for the screen.

**Pacing.** With the sound on, the speaker's ring is the clock: a frame runs
whenever fewer than 60 ms of sound wait, so picture and sound never drift
(gnuboy steps a sample every 131 double-speed cycles, 16009 Hz for the
ring's 16000). With the sound off the millisecond clock sets each frame's
deadline (16743 µs). Either way a frame that runs late is emulated but not
drawn, up to three in a row, so the game keeps its speed when the watch
cannot draw sixty pictures a second. In the simulator, `GAMEBOY_SLOW=25`
makes each drawn frame cost 25 ms more: the game stays at 59.5-60 frames a
second, 34 of them drawn, with the sound on and off.

**Memory.** Everything big is PSRAM: the ROM, read whole (most games are
32 KB to 2 MB; the biggest, 8 MB, do not fit beside the watch), every
block gnuboy allocates (its `malloc`/`calloc`/`free` go through the adapter,
small ones too), the three slots (3 x 45 KB) and the two doubled buffers
(2 x 180 KB). Internal RAM: the worker's 10 KB stack and the screen's LVGL
objects, about seventy.

**Commands** from the menu to the worker are bits in a mask (flush, quick
save, quick load, reset, palette, quit): two in a row are both done, between
frames, and each result comes back once for the menu's status line.

## The core

`main/core/gnuboy/` is gnuboy as Retro-Go carries it (commit `4ced120`,
`retro-core/components/gnuboy`), through P4OS's Emulador
(`apps/emulador/cores/gb`), whose fixes it keeps: they are marked `P4OS` in
the source and listed in that core's README (the MBC3 clock's 9-bit day
counter and its timing, frames with the screen off, the envelopes in the save
states, the wave channel's length after a state load, unaligned 16-bit
accesses). The adapter `main/core/gbx.c` is P4OS's `gb_core.c` without the
multi-console table: the battery save in the common format with the clock
catching up on real time, state files checked before they are trusted, the
battery RAM and the clock kept across a reset and the clock across a state
load. What changed here is marked `AmoledOS`:

| File | Change |
| --- | --- |
| `gnuboy.h` | messages to the adapter's log; `malloc`, `calloc` and `free` through the adapter (PSRAM on the watch) |
| `sound.c` | the sample step rounded in integers: the firmware lends no `double` helpers |
| `cpu.c`, `cpu.h` | the disassembler (switched off upstream) left out |
| `cpu.c`, `gnuboy.c`, `hw.c`, `lcd.c`, `sound.c` | `#pragma GCC optimize("O2")`: the `.so` is built with `-Os`, and per-file options do not reach it |
| `gbx.c` (adapter) | mono sound at 16 kHz; pictures in either byte order (the panel's, big-endian, on the watch); drawn into the app's slots; a game made for both consoles runs as a Game Boy when a Game Boy palette is chosen (byte 0x143 of the copy in memory) |

In the simulator the core is a library of its own (`sim/CMakeLists.txt`):
gnuboy's globals have generic names (`GB`, `cart`, `cpu`...) and the
simulator holds every app in one executable, so its objects are linked with
`-r` into one in which only `gbx_*` stay global, as P4OS does with its cores.
On the watch the `.so` is its own namespace.

## Licence

gnuboy is by Laguna, Gilgamesh and the people in `main/core/gnuboy/CREDITS`
(Alex Duchesne for the Retro-Go rework), under the **GNU General Public
License version 2** (`main/core/gnuboy/COPYING`); the colourisation tables in
`gnuboy.c` are adapted from VisualBoyAdvance-M (GPL-2.0). So this app, as
built, is GPL-2.0; the rest of AmoledOS is MIT. No game and no boot ROM come
with it.

## Measured

| | |
|---|---|
| `tools/build_apps.sh gameboy` | ok, 80 KB, ABI 3, 104 symbols, every one in the firmware's table |
| Simulator | 59.5-60 fps emulated and drawn; with `GAMEBOY_SLOW=25`, 59.5-60 emulated and 34 drawn |
| AddressSanitizer | clean over the list, two games, every menu entry, *Salir*, and closing the app with a game running |

### What to measure on the watch

The board's numbers are not in yet. While a game plays the app logs every
5 s (`/api/log`):

```
gameboy: 59.7 fps emulated, 30.1 drawn, 9 ms a frame, worker 85% busy, 0 speaker underruns | internal ... B, psram ... B
```

What to expect: Retro-Go plays gnuboy at full speed on the first ESP32 with
one frame in two drawn, with its hot code in IRAM; here the code runs from
PSRAM through the 16 KB instruction cache, which is the unknown. The guess is
60 emulated and 20-40 drawn; if the emulated rate falls below 60 the game
slows down (it never runs fast), and the sound with it. The internal heap
should be about 15 KB below what the watch has before opening the app (the
worker's stack and the screen's objects). Worth trying:

- both thumbs at once: the cross held while tapping A and B, in the hand and
  in the case, and a thumb rolling from B to A;
- sound on and off, and with music playing (the app's sound mixes in or
  pauses it, as the firmware decides);
- *Salir* and then the game again (it goes on from where it was), a quick
  save and load, and a long press of the side button in the middle of a game.

## Development switches

Simulator only (`getenv()` is NULL on the watch):

- `GAMEBOY_ROM=<file>` opens that game of `<card>/gb/` straight away.
- `GAMEBOY_PAD="ms:buttons,..."`: buttons held from that many ms after the
  game opens (`a b s`=START `e`=SELECT `u d l r`, `-` nothing). The simulator
  has one finger; this plays both thumbs.
- `GAMEBOY_SLOW=<ms>`: each drawn frame costs that much more.
- `GAMEBOY_WAV=<file>`: what goes to the speaker, raw 16 kHz mono (the
  simulator's own `AOS_SIM_SPK_TAP` records after `AOS_SIM_SPK_MUTE`).

```bash
GAMEBOY_ROM=ucity.gbc GAMEBOY_PAD="3500:a,3650:-" AOS_SIM_VIEW=demo.gameboy ./build/amoledos_sim
```

Preferences, in `data/gameboy.prefs` on the card, with the app's own `gb_`
prefix: `gb_sound`, `gb_pal`, `gb_last`. Translations:
`sim/sim_fs/lang/{en,de}/demo.gameboy.lang` (38 strings) and the name in
`_sistema.lang`.

## Row for the general README

```
| <img src="docs/img/app-gameboy.png" width="200"><br>**Game Boy** — a Game Boy and Game Boy Color emulator for your own games on the card: gnuboy, P4OS's core, as an app of its own. The picture doubled to 320x288, the cross and the buttons below it for two thumbs, the watch in the hand. | <img src="docs/img/app-gameboy-libbet.png" width="200"><br>Battery saves in the format other emulators use, a quick save, and leaving keeps your place. Game Boy games in colour or on the first Game Boy's green, Grey or Pocket screen. Sound through the speaker. | <img src="docs/img/app-gameboy-menu.png" width="200"><br>The console runs on the second core and draws into three slots; LVGL's core doubles the newest and blits it to the panel, and a late frame is not drawn so the game keeps its speed. No game comes with it. More in [apps/gameboy/README.md](apps/gameboy/README.md). |
```
