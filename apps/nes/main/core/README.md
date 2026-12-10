# The NES core (nofrendo)

nofrendo as [Retro-Go](https://github.com/ducalex/retro-go) carries it
(commit `4ced120`, `retro-core/components/nofrendo`), taken from P4OS's
multi-console Emulador (`apps/emulador/cores/nes`, P4OS commit `ec0c5a6`),
where it sat behind that app's console table. Here the table is gone:
`nes_core.h` is a handful of plain functions, called from the app's worker.

nofrendo is (c) 1998-2000 Matthew Conte and the people in
`nofrendo/CREDITS`. Its source headers put it under the **GNU Library
General Public License version 2**; the `COPYING` Retro-Go ships beside it
is the GPL v2 text. Its game database (`nofrendo/database.h`) comes from
Mesen's, by way of Retro-Go.

## Files

- `nes_core.c` / `.h`: the adapter. Load and unload, a frame, the 8-bit
  picture and its RGB565 palette (byte-swapped for the panel), the sound
  of the frame, the battery save, the quick save (checked before it is
  trusted), reset.
- `nes_rg_shim.c` / `.h`: the Retro-Go functions nofrendo calls
  (`rg_system_log`, `rg_crc32`) and `strdup`, which the firmware does not
  lend. Every file of the core includes the header (through `nes/utils.h`),
  so it also carries the `#pragma GCC optimize("O2")` for the board.
- `nes_rename.h`: forced into every file of the core in the simulator only
  (`sim/CMakeLists.txt`): it puts `nes_` in front of nofrendo's globals
  with generic names (`apu_init`, `input_update`, `mem_reset`...), because
  the simulator links every app into one executable. On the watch the app
  is a `.so` of its own and needs none of it.
- `nofrendo/`: the vendored core. Left out of Retro-Go's copy: `docs/` (the
  test ROMs and the hardware texts), `nes/dis.c` (a disassembler) and the
  placeholder mapper files that only point at `map004.c`.

## What it plays

`.nes` files (iNES), NTSC and PAL; PAL comes from the database or from
`(E)`, `(Europe)`, `(A)`, `(Australia)` in the file name. The mappers are
nofrendo's: 0-5, 7, 9-11, 15, 16, 18, 19, 21-25, 30, 32-34, 40-42, 46, 50,
64-66, 70, 71, 73-76, 78, 79, 85, 87, 93, 94, 119, 160, 162, 163, 176, 185,
191-195, 206, 228, 229, 231. Another one fails the load with "Mapper N no
soportado". The Famicom Disk System and NSF music (which P4OS's Emulador
plays) are left out: neither fits a watch without a BIOS folder and a
player screen of their own.

## Sound

16000 Hz, mono, the rate of every other app on the speaker. nofrendo makes
a whole number of samples a frame (266 NTSC, 320 PAL), so a frame is
16.625 ms (60.15 fps, the console's 60.10) and 20 ms for PAL, and picture
and sound never drift.

## Changes to nofrendo

P4OS's are marked `P4OS` in the source, ours `AmoledOS`.

- P4OS: `nes/nes.c` frees the FDS BIOS path in `nes_shutdown()` and no
  longer calls `fclose(NULL)`; `nes/state.c` adds a `NOFR` block with the
  state the SNSS blocks leave out (scroll latch, cycles left over, the
  APU's channels), so a loaded state replays frame for frame;
  `mappers/map019.c`, `map020.c`, `map031.c`: a static mapper state, a
  static `irq`, the NSF player starting from the first song.
- AmoledOS: `nes/utils.h` always takes the shim (it was behind
  `RETRO_GO`); `nes/apu.c`'s triangle length table is worked out in
  integers (`0.25 * i * n` was the only `double` in the core, and the
  firmware lends no soft-double helpers; the values are the same).
