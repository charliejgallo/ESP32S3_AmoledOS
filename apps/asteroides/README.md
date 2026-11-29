# Asteroides

Rocks in space, in neon: a ship that turns, thrusts with inertia and
shoots, on a field that wraps at its edges. The port of P4OS's **Deriva**
(`P4OS/apps/asteroides`, the same id, `demo.asteroides`): its rules, its
rocks, enemies, bosses, powers, sectors and sounds come over as they are;
the picture and the hands are made again for a 368 x 448 watch and one
finger.

![Asteroides: the finger's stick and the ship](../../docs/img/app-asteroides.png)
![The Serpent, the last boss](../../docs/img/app-asteroides-boss.png)
![The title](../../docs/img/app-asteroides-menu.png)
![The workshop between sectors](../../docs/img/app-asteroides-shop.png)

## The game

- **The ship** turns, thrusts and shoots; nothing slows it but a little
  drag, so to stop you turn round and thrust. The **jump** takes it to the
  clearest spot of the field and recharges in 5 s (2.8 s with upgrades).
- **Rocks of five kinds:** plain ones split in two down to the small ones;
  violet ones split in three; metal ones take several shots and break into
  plain ones; orange ones blow up and take what is near (in a chain); green
  ones (the lapa) drift towards the ship and stick to the hull: each one
  slows it, three crush it, and a jump or a shield gets them off.
- **Enemies:** the seeker (a dart that chases), the layer (a hexagon that
  drops mines), the lancer (aims with a dashed line, then charges) and the
  weaver (rides a wave and shoots slow orbs).
- **Bosses** every fourth sector of the campaign and every sixth wave of
  the arcade: the Colossus (a rock in six armour plates), the Hive (three
  turrets and a hangar of seekers) and the Serpent (fourteen rings to shoot
  off before the head can be hurt).
- **Powers** fall from enemies and big rocks: triple shot, shield, beam and
  magnet, and now and then a ship. **Crystals** fall from everything; in
  the campaign they buy upgrades in the workshop between sectors: engine,
  gun, armour, jump, magnet, or an extra ship.
- **Modes:** the campaign (twelve sectors, three waves each, every sector
  with its sky and colours; a lost sector is tried again from its start
  with the crystals and the upgrades kept; it goes on from the title) and
  the arcade (endless waves, five records). Three difficulties. P4OS's two
  players are gone: they needed USB gamepads.

## The hands

Decided in the simulator, for one finger and no keys:

- **Finger** (the default). Wherever a finger lands becomes the base of a
  stick it carries with it (a faint ring shows where). Dragged away, the
  ship turns to where it points; past half the stick's reach (56 px) it
  also thrusts, harder the further. The base follows a finger that goes
  past 1.25 times the reach, so there is no wall. Lifted, the ship keeps
  its heading and drifts. A relative stick, so the thumb goes wherever the
  field is empty instead of hiding the ship under a fixed pad.
- **Tilt**. Tilting the watch left or right turns the ship, as fast as it is
  tilted (full at 0.32 g past a 0.05 g dead zone; the right of the screen
  is -ay); a finger anywhere thrusts. The level is taken when the game
  starts and when it comes back from the pause.
- Either way the **gun fires on its own** (one finger is busy steering), a
  quick **double tap** anywhere is the jump (a second finger landing too,
  where the glass sees two), and the small **round button at the top** is
  the pause. So are the board's button and going back. Controls change in
  Settings and in the pause, where a wrong choice is found.

The steering reads `aos_touch_points()` from LVGL's timer (the touch task's
own samples, some 70 a second, instead of LVGL's 33 ms input device). The
taps come from `aos_gesture`: `aos_touch_points()` keeps a finger the chip
dropped for up to ~120 ms, and two quick taps there are one press.

## How it is drawn

The field is the game's 640 x 779 units drawn at 0.575 px a unit over the
whole screen (`AST_K`); P4OS's field was 720 x 976, and the bench says the
smaller one plays the same (below).

- **The compositor** (`ast_gfx.c`, P4OS's, itself Metegol's and Bastion's):
  a frame is a list of strokes of light (capsules whose brightness falls
  off with the distance, a white-hot core and a coloured halo, added to
  what is under them). The screen is cut in 16 x 16 tiles; each tile's
  list is hashed, and only the tiles whose hash changed are drawn again,
  from the sector's sky, into a frame buffer in PSRAM. Black and neon on an
  AMOLED: the pixels that are off cost nothing to look at and most tiles
  stay the same from one frame to the next.
- **To the panel without LVGL.** A second set of hashes says what the
  panel already has. The worker packs the tiles it lacks into runs along
  each row of tiles (a clean tile between two dirty ones goes too; a run
  just under one of the same columns joins it), in the panel's byte order,
  into one of three packets of up to half a screen; LVGL's timer (8 ms)
  pushes them with `aos_hal_display_blit()`, in order, never dropping one
  (each is a difference from the last). What does not fit waits for the
  next packet. One row of tiles is sent again every frame whatever
  happened, so anything the system paints over the game heals in half a
  second, and a push that fails makes the worker forget the panel.
- **LVGL only for the menus and the panels.** The canvas under them shows
  the same frame buffer; while a panel is up the worker is parked, and when
  it goes LVGL paints the frame back (`lv_refr_now`) before the worker
  writes into it again.
- **The worker** runs on core 0 at priority 3 (below LVGL: it is busy most
  of the time), at 60 frames a second at most, sleeping until the next
  1/60 s; the game steps in fixed 1/120 s (`ast_game.c`). It owns the game;
  LVGL's thread parks it before touching it (there is no mutex in the HAL).
  It also makes the sounds and the music, after the title's still, while
  nobody plays: the music now falls by a factor a sample instead of an
  `expf`, about a quarter of a second in the simulator.
- **Memory:** everything is PSRAM through `ast_malloc()` (PSRAM or
  nothing). About 2.7 MB held on the board while playing: the frame and the
  sky (330 KB each), the three packets (165 KB each), the sounds and two
  pieces of music (about 1.3 MB), the list and the game. Internal RAM: the
  worker's 12 KB stack. When the app closes the log says what its own
  allocator still holds (it must be 0 KB).

## Measuring

The log says every 5 s, on the board as in the simulator:

`asteroides: 60.0 fps, a frame 1069 us (sim 26, list 73, draw 965, pack 4), 148 tiles, 360 things, 39 rects 86 KB a frame, push 24 us; heap 240 KB internal, 6144 KB PSRAM free, 2216 KB held; campaign sector 1 wave 3, 2 rocks`

`sim`, `list`, `draw` and `pack` are the worker's (microseconds, from the
CPU's cycle counter on the board); `push` is LVGL's timer pushing one
packet; `rects` and `KB` are what each frame sends to the panel. In the
simulator it also says how many pixels the strokes looked at a frame
(30-46 thousand in a busy sector), which is most of the draw on the board.

`AST_PANEL_CHECK=1` runs the board's way in the simulator: the packets are
made, swapped and laid at once on a panel of pretend, and every tile the
hashes say the panel has must be the frame buffer's to the pixel (1200
frames of a campaign: 0 wrong).

`tools/harness.sh` plays with no screen, as P4OS's did (`-p` for P4OS's
field):

```bash
apps/asteroides/tools/harness.sh -m campaign -n 12        # a person, normal, the watch's field
apps/asteroides/tools/harness.sh -m campaign -n 12 -p     # the same on P4OS's field
```

On the watch's field the person (`ast_bot.c`: decides every 150 ms what
they saw 220 ms ago, aims a little off, misses one danger in five) loses
0.3 to 2.4 lives a sector, 6.3 at the last boss, and finishes the campaign
in 20 minutes; on P4OS's, 0.3 to 2.5, 5.9, and 23 minutes (12 runs each,
2026-11-29). The same game, a little denser.

Simulator switches: `AST_PLAY=campaign|arcade` starts at once, `AST_DEMO=1`
lets the bot play, `AST_SECTOR=<n>`, `AST_WAVE=<n>` (the last wave of a boss
sector is the boss), `AST_DIFF=<0..2>`, `AST_CONTROLS=1` (tilt),
`AST_SHOP=1` (the workshop even with the bot), `AST_PANEL_CHECK=1`,
`AST_SIM_TAP=<file.wav>` (what the speaker would play). With any of them the
settings and records are not written.

## Files

- `main/asteroides.c`: the life cycle, the worker, the packets to the
  panel, the panels over a game.
- `main/ast_game.c`, `ast_bot.c`, `ast_font.c`: P4OS's, untouched but for
  the names.
- `main/ast_gfx.c`: the compositor and the packer. `ast_scene.c`: a frame
  (P4OS's drawing, scaled, with the stick, the pause and the score laid out
  for the round corners). `ast_bg.c`: each sector's sky.
- `main/ast_input.c`: the finger, the tilt, the taps. `ast_menu.c`: the
  menus and the workshop. `ast_audio.c`: the sound, synthesised.
- The texts in `en` and `de` are `sim/sim_fs/lang/{en,de}/demo.asteroides.lang`
  (most from P4OS's catalogues), and the name in `_sistema.lang`. No packs:
  the app is the `.so` alone.

## Pending

- **The board.** The frames a second while playing, with the heap beside
  them (the log line above), in a busy sector and at a boss; the cost of a
  push per rectangle (`push`, with `rects`): if many small transfers cost
  more than they save, `BRIDGE` in `asteroides.c` joins runs across wider
  gaps. If the draw falls short of 60, `wk` (the strokes' width) and
  `GLOW_R` (the halo's reach) are the knobs.
- **By hand:** the stick's reach (56 px) and the thrust at half of it; the
  double tap for the jump; the tilt's range; that nothing LVGL paints
  stays over the game (the row sent again every frame should heal it).
- The sound on the real speaker: the levels are P4OS's.
