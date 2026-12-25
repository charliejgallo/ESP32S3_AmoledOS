# Bastión

A tower defense: a fort in space, waves of aliens that walk a road to it,
and towers built on the pads beside the road. Ten worlds of three sectors,
fourteen towers with three tiers, twelve aliens and three bosses, three
powers and a laboratory where what a battle pays buys what stays for good.

It is the port of P4OS's Bastión. The rules, the numbers of the towers and
the aliens, the models and the sounds come from there; the roads, the
pictures, the panels, the touch and the way to the screen are made again
for a 368 x 448 watch and a finger.

![A battle](../../docs/img/app-bastion.png)
![The Titan, a boss](../../docs/img/app-bastion-boss.png)
![Choosing a tower](../../docs/img/app-bastion-build.png)
![The worlds](../../docs/img/app-bastion-map.png)
![The laboratory](../../docs/img/app-bastion-lab.png)

## Playing

- **Build:** tap a pad, then a tower: the first tap shows its reach and what
  it does, the second builds it. The panel opens on the half of the screen
  away from the pad. Tap a tower to upgrade it, choose whom it aims at (the
  first, the strongest, the weakest, the nearest) or sell it.
- **Waves:** nothing moves between them. The button at the bottom right says
  who comes next and calls them.
- **Powers** (bottom left, unlocked in the laboratory): the orbital strike
  (tap it, then where it falls; tapped twice it aims itself), the cryo bomb
  and the repair.
- **On top:** the fort's life, the credits, the wave, the speed (x1, x2, x3)
  and the pause. The board's button and going back pause too.
- **Modes**, with the button over the map: the *campaign* (thirty sectors
  with stars, a boss at the end of each world), *survival* (twice the life,
  waves without end, a prize every twenty) and *free* (every tower and power,
  three times the credits, nothing is kept).
- **Difficulty** (Settings) is the purse: more or fewer credits in battle,
  fewer or more cores for winning.
- **The gallery** has a card for every alien, tower and world met so far.

A press counts as a tap wherever the finger went down, however long it
lasted, if it lifts within 30 px. The system's gesture recogniser is not
used in the battle: it drops a press of 300 to 550 ms and one that rolls
10 px, and hands the second of two quick taps as a double one.

## Made for this screen

P4OS's board is 18 x 40 metres and its screen 720 x 1280. Scaled to the
watch, a pad would be 27 px across, under anybody's finger. So the worlds
were laid out again (`tools/bsworlds.py`): 13 x 16 metres to play in, at 28 px
a metre, the same idea of each road in fewer bends, with ten to thirteen pads
of 50 px where P4OS has fourteen to eighteen. The
centres of two pads are never less than 2.35 m (66 px) apart and none is
under the bar, the buttons or the rim the touch does not reach;
`bsworlds.py check` says so. Every world was rendered again in Blender with
the camera on that board, and every tower, alien and the fort at the size
they have here: nothing is a P4OS picture made smaller.

With another board the health of the aliens had to be measured again (the
table `HP`): `tools/harness.sh -c` plays the campaign with a bot and finds,
sector by sector, what it just holds.

```bash
apps/bastion/tools/harness.sh 0.85        # the bot plays the campaign
apps/bastion/tools/harness.sh -c 0.85     # measures the table to paste
```

With the table as it is the bot wins the thirty sectors at the first try, with
83 stars of 90 (87 with the easy purse, 75 with the hard one), and holds 27 to
45 waves without end. A bot is not a person: how hard it feels is still to be
played.

## How it is built

- **The pack** (`main/bs_pak.c`, `tools/pack.py`): one file, `bastion.pak`,
  10 MB of LZ4 entries (P4OS's are 39 MB). `tools/install_apps.sh` and the
  Store cut it in two parts, `bastion.pak` and `bastion.pak.1`. The pack is in
  git; what Blender renders (`render/`) is not.
- **Sprites as runs** (`main/bs_gfx.h`): each row is skips, opaque pixels and
  edge pixels with their alpha; a pixel is a byte of the sheet's own 256
  colours. The aliens turn to each world's hue as they load, and whiten when
  hit, by their palette.
- **The picture** (`main/bs_gfx.c`): a frame is a list of things; the screen is
  tiles of 16 x 16 and only the tiles whose list changed are drawn again. Each
  world comes with the depth of its pixels, a byte each, so a sprite goes
  behind the rocks.
- **To the panel** (`main/bastion.c`), as Asteroides does: a second set of
  hashes knows what the panel has, the worker packs what it lacks into one of
  three packets, and an LVGL timer pushes them with `aos_hal_display_blit()`.
  One row of tiles is sent again every frame, so whatever painted over the
  battle heals. LVGL draws the menus and the panels over a battle.
- **The worker** (core 0, 12 KB of stack) loads the battle and then runs it:
  the simulation in steps of 1/60 s, the list, the tiles, the packet; 30
  frames a second at most. Taps reach it through a ring, and through another
  one it asks for sounds.
- **Sound** (`main/bs_audio.c`, `tools/sounds.py`): 37 effects and five pieces
  of music, all synthesised, IMA ADPCM at 16 kHz, decoded as they play.
- **The save:** `bastion.sav` in the data folder.

### Memory

Everything is PSRAM (`bs_malloc()`: PSRAM or nothing); internal RAM is the
worker's stack. What the app holds, by its own count (the log's `KB held`):

| | KB |
|---|---|
| The world's picture, its depth and the frame | 825 |
| Three packets to the panel | 384 |
| Effects, and one piece of music | 480 |
| The fonts and the icons | 230 |
| The list of a frame, the game, the tables | 200 |
| The aliens of the sector's waves | 200 to 900 |
| The towers that are standing, each in its tier | 0 to 550 |
| **A battle, at the start of the campaign** | **about 2300** |
| **The worst seen: the last sector, every tower** | **about 3400** |

A tower's sheet is read from the card when it is built or upgraded (some
20 KB) and dropped when none is left: all of them would be 1.4 MB. In the
menus the app holds 1.2 MB, and nothing when it closes, which the log says.

## Making the art

```bash
B=/Applications/Blender.app/Contents/MacOS/Blender
cd apps/bastion/tools/blender
$B -b -P towers.py && $B -b -P aliens.py && $B -b -P fort.py && $B -b -P gallery.py
$B -b -P worlds_a.py && $B -b -P worlds_b.py
python3 ../pack.py          # -> assets/bastion.pak
```

`tools/fonts/Rubik-Medium.ttf` (SIL OFL, its licence beside it) is baked into
the pack for the numbers of the battle.

## Left out against P4OS

- USB gamepads, and the frame that moved from pad to pad with them.
- The size of the boards, above; and the old version 1 of the save.
- Two of the twelve voices of the mixer, and mu-law (ADPCM is half the size).
- 60 frames a second: here it is 30 at most, on purpose.

## In the simulator

`BS_WORLD=<n>` and `BS_SECTOR=<k>` open that battle at once; `BS_MODE=1` is
survival and `2` free, `BS_DIFF=1` easy and `2` hard. `BS_ALL=1` owns every
tower and power, `BS_OPEN=1` opens every sector. `BS_CREDITS`, `BS_LIVES`,
`BS_CORES` set those; `BS_SEEN=<hex>` is the aliens met. `BS_SHORT=<n>` ends a
sector after n waves, `BS_MILE=<n>` puts a prize every n. `BS_AUTO=1` plays by
itself and `BS_FAST=<n>` runs n more steps a frame. `BS_PANEL_CHECK=1` makes
the packets of the board and compares what the panel would show with the frame,
tile by tile.

## Not measured on the watch

None of this has run on the watch yet: not the frames a second, the internal
and PSRAM left while playing, how long a battle takes to load from the card,
whether reading a tower's sheet shows as a hitch, nor how the pads feel under a
finger. The log says every ten seconds of battle:

`30.3 fps, a frame 332 us (sim 96, list 19, draw 214, pack 2; the longest 2058), 216 tiles, 120 things, 18 rects 118 KB a frame, push 8 us; heap 240 KB internal, 6144 KB PSRAM free, 3801 KB held; magma wave 8, 2 aliens`

(from the simulator: its microseconds are the Mac's, and its heap is made up).
