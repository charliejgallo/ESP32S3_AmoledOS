# Changelog

Newest first. Versions are git tags; what is above the latest tag is on
`main` and not yet in a release.

## Unreleased

**SDR**, the first app of the community, by **Dmitriy Nasvit**
([nasvit](https://github.com/nasvit), pull request
[#11](https://github.com/charliejgallo/ESP32S3_AmoledOS/pull/11)). Thank you!

- **Spectrum**: the 2.4 GHz band live, with a waterfall, received by the
  watch's own radio. **Scan**: Bluetooth devices, trackers, Wi-Fi and home
  things in one list, and a hot or cold page to walk towards one. In the five
  languages. How it works: [docs/SDR.md](docs/SDR.md).
- **Who is on which Wi-Fi** (his too, pull request
  [#12](https://github.com/charliejgallo/ESP32S3_AmoledOS/pull/12)): Scan also
  lists the devices it hears using the networks nearby, each with its network,
  its signal and how much was heard of it, and Find walks towards them too.
  Only who talks to whom and how much is looked at, never what they say; only
  2.4 GHz, and a device that says nothing is not seen.
- The spectrum's narrow views (40 and 16 MHz) no longer show signals that are
  not there.
- Apps can borrow the radio, listen to Wi-Fi's management frames and ask the
  network who is there (`aos_hal_wifi_sniff_*`, `aos_hal_lan_browse_*`,
  `aos_hal_sdr_*`), and Bluetooth stops in the right order: his too.
- The 64 KB of internal RAM the spectrum needs are taken only while it is
  open. Measured on the watch: 139 KB free before, 106 KB with it open, 139 KB
  after, six times in a row.
- **A Community group** in the Store and on the page, for the apps and
  watchfaces other people make, with their name on them, and
  [a form](https://github.com/charliejgallo/ESP32S3_AmoledOS/issues/new?template=share.yml)
  to share one or [an idea](https://github.com/charliejgallo/ESP32S3_AmoledOS/issues/new?template=idea.yml).

Two restarts found and mended by **Dmitriy Nasvit**
([nasvit](https://github.com/nasvit), pull request
[#10](https://github.com/charliejgallo/ESP32S3_AmoledOS/pull/10)). Thank you!

- **Waking the screen with a finger could restart the watch**, some time later
  and with no apparent relation. The wake draws the whole screen, and it was
  drawn on the touch task's 3 KB stack: a watchface that takes more ran over
  the memory below. LVGL's own task draws it now, for a finger, the buttons
  and the raised wrist. A touch as the screen goes off no longer leaves it dark.
- **A beep could restart the watch** when it met a preference being read: the
  tone task's stack was in PSRAM, which cannot be reached at that moment. It is
  in internal RAM again, for 4 KB.

And two of our own:

- **Installing or updating a watchface no longer makes the next start slow.**
  The watch opened every installed face again, some 10 seconds with 46 of
  them; it opens the one that changed, in under a second.
- **A restart by the watchdog keeps its crash report.** The Bluetooth could
  interrupt it while it was being written, and it was lost.

## v0.27.1 — 2026-12-30

An urgent one: **install it before updating or adding watchfaces.**

- **The watch no longer gets stuck restarting on a white screen after
  watchfaces are installed or updated.** The next boot describes every
  installed face again: 8.3 s with 46 on the watch it was found on. It did it
  without a pause, the watchdog restarted the watch at 5 s, and as the work was
  only written down at the end, every boot began it again. It pauses after each
  face now, and after each app: the 81 of the Store, all new at once, take 7 s.
  It was not new in v0.27.0 (v0.26.0 does the same); it takes many faces to
  show. **A watch caught in it** is mended by installing this version over USB
  *without erasing*: settings, faces and the card stay as they were.
- **A loading screen**, *AmoledOS* and a bar, while that work is done. Before,
  the screen was white. An ordinary boot does not show it.
- **The Store offers the update of an app copied by hand** when its file is
  another build of the very same size. *Check them* saw that it was not the
  catalogue's but did not say so, and the app stayed "Copied by hand" with no
  Update button. Until then: Remove, and Install again; what the app saved
  stays.

## v0.27.0 — 2026-12-30

- **Several Wi-Fi networks**: the watch remembers up to six and joins the
  strongest of those it finds; when one goes away it looks for another.
  Settings > Wifi and the portal's Wifi page list them, to use one now or to
  forget it.
- **Alarms with Snooze and Stop**: a screen of its own with the time and two
  buttons, and back or the power button snoozes. Four tones, or the first
  20 s of an MP3 or WAV of the card (`/alarms`, `/music`); their own volume,
  which can rise over 45 s; heard over music and games. With nobody answering
  for two minutes an alarm snoozes by itself, up to three times. Settings >
  Sound, and the portal's Alarms page.
- **A notice when there is a new version**: the watch looks once a day and
  says so once, on the watchface. It never downloads or installs by itself
  (Settings > Update, *Tell me when there is one*).
- **Recent apps**: the last four at the top of the menu, in its three styles
  (Settings > Menu turns them off).
- **Night mode**: warmer colours on the whole screen and less light, always or
  between two hours (Settings > Display, and the portal).
- **PIN lock**: four digits to get past the watchface, asked when the screen
  dims (at once, or 1, 5 or 15 minutes later) and at every start. Alarms and
  calls need no PIN; a notification says only which app it is from. Five wrong
  ones and it waits, longer each time, a restart included. Forgotten, the
  portal's Settings remove it. What it does not protect is in
  [SECURITY.md](docs/SECURITY.md).
- **Mila Kart**, kart races in 3D with Mila and her friends: four circuits, a
  cup, a time trial against your best run and a race between two watches,
  tilting or with a finger (`apps/milakart`). On the watch, 19 to 20
  frames a second in the four circuits, with 71 KB of internal RAM free (143
  with it closed). The race between two watches is not tried on them yet.
- **Bastión**, a tower defense in space, ported from P4OS: ten worlds of three
  sectors, fourteen towers, twelve aliens and three bosses, powers, a
  laboratory, a mode without end and a free one (`apps/bastion`). The worlds
  are laid out and rendered again for this screen, with pads a finger finds.
  Its pack is 10 MB. Played on the watch.
- **Arduboy**, the little 8-bit console's games from the card (`apps/arduboy`):
  `.hex` files and `.arduboy` packages, FX data included, each with its own
  save, a quick save and its place kept on leaving. The picture at 2.5x or
  2x, seven palettes, sound. The machine is P4OS's with its interpreter
  rewritten for this chip, and checked against it instruction by instruction
  and over whole games. It brings no games. On the watch, Ardu-Racer, which never
  rests, runs at 97 % of its speed.
- **The portal's Store opens sooner**: its list, 280 KB since it is in six
  languages, goes gzipped, a third of the size: about 4 s where it took 7 to
  8, measured in turns on the watch. A bad moment of the Wi-Fi still shows.
- **Game Boy and NES: no stray diagonals while a button is held.** The panel
  mixes two fingers' heights, and the cross could read "right" as "right and
  down". Their pads now work out the thumb's own height, as Arduboy's does.
- **Two thumbs at once, really.** With one thumb resting on the cross, a
  still press of A was never seen, so a Mario that ran could not jump: the
  touch panel says nothing while the fingers rest, and the firmware waited to
  hear of the second one twice. And lifting one of two fingers could leave the
  cross stuck. Every game with two fingers gets both fixes.
- **NES and Game Boy: three views**, in the game's menu: the usual one, a
  smaller picture with a much bigger pad, or that pad see-through over the
  lower edge of the whole picture, which is now how a game starts. In the two
  new ones SELECT, START and MENU leave the middle, where the left thumb could
  press them.
- **Game Boy and NES: no more ghosts of earlier frames.** When the screen's
  turn came late and two frames were waiting, the newer was shown and then the
  older one after it, one frame in five on the watch. The older one is now
  dropped.
- **Game Boy: a rest for the core in a heavy game**, 3 ms in every 100.
  µCity's heavy parts left core 0's idle task without a turn for 5 s, and the
  watchdog restarted the watch. NES and Arduboy rest as much.

## v0.26.0 — 2026-12-24

- **Lienzo ("Canvas"), a watchface drawn by you**, with its editor in the
  portal (`/face_lienzo`): a background painted by hand (brushes, shapes,
  bucket, up to 12-fold symmetry, layers) or a photo; the time in digits or
  with hands, both of which can also be drawn by hand; dial marks; the
  watch's figures dragged, sized and coloured, as text, with an icon, in a
  ring or as a bar; free text. Undo, a dimmed preview, several designs, a
  copy to a file. Everything is kept in the flash, so it needs no card. The
  browser draws the letters and the pictures and the watch only puts them
  together (`faces/face_lienzo`). It is a module: it also loads on v0.25.0,
  where saving a big design may take half a minute (the next point).
  Measured on the watch: a design is on the screen 0.1 to 0.7 s after it is
  chosen, read a slice at a time with the screen never held up for more than
  0.1 s; the internal heap does not change (143 KB).
- **The portal no longer seems dead on battery.** The home page shows a picture
  of the watch's screen, 483 KB that on battery took 10 to 20 s to send, and
  the watch answers one request at a time: any other page waited for it and
  looked as if it did not open. The picture, the apps' own pages and their
  texts now go gzipped to a browser. On the watch, on battery: the picture of
  a drawn face is 15 KB and takes 1 to 2.4 s (11 to 14 s before), and an
  editor asked for meanwhile starts to arrive after 1.2 s instead of 10.5. A
  picture full of detail shrinks less. A client that does not ask for gzip
  still gets the plain file.
- **Writing to the flash no longer fails with room to spare, and is ten times
  faster.** The flash's file system (SPIFFS) cleaned at most ten blocks per
  write, the oldest first even if they were full, and then said it was full:
  with 2.4 MB free, a 72 KB file went in at the seventh try, some 30 s. Now
  it cleans the blocks with the most deleted in them (`aos_spiffs_gc.c`, put
  in by the linker: the IDF is not changed), and uploads, the Store's
  watchfaces and the ones copied from the card have it make room before they
  write (`aos_hal_flash_fs_make_room()`). Measured on the watch: ten saves in
  a row of 72 and 92 KB, all at the first try, 2 to 3.5 s each. On the Mac,
  over the IDF's own SPIFFS (`tools/spiffs_gc_test`), 7,700 random saves with
  none failed and every byte read back, against 123 failed out of 1,329. Four
  of its files can be open at once instead of two.
- **A setup assistant on the first switch-on**: language, touch calibration,
  Wi-Fi, time zone and 12 hours, phone, the gestures and buttons, and the
  portal's address (`aos_setup.c`). Each page can be skipped. The Wi-Fi takes
  two QR codes and no typing on the watch: the first joins the watch's
  network, and once a phone is on it the second opens the form. A watch
  already in use never sees it by itself; it is in Settings → About.
- **Colour filters**, in Settings → Accessibility: greyscale, inverted
  colours, and three for colour blindness (red-green, green-red,
  blue-yellow) that move what the eye loses to colours it tells apart. On
  the pixels sent, so apps, faces, games and video have them too
  (`aos_filter.h`). The always-on display is never inverted: it would be a
  white screen all day. Measured on the watch, all five: the same frame rate
  (Lluvia 14 fps, Agujas 28), up to 20 points more of one core in a face that
  repaints everything, no internal RAM.
- **No more touch errors when the screen lights** by the button or the
  portal: the chip is asleep and does not answer. It is called every 100 ms
  until it does, instead of read in vain 30 times a second; a finger wakes it
  by itself. On the watch, lit six times with nobody touching: asleep from
  0.1 to 2.8 s in four of them, no errors in the log.
- **`<name>.local` opens at once** from a computer that also asks for an IPv6
  address (macOS): the watch now says it has none, and before the computer
  waited 5 s for an answer. Measured: 5.2 s before, 0.2 to 0.5 s now.
- **The Store in six languages**: what it says of each app, watchface,
  language and voice is now in French, Italian and Portuguese too (131 texts
  each; they fell back to English), and so are a new version's notes on the
  watch.
- After a check of every catalogue and page in the five languages: the pages
  of Sensores, Paisaje and Terminal had a word or a line left in Spanish or in
  English, and the packs inside the firmware lacked 60 phrases, the setup
  assistant's among them: a new watch without a card would have asked them in
  Spanish.
- **A v2 that was never calibrated starts from its glass's known window** and
  not from nothing, which put the finger up to 55 px off.
- Time zones in the portal: Mexico has no summer time since 2022, and
  Paraguay is UTC-3 all year. A watch set to Mexico has to choose it again.
- **A smaller firmware**: 340 KB less (4.09 MB to 3.75). The fonts of 24 px
  and up are stored compressed and drawn by a decoder of our own, every glyph
  the same as before (`tools/gen_fonts.py --test`); what never draws (menus'
  logic, the portal, Bluetooth, WPA) is compiled for size. mDNS's task moves
  from internal RAM to PSRAM: 5 KB more of it free. Apps need no change.
  Measured on the watch: five animated faces at the same frame rate.
- **Large text**, in Settings → Accessibility: Settings, the menu,
  notifications, the messages that pop up and the control centre go from
  20/16 px to 24/20. The rows make room (the value under the name, the tiles
  and the grid two to a row) and the page changes as it is switched. Apps and
  watchfaces keep their sizes. A 24 px font more in the firmware (65 KB). Tried
  on the watch.
- **The screen upside down**, in Settings → Screen and in the portal: for the
  other wrist, or a watch that hangs. The touch and the accelerometer turn
  with the picture, so every app and game works as it is. On the pixels sent
  and not in the panel (`aos_flip.h`), so both boards have it. Tried on the
  v2: touch and gestures right, five watchfaces at the same fps both ways, 29
  KB of PSRAM. Full-screen games and video not measured.
- **Gemas, Dados and Flappy no longer show Spanish in the other languages**:
  the level and the chain in Gemas, the number of dice and the last rolls in
  Dados, the points and the record in Flappy.
- The same in Buscaminas (the mines left), Cotizaciones (how old a price is,
  "buy"), the Recorder (today, yesterday, saved, the recordings' names),
  Laberinto, the Level and Radar, after a search of every app. Truco stays in
  Spanish: its calls are the game.

## v0.25.0 — 2026-12-22

**The watch speaks, learns three more languages and races jet
skis in 3D.** A voice that says the time and reads notifications, the system
in French, Italian and Portuguese from the Store, accessibility settings, a
12-hour clock, a faster start, four games and five watchfaces.

- **The watch speaks.** `aos_hal_say()` with PicoTTS (SVOX Pico, Apache-2.0,
  from P4OS) and voices on the card's `tts/` (Spanish, English, German,
  French, Italian; no Portuguese voice). On the S3 the engine makes speech
  in 60–63 % of its length; the first word loads the voice (2–3.5 s), about
  2 MB of PSRAM while it talks and none after 30 s of quiet. `/api/say` in
  the portal. The firmware grows 162 KB.
- **Ready for French, Italian and Portuguese.** The fonts gain Œ œ and "…";
  the portal pages read their texts for languages that travel only on the
  card from `<card>/lang/<xx>/web/<page>.json` (es/en/de stay inside each
  page). Tried with the French pack on the watch: Settings and the apps in
  French, "Couver un œuf" drawn whole.
- **Settings → Accessibility**: **high contrast** (the system's grey text
  much lighter), **reduce motion** (the menu, folders, control centre and
  face flip without animation) and the **hourly chime** (a ding-dong on the
  hour, a short tone on the quarters if asked, never in do-not-disturb).
  Two more with the voice: **say the time** (two clicks of the power
  button say it as a person says it, or in tones with no voice) and **read
  notifications aloud** as they arrive, never in do-not-disturb.
  `POST /api/accion que=decir_hora` says the time too.
  Card apps and watchfaces keep the grey they were built with
  (`AOS_MODULE_BUILD`), so none of them needs this firmware for it.
- **A faster start, and a smaller firmware.** From power-on to everything
  ready, 6.7 s become 4.5 s (measured on the watch). Every boot since the first
  version ran a benchmark of the screen (1.7 s) that only wrote to the log:
  it is now behind `AOS_BOOT_BENCH`. `lua.so` and `python.so` are opened once
  and not twice (about 0.4 s). The portal's pages are gzipped at build time,
  which is also what travels to the browser (`tools/gz.py`), and the
  languages inside the firmware are compressed (`tools/pack_lang.py`): 344 KB
  of flash back.
- **20 KB more of internal RAM.** The fast part of the H.264 decoder was in
  internal RAM from boot to power off, for one app. Now it is loaded when
  Cameras opens a video and freed when it closes it
  (`components/aos_hal/aos_h264_hot.c`, `tools/gen_h264_hot.py`); with no
  room for it, the video is decoded from flash, slower, instead of failing.
  Free at rest: 139 KB, from 118.
- **The translations are in the repository** (`sim/sim_fs/lang`: English,
  German, French, Italian and Portuguese). They were only on one computer.
- **Languages and voices in the Store**: a new *System* category with
  French, Italian and Portuguese, each whole in one download (the system,
  every app and watchface, the portal), and the five voices, from
  `store/system.json`.
- **Fixed: apps installed from the Store kept their Spanish name in the
  launcher** on a watch in English or German whose card had no language pack,
  or an older one: 66 names were missing from the firmware
  (`gen_lang.py embed-names`).
- **Fixed: the voice, and any streamed sound, right after a beep**. The tone
  task keeps the speaker for 5 s after its last note and was never asked for
  it, so what came in that time was not heard: the Basquet narrator, a
  notification that beeps and is then read out loud.
- **Fixed: a message cut in the middle of an emoji** made the voice read past
  the end of its text.
- **The Store keeps as many receipts as it needs** (400 before), written once
  per item, and a watch on v0.24.0 or earlier reads the new catalogue as
  before.
- **The 12-hour clock**: Settings → Time → *12-hour clock* writes "9:05"
  with "p. m." where the firmware shows the time (the status bar, the
  built-in faces, Settings, notifications, alarms, world clock) and says it
  with the part of the day. Modules can follow it with
  `aos_hal_clock_12h()`, `aos_ui_time_hm()` and `aos_ui_ampm()`.
- **Speech ahead of the first word**: `aos_hal_say_prepare()` loads the
  voice before anything is said, for what speaks on a tap.
- **Hablada**, a watchface: the time very large, said out loud on a tap in
  the watch's language, or in tones with no voice.
- **Three more watchfaces:** Fútbol (kick and tilt the ball, a goal on the
  scoreboard that keeps the time), Partidas (a split-flap departures board
  with other cities' time) and Tocadiscos (a turning record, the tonearm as
  the minute hand).
- **Básquet**, a watchface: swipe up from the ball to shoot at the hoop, with
  the time on the arena's scoreboard, a crowd and a narrator.
- **Three games:** Preguntas (trivia, 303 questions in six languages, read
  out loud if asked), Ritmo (a rhythm game with five songs of its own
  synthesised on the watch) and Adiviná quién soy (the word on your forehead:
  nod when you get it, tilt back to pass; 480 words a language).
- **Marejada**, a jet ski racer in real 3D: a software engine on both cores
  (depth buffer, textures, light, fog) over an ocean whose waves move the
  skis, with wakes and spray. Three places, three skis and a speedboat, four
  skies and four seas; race, relay, checkpoints, time trial with a ghost,
  free ride and a race against the paired watch (tried on the Mac with
  messages lost and late, not yet between two watches). Tilt or touch.

## v0.24.0 — 2026-12-21

**Seven apps, six watchfaces, and sharing your Wi-Fi.** A space shooter you
play by looking around, Generala, a sanctuary of mythical creatures, a chess
clock, habits, notes and QR codes; Christmas, retro LCD, falling blocks, an
infographic, a terminal and generative art; and the watch shows its network
as a QR, and how full its watchfaces' memory is.

- **Share this network.** Settings → Wi-Fi → *Share this network* shows the
  saved network's name and a QR a phone's camera joins it with. The firmware
  draws it, so the password never reaches an app; card apps can open it with
  `aos_ui_wifi_share_open()`. Tried with a phone on the watch.
- **The watchfaces' flash, in sight.** Settings → About shows how full the
  internal partition with the installed watchfaces is (on Charlie's watch,
  1.6 of 4.8 MB for 36 faces), the portal's Home too, and the Store says so
  plainly when a face would not fit, instead of failing halfway:
  `aos_hal_flash_fs_usage()`.
- **Room for 96 watchfaces**, built in and modules together (it was 48, and
  43 were in use). The table lives in PSRAM: no internal RAM spent.
- **Three apps:** Reloj de ajedrez (a chess clock for two across a table,
  with increment, delay and an hourglass), Hábitos (habits, weight or mood,
  with its portal page) and QR (your Wi-Fi, contact and links as codes to
  scan; it needs this firmware for the Wi-Fi one).
- **Espectros**, a space shooter played by looking around with the watch in
  the hand (gyroscope and accelerometer), and **Notas**, notes and lists
  written in the portal and ticked on the watch.
- **Generala**, the five-dice game with Argentine rules: alone, against the
  watch or 2 to 4 passing it around, rolled by shaking the watch.
- **Criaturas míticas**, an idle game: a floating sanctuary of ten mythical
  species modelled in Blender, each in four stages, that hatch, grow and
  breed while the watch sleeps.
- **Retro LCD**, a watchface: an eighties liquid-crystal digital watch of its
  own design.
- **Navidad**, a watchface: a Christmas tree under snow that piles up and
  slides as the watch tilts, with the countdown to Christmas and New Year.
- **Bloques**, a watchface: the time built of falling pieces that rebuild
  the digits that change every minute.
- **Three more watchfaces:** Infográfica (six complications round the time),
  Terminal (a console that types the time and the watch's state) and Arte
  generativo (spirographs, Lissajous curves, fractals and flow fields).

## v0.23.1 — 2026-12-20

**An easier first Wi-Fi.** The setup network's screen points straight at the
Wi-Fi form, and the README and the project page walk through the setup step
by step, with pictures. Nothing else changed: the apps and watchfaces of
v0.23.0 stay as they are.

- **Setting up Wi-Fi is easier to follow.** The setup network's screen shows
  the address of the Wi-Fi form, `http://192.168.4.1/wifi`, not the portal's
  home. The README has a step-by-step guide with what to check when the
  watch does not connect.
- **A v1 board runs AmoledOS**, reported in issue #6: the screen, the touch
  and its calibration and the languages work.

## v0.23.0 — 2026-12-20

**Six watchfaces and ESP-IDF 5.5.7.** Faces that look around (the WiFi
networks and Bluetooth devices near, the day's steps, the iPhone's
notifications, the real sky, the world's day and night) and one you draw on
with a finger. No app changed: the apps of v0.22.0 keep loading.

- **Built with ESP-IDF 5.5.7** (and its esp-14.4.0 compiler). The symbol
  table the apps see is unchanged, so every app keeps loading.
  `tools/build_apps.sh` configures an app again when its build was made with
  another compiler.
- **A WiFi scan in the background** for code that cannot wait or own a task:
  `aos_hal_net_scan_start()` and `aos_hal_net_scan_result()`. The simulator
  gets network scans too, with made-up networks.
- **Three watchfaces that look around:** Radar (WiFi networks and Bluetooth
  devices on a sonar; needs this firmware), Jardín de pasos (a plant that
  grows with the day's steps) and Órbita (the iPhone's notifications as
  planets round the time).
- **Three more watchfaces:** Cielo de hoy (the real sky over your city, with
  stars, constellations, planets and the Moon, worked out with no network),
  Mundo (the world map with day and night, and two other cities' times) and
  Touch glow (neon traces under the finger that fade like photoreactive
  paper).

## v0.22.0 — 2026-12-10

**Python, two emulators and nine watchfaces.** MicroPython runs scripts
written in the portal, NES and Game Boy games play on the watch, and nine
new faces, most of them playing with the sensors.

- **Python**: MicroPython 1.29 as an app. The watch lists the scripts of
  `/sdcard/python/apps` and runs them, a mistake is a traceback, never a
  reboot; they are written and sent from the portal's `/python` page, with
  no keyboard on the watch. `python-scripts.zip` brings examples.
- **NES** and **Game Boy** (and Game Boy Color): two emulators as apps of
  their own, for your own games in `nes/` and `gb/` on the card (none are
  included), the picture as large as the screen allows and the buttons
  below it.
- **Five more watchfaces:** Esqueleto (a skeletonised movement with a flying
  tourbillon), Péndulo (a pendulum that swings with real gravity), Lámpara de
  lava, Jardín zen (rake the sand with a finger) and Criatura (a creature
  that lives on the battery).
- **Four watchfaces that read the sensors:** Ferrofluido (a magnetic drop
  that leans with the watch and grows spikes with sound), Ojos (eyes that
  follow the tilt, blink, squint at noise and sleep at night), Horizonte (a
  cockpit's attitude indicator) and Sismógrafo (a pen writing the watch's
  movement on a running strip, and the day as a helicorder sheet).

## v0.21.0 — 2026-12-09

**Three apps, two watchfaces, and updates that are not cut halfway.** The
apps and faces of the December tanda, each designed in the simulator and
used on the watch, all of them in the Store; and a firmware fix that every
watch on v0.20.0 wants: install the update with the screen still and the
watch on the table, since it is v0.20.0 that receives it.

- **New apps: Vuelos**, the aircraft passing near on a wrist radar, with
  each one's card and route (adsb.fi's open data), and **Marcador**, a
  scorekeeper for truco, beans, tennis, padel and a tally counter.
- **New app: Sorteos**, a coin, a wheel and names drawn from your lists,
  drawn by shaking the watch; the lists come from its page in the portal.
- **New watchface: Agujas**, the time written by twenty-four small clocks
  whose hands turn together when the minute changes.
- **New watchface: Crono**, a chronograph that works: the dial of an
  expensive watch on the whole screen, round or in the screen's shape, with
  a tachymeter, three subdials and a date; two marks on the right edge start,
  stop and reset it. Six backgrounds and steel or gold, on its page.
- **Updates no longer cut by the watchdog.** On v0.20.0 two uploads in a row
  reset the watch halfway: a read of the accelerometer over I2C waited out
  the flash write and kept CPU 1 from its idle task for over 5 s. The I2C
  interrupt now runs from IRAM during flash writes
  (`CONFIG_I2C_ISR_IRAM_SAFE`, about 3.5 KB of internal RAM), and nothing in
  the background talks I2C while an update is being written. Two uploads with
  the screen on and an animated face went in.
- **Room for 48 watchfaces** (24 before: seven built in and seventeen
  modules filled it, and the eighteenth never showed). The table moved to
  PSRAM.

## v0.20.0 — 2026-12-05

**Five apps, a watchface that listens, and the apps' settings on the card.**
A firmware and every app together: the apps are rebuilt for the new
firmware (app ABI 3), so update the watch first (Settings → Update) and then
the apps from the portal's Store.

**New apps**, each designed in the simulator and played on the watch:

- **Lumbre** — a turn-based roguelike in pixel art, ported from P4OS: twelve
  floors of a well, four heroes, fourteen monsters and four guardians.
- **Palabra** — guess the five-letter word in six tries, in Spanish, English
  or German: the word of the day is the same on every watch.
- **Caños** — join the tank to the drain before the liquid runs: six plants
  with their own liquid, turning pipes or completing the run.
- **Bolos** — ten-pin bowling thrown with a swing of the arm: hold the ball
  with the thumb, swing and let go, and the accelerometer reads the throw.
- **Crucigrama** — a 5×5 mini crossword a day in Spanish, English or German,
  the same on every watch, with a calendar of the past ones.

**New watchface: Eco**, lines round the time that move with the sound of the
room while the screen is lit; style and colours from its page in the portal.
12 frames a second (20 with "more fluid"); the microphone is closed while the
screen is dimmed or off.

**The card apps keep their preferences on the card.** The NVS (24 KB, shared
with the WiFi and the Bluetooth bonds) was full in v0.19.0, which only
patched it by sending what did not fit to a file in the flash. Now each card
app has a file of its own, `<card>/data/<app>.prefs`; the firmware, its own
apps and the watchfaces stay in the NVS, which works without a card.

- **Nothing to do:** a record from before moves to the card the first time
  its app reads it, and leaves the NVS once it is written there. On the
  test watch the NVS went from 373 keys to 253 after three apps.
- **No app changed a line:** the build sends their `aos_hal_pref_*` to the
  new `aos_hal_app_pref_*`. Keys shared with the portal or a watchface
  (Radio's stations, the cameras, the weather, Home Assistant) stay in the
  NVS.
- **Writes wait half a second** and go in one: a write on the card costs
  about 120 ms, against a few ms in the NVS. Power-off, the night's deep
  sleep, restarts and disk mode write what is pending first.
- **The portal's backup** carries the apps' files too, and restores them.
- **App ABI 3.** Apps built now need this firmware; the Store of an older
  one says "update the watch first". Apps from before (ABI 2) still load and
  keep using the NVS until they are updated.
- `tools/install_apps.sh` cuts a big pack into parts from the current pack
  every time, and waits longer for each part: it used to upload an old copy.

## v0.19.0 — 2026-11-29

**Fifteen apps and six watchfaces, all in the Store, and settings that stay.**
A firmware (the settings fix below; nothing else in it changed), and the
biggest batch of apps since the first release. Each was designed in the
simulator and played on the watch before it came in, and every one is in the
portal's Store: a watch on v0.18.0 installs them from there, or updates the
firmware from Settings → Update. The apps of earlier releases are unchanged.

**Games**

- **Gecko** — an endless runner in 3D: a gecko rendered in Blender, in four
  skins, sprinting down causeways over a jungle, a lost temple and a desert;
  three lanes, jumps, slides and bends taken with the wrist. 18.8 to 19.5 fps
  on the board, after an optimisation that took the sprites from 34 to 17 ms
  a frame and the floor from 28 to 19, with nothing in internal RAM.
- **Fusión** (the 2048 of P4OS's *sumar*, remade for this screen), **Ruedas**
  (wheels of beads that cross), **Vitral** (glass falling into lead; a row of
  one colour is worth triple), **Parejas** (the memory game), **Cauce** (slide
  the wooden pieces until the groove carries the ball), **Sudoku** (five
  levels, 6×6, Diagonal, Killer and a daily board), **Solitario** (TriPeaks,
  Golf, FreeCell and Pyramid), **Tablero** (four in a row, reversi and
  draughts), **Hockey** (air hockey), **Asteroides** (neon rocks, a campaign of
  twelve sectors), **Flipper** (a pinball upright like the screen) and
  **Mate en dos** (chess puzzles from the Lichess database, CC0).
- **Parejas, Tablero and Hockey** also play across two watches, over the
  link: fourteen apps on it now. Their two-watch modes were tried with two
  simulators linked over UDP, not on two boards.

**Tools**: **Metrónomo** (30 to 250 BPM, tap tempo, nine time signatures;
in the simulator no drift and no jitter over five minutes) and **Respirar**
(guided breathing: 4-7-8, box, coherence and your own, and the days in a
row).

**Watchfaces**: **Moon** (the phase as your hemisphere sees it, the Sun's
and the Moon's rising and setting worked out offline, the month's calendar),
**Gecko** (the game's gecko living on the glass), **Photo** (a photo from the
card, chosen and cut on its page), and **Rain**, **Fire** and **Plasma**
(the time over code rain, the demoscene's fire and a plasma that follows the
tilt).

**Settings that would not stay: the NVS was full.**

- The preferences share a 24 KB NVS partition with the WiFi and the Bluetooth bonds, and by
  2026-11-29 it held 365 keys (Monster Hop alone 95); every new write failed
  in silence. What showed was a watchface that went back to the old one
  after choosing another, and the WiFi failing to save its own settings.
  Now a preference the NVS refuses goes to a file in the internal flash
  (`/spiffs/prefs.kv`) and is read from there; a key lives in one of the two
  only. The apps see the same calls and need no rebuild. A write that goes
  to the file takes ~0.35 s on the board (the file is rewritten whole), so
  only what does not fit pays it. Measured on the board: the NVS full (630
  of 756 entries), 60 keys and the watchface written to the file, all of
  them back after a restart.
- **The portal's backup can erase a preference:** a line `x<TAB>key<TAB>`
  in what `POST /api/respaldo` receives takes the key away.

## v0.18.0 — 2026-11-25

**The watch updates itself, and the portal has a store.** Settings → System → **Update** looks at the
latest published release on GitHub, says whether it is newer than what runs,
with its notes in the watch's language, and on a tap downloads it straight
into the idle half of the flash: hashed as it arrives, and set to boot only
when its size and SHA-256 are the published ones. Restarting is a long press;
the new version boots on trial as one from the portal, and the page offers to
go back to the previous one, which stays in the other half. The portal has
the same in `GET/POST /api/update` ([docs/UPDATE.md](docs/UPDATE.md)).

- Each release carries one more file, `amoledos-update.json`, written by
  `tools/gen_update.py`. This is the first: from v0.18.0 on, the next
  versions arrive at the watch by themselves. v0.17.0 and earlier have no
  such page, so getting to v0.18.0 is the usual portal OTA.
- Measured on the board: 4.08 MB from GitHub over TLS (two redirects, the
  last to `release-assets.githubusercontent.com`) in 48 s, 82 KB/s, the flash
  being written as it comes; 4.10 MB from the local network in 42 s. Free
  internal RAM went from 157 KB to 147 at its lowest during the TLS download.
- **The Store**, a page of the portal (`/tienda`, under Apps): the apps and
  watchfaces of the latest release with their icons, pictures and a line
  about each in the watch's language, and Install, Update, Update all and
  Remove. The watch downloads every file from the release itself, hashes it
  as it arrives and puts it in place only when it is the published one; the
  page only says what to fetch, and the watch accepts nothing but the
  release's addresses and the places an app's files may go. Apps copied by
  hand are recognised, once checked, as the catalogue's. Each release carries
  `amoledos-store.json` and one file per piece (`tools/gen_store.py`,
  [docs/STORE.md](docs/STORE.md)).
- **A newer firmware under an older language pack.** A card's
  `_sistema.lang` used to replace the firmware's catalogue whole, so a
  firmware with new strings showed them in Spanish under an older English or
  German pack. What the card's pack lacks now comes from the firmware's own.
  A new `lang.zip` comes with the release all the same.
- **A watch whose date was 1970.** The RTC can keep the time of day and lose
  the year, and nothing syncs over NTP by itself after a restart: the face
  showed the right time and every certificate was "not valid yet". The
  update syncs the clock first when the date is impossible.

## v0.17.0 — 2026-11-10

**The portal, easier to move around, and the Landscape from a city or a
beach.** A firmware (the portal is in it), the Landscape's new module and its
page in `apps.zip`'s `faces/`, and four pages that lose a button the portal
now puts itself (Home's and the Pet's, Lua's and the template's). The other
faces and every app are those of v0.16.0; so are the language packs.

**The portal.** No change on the watch's screen.

- **A side menu instead of the ribbon.** The pages were a row of pills above
  the content, and with the card's apps and faces they were three rows with
  no way along them. Now a column on the left (a drawer on a phone, opened
  from a bar that keeps the battery and the network in sight), in groups that
  fold: Watch, Network, Apps, Watchfaces. A search box (`/` from anywhere,
  Enter opens the first match) and a star on each page that pins it to the
  top; what is pinned and folded is remembered by the browser. The watch's
  name is beside the logo and in the tab's title.
- **Home shows the screen**: a capture of what the watch is drawing, with
  back, watchface, menu, wake and screen off beside it. It is taken by itself
  only while the screen is lit; a tap on it wakes the watch and looks again.
- **"Open on the watch" on every app's page, "Use this watchface" on every
  face's**, beside the title, added by the portal (the pages that had their
  own lost it).
- **When the watch stops answering** the portal says so and keeps asking,
  every 3 s; when it is back the notice goes, and after an update the page
  reloads itself and Home says which version it is running.
- **The pages' stylesheet and script are fresh after an update**: they are
  served with an ETag of the build instead of an hour's cache, which left the
  new pages with the old menu until a reload without the cache.
- Home (the face) against a real Home Assistant: tried, lights and a sensor.

**The Landscape, from a city or from a beach.** The face had one place, a
valley; it has three, chosen with a tap on the time or on its new page,
`<watch>.local/face_paisaje`, and kept in `face_paisaje.cfg`.

- **City**: two rows of buildings over a street. The windows and the street
  lamps light as the day goes (a few under a heavy sky), the street mirrors
  the lamps when it rains, the chimney smokes under 12 degrees and the wind takes
  the smoke, snow stays on the roofs and the cars go slower on it.
- **Beach**: the sea takes the sky's colour and carries the sun's road, or
  the moon's; its edge runs up the sand and back, further in a wind; the
  parasol is open only on a fine calm day, the sailing boat stays in when it
  rains, and the palm bends as the valley's tree does.
- A tap below the time is still tomorrow's forecast.

In the simulator: the three places by day, at dusk, at night, in rain, fog,
snow and a storm; the page saving and the face reading it; the taps. On the
v2 board, a cloudy night with the real forecast: the place changed through
its file and seen in a capture, and by `/api/status` the valley 19 fps and
18 % of the time drawing, the city 19 and 18 %, the beach 19-20 and 19-23 %;
the internal heap 141-155 KB. Not tried on the board: rain, snow and a
storm, which draw every frame, and the taps by hand.

- **The portal read the screen's state one off**: `display` is 0 lit, 1
  dimmed, 2 off, and the pages took 1 for lit and 2 for dimmed, as the
  development server sent it. On the watch the chip said "screen off" with
  the screen lit, since the first release. Found while measuring this.

Tried in the development server (`tools/portal_dev_server.py`), wide and at a
phone's width, and on the v2 board by hand from a browser; there, too, that
the shared files are answered with a 304 to the ETag they were sent with. A
capture asked while the screen is dimmed is slow (over ten seconds); Home
asks by itself only while it is lit.

## v0.16.0 — 2026-11-10

**Four more watchfaces, and all of them drawn faster.** Nine faces in
`apps.zip`'s `faces/` (the four new ones, and the five of v0.15.0 rebuilt),
the language packs, and a firmware that gains a way to measure a face. The
new faces load on v0.15.0's firmware as it is; the apps are those of v0.14.0.

- **Words**: the time written out on a grid of 11x10 letters, in Spanish,
  English or German ("SON LAS DIEZ MENOS CUARTO"), following the watch's
  language or the one a tap chooses; the minutes over the five are four dots.
  The face that was once taken out of the firmware for its 110 LVGL objects,
  now one canvas.
- **Pet**: a small animal under the time, made of parts drawn every frame:
  six animals in nine colours. A tap on it strokes it, a shake makes it
  dizzy, it sleeps at night and with the battery under 15 %, and eats while
  the watch charges. A tap on the time changes the animal (left) or the
  colour (right); its name is set at `/face_mascota`.
- **Aquarium**: seven fish that wander, come for the food a tap drops, dart
  away when touched and scatter at a shake; bubbles rise towards "up".
- **Landscape**: a valley whose sky is the hour's (the place's real sunrise
  and sunset) and whose weather is Open-Meteo's for the Clima app's place:
  clouds, rain, snow, fog, lightning, wind. A tap shows tomorrow's.
- `faces/common/face_draw.h`: soft-edged ellipses, lines and triangles, and
  `fd_show()` to present only the rows that changed.
- **Measuring a face on the watch**: `/api/status` has `face`, `face_fps` and
  `face_busy` (`aos_watchface_stats`): the frames a second `frame()` really
  ran, and the share of the time spent in it.
- **The animated faces push to the panel a strip at a time**, each strip
  made while the previous one is on its way, and only the runs of rows that
  changed; the second full-screen buffer they kept is gone (330 KB of PSRAM
  less per face). The Kaleidoscope went from 15-16 fps to 19; the faces of
  v0.15.0 are rebuilt with it. Everything stays in PSRAM: the strips were
  tried in internal RAM (29 KB) and gave the same frame rate.
- Measured on the board: Words 19 fps and no work between changes, the Pet
  19 at 16 % busy, the Landscape 19 at 18 % (a cloudy night), the Aquarium
  21 at 65 %. The Water with the charger's bubbles had fallen to 14 fps and
  now asks the wave only near the surface.

Tried on the board: the four faces installed and by hand (the taps, the pet,
the fish, tomorrow's weather), the Landscape with the real forecast, the
frame rates above and the internal heap with each face up (142-157 KB).
Not tried yet: a boot with the card out, and Home against a real Home
Assistant.

## v0.15.0 — 2026-11-01

**Watchfaces from the card, animated and that you can touch**
([docs/FACES.md](docs/FACES.md)). Firmware, five watchfaces on the card
(`apps.zip` has them in `faces/`, for the card's `/faces`) and the language
packs; the apps are those of v0.14.0.

- **A watchface can be a module of its own**, `face_<x>.so`, built like an
  app (`faces/`, `tools/build_apps.sh face_x`). The card delivers them in
  `/faces`; at boot, before the UI, the watch installs into the flash
  (`/spiffs/faces`) whatever the card has new or newer, and registers every
  installed face. The chosen face is mounted from the flash, so it is there
  with or without a card; a face whose file went away falls back to the first
  that loads and comes back when it is found. Only the face on the screen is
  in memory. What is installed is read from one index (`faces.idx`): the
  faces cost a boot 34 ms (asking SPIFFS about each one cost 0.6 s).
- **Five new faces**: **Water** (the battery as water that stays level with
  the ground and sloshes when you move the wrist, bubbles when you shake it
  or charge it, a ripple where you tap), **Kaleidoscope** (twelve mirrors;
  tilt turns the tile, a tap makes the colours flow, a shake drops in a new
  tile), **Home** (the time and four entities of Home Assistant; a tap
  toggles a light or a switch; its list is chosen at `/face_casa`, and with
  none it shows the Sensores app's), **Sand** (an hourglass with no glass: a
  handful a minute, a colour every ten minutes, piling on the digits and
  pouring when tilted, drained on the hour) and **Orbits** (the time as
  planets and a comet, stars in three layers of parallax).
- **What a face gets from the host**: an animation timer that exists only
  while the face is lit on the screen (none dimmed, so light sleep is not
  woken), the touch (press, move, release, tap, long press), gravity in the
  screen's axes (`aos_watchface_gravity`), its own language catalogue, and
  the panel itself: an animated face pushes its frames straight to it when
  nothing is drawn over the face (`aos_watchface_can_blit`), and its canvas
  is brought up to date just before LVGL next draws it. The animated faces
  share `faces/common/face_common.h`. Measured on the board: Water and Sand
  29 fps, Orbits 24, the Kaleidoscope 15-16 (9-10 through LVGL).
- **A bigger picker**: 70 px buttons for a finger, the face's name large,
  "3 / 12" instead of a dot per face, and a swipe sideways for the next or
  the previous face. **A double tap on the clock opens it** too, on every
  face. The registry holds 24 faces (12 before).
- **Removing a face** from the portal's `/ajustes` (*Watchfaces from the
  card*, `POST /api/esferas/quitar`): out of the registry, the flash and the
  card; its settings stay. Removing the face on the wrist puts the first one
  in its place. A face's page (`face_x.html`) is served at `/face_x` and
  listed in the portal's ribbon; `dir=faces` writes into the flash.
- **Making your own**: [docs/FACE-GUIDE.md](docs/FACE-GUIDE.md), from the
  template `faces/face_hello` (the time, a ball that rolls with gravity, a
  tap) to giving the `.so` to someone. The template is not among the
  release's faces.
- **Changing the language rebuilds the face**: before, a face kept the old
  language until its texts next changed (the date, until midnight).
- **The modules no longer get the portal's security API**: regenerating
  the symbol table would have lent them `aos_access_*` (approving a browser,
  the token for scripts); `tools/gen_symbols.py` leaves the prefix out. It
  lends `__bswapsi2`, which gcc turns a byte swap into on the S3.
- **The release's ELF no longer carries the build machine's paths** (its
  debug information had them ~10,000 times): `-fdebug-prefix-map` writes the
  project as ".", the IDF as "/IDF" and the rest of the home as "~".
- Tools: `install_apps.sh` uploads faces into the flash and restarts the
  watch over wifi when there is no serial cable; `build_apps.sh`,
  `gen_lang.py`, the simulator (`AOS_SIM_FACE=face.agua`) and
  `portal_dev_server.py` know `faces/`; `fake_ha.py` answers
  `|default('',true)` and gives its sensors units.

Tried on the board: the install from the card and the update from it, the
upload through the portal, removing (the face on the wrist too), the picker
by hand, the five faces and their frame rates, the boot's 34 ms. Not tried
yet: a boot with the card out, and Home against a real Home Assistant.

## v0.14.0 — 2026-10-14

**Updates that no longer cut, readable crashes, and a quieter Bluetooth
link.** Firmware only; the apps, their pages and the language packs are
those of v0.13.0. Releases carry the firmware's ELF from now on
(`amoledos.elf.xz`).

- **A core dump says which firmware made it, and is decoded only against
  that ELF** (from P4OS). `GET /api/coredump?info=1` reads the ELF sha from
  the dump's notes (16 characters now) and tells whether it is the running
  firmware's or the other slot's, with its version, task and pc; the
  portal's *Log* page shows it, to download or erase. `tools/coredump.sh`
  decodes it against `build/elf/<sha>.elf`, which `install_fw.sh` keeps for
  every firmware it installs (`tools/elf_keep.sh`), or the release's
  `amoledos.elf.xz`, and refuses without it. Releases carry their ELF from
  now on. Tried on the board: the test panic decoded to the very `abort()`,
  and the refusal with its ELF away.

- **An over-the-air update no longer restarts the watch halfway.** The
  image's ~4 MB used to be erased in one go before the upload: for that
  long the flash driver kept a core busy, the task watchdog fired, and the
  panic handler hung writing the core dump with the erase half done, so the
  chip's hardware watchdog reset it (boot reason "watchdog", no dump, the
  phone dropped; 1 upload in 6, seen with the console on the cable). Each
  sector is now erased as its data arrives, and the Wi-Fi leaves power save
  before the upload starts. On the board: 8 uploads in a row, none cut, the
  phone connected throughout; an upload takes ~45 s instead of ~30.

- **Bluetooth: the watch asks for encryption only if the iPhone did not**
  (from P4OS). A bonded iPhone encrypts the link by itself as it
  reconnects; the watch's own request, started at the same instant, was a
  second security procedure that ended in "encryption failed (13)" 30 s
  later. Now the watch asks 1.5 s after the connection, and only on a link
  still not encrypted (what starts a new phone's pairing). On the board,
  reconnecting the paired iPhone: 2 failures in 3 before, none in 4 after.

## v0.13.0 — 2026-10-14

**The portal's security**, brought from P4OS and made for a watch: other
sites can no longer drive the watch through your browser, and off a trusted
network the watch approves each browser with a tap. Firmware and the
language packs; the apps and their pages are those of v0.12.0.

- **The portal refuses requests from other sites and other names**
  (docs/SECURITY.md, from P4OS). A page from anywhere could make your
  browser send the watch a form or a simple `fetch`, and the API acted on
  it (delete a file, change the Wi-Fi, install firmware): the API now
  answers only the portal's own pages (`Sec-Fetch-Site`, `Origin`); curl and
  the scripts are not affected. And against DNS rebinding the portal answers
  only to its IP or its own name (421 otherwise). Every answer carries
  `nosniff` and `X-Frame-Options: DENY`. Tried on the board with the
  requests a browser sends.
- **Off a trusted network, the watch approves each browser**
  (docs/SECURITY.md). Trusted networks are chosen on the watch (Settings >
  Wi-Fi, *Web portal*); the network the watch is on when this firmware
  first runs becomes trusted. On any other network the portal asks the
  watch: the watch wakes with *Allow this browser into the portal?* and a
  code the browser shows too, and a tap gives that browser a session (an
  HttpOnly cookie, kept in RAM). Refusals make the next request wait longer.
  The cable and the watch's own access point need nothing. Scripts send a
  token, `AOS_TOKEN`, shown in the portal's Settings, *Security*; a backup
  neither carries nor restores the trusted networks or the token. Tried on
  the board: the first-run rule, the API closed and open by token, the
  watch's prompt in English, a session given, used and ended, a refusal and
  its wait.

## v0.12.0 — 2026-10-14

**A faster boot, apps that bring their own portal page, and the previous
boot's log**, all brought from P4OS. Firmware, and the apps' pages for the
card (`apps.zip` now carries them); no `.so` changed.

- **The boot scan remembers the card's apps.** What each `.so` says about
  itself (name, icon, colours, flags) is kept in `/spiffs/data/apps.cache`,
  checked by file name, size and date and by the firmware's ELF hash, so only
  new or changed modules are opened at boot: on the board the scan went
  from 2820 ms to 396 ms (41 modules), and the apps are in the launcher at
  4.5 s of boot instead of 6.9 s. The first boot after an update opens them
  all once.
  `lua.so` is not cached: its apps are the scripts on the card (docs/MENU.md).
- **An app brings its own portal page**, `apps/<app>/web/<app>.html`, which
  goes next to its `.so` (`/sdcard/apps/<app>.html`) and is served at
  `/<app>`: a new app with a web page needs no firmware, and a page is
  updated with one upload and a reload, without restarting the watch. The
  ribbon lists them from `GET /api/paginas`, under the app's translated name.
  `apps/hello_app/web/hello_app.html` is the template (docs/PORTAL.md, "The
  apps' own pages").
- **Ten pages moved out of the firmware into their apps**: Weather, Rates,
  Cameras, Radio, Maps, Sensors, Remote, Pixel Art, Lua and the 3D viewer,
  238 KB of flash. Their addresses are the same (`/radio`, `/clima`...),
  except the 3D viewer's, `/visor3d`, to which `/3d` leads. Their JSON APIs
  stay in the firmware. **Updating from a release: copy the `.html` files
  of `apps.zip` to the card's `apps/` folder with the `.so` files**, or those
  pages are missing.
- **Going from one Lua script to another restarted the watch** (a
  CacheError: the code of the open script unmapped). The loader's `dlopen`
  hands back a module already loaded without counting it and `dlclose`
  unloads it outright, so closing one app of `lua.so` took the code from
  the next. Every close goes through `module_release()` now, which keeps a
  module while one of its apps is alive (the fix P4OS made for Python).
  Reproduced and tried on the board.
- **The previous boot's log survives the restart.** The log ring is 64 KB
  now (16 before) in a part of PSRAM a restart does not clear, and each
  line is pushed out of the cache as it is written. After a panic, a
  watchdog or a restart, `/registro` shows "the previous boot" with how it
  ended (`GET /api/log?prev=1`, `X-Motivo`); a power cut loses it.
  `POST /api/coredump/test` panics on purpose to try it. Tried on the board:
  after a software restart and after a panic, the last line kept is the
  last one written.
- `tools/install_apps.sh` uploads the pages too, and does not restart the
  board when only pages went up (`PAGES=1` for just the page).

## v0.11.0 — 2026-10-10

**BLE: a Bluetooth LE scanner and analyser for the watch**
([apps/ble/README.md](apps/ble/README.md)), brought from P4OS with the same
firmware API. Firmware and a new app (`ble.so`, which needs this firmware);
the other apps are those of v0.10.1.

- **The app** (`aos.ble`): who is around (sorted, filtered, the signal and
  its last 30 seconds), a radar by estimated distance, a finder that beeps
  faster as you get closer, the readings thermometers broadcast (BTHome,
  pvvx/ATC, MiBeacon, Govee, Ruuvi, SwitchBot, Qingping, Inkbird, Eddystone
  TLM; the encrypted ones with their key), the statistics of the air, every
  AD structure explained with its bytes, and a GATT explorer for the
  devices that take a connection. A CSV of the sensors on the card. It
  scans only while open and keeps the screen on meanwhile.
- **Firmware: `aos_hal_ble_*`**, the apps' scanner and a GATT client of
  their own (`components/aos_ble/aos_ble_scan.c`): every packet heard into a
  ring in PSRAM, and one connection as a central with its own GAP callback,
  so the phone's code never sees it. `CONFIG_BT_NIMBLE_MAX_CONNECTIONS` goes
  from 1 to 2. `tools/gen_symbols.py` lends only that prefix of `aos_ble`.
- **`/api/ble`** drives the same calls from the Mac to measure: packets a
  second, devices, losses, memory, a GATT connection.
- **The simulator** has a made-up neighbourhood (`sim/ble_sim.c`), and a
  crowd with `AOS_SIM_BLE_CROWD=N`.
- **Measured**: scanning at 100 % did not slow the WiFi down and internal
  RAM does not move; the second connection costs nothing measurable at
  rest. The GATT client connects at 15-30 ms: with NimBLE's default a stock
  Xiaomi thermometer asked for it mid-discovery and the request in flight
  was lost (ATT timeout 7 times in 13); now 17 in 17.

## v0.10.1 — 2026-10-03

**The watch pairs from the iPhone's Settings.** Firmware only; the apps
and the language packs are those of v0.10.0.

- **The watch shows up in the iPhone's Settings -> Bluetooth**, under Other
  Devices, and pairs from there: LightBlue is no longer needed. iOS lists
  there only accessories of the kinds it handles, so the watch now
  advertises the HID service UUID (0x1812) next to the ANCS solicitation,
  as Espressif's own ANCS example does, with no HID service behind it. The
  advertising packet carries the name shortened to "Amol"; the whole name
  and the appearance (a watch) go in the scan response, and the list shows
  "AmoledOS". Pairing, ANCS, AMS, the phone's battery and its clock all
  checked again on an iPhone 15 Pro Max. A watch already
  paired through LightBlue keeps working; to try the new way, Forget it on
  the phone and pair again.

## v0.10.0 — 2026-09-28

**Monster Hop: the Lost Valley and Abyss Bay, and the map becomes a hub.**
Two new zones of four levels each, 24 in all
([apps/monsterhop/README.md](apps/monsterhop/README.md)):

- **Lost Valley**: raptors that stalk and pounce, triceratops that charge,
  pterodactyls that swoop, packs of compies running across like traffic;
  tar pits, lava cracks that glow and then erupt on a clock, volcanic rocks
  that fall where their shadow warns. The lair is a chase: the T-Rex runs
  Tommy up the valley.
- **Abyss Bay**: fish-men that rise out of the water, crabs that snap
  sideways, jellyfish, piranha pools not even a raft survives; the tide
  floods and drains the quays, waves push, whirlpools drag. The lair is the
  Kraken's: tentacles slam where their shadow shows first.
- **The map is a hub**: Zombie Town, the Lost Valley, Werewolf Forest and
  Abyss Bay are open from the house; the castle asks for 12 stars and the
  desert for 24. 24 stickers, two new trophies, a theme for each zone.
- **Every level audited**: `mhh bot` plays each one with a Tommy the
  monsters cannot hurt, testing every hop on a copy of the game, pushing
  crates and pulling levers; it wins all 24. It found Main Street's lamps
  standing on the bridges, now moved.
- **Memory**: only the monster kinds a level uses get palettes and rigs,
  so eight more monsters cost the old zones nothing. Measured on the two
  boards, memory free while playing: the castle's lair 128 / 220 KB, the
  Lost Valley 375-542 KB, Main Street 629 KB with four frame buffers.
- **The key race changed its protocol** (2): both watches need v0.10.0's
  `monsterhop.so`. The pack is 17.7 MB, three parts for the portal.

The same game on macOS and Windows, in HD and with two players on a split
screen, is [charliejgallo/MonsterHop](https://github.com/charliejgallo/MonsterHop);
its code lives here under `MH_DESKTOP` and leaves the watch's build as it
was. The firmware only changes its embedded language packs.

## v0.9.1 — 2026-09-27

**Mapas: the centre of a city at z15 about three times faster.** Measured
on the board over the Obelisco, the same view rendered six times: 925 →
280 ms at z15.0, 785 → 375 at z15.5, 480 → 270 at z16. The street names
went from 524 ms to 90 (turned glyphs in fixed point, in a tight box, level
ones unturned, a binary search along the street); buildings are no longer
drawn at z15.0, where their fade-in left them the colour of the land (155
ms); lines up to 4 px take the fast path; small polygons fill with their
edges on the stack, and buildings without anti-aliasing. What was tried and
lost is in [docs/MAPS.md](docs/MAPS.md#the-centre-at-z15-v091). Only
`mapas.so` changed; the firmware is v0.9.0's under a new version number.

## v0.9.0 — 2026-09-27

**Mapas: a street map on the watch.** OpenStreetMap's data as vector tiles
from OpenFreeMap (no key, no quota), drawn by the watch in a dark style for
the AMOLED; everything measured in [docs/MAPS.md](docs/MAPS.md).

- **The app** (`apps/mapas`, `demo.mapas`): drag with a flick, pinch, double
  tap, + and −, street names along the streets, a scale and the attribution.
  A background task renders into a buffer bigger than the screen and the
  frame goes out in strips of internal RAM: 28-31 fps panning and 29 pinching
  on the board, a render of the centre of Buenos Aires at z13 in 240-320 ms
  and at z15 in ~70 ms. Tiles come from RAM, the offline packs, the card's
  cache (`maps/cache/`) and the network, one download at a time.
- **Zones**: saved from the portal or from the watch ("Save this view"),
  listed in the app's ≡ menu, and "Show it on the watch" from the portal.
- **Offline**: the portal's new `/mapas` page downloads what its map shows,
  packs it for the card (`maps/*.amp`) with an index of every name
  (`maps/*.idx`); `tools/map_pack.py` does the same from the command line.
- **Search**: a 3 x 4 keypad like an old phone's (multi-tap), over the
  downloaded zones' names and, online, Photon, which adds street numbers.
  The place found gets a pin. The zones' index (AIX2) has a key per word,
  sorted, and is searched by blocks: 199 ms over the city and Greater Buenos
  Aires together, where reading it whole would have been ~17 s.
  `tools/map_pack.py --reindex` rewrites an index of the first format.
- **The portal's size estimate is measured** on a sample of the zone's
  tiles: 15.1 MB for the city (15.6 real; the first version said 35).
- **Firmware**: the `/mapas` page and the `maps` folder for the file API.

**Languages, audited end to end** ([docs/I18N.md](docs/I18N.md#audit-before-v090-2026-09-27)):
the English and German packs embedded in the firmware were v0.7.0's, so
without the card's packs Radio showed in Spanish; they carry all 40
catalogues again. Lua's "no scripts" message had never been translated. The
pseudolocalisation pack lacked Cámaras, Radio and Mapas. The layout sweep in
Spanish, English, German and pseudo found no regression, and now also opens
Mapas' list, keypad and results.

**README**: the app counts were three releases old (20 built-in apps and 40
on the card, sixty in all; eleven on the link), and Mapas is in it.

## v0.8.2 — 2026-09-26

**Cámaras: opened in fill mode, no labels over the picture.** The app
remembers whether it was left showing the whole picture (fit) or the whole
screen (fill). Opened in fill, it still showed the camera's name and the
numbers on top of the picture, and on the watch they flickered each time they
changed. They follow the mode now. Only `camaras.so` changed. The firmware is
v0.8.1's under a new version number.

The README's app table now has Cámaras, with pictures from the simulator of
the U.S. National Park Service's North Entrance webcam at Yellowstone (public
domain).

## v0.8.1 — 2026-09-26

**Radio: AAC and HLS, and uploads that no longer reset the watch.**
Everything is measured in [docs/RADIO.md](docs/RADIO.md).

- **AAC:** AAC-LC, HE-AAC and HE-AACv2 streams play, through Espressif's
  `esp_audio_codec` on the board and libavcodec in the simulator. The format
  is told from the bytes, not from the server. HE-AAC costs 25-28 % of one
  core and HE-AACv2 38 %; four minutes of HE-AACv2 with the screen off, 0
  underruns. The dial and the info card say which one it is.
- **HLS:** `.m3u8` stations play: master playlists (the audio variant up to
  160 kbit/s is chosen), live playlists joined three segments from the end,
  MPEG-TS and packed-audio segments. fMP4 and encrypted HLS are refused with
  the reason. Segments are told apart by name, because a server that stitches
  ads in kept its media sequence at 1.
- **WiFi power save** goes off while a segment or a playlist is fetched and
  while a station reconnects: a 6 s HLS segment took up to 5.7 s to arrive in
  modem sleep. Five minutes of HLS with the screen off, 0 underruns.
- **OTA with a station playing no longer resets the watch.** The decoder,
  slowed by the flash writes, starved core 0's idle task and the task
  watchdog fired halfway through the upload. The player now stops when an
  upload begins, the decoder always leaves its core a tick every 100 ms, and
  the WiFi stays out of power save during the upload. Four uploads in a row
  with a station playing and the screen off: four took.
- **The /radio page** searches for everything the watch plays (MP3, AAC,
  AAC+, HLS), marks the rest in red, and its first list has 33 stations, 8 of
  them AAC or HLS.
- The reader's stack is 9 KB (it had 360 bytes to spare on some https
  servers); its big buffers moved to the heap.

## v0.8.0 — 2026-09-26

**Radio: internet stations on the watch.** A new app, `Radio`, and a portal
page, `/radio`. Everything is measured in [docs/RADIO.md](docs/RADIO.md).

- **The sound is the firmware's.** A station is one more source for the MP3
  player: the same decoder, ring and writer, so it keeps playing with the app
  closed, the control centre drives it (it shows the song, or the station
  between songs) and an app that opens the speaker pauses it.
  `aos_hal_radio_play(list, n, i)` takes the app's keys, and next/previous
  walk them from anywhere.
- **What plays:** MP3 over `http://` and `https://` - Icecast, Shoutcast and
  the big stations' CDNs - following redirects (relative ones too) and
  `.pls`/`.m3u` playlists, with the ICY titles taken out of the stream and
  shown when their song is heard. AAC, Ogg and HLS are refused with the
  reason. A dropped connection is retried on its own; a pause of more than
  20 s resumes live.
- **The app:** a front panel from the sixties. A lit dial with the station,
  the song, its artist, the stream's format and the cover; a needle that
  travels over a numbered scale to the key on air; mute, previous,
  play/pause, next, the stream's data; volume; nine keys with LEDs. The cover
  is the song's, looked up on iTunes by its title (only taken when the artist
  matches; can be turned off), else the station's logo.
- **The page:** what plays with its controls, the nine keys (drop a station
  on one, drag to swap), a list of stations kept on the card (25 checked ones
  to start with), a search in radio-browser.info that marks what the watch
  cannot play, an address by hand. Logos are drawn in the browser.
- **Measured:** 1.2-1.3 s to sound over http, 3-4 s over https with a
  redirect; four minutes with the screen off, 0 underruns; 17.9 KB of
  internal RAM while playing and none at rest; 11-12 % of one core.
- **WiFi:** power save goes off while a station connects (a TLS handshake in
  modem sleep took 6-10 s), and while one plays the watch never drops to the
  deepest modem sleep with the screen off.
- `aos_audio_open_src()`: MP3 from a function instead of a file.
  `/api/player` says whether it is a station (`live`) and the reader's stack.
  The Music app no longer takes a station for a track of the card.
- The simulator plays stations for real (SDL), and `tools/radio_bench/` runs
  the stream code alone against a URL on the Mac.
- **`doom.so` without local paths.** Since v0.5.6 it carried the build
  machine's paths through `__FILE__`; the `.so` compile now maps them away,
  and `build_apps.sh` refuses an app that leaks them. This `apps.zip` has the
  rebuilt `doom.so` (the same game, byte for byte otherwise).

## v0.7.0 — 2026-09-26

**Cameras: the house's IP cameras on the watch.** A new app, `Cámaras`, plays
RTSP straight from the camera and MJPEG over HTTP from a transcoder such as
go2rtc. Everything is measured in [docs/CAMERAS.md](docs/CAMERAS.md).

- **What plays:** H.264 **constrained baseline**, decoded on the board with
  Espressif's software decoder (tinyh264); MJPEG over RTP (RFC 2435); and MJPEG
  over HTTP (`multipart/x-mixed-replace`, chunked or not). Digest and Basic
  authentication, interleaved RTP over one TCP connection, keep-alives, and a
  reconnection every 3 s if the camera drops.
- **What it reaches, measured on direct feeds:** 640x360 H.264 at 20 fps and
  640x480 at 12 without a skip; 704x576 about 10 fps; 1280x720 about 4 fps,
  with the camera set to 4; 1920x1080 keyframes only (the decoder alone does
  2.5 fps and takes 6.3 MB of PSRAM). MJPEG: 640x360 12 fps, 640x480 10-11,
  1280x720 3.5. H.265 and H.264 Main/High are refused with a message that says
  why.
- **The portal's `/camaras` page** keeps up to eight cameras (name, `rtsp://` or
  `http://` address, user, password). The password never goes back to the
  browser. An address pasted with the credentials in it is taken apart on
  save.
- **On the watch:** tap a camera to open it. Tap the picture to switch
  between the whole picture (with the name and the numbers) and the whole
  screen.

**For apps** (APP-API.md, "Sockets, MD5 and H.264"):

- `aos_hal_tcp_*`, a TCP stream with timeouts for a worker, and
  `aos_hal_md5_hex()`.
- `aos_hal_h264_open/decode/close`, with `AOS_H264_ERR_MEM` when a size does
  not fit.
- `aos_hal_net_low_latency()`, which turns WiFi power save off while an app
  streams. In modem sleep the watch answered ping in 180-315 ms, which capped a
  stream at 5-9 fps. With power save off it is 12.

In the simulator the decoders are libavcodec (`brew install ffmpeg`), so the
Cameras app plays real cameras on the desktop.

**Fixed and learned on the way:**

- **The TCP receive window is 16 KB**, up from lwIP's 5.7 KB, at no cost in
  internal RAM at rest. An MJPEG camera went from 2.2 to 3.2-3.8 Mbps.
- **A worker on core 0 above LVGL's priority froze the UI for seconds.** It
  starved `app_main`, which holds the LVGL lock. APP-GUIDE section 14 has the
  rule: below priority 4 if the worker is busy nearly all the time.
- **`/api/h264bench`** measures the H.264 decoder on a clip from the card, the
  way `/api/jpegbench` does for JPEG.

## v0.6.3 — 2026-09-26

**A watch in a pocket, away from home, was flat in 70 minutes.** Three causes,
none of them light sleep, all in [docs/POWER.md](docs/POWER.md) section 9.

- **The WiFi retried for ever, at once.** Away from its network the watch
  scanned every channel back to back and never slept. Now each failure waits
  longer (0 s to 10 min), and on battery with the screen off it stops after
  three until the screen or USB comes; lighting the screen tries again at once.
  With the screen off the station also wakes every 10 beacons instead of 3.
- **The percentage is the firmware's own.** The AXP2101's gauge read 49 % and
  65 % with the cell empty. The new estimate (`aos_soc.c`) reads the voltage at
  rest, learns the sag with the screen lit, counts charge in while charging and
  measures the cell's capacity on charges that start low; checked against
  simulated cells in `tools/soc/`. The low-battery warning and the clean
  power-off use it. The battery history keeps the voltage. After a charge it
  waits half an hour for the cell to relax before trusting its voltage.
- **The cell is 200 mAh** (302530, read off its label), not the 300 assumed
  in v0.2.0. Battery care charges at 100 mA (0.5 C), and without it at 200 mA
  (1 C) instead of the chip's 300 mA (1.5 C). **The percentage is of the cell
  full at 4.2 V**: charged to battery care's 4.1 V it is never full, and a
  finished charge reads about 87 %, as a phone with a charge limit does.
- **The low-voltage backstop cut with charge left.** Under the radio's load it
  switched the watch off twice with a fifth of the charge in the cell; loaded,
  it now waits for 3.20 V (3.30 V at rest).

**The chip sleeps far more.** With the screen off, 93.5 % of the time in light
sleep (81 % before) and 16.5 I2C transactions a second (145 before: a battery
check on every housekeeping pass, and three reads per IMU sample). The touch
controller goes into its own auto-sleep and a touch still wakes the screen
through its INT line; the touch that wakes the screen is swallowed. Light sleep
now also while dimmed: 91.5 % of the time (none before).

**Deep sleep at night** (Settings, Battery; off by default): in the scheduled
do-not-disturb hours, on battery, screen off for ten minutes. Woken by a touch,
BOOT, the end of the hours or two minutes before an alarm; half-hour chunks
with a quick re-sleep boot in between. Apps with state hold it off with
`aos_hal_sleep_hold()`; the timer, pomodoro and stopwatch do.

Also: the touch controller is reset (EXIO2) at every start and a failed touch
read no longer aborts the watch; the panel's whole memory is cleared at start
(a green bar after its rails were cut); steps are saved before a restart or a
power-off (an OTA used to lose up to five minutes of them). `/api/status`
gains the estimate, the WiFi pacing, the touch counters and the nights;
`/api/pmu` gains bench hooks (`wifitest`, `deep`, `touchslp`, `tasks`).

## v0.6.2 — 2026-09-25

**The Scanner lists the networks around without being connected.** With the
watch not associated to any network, "networks" found 0 instantly. Listing
what is around is the one thing a scanner can do without a network, so it is
the one thing that must not need one.

- **Two ways to that zero, both fixed.** With the wifi off (or no credentials)
  there was no wifi stack to scan with and the phase gave up. With the wifi on
  but its access point out of reach, the watch retries the connection forever,
  and the IDF refuses to scan while the station is connecting
  (`ESP_ERR_WIFI_STATE`). The log only said "did not start", which made the bug
  look like an empty neighbourhood; it now says why.
- **The scan borrows the radio** (`aos_wifi_scan_prepare/finish`, internal to
  the HAL): it brings the stack up just to look, without letting it connect,
  and takes it down again (some 60 KB of internal RAM, and it was off for a
  reason); or it pauses the reconnect loop and resumes it. It survives the user
  turning the wifi on or off in Settings while it runs. The portal's `/wifi`
  page uses the same thing: it had the same bug in the worst moment, with
  credentials that do not work.
- **The first version rebooted the watch**, and the core dump is why the fix
  looks the way it does: the scan task keeps its stack in PSRAM (RAM audit), and
  a task like that cannot touch the flash, which borrowing the radio does (the
  wifi preference and the PHY calibration are NVS). The radio work runs in a
  short helper task with an internal stack, on core 0 with the IDF's wifi; the
  long sweep stays in PSRAM. [docs/RAM-AUDIT.md](docs/RAM-AUDIT.md) 6.4 had
  the rule; it now also says it where the task is created.
- **The report says "not connected to any network"** instead of the configured
  network with the address 0.0.0.0.

Verified on the watch: 9 networks in 2.7 s with the wifi off, stack brought up
and taken down, no panic. The "on but out of reach" path runs the same code and
logs which way it went; it has not happened on hardware yet.

## v0.6.1 — 2026-09-25

**MP3 on the watch.** The Music app listed `.mp3` files and could not play
them; now it plays MP3 and WAV, browses folders, and the music goes on with
the app closed. [docs/MUSIC.md](docs/MUSIC.md) has the measurements.

**The player** (HAL)
- **MP3 through minimp3** (CC0, vendored, its 16 KB scratch moved off the
  stack): MPEG-1/2 layer III, CBR and VBR, 8–48 kHz. Checked against ffmpeg on
  31 real 320 kbps files: 83 dB SNR, durations exact, seek within 6 ms. ID3v2
  title, artist and album; "Artist - Title" from the file name when there are
  no tags.
- **Two tasks and a 2 s ring in PSRAM**: the decoder runs under LVGL's
  priority while the ring is over half full, and the writer raises it when
  it is not. **The decoder follows the app**: FPU tasks are pinned to the
  core they first used the FPU on, so it moves to the core the app's worker
  is not on. Visor 3D, the worst case, renders at 12.7 fps with music
  instead of 14.1; no underruns through app launches, pak loads or uploads.
- **Costs** 11.3 KB of internal RAM while playing (the two stacks), 0 at
  rest, 243 KB of PSRAM, 12–14.5 % of one core for 320 kbps; the image grows
  42 KB (minimp3 is 30 of them).
- **The folder is the queue**: `aos_hal_player_play_folder()`, next, previous
  (the start first), seek, shuffle; tracks follow each other with no app
  open. `aos_hal_player_play()` still plays one file and stops (Video).
- **The app in front wins the codec**: an app that opens the streaming
  speaker, or the microphone, pauses the music, and it comes back when they
  let go. Or, with **Settings → Sound → Mix music and apps** on (off by
  default), a game's sound plays over the music, which drops to half volume:
  the app's ring is resampled from 16 kHz into the player's own writer. The
  walkie-talkie and the microphone always pause.
- **Gapless**: the next track decodes right behind the last and the title
  changes on the sample; the LAME delay and padding are trimmed (the same
  samples as ffmpeg, start and length).
- **Remembers** the last track and where it was across restarts; the Music
  app offers to resume it.
- **Mono**: stereo is mixed to (L+R)/2. The ES8311 has one DAC and took the
  left slot only.
- The volume slider is heard at once (it used to wait for the next track).
- `aos_hal_player_info()` and `aos_hal_player_stats()`; the old status struct
  keeps its size.
- The card is no longer unmounted under an open track (USB disk mode stops
  the player first).

**The Music app**
- Folders first, then tracks, in natural order; title over artist; names up
  to 255 bytes (72 before, and the cut name was the path it tried to open).
- A "now playing" row; opening the app while music plays goes to the player.
- The player: the cover (embedded in the MP3, or cover/folder/front.jpg
  beside it, decoded in the background at 112 px), position in the folder,
  shuffle, two-line title, format and bitrate, a draggable progress bar.
- A "Resume" row with the last track and where it was.
- The control centre's player row drives the watch's own music when it plays.

**Tools**
- `/api/player`: play, pause, next, seek, shuffle and volume from a computer,
  and the pipeline's numbers (ring, underruns, decoder load, stacks, RAM).
- The simulator reads real tags and lengths through the same `aos_audio.c`;
  `AOS_SIM_PLAY=<file>` starts it.

## v0.6.0 — 2026-09-24

**Two fingers.** The v2's touch chip reports a second finger in registers no
driver reads; the firmware now reads them, and apps get pinch-to-zoom and a
gesture recogniser. Seven apps use it, and a new one is built on it: a 3D
model viewer. [docs/GESTURES.md](docs/GESTURES.md) has the whole story, in
phases, with the measurements.

**The touch**
- **The CST820's second finger** is at `0x07..0x0A`, while its finger count
  (`0x02`) never says more than 1 — which is why nobody had seen it.
- **A touch task of its own**: the chip is read on its interrupt line by a
  task on core 1 (one 15-byte read per sample, the only owner of the chip's
  I2C), into a 16-sample ring that apps read in full. The chip gives
  **~73 samples a second**; the 14 Hz measured at first was our own read
  rate, LVGL's task polling it between redraws. LVGL still sees one pointer,
  so nothing that existed changes.
- **`aos_gesture.h`**: tap, double tap, long press, drag with fling speed,
  and pinch (scale, centre, centre motion), with the chip's measured faults
  filtered — the second finger dropping out on the ↗↙ diagonal, the swapped
  X on that diagonal, the garbage sample when a finger lifts, a bogus first
  point. `aos_touch_points()` gives each finger with an id that survives the
  other one lifting.
- **Settings → Touch → Try gestures**: both fingers with their ids, every
  event, reads and samples per second, and the chip's config registers.
  The raw view shows the registers and the second point, and no longer
  slides sideways when a dot reaches the edge. The CST820 turned out not to
  implement the CST816's config registers (scan period and the rest read 0):
  nothing to tune there.

**The apps**
- **Visor 3D** (new): STL (binary or ASCII) and M3D from the card's `3d/`,
  turned with one finger (a flick keeps it turning), zoomed with two about
  the point between them, a ↻ button and a double tap back to the first
  view, a turntable, solid or wireframe, and a dark, grey or light
  background. A software rasteriser on core 0: about 18 fps at 16 000
  triangles while moving, a full-size frame when still. Big STLs are welded
  and reduced to 24 000 triangles while loading. Four samples from the games'
  own Blender models: Mila (the mascot), Tommy, the zombie and Turbo's
  muscle car ([apps/visor3d/README.md](apps/visor3d/README.md)).
- **Portal `/3d`**: STL, OBJ (with its `.mtl`) and GLB read in the browser,
  welded, reduced per colour to the triangle cap you pick, previewed,
  recoloured if you like, and saved to the watch as `.m3d`.
- **Photos**: decoded at the photo's own resolution (up to 2 MB), pinch to
  zoom where your fingers are, drag and fling to pan, double tap to 3× and
  back, fling sideways to change photo.
- **Doom**: walk with one finger and shoot with the other; FIRE and USE are
  columns below the picture, so the chip's diagonal fault cannot give the
  fire finger the stick's height, and a press lasts at least 70 ms so a
  quick tap reaches the engine. The side button still fires.
- **Pixel Art**: pinch to zoom the canvas 1×-4× and move it with two
  fingers; the stroke the pinch's first finger started is taken back.
- **Control PC**: the mouse face is a touchpad — pointer, tap to click,
  two-finger scroll, two-finger tap for the right button, pinch for
  zoom in and out (cmd+= / cmd+-).
- **Mila**: pinch in to see the whole room, out (or a tap) to go back to
  her. Also fixed: going from the casita to a level could hang on the
  loading bar.
- **Golf**: pinch and two-finger drag on the aiming map, with a stretched
  preview while the fingers move and the map redrawn sharp when they lift.
- **Buscaminas**: two bigger boards, 16×16 and 20×20, with pinch and drag.
- **Laberinto**: a 29×29 maze with a camera that follows the ball and a
  pinch from the whole maze to close up; three buttons of the same size.
- **Lua**: `gesture(ev, x, y, a, b, c)` and `aos.fingers()`, with
  `gestos.lua` as the example ([docs/LUA.md](docs/LUA.md)).

**Everything else**
- `setvbuf` is lent to apps: on newlib-nano a file without a buffer reads
  one byte a call.
- English and German for everything new, and Doom's catalogue embedded in
  the firmware at last.
- **README**: a first-install guide (the browser flasher at web.esphome.io
  with `amoledos-full.bin`, filling the card, language, **calibrating the
  touch on every new watch**, wifi), a table of what goes where on the
  microSD, and a note that everything was tested on v2 boards — v1 owners,
  please open an issue if something fails. The old "nothing below y = 395"
  example is corrected: the dead band was the calibration's.
- Simulator: Option-drag is a pinch, Option+Shift a two-finger pan;
  `pinch:` and `drag:` script steps; touch samples rationed to the chip's
  rate (`AOS_SIM_TOUCH_HZ`, now 73 by default).
- New symbols only: **no app needs rebuilding**; the apps above changed
  because they use the new gestures.

## v0.5.6 — 2026-09-24

**Doom**, from the card: Chocolate Doom through doomgeneric, as an app.

- **35 fps in E1M1 on the board**, Doom's own tic rate; the engine renders
  on core 0 in the app's worker, and LVGL's task blits the newest of three
  frame slots (368x230, scaled from 320x200) straight to the panel.
- **A pad below the picture**: a floating analogue stick, fed to Doom as a
  mouse, plus FIRE, USE, MENU, MAP and next weapon; the side button fires
  while held, so walking and shooting go together with one finger on the
  glass. In the menus the stick is the arrows and FIRE/USE are Enter/back,
  or yes/no on a question.
- **Leaving gives everything back**: `exit()`, `I_Error` and the app's stop
  all `longjmp` to the worker, which frees every block and file the engine
  had.
- **Sound effects and the OPL2 music**: Chocolate Doom 2.2.1's OPL player on
  DOSBox's DBOPL, generated from the effects mixer on the sample clock, 3-13 %
  of core 0 depending on the track, with E1M1 still at 35 fps. The options are saved in
  `default.cfg` (doomgeneric had the config switched off).
- **No firmware change**: all of its symbols are already in the table, so it
  runs on v0.4.10 and later. GPL v2, like the engine.
- **Bring your own WAD** to `<card>/doom/`: tested with the shareware
  `DOOM1.WAD` 1.9, which may be shared for free but is id Software's and so
  is not in the repository or the release; `doom.wad`, `doom2.wad` and Final
  Doom are searched first and should work, untested.

## v0.5.5 — 2026-09-23

**Mila**, a Sokoban with a black kitten, with its art rendered in Blender.

- **Forty levels in five worlds**, each world with its own thing to push and
  its own mechanic: yarn balls into baskets in the living room; cookie tins
  onto placemats in the kitchen, where a wet floor lets them slide on; flower
  pots in the garden, past gates that open while a plate holds something;
  cardboard boxes in the attic, where only Mila fits through the cat flaps;
  crates on the rooftops at night, into holes they fill, and balls that roll
  until they hit something.
- **Every level is solved by the game's own rules.** The rules are one C file
  (`main/ml_rules.c`) shared by the watch and a solver on the Mac
  (`tools/solve.c`); the solver's shortest solution is the level's **par**:
  three stars at par, two within a quarter more, one for solving it. The
  levels came from a generator that builds rooms, places the world's pieces
  and keeps the candidates the solver scores best and that really use the
  mechanic (`tools/gen.py`); the garden's first level is by hand.
- **The camera**: a level opens on the whole room and its goal, a tap flies
  down onto Mila and from then on it follows her. A finger held on her shows
  the whole room again, with the things where they are now. Swipe to step
  (hold to keep walking), tap a cell and she walks there without pushing,
  undo as far back as you like (also BOOT), restart.
- **The casita** is the hub: Mila wanders, sits, grooms, sleeps in her bed,
  eats, and uses the toys you buy (a scratching post, a tunnel, a box, a fish
  bowl, a window hammock, catnip...); tap her and she meows, purrs or rolls
  over, drag the mouse or the feather and she chases it. A small present by
  her bed once a day. No bars, nothing to keep up.
- **The shop**: eight hats, six things for her neck (collars with a bell or a
  fish tag, scarves that show from the front, a bow tie, pearls) and ten toys.
  Hats and scarves come in eight colours, free once bought; finishing a world
  gives one of them.
- **The worlds are data.** The pack carries the worlds table (names in three
  languages, kit, map panel, stars needed, mechanics, the gift) and the levels
  as text; progress is saved by world id, the map is a strip of panels that
  chain at their centres, and the link names a level by world id. A new world
  that uses the existing mechanics is a table entry, a level file, a kit and a
  map panel, with no code.
- **Two watches**: a **visit** (the friend's Mila comes in through the door in
  her own outfit and plays with yours) and a **race** on a level open on both,
  the other's progress on a pill; the first to solve it wins. Both watches
  compare their packs before playing.
- A colourful loading screen with a bar measured in bytes read, and a tip.
- The engine is Monster Hop's, with a straight camera (72 x 54 px per cell)
  so a swipe means what it looks like. On the board: 26 fps in the living
  room, 25 on the busiest rooftop, a level loads in 2 s.
- The art is 6.6 MB in `mila.pak` (one part), next to `mila.so` in `/apps`.
  `mila.so` needs firmware **v0.4.10** or later.

The firmware changed only in its catalogues (Mila in English and German).

## v0.5.4 — 2026-09-23

More memory for apps.

- **The watchface steps aside for apps.** It stayed alive, hidden, under
  every app; the analogue face alone kept a 185 KB canvas for its dial. Now
  it is taken down once an app has slid in and built again when you go back
  home (the launcher and the control centre still just cover it). With the
  analogue face that is 185 KB more free PSRAM for any app (measured on the
  board by switching faces); on the watch that had it, Monster Hop now plays
  with its fourth frame buffer.
- **Monster Hop** gives its fourth frame buffer back on the menus: 330 KB
  that the map and the album can use.

## v0.5.3 — 2026-09-23

Monster Hop's menus, fixed.

- **Monster Hop**: after playing a level, the world map and the title came
  back blank (and Tommy's marker was gone). Going back to the menus freed
  the level's world but kept its monsters and objects, about 2 MB, so the
  map (1 MB, and as much again to unpack it) had no room to load. They are
  freed now, and the next level loads them again. On the board the menus
  have 3.0 MB free after a level, as when the game opens. Only
  `monsterhop.so` changed.

## v0.5.2 — 2026-09-23

The control centre's music row, fixed.

- **Control centre**: the music row shows which app is playing ("Spotify",
  "Music") on one line instead of the track and artist, which did not fit
  beside three buttons: the label wrapped and ran out of the row. The row is
  now as tall as the Settings one.

## v0.5.1 — 2026-09-23

A control centre on the watchface, and Battery and Diagnostics in Settings.

**Control centre.** A swipe down on the watchface pulls down a panel with
the date, the watch's and the phone's battery, Settings' six quick tiles,
the brightness and the volume, the phone's music with previous, play/pause
and next while something is playing, and a row into Settings. A swipe up,
the button or the screen dimming puts it away; a swipe right does not, so
dragging the brightness never closes it. Built in 47-59 ms on the board.

- The tiles and the pill slider moved out of Settings into one shared
  piece (`aos_quick`), so Settings and the control centre are the same code.
- Eight more Material Design glyphs in Settings' icon font.

**Battery and Diagnostics, in Settings.** The Battery app is removed and its
figures moved into Settings, which gained bars and graphs.

- **Battery** (was "Power"): the charge as a big number and a coloured bar,
  the charger's stage or the time on battery, the time left, the last 24 hours
  as a graph (discharging teal, charging green, gaps where the watch was off),
  voltage, drain, charger, cycles and time on battery, then the four switches.
  The first page's row says "66 % · 1h 35m".
- **Diagnostics**: bars for internal RAM, PSRAM and apps' code memory, the
  frequency and a bar per core, the chip's, PMU's and board's temperatures,
  the last hour of load and temperature as graphs, and the uptime, boot reason
  and the PMU's last power-on and power-off reasons.
- New HAL API (`aos_hal_sys_stats`, `aos_hal_batt_history`,
  `aos_hal_minute_history`, in `aos_stats.c`): sampled once a second from the
  housekeeping task. The per-core load comes from FreeRTOS run-time stats,
  now enabled; a JPEG decode benchmark measured 111.1-111.6 ms with them and
  111.2-111.7 ms without. The ESP32-S3's own temperature sensor is read too.
- The battery history is `data/battery24.bin` on the card (600 bytes),
  written every half hour and on a clean restart.
- The housekeeping task's stack went from 4 to 5 KB (peak use 2.3 KB).

## v0.5.0 — 2026-09-23

The launcher in your order and a new Settings.

**Folders and order.** The launcher shows the apps in the order the user
chose, with folders, arranged from the portal's new `/menu` page.

- **Folders** are hexagons, pointy side up, so they are never mistaken for an
  app's circle: two colours, solid, vertical, diagonal or radial fill, and a
  white or black glyph from a catalogue of 66 Material Design Icons. The icon
  is computed per pixel once and then only copied. A folder opens as a second
  page in the launcher's own style; back closes it, and an app opened from a
  folder returns to it.
- **`/menu`** arranges the top level and the folders by dragging (finger or
  mouse), arrows or "move to", and edits a folder's name and icon with a
  preview drawn with the watch's own numbers. Everything lives in one text
  file, `menu.txt`, on the card; apps it does not name go at the end, and
  apps it names but are not installed keep their place.
- **Room for 256 apps**, with every ceiling tied to the others (the
  simulator was already two apps short). Internal RAM unchanged.
- **The launcher builds a few cells at a time**: 245 apps built at once made
  the watchdog restart the watch; now the first screen is up in 179 ms and
  the rest arrives in the background.
- **Boot is faster**: the loader's symbol lookup is a binary search instead of
  a walk of 2,767 names, which took the card scan from 16.1 s to 5.3 s with
  245 apps, and every app opens faster for the same reason. Lua scripts can
  no longer take the place of a real app, and the boot log is no longer
  flooded by the loader.
- The grid and the honeycomb open at the first row instead of the middle.

**Settings, redesigned.** One page nine screens long became a short first
page and a page per category.

- **Quick tiles**: Wi-Fi, Bluetooth, Flashlight (opens the app), Always on,
  Saver and **Do not disturb**, plus the brightness as a pill slider, then
  twelve categories in three groups, each with its current value.
- **Display** gets the **screen timeouts**, until now fixed: dims after
  15 s to 2 min, and once dimmed turns off after 1, 5 or 10 minutes, or
  never. Also in the portal's `/ajustes`.
- **Do not disturb** is the notifications switch named for what it does:
  notifications stay in the list without lighting the screen or sounding,
  and calls get through with "Calls always".
- USB and Language are lists with a tick; the menu styles are cards with a
  sketch; Power explains each switch; About shows the name, the card's
  usage, a QR to the portal, and restarts on a long press; diagnostics have
  a page of their own. Icons from Material Design Icons.
- **Scheduled do not disturb**: every day between two times (23:00 to
  07:00 by default), on top of the switch; also in the portal.
- **Raise to wake** can be switched off, in Display and in the portal. It
  was always on: in bed or at a desk it lit the screen for nothing.
- **Hidden apps**: "Hide" in `/menu` takes an app off the launcher without
  uninstalling it (a `hide <id>` line in `menu.txt`); "Show in" brings it
  back.
- **Backup and restore** in the portal's `/ajustes`: every preference of the
  watch and its apps, and the menu with its folders, in one file; the Wi-Fi
  password only if asked for. Restoring leaves alone what belongs to each
  watch: touch calibration, battery history, steps, the paired watch, and
  the name unless asked.

## v0.4.13 — 2026-09-22

**Monster Hop**, a hop-by-hop action game in sixteen levels, with its art
rendered in Blender.

- **Tommy**, an eleven-year-old in a cap, hops cell by cell through Zombie
  Town, Vampire Castle, Mummy Desert and Werewolf Forest, four levels each,
  collecting five keys to open the exit. Zombies notice and lunge, vampires
  turn into bats, mummies push boulders, werewolves charge on sight, and a
  second monster per zone: zombie dogs, marching armour, scarabs, diving
  crows. The fourth level of each zone is a lair with a boss: the Brute, the
  Count, the Pharaoh, the Alpha.
- Swipe to hop, tap to hop up the screen; **BOOT** pulls levers, opens
  chests, pushes crates into the water, or makes a super hop. Runaway cars,
  sewer water, rafts, logs and lily pads, quicksand, spikes, darts, bear
  traps, moving platforms. Three difficulties, stars by time and lives, and
  zones that open with stars.
- **Tommy's house**: a wardrobe and a shop (caps, shirts, capes, things in
  hand, three pets that follow him, trails, skin and hair, and seven odd
  skins bought with coins), a sticker album with one sticker hidden in every
  level, fourteen trophies, stats.
- **The key race** with the paired watch: both play the same level with the
  same clock, each sees the other's Tommy as a ghost, and the keys, levers,
  crates and chests are shared. A key is a point and the first one out gets
  two more.
- How it draws: every level is built on the watch from block and prop
  sprites into a background cache that keeps the depth of every pixel, and
  the sprites are tested against it one pixel at a time, so Tommy walks
  behind walls and shows through them as a silhouette. 25.5 fps on the
  board over a minute of play.
- The art is **13 MB** in `monsterhop.pak`, which the watch reads in two
  parts (`monsterhop.pak` and `monsterhop.pak.1`) because the portal takes 8
  MB per upload; `apps.zip` carries the parts. A loading bar shows when
  opening the game or a level takes more than 2 s (about 4 s on the board).
- Two more zones, a witch swamp and a skeleton graveyard, are planned in
  `apps/monsterhop/ZONE-IDEAS.md`.

The firmware changed only in its catalogues (Monster Hop in English and
German); `monsterhop.so` needs **v0.4.10** or later. The simulator keeps up
to 512 preference lines (it kept 64 and silently cut the rest, the language
among them).

## v0.4.12 — 2026-09-22

**Turbo: two new stages**, and ready for more.

- **Hollow Road**, for Halloween, open from the start: a night road through
  a haunted valley with violet fog, twisted dead trees, glowing pumpkins, a
  cemetery, scarecrows and a mansion under an orange moon (24.7 fps, like
  Snow Pass: the headlights are what costs). A **hearse** joins
  the traffic, and a third of the traffic are **ghosts**: pale, see-through,
  and the car drives through them.
- **Tunnel Ridge**, an alpine gorge by day with a reservoir, a dam and four
  road **tunnels**: a new thing for the renderer (walls, a lamp-lit ceiling,
  the exit seen through its mouth); it runs at 30 fps on the board. Opens by
  finishing Snow Pass.
- Three more stage ideas written up for later in `apps/turbo/STAGE-IDEAS.md`.

Ready for more stages and vehicles:

- Vehicles are loaded per race, only the ones the stage's traffic uses (each
  stage now has its own mix: no box trucks on the coast, the fast cars in
  space), instead of all eight for the whole session. Free PSRAM while
  racing: 1.21 MB in the city (0.84), 1.91 on the coast (1.02), 2.22 in the
  mountains (1.37); the lowest point since boot 1.12 MB (0.72).
- Metro Freeway, Costa Azul and Red Canyon are open from the start in the
  time trial; Snow Pass opens by finishing Red Canyon, Orbit 9 by finishing
  the tour. How each stage opens, whether it is in the tour and its traffic
  are data in the stage table.
- The stage list scrolls; records, unlocks and each car's paint are stored
  per number (`tb_best<n>`, `tb_pc<car>`: no cap of 16 paints and 8 cars);
  the paints saved before carry over.
- Link protocol 2: the records travel as a count and a list, and a watch
  with another version of Turbo says so in the lobby. **Both watches need
  this `turbo.so` to race each other.**

Only `turbo.so` and `turbo.pak` changed (the pack grew from 2.9 to 4.0 MB);
`turbo.so` still needs firmware v0.4.10 or newer. The firmware carries the
new strings in its built-in catalogue and is otherwise v0.4.11.

## v0.4.11 — 2026-09-22

**Turbo** gets a fourth frame buffer when PSRAM allows (asked for after the
race's first frame, only with 600 KB left over): with three the worker waited
2-4 ms a frame for LVGL to push one. Measured on the board: 26.7 fps in the
city (24.9), 30.3 on the coast (26.0), 31.5 in the desert (26.6), 24.7 in the
mountains (24.0), 28.9 in space (25.3). The player's car frames are dropped
once coloured and the coloured car while a stage loads, which lifts the
lowest free PSRAM from 371 to 723 KB. Needs no new firmware.

## v0.4.10 — 2026-09-22

**Turbo**, a new dynamic app (`turbo.so` + `turbo.pak`, `demo.turbo`): an
arcade racer drawn in pseudo-3D with cars and scenery rendered in Blender.

- Five stages with checkpoints that refill the clock: Metro Freeway (a city
  highway with overpasses), Costa Azul (the sea beside the road), Red Canyon
  (desert straights), Snow Pass (a mountain pass at night, with headlights)
  and Orbit 9 (a road floating in space, the tour's final stage).
- Eight vehicles modelled from a script (`apps/turbo/tools/blender/cars.py`):
  four to drive (a wedge, a fastback, a rally hatch and a pickup, each with
  its own speed, acceleration, grip and toughness) and four for the traffic.
  Rendered as a lighting pass plus region ids and coloured on the watch
  through a table, so the traffic comes in any colour and the garage sells
  twelve paints from the same pixels. 36 props and a 360° backdrop per stage
  (`props.py`). All of it in a 2.9 MB `turbo.pak` read from the card.
- Steering by tilting the watch (centred during the countdown, three
  sensitivities), pedals on the screen, three difficulties, a tour of the
  five stages and a time trial with records; coins and a garage.
- **The paired watch over the link**: both race the same stage at once and
  see each other as a ghost; they start together when both have the stage
  built (34 ms apart on two boards), and the lower time wins. Records travel
  too.
- The frame skips LVGL: a worker renders into PSRAM buffers, in bands of
  internal RAM, and an LVGL timer pushes each one to the panel. Measured on
  the board over whole races: 24.9, 26.0, 26.6, 24.0 and 25.3 fps. An engine,
  tyres, gravel and wind on the streaming speaker.

**Firmware: `aos_hal_worker_start_on(name, fn, arg, stack, core, prio)`.**
The app's worker on a chosen core. LVGL has been pinned to core 1 since
v0.4.4, and the worker on core 1 at a higher priority kept it off the CPU:
an app that renders in the worker and pushes frames from an LVGL timer got
the two in series. `aos_hal_worker_start()` is unchanged. `turbo.so` needs
this firmware.

## v0.4.9 — 2026-09-21

**Golf**, a new dynamic app (`golf.so` + `golf.pak`, `demo.golf`), and the
first built from **3D assets**.

- The golfer is modelled, animated and rendered in **Blender** from a script
  (`apps/golf/tools/blender/golfer.py`, no `.blend`): swing, wait, cheer,
  sulk and a turntable. Each frame is rendered as a lighting pass and a
  region-id pass, and the watch colours every pixel as `palette[id] * light`,
  so every item in the shop is the same render. Hats are separate layers.
  750 renders packed with LZ4 into a 1.1 MB `golf.pak` read from the card.
- A **voxel-space 3D view** of each hole from behind the ball, from the same
  camera Blender used, with sky, clouds, hills or the sea, and trees tested
  against depth; rendered ahead while you aim. A **top-down map** drawn from
  vector shapes at any zoom, with world-space textures, hill shading and the
  ball's line.
- Deterministic ball physics (drag, lift, spin, wind, bounce and roll per
  surface, trees, lip-outs). Three courses of eight holes: Sierra Verde
  (woods), Dunas del Faro (links by the sea, 1.6× the wind) and Parque de los
  Lagos (water on every hole, an island green).
- Quick game, a tournament against three computer golfers, practice, three
  difficulties, 2-4 players on one watch, and **the paired watch over the
  link** (only the shots travel, with where the ball stopped as a check).
- Coins from rounds and a **shop**: shirts, trousers, six hats, shoes and
  clubs, tried on a turntable. A small synthesiser on the streaming speaker.
- Measured on the board: 23 fps in the swing, 29 in the flight, 1.0-1.4 s
  for a map and 1.8 s for a 3D view in a worker task, 2.3 s to open. 11 KB
  of internal RAM while playing; everything else in PSRAM.

**Firmware: the `.so` loader dropped the addend of `R_XTENSA_GLOB_DAT`.** A
global table read from another file as `table + 4` got `table + 0`. Fixed in
`components/elf_loader/src/arch/esp_elf_xtensa.c`, with a regression test in
`tools/so_tests/globtest`. The fix also corrects two apps that had the bug
without recompiling them: **Chatarra** (each sub-boss used the next zone's
trick, and zone 8 read past the table) and **Lua** (character classes off by
one, in patterns and `tonumber` with a base).

Also: `tools/install_apps.sh` uploads `apps/*/assets/*.pak`; the embedded
language pack has Golf's strings in English and German. `golf.so` loads on
v0.4.3 or newer.

## v0.4.8 — 2026-09-21

**Neon Snakes**, a new dynamic app (`neon.so`, `demo.neon`): neon snakes eat
neon fruit on a screen that is black everywhere else. No score, no HUD.

- **Normal**: one snake, one fruit, 21x24 cells of 16 px; faster as it grows.
- **Battle**: 34x40 cells of 10 px (the camera further away) and four snakes.
  One player is you against three bots; **multiplayer** is you and the watch
  you are paired with in Link, plus two bots. A snake that dies flashes, leaves
  every other segment as sparks of its colour, and comes back.
- Seven fruits and every part of four snakes (bends, tails, heads with eyes
  and tongue, the flash) are drawn by code from distance fields at the cell
  size of each mode; glows are baked into the sprites and combined by the
  brighter channel, and only the 3x3 blocks around what changed are
  repainted. 28 fps on the board.
- Steering by touch (swipe, or tap beside the head) or by tilting the watch,
  kept in preferences. The icon travels inside the `.so`.
- Two watches in lockstep: the host decides both turns on every step and
  sends it on the reliable channel; the guest checks a hash of the board after
  each one. Measured on two boards: 470 steps, 0 resent, no divergence.

Firmware: only the embedded language pack changed (the app's strings in
English and German). `neon.so` loads on v0.4.0 or newer (the link API).

## v0.4.7 — 2026-09-21

**Chatarra**: the fair's prize no longer disappears into a full bag. Same save
as v0.4.5 and v0.4.6 (`ch_save_t` is 200 bytes in all three).

- The prize screen **says when there was no room**, in two lines, and the flag
  is not set when the part does not fit: it is still waiting for you to make
  space. Which is what sends you to the scrap dealer, so the two things added
  in v0.4.6 finally point at each other.
- The prize loop ran to the factory twelve slots and **not to the bag's real
  size**, so the four slots you can buy were never used for it.

Combat already announced a full bag; the link swaps one part for one part, so
it has no full case.

Firmware: only the embedded language pack changed (577 strings). Everything
else is `chatarra.so`.

## v0.4.6 — 2026-09-21

**Chatarra: the world drawn by hand, and six things that change how it is
played.** Same save as v0.4.5 (`ch_save_t` is 200 bytes in both), so a game in
progress carries straight over.

- **The 42 rooms of zones 3 to 8 are drawn one at a time** instead of coming
  out of seven templates per role. Each zone has a shape now: Alto Voltio
  climbs a zig-zag of terraces, Fundicion is crossed on walkways — the lava
  tile is SOLID, so it draws the path rather than decorating it — Criovalle
  pinches between rock, Ciudad Malla is a grid, Villa Oxido is open with a
  broken one, and Prisma closes in a spiral around the last chest. World check
  clean across all 61.
- **Difficulty** in Settings, changeable whenever: easy deals 20% more, takes
  25% less and halves the encounters; hard the other way. It does not touch
  stats or levels, only what hurts.
- **A scrap dealer in every town** who buys the spare parts you will never
  fit, at four times the part's four stats. Between the fair, the chests and
  what you tear off rivals, the bag filled with parts worse than the ones
  fitted and there was nothing to do with them.
- **A bigger bag** (12 to 16 slots, bought twice) and **two upgrades**: a
  repellent worth 200 steps with no encounters, and treads that make you walk
  three times the step.
- **Eight sub-bosses that are no longer the same fight**: one repairs itself
  once at half health, one drinks a third of what it deals, one
  short-circuits you on the way in, one hits harder the less health it has,
  one armours up every three turns, one hits twice, one leaves you
  overheating. The three that need it announce themselves.
- **A clock and weather.** The hour is `pasos / 300` — 300 steps an hour, a
  whole day about two hours of play — and outdoors the map takes a wash on
  top of the zone's air: blue at night, orange at dawn and dusk. Each zone has
  weather on certain hours: the harbour wakes clear and rains mid-morning, the
  foundry's ash falls at night, Rust Town's dust blows in the afternoon.
  Cryovale snows around the clock.

None of it needed a new field in the save: the flag array reserves 240 upward
for settings, `obj[]` had 15 spare slots and `piezas[]` was always 16 long
while the game used 12.

Firmware: only the embedded language pack changed (575 strings). Everything
else is `chatarra.so`.

## v0.4.5 — 2026-09-20

**Chatarra v2.** The robot RPG redrawn: the map goes from 21x22 cells of 8 px
to **15x14 of 12 px**, and everything else follows from that one measurement —
in a dirty-rectangle engine what costs is AREA pushed, not drawing, so fewer
and bigger cells cost the same and a door is 24 real pixels instead of 16.
29.2 fps before, 29.5 after.

- **61 rooms** instead of 51: every town is two or four sectors, and the seven
  zones after the first were rebuilt from seven templates, one per role, which
  read every text, flag, item and level out of the tables that were already
  there. The world check reports **0 problems** across all 61.
- **A team of three** robots, with a reserve to fall back on when one breaks,
  and a **workshop** that builds any of them: the robot at scale 3 on the left
  and the four part categories down the right, each opening its own list with
  the part drawn, its type and the difference against the one fitted.
- **Parts of the same elemental type work together**: two +10% attack, three
  +20% and +10% defence, four +30/+20/+10.
- **A phone booth in every town** — fight or swap robots and parts with another
  watch over the link — and **the scrap belt** at Bujia docks: a three-lane
  conveyor for credits and, once, a part.
- **Fast travel** to any zone you have set foot in, **a diary** of the eight
  errands that walks the world rather than keeping a table of its own, and
  **shop stock that grows with the zone**.
- **Robots at twice the resolution**: two half-unit primitives let the same
  code draw the small robot on the map and an effective 52x80 one everywhere
  else, with rivets, plate seams, a waist, vent grilles, elbows and soles.
- **Towns that are inhabited**: seven new ground tiles, eleven pieces of
  furniture that are entities and can be looked at, a cat and a bird that walk,
  and the player looking around after five seconds standing still.
- **Eight zone themes** on the four-voice synth, and the interface rebuilt out
  of tiles and tall rows: the menu, the items, the shop, the register, the map
  and the booth.
- Its icon travels inside the `.so` (the AIC facility of v0.3.8).
- Catalogues at **554 strings** in Spanish, English and German.

Firmware: only the embedded language pack changed. Everything else is
`chatarra.so`.

## v0.4.1 to v0.4.4 — 2026-09-19 and 2026-09-20

Released from `main` with notes on GitHub and not written up here at the time:
**v0.4.1** two-player Truco over the link, **v0.4.2** Pixel Art sending
drawings and the Radar (RSSI and real FTM), **v0.4.3** the Walkie with a
streaming speaker, **v0.4.4** the panel's SPI and LVGL pinned off WiFi's core
(esp-idf#18527).

## v0.4.0 — 2026-09-19

Two watches talk. The whole of [docs/LINK.md](docs/LINK.md) is the record:
the plan written before the code, then each phase measured on the two
boards and between two simulators.

- **The link** (`aos_hal_link_*`): ESP-NOW between watches, the same common
  layer on the board and in the simulator (UDP on loopback, one port per
  window) over a raw layer per platform. Beacons with the watch's name,
  neighbours with their RSSI, and **pairing by bumping the two watches
  together**: a knock on each within 400 ms, close by, a key from both
  nonces, an encrypted peer, the partner kept in NVS. Two channels on top:
  fast (send and forget, the last one wins) and reliable (go-back-N, window
  4, in order, resent, with a sync so a restarted sender is understood).
  Measured: nothing lost on the air in 6000 frames, 3-5 ms round trip,
  60 KB/s raw and 32 over the reliable channel, 100 KB whole with 30 % of
  the frames dropped on purpose, 4.5 KB of internal RAM while the link is
  up, and 1.1 s to rejoin the network after parking on a fixed channel.
- **Enlace**, a built-in app: this watch's name, the partner (around?
  encrypted channel confirmed?), the neighbours, "bump to pair", forget.
- **Pong**, a dynamic app and the first on the link: the field is two
  screens glued top to top, the host simulates at 30 Hz and the guest draws
  the last state; 30 states a second each way with an iPhone connected.
- **`/api/link`** drives and measures all of it from a laptop: start,
  test frames with an echo, park on a channel, pair with simulated bumps,
  the bulk transfer with forced losses.
- Traps written down: a real knock paired seventeen times until three
  seconds of deafness after a pairing; mismatched keys drop every frame
  silently with the MAC ack saying all is well (the "canal cifrado listo"
  line is the proof); the fonts have no block glyphs; a sender that
  restarts its numbering must say so.

## v0.3.19 — 2026-09-19

- **The watch has a name.** Settings in the portal (and `POST /api/ajustes
  nombre=`) set it: lowercase letters, digits and hyphens, up to 24. It is
  the mDNS hostname, re-announced at once without a restart, so
  `charlie.local` and `amigo.local` are two watches on one network; the
  portal shows it next to the logo and in the browser's tab, `/api/status`
  publishes it as `name`, and the watch's network screen prints it under the
  IP. Default `amoledos`, as before. The BLE name stays `AmoledOS` (the
  advertising packet is full, see ROADMAP.md) and the USB strings are fixed
  at boot.

## v0.3.18 — 2026-09-18

- **Blackjack**, a new app that lives on the card and touches no firmware
  (`apps/blackjack`, `blackjack.so`, 42 KB; needs v0.3.8 or later for its
  icon). Against the house: a six-deck shoe with a cut card, the dealer
  stands on every 17, blackjack pays 3 to 2, insurance 2 to 1 with the dealer
  peeking, double on any two cards and after a split, one split per round.
  Chips of 10 to 500, a bank kept between sessions, and a **Hint** switch that
  rings the button basic strategy would press.
- The cards are drawn in code, not stored: suits as implicit curves sampled
  into masks, indices in a stroke font, the court figures as pixel art turned
  180 degrees for the other half. Each card is an ARGB8888 canvas moved as an
  object, animated by the app's own timer - no `lv_anim`, whose ready callback
  is not in the firmware's symbol table.
- `apps/blackjack/tools/bj_harness.c` lays out the deck on a sheet and plays a
  million hands recomputing every payout from the cards; with basic strategy
  alone the house edge comes out at 0.46 %, the published figure for these
  rules.
- Measured on the board: the app opens in 729 ms (the felt, drawn once) and
  does not move internal RAM.
- English and German catalogues (`demo.blackjack.lang`).

## v0.3.17 — 2026-09-17

- **A Lua frame only pays for what it moves.** The frame buffer survives
  between frames and the app now pushes only the rows the script touched:
  every primitive marks the box it draws into, the boxes are merged into
  full-width bands, and only those go to the panel. A script does not call
  anything for this and does not know it is happening. `aos.clear()` marks
  everything, so a script that clears every frame costs exactly what it did
  before.
- **`aos.background()`**, so a script never has to erase. It freezes what is
  drawn, and from then on the app puts back whatever the last frame drew,
  copying those rectangles out of the frozen copy. Erasing by painting the
  background colour over the old position only works over a flat colour; a
  DRAWN background can only be restored, which is why `pelota.lua` runs over a
  grid it could not have had before. 82 KB of PSRAM, allocated on first use,
  nothing if unused, and internal RAM does not move.
- Measured on the board, and both are right:

  | | rows | script | upscale | push | frame | fps |
  |---|---|---|---|---|---|---|
  | `cubo.lua`, clears every frame | 224/224 | 4 ms | 9 ms | 24 ms | 40 ms | 25 |
  | `pelota.lua`, over a background | 76/224 | 0 ms | 2 ms | 9 ms | 21 ms | 47 |

  `aos.stats()` returns the row count as a fourth value, so a script can see
  this for itself.
- **`AOS_MAX_APPS` 48 → 80, and it says so when it fills up.** Since a module
  can declare several apps, twenty built-in plus a full card came to exactly
  48 and the forty-ninth — a Lua script — was refused by
  `aos_ui_register_app()` **with no message at all**, which looked from the
  outside like an app that had failed to build. The same shape of bug as
  `MAX_DYNAPPS` at 16 with 17 apps and `MAX_SIM_APPS` at 12 with 14. The
  launcher and the loader log the refusal now, and the Lua app logs how many
  scripts the boot scan found.
- `hola.lua` gets an icon too (`apps/lua/scripts/hola.aic.txt`): the cyan disc
  the script itself draws, with two rings around it for the pulse. It is the
  first blob written with the assembler that uses `AIC_RING` and a literal
  colour, so between it and the cube the opcodes a script is likely to want
  are exercised.

## v0.3.16 — 2026-09-17

Tools and documentation only: nothing under `components/`, `main/` or any
app's sources moved, so the firmware is v0.3.15's code with a different
version string and `apps.zip` is the same one.

- **`tools/aic.py asm`**: the assembler for icons. The firmware has read
  `.aic` files from the card since v0.3.8 and a Lua script has been a launcher
  app since v0.3.15, but there was no way to *make* one of those files without
  ESP-IDF — the icon had to be C macros compiled into a `.so`. It now takes
  the same macros from a text file, so a `.c` with an icon in it is valid
  input as it stands, and it accepts what `dump` prints as well.
- **`aic.py selftest`** checks that the two are inverses: every `.aic` in the
  tree and every icon written as C macros, dumped, assembled and compared byte
  for byte. 50 blobs, 0 failing.
- Writing it found a bug in `aic.py`: the RECT radius was read as unsigned,
  but `radius_px()` in the firmware reads 255 as `LV_RADIUS_CIRCLE` and the
  rest back as `int8_t`, so `dump` printed the `AIC_DIV(38)` of six icons as
  `218`. Both sides say signed now.
- `cubo.lua` gets an icon of its own (`apps/lua/scripts/cubo.aic.txt`).

## v0.3.15 — 2026-09-17

- **Lua on the watch.** A Lua 5.4.8 interpreter as a dynamic app
  (`apps/lua/`, 148 KB): a `.lua` file in `/sdcard/lua` runs when you open it,
  with no toolchain, no symbol table and no reboot to install it. A mistake is
  a message with the file, the line and the name of the variable — never a
  reset. [docs/LUA.md](docs/LUA.md).
- **A script is an app.** `aos_app.h` gains two OPTIONAL entry points,
  `aos_app_count()` and `aos_app_init_at()`, with the macro
  `AOS_APP_ENTRY_MANY`: a module can declare several apps and the loader
  registers them all from one `dlopen`. The Lua module declares one per
  script, so each `.lua` is a launcher entry with its own name (`-- @name`)
  and its own icon (an `.aic` beside it). The ABI does not move — the 26
  existing `.so` load untouched — and a multi-app module still works on a
  firmware that predates this. `MAX_DYNAPPS` 32 → 48.
- **The `/lua` page** in the portal: the scripts on the card, an editor, and a
  console with the running script and its error. While a script runs the app
  watches the file it came from and reloads it when it changes, so saving in
  the browser is the whole step.
- **What it costs, measured on the board.** 1.9 M loop turns a second with the
  code running from PSRAM, and **52 bytes** of internal RAM for a state whose
  heap is 77 KB, because `lua_Alloc` allocates out of PSRAM; with the default
  allocator the same state took 50 KB of the scarce kind. A frame of the cube
  bench is 3 ms of script, 8 of upscaling and 26 of pushing pixels: the panel
  is the ceiling, not the interpreter.
- **Two flags without which none of it works**, both with the measurement in
  the CMakeLists: `LUA_32BITS` (the S3 has no double-precision FPU, and
  without it 45 symbols were missing) and `LUAI_MAXCCALLS=40` (the factory
  guard of 200 asks for ~21 KB of C stack and the LVGL task has 16 — measured,
  66 levels of nested parentheses survived and 68 panicked the board).
- Symbol table 2672 → 2705, the new ones being `setjmp`/`longjmp` — which are
  the reason an interpreter cannot be "just an app" — the `heap_caps_*`
  allocator and a handful of libc that was missing anyway.
- `aos.js` gains `data-t-html` for translated strings that carry markup: the
  `<code>` tags in several help panels came out as literal text in English and
  German, which `/pato` had been doing since it existed.
- APP-GUIDE: the bottom strip of the screen loses about ten pixels at each end
  to the corner radius, the same bite already written down for the top.

## v0.3.14 — 2026-09-16

- **Steps, done properly.** A new detector (`aos_step_detect.c`, pure C,
  shared with a desktop bench) works on the magnitude of the acceleration
  with an adaptive threshold and a rhythm gate, so the watch counts the same
  on the wrist and in a pocket and a grab of it counts nothing. Tuned
  against recorded, counted walks in `tools/steps/`: 98 for 100 steps in a
  pocket where the old fixed threshold said 124, 98 on the wrist, 0 at the
  desk. `/api/imu` serves the last three minutes of the accelerometer for
  the next tuning. [docs/STEPS.md](docs/STEPS.md).
- **The count is kept**: today's steps survive a restart (NVS, every five
  minutes and at midnight), the day is cut by the clock, seven days of
  history, a goal changed by tapping the ring. `/api/status` publishes
  `steps` and `steps_goal`.
- **Activity redesigned** around it: the ring against the goal, distance,
  the week as bars. The level bubble is gone; the Level app has it.
- **The board's IMU is a QMI8658C**: no hardware pedometer, and its
  interrupt goes to the expander, which cannot wake the ESP32. Written up in
  HARDWARE.md so nobody plans around a feature the part does not have.

## v0.3.13 — 2026-09-16

- **Video**, a player of MJPEG AVIs from the card with sound, as a dynamic
  app (`apps/video/`, 14 KB, ABI 2). `tools/video_convert.sh` turns anything
  ffmpeg reads into a 368x448 AVI plus a mono WAV; the portal's Files page
  got a Videos folder for the pair. The sound goes to the firmware's player
  and is the clock the frames follow: a late frame is skipped with a seek, a
  click in the sound is never traded for a picture. Tap to pause, swipe back
  to stop. The numbers and the design are in [docs/VIDEO.md](docs/VIDEO.md).
- **The firmware carries Espressif's `esp_new_jpeg`** (77 KB of flash, 8.5 KB
  of internal RAM while open) and exports its decoder to the apps through the
  symbol table: 4:2:0 JPEGs to RGB565 three times faster than LVGL's TJPGD.
  `/api/jpegbench?file=<photo>&n=5` measures it on any photo on the card. The
  photo viewer keeps TJPGD, which decodes the 4:4:4 JPEGs the new one refuses.
- **One background task per app**: `aos_hal_worker_start/stop/should_stop/
  sleep`, pinned to the second core at the player's priority, a pthread in
  the simulator. Reading and decoding a frame is 50-90 ms on the board, and
  in LVGL's task that starved the touch, the back swipe and the portal's
  capture; in the worker the UI does not feel it. The contract is short and
  in `aos_hal.h`.
- **A direct blit to the panel**, `aos_hal_display_blit`: big-endian RGB565
  straight over the QSPI, past LVGL's render, under the LVGL lock. Through
  a canvas a full frame cost about 95 ms of LVGL's time and the video was
  stuck at 10 fps with the decoder idle; blitted, it plays at 15 with nothing
  skipped. LVGL's snapshot (the portal's capture) does not see it.
- **LVGL pinned to 9.5.0** in the firmware's manifest and every app's.
  `idf.py reconfigure` had re-solved it to 9.6.0 on its own when the manifest
  changed, with the apps and the simulator still on 9.5.0: the silent
  corruption `build_apps.sh` warns about, caught this time at link.
- The reader of AVIs seeks only when the file is not already where it wants
  it: an `fseek` to the current position is not free on FatFS.

## v0.3.12 — 2026-09-16

Small on purpose: the firmware is identical to v0.3.11 but for the version
string, and the release exists so that `apps.zip` matches the source.

- **Burbujas: a long chain sounds like one.** Six bubbles burst at once, or
  four dropped, now play a seven-note flourish that climbs two octaves and
  holds, with the falling ones answering underneath. It replaces the note per
  bubble rather than adding to it: the HAL's tone queue is sixteen notes deep
  and drops what does not fit, so a chain of twenty would eat the queue and
  leave the next shot silent.
- The README's table of dynamic apps gained the row it was missing, with the
  title, the aiming guide and time attack.

## v0.3.11 — 2026-09-15

- **Burbujas**, a bubble shooter, as a dynamic app (`apps/burbujas/`, 40 KB,
  ABI 2). A hexagonal board hangs from the ceiling, you aim by dragging -the
  dotted guide is the shot itself, run ahead of time through the same
  stepping function- and three of a colour burst, taking down whatever was
  hanging from them. Three modes: endless, generated levels where the ceiling
  comes down instead, and two minutes against the clock. Bombs and rainbow
  bubbles are earned by bursting six or dropping four.
- **It is the first app that needed nothing from the firmware at all**: the
  icon travels inside the `.so` (v0.3.8) and the name is translated by one
  line in the card's `_sistema.lang`. Installing it is copying one file.
- The still board lives in the BACKGROUND rather than in a slot per bubble,
  which is what keeps a full field cheap: 9-18 % of the field pushed per
  frame. Written up in `APP-GUIDE.md` 6.3.
- Level 1 starts with three rows and not four. Measured on the watch and
  reproduced on the bench (`bb_harness poke`, which shoots at four fixed
  points): shots that burst nothing stack downwards 19 px at a time, and with
  four rows a bad streak reached the line in seven shots without the ceiling
  coming down once. The level you play before knowing how the thing aims now
  has a row of headroom.

## v0.3.10 — 2026-09-15

Two more apps bring their own icon, and `apps.zip` is fresh.

- **`hello_app`**, the template every new app starts from, draws a speech
  bubble with a face: RECTs, INTO/OUT and an ARC, none of it in the firmware.
  Copy the template and the pattern comes with it.
- **`escaner`** carries its radar as the very bytes of the firmware's
  `ICON_RADAR` table, so it no longer depends on `AOS_ICON_RADAR` being there.
  Verified byte for byte on the board through `/api/icons?id=aos.netscan`.
- `APP-API.md`'s "The icon" example is now the template's real code.
- Firmware identical to v0.3.9 but for the version string.

## v0.3.9 — 2026-09-15

- **A panic on the idle timeout, fixed.** The housekeeping task turning the
  screen off wrote the panel's brightness register while the LVGL task was
  flushing pixels over the same SPI device; esp_lcd's bus lock is per device,
  not per task, and the second releaser tripped `assert` in
  `spi_device_release_bus()` - or, under load, lost the flush's completion
  and the LVGL task hung until the task watchdog. Every brightness write now
  takes the LVGL lock, as the panel sleep commands already did. Reproduced
  and closed with an A/B (`/api/mem?spin=N`, `tools/spi_stress.sh`): the
  unlocked build reboots in 5,000 writes while the launcher scrolls, the
  locked one runs clean. `POWER.md` 5.9.
- The portal's server can be starved of sockets by a few hundred
  back-to-back connections; documented in `PORTAL.md`, not fixed.

## v0.3.8 — 2026-09-15

Icons as data — a dynamic app no longer needs a firmware reflash to have an
icon of its own.

### Icons

- **Why.** An icon was a `switch` case in `aos_icon.c`, picked by an enum
  baked into the firmware. Every new `.so` app that wanted a proper icon
  meant a firmware build and a reflash for that alone, which defeated the
  point of loading apps from the card. Now the icon travels with the app.
- **AIC**, a byte format for icons (`aos_icon_ops.h`): a few dozen bytes of
  shapes with percent coordinates, an append-only palette, a 256-byte cap,
  written in C with `AIC_*` macros. One interpreter in `aos_icon.c` turns a
  blob into the same LVGL objects the hand-written code created.
- **Three sources, one format, in this order:** a file `/sdcard/icons/<id>.aic`
  (SPIFFS without a card), the blob the app registered from `init()` with
  `aos_icon_set_ops()`, the firmware's own table. Then the glyph, as before.
  `AOS_ABI_VERSION` stays at 2: every `.so` on the card keeps loading.
- **The firmware's 36 icons are tables now** (`aos_icon_tables.c`), derived
  by `tools/aic_gen.py` from what the old switch drew at 66, 74 and 82 px:
  34 pixel-identical, 9 within a pixel at one size. The switch is gone:
  −20.5 KB of `.flash.text`, 2.5 KB of tables. `tools/icon_golden/` keeps the
  original pixels and `tools/icon_bench.sh --golden` checks against them.
- **Portal:** `/iconos` draws every icon in the browser from the watch's own
  bytes, shows where each comes from, and uploads, removes or downloads the
  `.aic` per app; the launcher redraws on the next tick, no restart.
  `GET /api/icons[?id=]`.
- Topos is the first app that brings its icon. The Pato goma symbol
  `aos_app_pato_get` was missing from the symbol table and is back.
- Internal RAM unchanged in every phase; the two registries take 26 KB of
  PSRAM. The whole feature, page included, is 8.3 KB of binary.

## v0.3.7 — 2026-09-14

Pato goma — the USB port put to work as a scriptable keyboard and mouse.

### Pato goma

- A new built-in app (`aos.pato`) that plays little keyboard-and-mouse
  scripts over USB onto the computer the watch is plugged into. You write
  them in the portal's new `/pato` page — a step builder and a raw
  DuckyScript-like text view of the same format
  (`STRING`/`KEY`/`DELAY`/`MOUSE`/`SCROLL`/`CLICK`/`REPEAT`/`#`) — pick one
  on the watch and confirm, with a preview, before anything is sent.
- The steps play out one action per LVGL timer tick, so a long script does
  not freeze the screen and the Stop button always answers. A big mouse move
  is split into 120-px reports at parse time.
- The list refreshes itself: a script saved from the portal shows up without
  leaving and re-entering the app.
- New `AOS_ICON_DUCK`, English and German strings, a `/pato` portal page.
- **For education and demonstration only**, to show the HID capabilities of
  the ESP32-S3 in AmoledOS. We take no responsibility for the scripts third
  parties run with it, nor for any misuse they may give it.

## v0.3.6 — 2026-09-14

The USB port. Two days of building, a day and a night of use, and every
measurement in [docs/USB.md](docs/USB.md); [docs/HANDOFF-USB.md](docs/HANDOFF-USB.md)
for building on it.

### USB

- The dynamic apps can use the port: `aos_usb` joins the exported libraries
  of `tools/gen_symbols.py` (2584 → 2646 symbols), since `aos_hal_usb_*`
  live there and not in `aos_hal`. The ABI did not move.
- `docs/USB.md`: what the USB-C port can become. The schematic read (D+/D-
  straight to GPIO19/20, VBUS only into the charger, 5.1 K pull-downs on CC,
  a second copy of the data lines on solder pads through 22 Ω), the
  constraints (one PHY shared by the Serial-JTAG and the OTG controller, no
  5 V for a peripheral, full speed, internal RAM for transfer buffers, the
  card has one owner), a catalogue of 12 device-mode and 12 host-mode
  functions rated by cost and value, three host-mode test rigs, the
  measurements to take and a plan in four phases.
- `components/aos_usb`: the switch. Three states, console (boot default),
  device (TinyUSB, one CDC port with the console on it) and host (the USB
  Host Library with an inspector that logs every device's descriptors and
  keeps them for the portal). Holds a `NO_LIGHT_SLEEP` lock while the OTG
  side is on and flips the PHY mux back to the Serial-JTAG on leaving, with
  the pad down for 100 ms so the Mac sees a detach (without it the
  Serial-JTAG never came back). Nothing runs at boot. Measured on the
  board: device mode costs 4.5 KB of internal RAM, host mode 11.6 KB, both
  returned in full; the Serial-JTAG is back 0.6 s after leaving either.
- Two things esp_tinyusb / the host library do not say: `tinyusb_console_deinit()`
  reopens `/dev/uart/-1` on a Serial-JTAG console and leaves `stdout` NULL
  (a panic on the next log line; `aos_usb` redirects the streams itself,
  back to `/dev/console`), and `usb_host_install()` fails with
  `ESP_ERR_NOT_FOUND` from the httpd task because that core has no free
  level-1 interrupt (it is installed from a task pinned to core 1).
- `/api/usb[?mode=console|device|host][&console=0|1]`: drives the switch
  from the portal and answers the mode, the devices seen in host mode and
  the heap figures around each switch (tests T1-T4 of the document).
- **Disk mode** (`/api/usb?mode=disk`): the microSD as a USB drive of the
  computer, CDC console alongside. The Mac mounts it in 9-12 s, writes at
  776 KB/s (8 KB MSC buffer; 74 KB/s with the 512 B default), and on eject
  the card goes back to the watch on its own. `aos_hal_sd_release/reclaim/
  mark_mounted` move the card between the BSP mount and esp_tinyusb's MSC
  storage. While the computer has it the watch has no card.
- The Mac's sleep no longer kills the USB network: TinyUSB's device events
  are logged and the network is re-armed on every attach; survived a night.
  The core dump partition is 512 K (a dump is ~330 KB); panics print on the
  console again, and go to flash too.
- The portal stays up while the USB network is up: `main.c` stopped it
  whenever WiFi was down and no access point was up, so switching WiFi off
  from the portal over the cable took the portal down with it (found in
  the week of use, 2026-09-13).
- **Gamepad** (D5): a gamepad report in the HID interface,
  `aos_hal_usb_gamepad` in the HAL, `?pad=` in `/api/usb`, and a "Pad"
  face in Control PC: cross, A/B/X/Y, shoulders, select and start, the
  side button as A, and the tilt as the left stick behind a switch with
  "Centre" for the rest position. macOS lists the Game Pad usage beside
  the keyboard, mouse and consumer control ones.
- The README has a section on the USB port with the pictures of Control
  PC's faces and Settings → USB; the Settings options are shorter (the
  English was cut in the dropdown) and the address sits on its own line.
- **MIDI** (D7): a USB-MIDI port in keys mode, `aos_hal_usb_midi_note/cc/
  bend` in the HAL, `?midi=` in `/api/usb`, and a "MIDI" face in Control
  PC: an octave of keys, octave up and down, and the accelerometer's roll
  as pitch bend behind a switch. Verified with a MIDI listener on the Mac.
- **Mouse by tilt** (D4): a mouse report in the HID interface,
  `aos_hal_usb_mouse/click` in the HAL, `?mouse=` and `?click=` in
  `/api/usb`, and a "Tilt mouse" face in Control PC: the gyroscope's rates
  move the computer's pointer fifty times a second with a dead band, three
  speeds, invert/swap switches for the wrist, tap for a click and hold for
  a right click. Verified through the API by reading the Mac's cursor.
- **`amoledos.local` over USB**: the USB network interface is registered
  with the mDNS responder (and brings it up when WiFi never did), so the
  name resolves to 192.168.7.1 on the cable beside the WiFi address. The
  board's non-existent Ethernet gives up its mDNS slot for it.
- **`/usb` in the portal**: the four modes as options that apply on click,
  the state of each side (keyboard, the USB network, whose the card is, a
  pendrive), a key pad and a text box that type on the computer, the
  devices seen in host mode with the pendrive's files, and the diagnostics
  (breadcrumb, OTG registers, TinyUSB's log, the last core dump). `/api/usb`
  reports `hid_ready`. Verified in a browser: switching modes from the
  page and pressing its vol+ moved the Mac's volume.
- **USB network** (D6): in keys mode the watch is also a network interface
  of the computer (CDC-NCM): its DHCP server hands out 192.168.7.2 and the
  portal, the log and the API answer at http://192.168.7.1 over the cable
  with no WiFi. Ping 1.5 ms, downloads 2.2x faster than over WiFi. The S3's
  five IN endpoints do not fit CDC + HID + NCM, so keys mode carries the
  keyboard and the network and the CDC serial port lives in disk mode.
- **Keyboard mode** (D3): device mode is a CDC + HID composite, the watch a
  keyboard and media controller of the computer. `aos_hal_usb_*` in the
  HAL (mode, a named key, typing, the card's whereabouts), the **Control
  PC** app (music, slides, cmd+tab, esc/space/enter, and the switch into
  keyboard mode when the port is something else) and a **USB section in
  Settings** (the four modes as a dropdown, a status line). Verified on the
  Mac by reading its volume around the presses. 21 new strings, in English
  and German.
- **Host mode** gained the pendrive: `usb_host_msc` mounts it at `/usb`,
  the portal's explorer reaches it as `dir=usb`, and
  `/api/usb?cp=<name>&from=<dir>&to=<dir>` copies files between any two
  folders, timed. Parked after T4 (docs/USB.md, "Where host mode stands"):
  powering a peripheral costs the watch its portability.
- Found on the way, each one a reboot: the MSC class with no driver behind
  it panics on TEST UNIT READY (device mode now has a CDC-only
  descriptor); the PHY mux survives a software reset (`aos_usb_init()`
  puts it back at boot); TinyUSB's log at level 2 prints from the ISR and
  the interrupt watchdog fires under load; reading the OTG registers with
  the peripheral's clock gated hangs the bus with no panic (the register
  dump is now OTG-modes only); macOS needs 9-15 s to register the device.
- Tooling: a `coredump` partition in the free tail of the flash with
  `/api/coredump`, silent-reboot panics so they are written and not printed
  into a dead console, RTC-memory breadcrumbs (`boot_step` in `/api/usb`)
  and TinyUSB's own log in a ring (`/api/usb?tusblog=1`).
- `main/idf_component.yml`: `esp_tinyusb` 2.2.1, `usb_host_msc` 1.2.0,
  `usb_host_hid` 1.2.1, `usb_host_cdc_acm` 2.4.1, `usb_host_uvc` 2.5.2.
  With the classes off the binary does not move.
- `sdkconfig.defaults`: `CONFIG_TINYUSB_CDC_ENABLED=y` and the device
  strings ("AmoledOS", "AmoledOS watch").

### Also (on `main` before the branch)

- `aos_hal_esp32.c`: the unused `s_media_enabled` is gone, together with the
  "WAITING ON HARDWARE" comment above it, left over from the BLE HID plan.
  Media control ended up on AMS and its on/off state lives in `aos_ble`, so
  nothing ever touched the variable: a warning since the first commit, which
  incremental builds hide. The simulator keeps its own, which it does use.
- `docs/ROADMAP.md`: Android phones, starting with music controls over BLE
  HID. Planned, not scheduled. The comments in `aos_hal.h` and Control BT
  that still gave BLE HID as the way the music is controlled now say AMS,
  and point there.
- `/api/apps`: whether an app came from the card is asked to `aos_dynapp`.
  It was guessed from the id, and twelve of the card's apps are `aos.*`
  (clima, dados, pixel, truco...), so the portal's Screen page showed them
  as built-in.

## v0.3.5 — 2026-09-12

### Topos, a whack-a-mole

`apps/topos/`, a dynamic app. Nine holes in a lawn; moles pop up and you tap
them. A mole in a hard hat takes two taps, a golden one is worth a lot, a bomb
must not be touched. Three modes with a difficulty that climbs as you play:
classic (60 s), survival (three hearts, a level every eight moles) and frenzy
(30 s, several at once, combos up to ×5). A record per mode.

- Every state has its own sprite: a mole peeks out, glances about, taunts
  with its tongue out when nobody hits it, and goes dizzy when whacked; the
  hard hat flies off spinning; a bomb burns its fuse, blinks red at the end,
  and either fizzles out or blows up. Bodies, hat, bomb and mallet are
  rendered when the app opens, lit and quantised into four tones; faces and
  paws are hand-drawn.
- The lawn never moves, so it runs on dirty rectangles, and the compositor
  goes one step past Claude Jump's: a slot that did not change costs nothing,
  and a changed one has its area rebuilt from the background plus everything
  touching it. `tools/tp_harness.c` compares every frame with a full redraw.
- English and German from the first commit.
- The firmware gets its icon, `AOS_ICON_MOLE` (a mole peeking out of its
  hole). Until the watch runs a build with it, the app shows an empty circle
  in the menu.
- Measured on the board: the sprites render in 22 ms when the app opens, and
  frenzy under a stream of taps holds 29 frames per second, LVGL's ceiling.

### Also

- `aos_dynapp.c`: `pool_init()` is compiled only in a build without
  `CONFIG_ELF_LOADER_TEXT_PSRAM_MMU`, the one that still sets the 48 K
  reservation aside. It had been a dead-code warning since v0.3.4.
- The apps' `.so` files are the ones of v0.3.4, plus `topos.so`.

## v0.3.4 — 2026-09-12

### The RAM audit, and the apps' code in PSRAM

Measured on the board with `/api/mem` (heaps by region, task stacks with
peaks, the owner of every internal block by call stack, a render benchmark,
an injected tap): where the 279 K of internal RAM in use went, what each
screen cost, and what could move. `docs/RAM-AUDIT.md` has all of it.

- **LVGL's objects, styles and layers live in PSRAM** (`aos_lvmem.c`, a
  linker wrap of `lv_malloc_core`, no LVGL config change, apps untouched).
  The launcher alone used to put 48 K of small blocks in the executable heap
  and pulverise it on every screen change; the watchface renders in the same
  115 ms with and without.
- **The apps' code runs from PSRAM** (`CONFIG_ELF_LOADER_TEXT_PSRAM_MMU`,
  `elf_loader/src/soc/esp_elf_esp32s3.c`): the loader gets a 64 KB-aligned
  PSRAM block and `esp_mmu_map()` gives it an executable alias on the
  instruction bus; `dlsym` now hands out the alias too. The 48 K reservation
  is gone. claudito, Claude Jump and 2043 keep their frame rate.
- The DMA reserve is 16 K (it was carved out of the executable heap and never
  used), assertion messages of cache-off code no longer live in DRAM (6.8 K),
  PHY strings and the SPI and I2C ISRs are in flash, IPv6 is off, our
  components' `.bss` is in PSRAM (`main/aos_psram.lf`), the LVGL task stack
  is 16 K (measured peak 9.1 K), the tone task's stack is in PSRAM.
- Stacks that ran out of margin: `main` 10 K, `sys_evt` 3 K, `nimble_host`
  5 K, `aos_hk` 4 K, `aos_tone` 4 K.
- Result, watchface idle with WiFi and BLE up: general executable heap
  **140 K free with 131 K in one block** (v0.3.3: 30 K / 22 K); after a day
  of use it never went below 125 K.
- Rejected with evidence: the ROM flash driver (corrupts the heap on this
  board), heap task tracking (deadlocks esp_timer), mDNS's `.bss` in PSRAM
  (its TCB), the http/player/mic stacks in PSRAM (they reach NVS), the heap
  allocator in flash (+16 % on every full render).
- Ajustes → SISTEMA no longer reports the reservation: its first line says
  how many apps are loaded and that their code is in PSRAM. `/api/mem` stays
  in the portal (PORTAL.md); `tools/ram_audit/` has the scripts. README,
  ARCHITECTURE, HARDWARE, APP-API and BUILDING describe the new model.
- The English and German catalogs get the power and settings strings that
  had stayed in Spanish since v0.3.0 (POWER, Battery care, Forget phone, the
  charger states, the battery toasts, "Hold to power off"), and keep the
  raw-view strings of v0.3.3, which the audit branch had embedded from a
  stale pack. The apps' `.so` files are the ones of v0.3.3, unchanged.

## v0.3.3 — 2026-09-11

### The touch window, audited end to end

Why a 448-row panel only answers between y = 55 and y = 395, checked at
every step from the chip to LVGL instead of measured from the outside:
`esp_lcd_touch_cst816s` reads the 12-bit X/Y as they come, `esp_lcd_touch`
has every mirror/swap flag off, the LVGL port multiplies by 1, our wrapper
clamps only to 0..447 and the display rotation is 0. Nothing downstream of
the CST820 clips a coordinate. The 16 px X gap the BSP sets is an offset in
the CO5300's memory addressing, invisible to the touch, and never needed
compensating — the old comment saying so was wrong.

Then the board was measured with the new raw view, and the chip was
acquitted: it reports 1..447 and reaches those values with the finger
against the bezel, not before (dragging to the edge read 441; only a tap at
the rim read 447). The digitiser already stretches its coordinates so that
the rim is the last pixel; the five-cross fit measures that stretch and
inverts it (a = 0.81, b = 29 here, twice), parking the rim at y = 30 and
390. **The dead bands were made by the calibration.** The map now keeps the
fit between two anchor rows (60..350) and ramps from each to the bezel, so
touches land anywhere in 24..410 (16..352 in X), continuously, and a
control that contains the landing row is reachable from the rim.

- **Calibration no longer wipes itself first.** It used to save the identity
  before measuring; an attempt cut short by the button or a reboot left the
  panel uncalibrated. Raw mode alone bypasses the fit while measuring.
- **A rejected fit is now said out loud** and keeps the previous
  calibration. It used to fall back to the identity under a "Touch
  calibrated" toast, and with the acceptance floor at 0.7 a real measurement
  of this panel (0.76) sat 0.06 from being thrown away. The floor is 0.5.
- The two top crosses moved from y = 55 — exactly where raw Y saturates,
  the same trap fixed at the bottom in v0.3.0 — to `AOS_TOUCH_Y_MIN + 40`.
- The five raw points of every calibration go to the log, the loaded fit is
  logged at boot, and `/api/status` reports it (`touch_cal`, `cal_*`).
- **Ajustes → TÁCTIL → Ver crudo**: the live raw point, the dot where the
  map puts it, a 50 px ruler and the extremes seen; logged on close. Swipe
  navigation is off while it and the calibration are up (a sweep is a long
  drag). `AOS_SIM_TOUCH=1` / `=2` open them in the simulator.
- `AOS_TOUCH_LAND_TOP/BOTTOM/LEFT/RIGHT` in aos_hal.h, and the layout audit
  no longer calls a control that contains a landing row untouchable.

### The v0.3.1 / v0.3.2 relocations, undone

They were made against the calibration's artefact, so the apps get their
room back: Pixel Art's canvas is 288 px again (bar at y = 8), Buscaminas's
board 330 px (bar at y = 8), Laberinto 15 rows (chips at y = 26), Vida at
x4 (bar at y = 6); the pause strips of Arkanos and Claude Jump are the HUD
again; the Conversor's keypad, the Calendario's header (rows 46 px), Clima's
head and search box, Remoto's pages and Claudito's name-hold and action
buttons are where they were. A bar at y = 8..48 contains the landing row
(24), so a finger against the top rim reaches it. What v0.3.2 fixed for
real stays: the tuner's noise page, whose "clear peak" had never been on
screen, keeps the x beside the peak.

## v0.3.2 — 2026-09-11

### Every control below the touch floor

The digitiser reports nothing above y = 55 (see v0.3.1), and once the panel
is calibrated a button drawn in the first rows is dead. It had gone unnoticed
because an uncalibrated panel reported those touches 50 px too high — the
bars "worked" by accident, and the recalibration after the NVS wipe of
v0.3.0 took that away. Measured with nine taps on Buscaminas's bar: all
`y = 55`.

- The layout audit now checks the top the way it checks the bottom:
  `UNTOUCHABLE` for a control with almost nothing left below y = 56,
  `HIGHEDGE` for a wide one that merely crosses it. It found eleven screens.
- Moved: the bars of **Buscaminas** (board 288 px), **Vida** (grid at x3,
  276 px), **Laberinto** (one row fewer, 14x15) and **Conversor** (family
  button, rows and keypad compressed); the tabs of the **Afinador** and the
  pages of **Remoto**; the header of the **Calendario** (rows 42 px); the
  head of **Clima**; the pause strips of **Arkanos** and **Claude Jump**
  (down to y = 84, the paddle and the critter only read x); Claudito's
  name-hold (to the top of the stage) and its action buttons (32 px taller,
  upwards — the bar left 11 px to touch).
- The other apps were already clean, Pixel Art included.

## v0.3.1 — 2026-09-11

### Pixel Art

- **A drawing app** (`apps/pixel`, dynamic): eight canvases of 8x8 or 16x16
  cells and a 32-colour palette; pencil, flood fill, colour picker and undo;
  up to 16 frames per canvas, duplicated and retouched into an animation that
  plays on the watch. **Exports to the card**: one frame as an indexed PNG,
  all of them as a looping GIF, both from encoders written for the app
  (`px_export.c`, verified byte by byte by `apps/pixel/tools/px_harness.c`).
  The `.pix` files live in `/pixel` on the card and are re-read when they
  change on disk. On first run it seeds four samples: a black kitten walking
  through a meadow (16x16, four frames), a beating heart, a winking face and
  a checkerboard.
- **Portal page `/pixel`**: the same canvases drawn with a mouse, frames and
  all, saved back to the watch through the generic file API (`dir=pixel`);
  PNG and GIF downloads generated in the browser.
- New menu icon `AOS_ICON_PIXEL`; the English pack embedded in the firmware
  regenerated (and two alarm strings that had lost their translation put back).
- Measured on the board: with the menu's forty icons, BLE and wifi up, the
  app must fit in what internal RAM is left or the **microSD driver runs out
  of DMA memory** and every file operation fails. So a gallery slot is one
  canvas with everything painted into it, the palette is one canvas, the menu
  is built only while open, files are read before any object exists, and a
  failed save backs off ten seconds instead of retrying every tick.
- The other 21 apps are untouched: no symbol was added to the table and
  `AOS_ABI_VERSION` stays at 2, so their `.so` files are the v0.3.0 ones.

## v0.3.0 — 2026-09-09

The portal grows from a file manager into the place to drive and test the
watch from a browser. Everything here was built in a fork, tested on the
board over OTA, and merged back. The rule for the whole batch: the
browser does the work, nothing new is static in internal RAM, nothing new is
a task. Measured with `idf.py size`, the static internal footprint went
**down** 1.9 KB (the PM dump of `/api/pmu` was a 2 KB static; it is a PSRAM
allocation now). See [docs/PORTAL.md](docs/PORTAL.md).

### The web portal

- **Home** (`/`): battery, network, memory and system cards from `/api/status`,
  which now also carries the network, the phone, the card's free space, the
  open app and the time; wake, screen off, sync time, restart; the firmware
  upload moved here from Files.
- **Settings** (`/ajustes`): every control of the watch's Settings app
  through `GET/POST /api/ajustes`: brightness, watchface, launcher style,
  always-on and its brightness, volume, the four power switches, time zone
  with a list of common zones, set the time from the internet or from the
  browser, language, wifi, Bluetooth, notifications. Applied on release.
- **Alarms** (`/alarmas`): the six slots, with time, on/off, days of the week
  and shortcuts for weekdays / weekend / every day.
- **Screen** (`/pantalla`): a live capture with the controls to drive the
  UI from the browser: open any app, back, watchface, menu, a toast.
- **Log** (`/registro`): the ESP_LOG output tailed over wifi from a 16 KB
  ring in PSRAM (`aos_log.c`), for when the USB console is gone.
- **Files** (`/archivos`): the card's free space, a photo preview, and a
  **Card** tab that explores the whole card: any folder, breadcrumbs, new
  folder, delete an empty one.
- Shared shell: navigation in three groups that scrolls sideways on phones,
  a live status strip on every page, a light theme following the system,
  and the controls the pages were missing (search, range, switch).
- `tools/portal_dev_server.py` serves all of it against `sim/sim_fs`.

### Firmware

- `aos_ui_request_open/nav/watchface/launcher_style/toast()`: notes the
  server task leaves and `aos_ui_tick()` applies with the lock held. This
  is how anything outside the UI task changes the UI.
- `aos_hal_sd_usage()` implemented (it was a stub), `aos_hal_path_sd_root()`.
- Alarms repeat by day of the week: the stored value gains a seven-bit mask
  above the enabled bit (zero reads as every day, so old cards keep
  working); the watch's editor gets a row of day buttons, tapping an
  alarm's time reopens it, rows show the days' initials.
  `aos_alarm_get()/set()` for the portal, with a reload flag the service
  applies on its tick.

## v0.2.0 — 2026-09-09

Power: the AXP2101 programmed and polled, the panel put to sleep, the CPU
scaled, light sleep on battery with the screen off, and the night-on-battery
recorder. See [docs/POWER.md](docs/POWER.md).

## v0.1.2

The first public release: seven watchfaces, eighteen built-in apps,
twenty-one dynamic apps, the portal, iPhone notifications over BLE, OTA.
