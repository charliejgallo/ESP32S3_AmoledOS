# The web portal

Served by `esp_http_server` on port 80 whenever the board is on a network or
its own setup access point is up. The system's pages are embedded in the
binary, in `components/aos_web/`: one HTML file per page, one shared
stylesheet and one shared script, and `aos_web.c` with the handlers. They are
gzipped when the firmware is built (`tools/gz.py`) and sent like that; a
client that does not accept gzip (plain `curl`) gets them opened. The
pages of the card's apps (Weather, Radio, Maps...) are not: each comes with
its app, from the card - see "The apps' own pages" below.

## Pages

| URL | What it is |
|---|---|
| `/` | **Home.** What is on the watch's screen (a capture, taken by itself only while the screen is lit and when what is open changes; a tap on it wakes the watch and looks again) with back / watchface / menu / wake / screen off; battery, network, memory and system cards fed by `/api/status`; sync time / restart; the firmware (OTA) upload, which says what it came back running. |
| `/ajustes` | **Settings.** The watch's name first (what answers as `<name>.local`, shown next to the logo and in the tab so two watches on one network are told apart; lowercase letters, digits and hyphens), then the same controls as the watch's Settings app: brightness, watchface, launcher style, always-on and its brightness, volume, the four power switches, time zone, set the time, language, wifi / Bluetooth, notifications. The two screen timeouts (dims after, turns off after) and "do not disturb" match the watch's Settings > Display and Notifications. Each control applies on release. |
| `/alarmas` | **Alarms.** The six slots of the Alarms app: time, on/off, the days of the week (with weekdays / weekend / every day shortcuts), delete, add. A change is stored in NVS and the alarm service reloads on its next tick, redrawing the app if it is open. |
| `/pantalla` | **Screen.** A live capture of the panel, with the controls to drive it from the browser: wake, off, back, watchface, menu, a toast, and a button per app to open it. For testing without the watch on the wrist. |
| `/archivos` | **Files.** The card by folder (apps, photos, music, videos, recordings): upload by drag, download, delete, listen, and a preview for photos. Shows the free space. A fifth tab, **Card**, is an explorer of the whole card: any folder, breadcrumbs, new folder, delete an empty one. |
| `/registro` | **Log.** The ESP_LOG output, tailed over wifi from a 64 KB ring in PSRAM. Filter, pause, save as text. The ring survives a restart: **the previous boot** shows below, what happened before a panic, a watchdog or a restart. When there is a core dump, a card says which firmware made it, to download or erase it. |
| `/wifi` `/ap` `/red` | Connect to a network, configure the setup access point, read the network surveys. |
| `/clima` `/cotiz` `/sensores` `/remoto` `/camaras` | *(the app's page, from the card)* Per-app configuration: weather location, exchange rates, Home Assistant sensors, the remote-control profile. |
| `/radio` | **Radio.** *(the app's page, from the card)* What plays on the watch now, with its controls and the volume; the nine keys of the Radio app (drop a station on one, drag one onto another to swap them, play, clear); **My list**, kept on the card as `radio/library.json` through the generic file API; a search in radio-browser.info (from the browser: the firmware learns nothing about the directory) with "only MP3" on by default; an address by hand; and the covers switch. A station's logo is drawn in the browser on a 160 px square and saved as `radio/logoN.jpg`. See [RADIO.md](RADIO.md). |
| `/mapas` | **Maps.** *(the app's page, from the card)* A map of the world (MapLibre GL with OpenFreeMap's style, loaded from the internet by the browser), a place search (Photon), the Mapas app's zones (save what is shown, go, show it on the watch - which writes `maps/goto.txt` and opens the app -, delete) and the offline zones: the browser downloads the tiles of what the map shows from OpenFreeMap, strips the layers the watch does not draw, reads every name into an index for the watch's search, and uploads `.amp` packs of up to 7.5 MB and the `.idx` with `dir=maps`. It wakes the watch before each upload. The firmware never learns the formats. See [MAPS.md](MAPS.md). |
| `/usb` | **USB.** (In keyboard mode the whole portal is also at `http://192.168.7.1` and at `amoledos.local` over the cable.) What the USB-C port is (console, keyboard and network, disk, host) as four options that apply on click, the state of each side (keyboard, the USB network, whose the card is, a pendrive), a key pad and a text box that type on the computer in keyboard mode, the devices enumerated in host mode with the pendrive's files, and the diagnostics (the RTC breadcrumb, the OTG registers, TinyUSB's log, the last core dump). docs/USB.md. |
| `/pixel` | **Pixel Art.** *(the app's page, from the card)* The eight canvases of the Pixel Art app, drawn in the browser: pencil, fill, colour picker, undo, frames, animation preview, and saved back to the card. PNG and GIF are generated by the browser at any scale; the exports the watch wrote are listed with a preview. It uses only the generic file API with `dir=pixel`, so the firmware never parses a `.pix` file. |
| `/lua` | **Lua.** *(the app's page, from the card)* The scripts of the Lua app, one `.lua` file each: the list, a text editor, and a console with what the watch is doing — the running script, or its error with the line number. Save, rename and delete go through the generic file API with `dir=lua`; the firmware never learns what a script is. The console is a file too (`_estado.txt`, written by the app beside the scripts) rather than an endpoint. While a script runs the watch watches its file and reloads it when it changes, so saving here is the whole step. `Ctrl`/`Cmd`+`S` saves. |
| `/pato` | **Pato goma.** The keyboard-and-mouse scripts of the Pato goma app, one `.pato` file each. A builder (a row per step: type, key, wait, mouse, scroll, click, repeat, comment) and a raw-text view of the same script, kept in sync. Save, rename and delete go through the generic file API with `dir=pato`; the firmware only stores the bytes. The script language (`STRING`/`KEY`/`DELAY`/`MOUSE`/`SCROLL`/`CLICK`/`REPEAT`/`#`) is the contract between this page and `aos_app_pato.c`. |
| `/menu` | **Menu.** The launcher's order and its folders: drag, arrows or "move to" to arrange the top level, drop an app on a folder to put it inside, and a folder's editor for its name, colours, fill and glyph, with a preview at the three launcher sizes drawn with the watch's own numbers. Nothing changes until Save, which writes `menu.txt`; "Original order" deletes it. `/menu#<folder id>` opens that folder's editor. See [MENU.md](MENU.md). |
| `/iconos` | **Icons.** Every app of the launcher with its icon drawn in the browser from the very bytes the watch holds (`GET /api/icons?id=`), the source of each (a file on the card, the app's own, the firmware, a glyph), and per app: upload an `.aic`, remove the file, download the blob. An uploaded file overrides the app's icon on the next tick, no restart. The format is `aos_icon_ops.h`; see [ICONS.md](ICONS.md). |

| `/visor3d` | **3D viewer** *(the app's page, from the card)*: STL, OBJ and GLB converted in the browser into the viewer's `.m3d` (apps/visor3d/README.md). `/3d`, its address while it lived in the firmware, leads there. |
| `/hello_app` | *(the app's page, from the card)* The template of an app's page. |

All pages share `aos.js` (language, the side menu, the live status chips,
helpers) and `aos.css` (tokens for dark and light, following the system
theme). Both are served with an ETag made of the build's hash: the browser
keeps them and a new firmware's are fetched on the first page after it. Spanish is written in the HTML; `en` and `de` dictionaries ride
in each page and are chosen by the **watch's** language, not the browser's.

## The side menu

![The portal's Home with the side menu](img/portal-inicio.png)

`aos.js` draws it on every page, the firmware's and the ones the apps and the
faces bring (v0.17.0; it was a ribbon of pills above the content, and with
forty apps on the card there was no moving along it). A column on the left
when there is room; under 900 px, a drawer opened from a bar at the top that
keeps the watch's name, the battery and the network in sight.

- **Groups**: Watch, Network, Apps, Watchfaces (the pages named `face_*`).
  Each folds, with its count; the one you are in never hides its page.
- **Search**: the box, or `/` from anywhere. It ignores accents and case;
  Enter opens the first match, Esc clears it.
- **Pinned**: the star on a page keeps it at the top, in the order pinned.
- What it remembers (pinned, folded) is the browser's (`localStorage`), not
  the watch's: nothing is written to the board.
- **The status chips** (battery, network, RAM, screen, version) are at the
  top of the menu, and *Wake* and *Log out* at its foot.
- **"Open on the watch" / "Use this watchface"**: on the page of an app or of
  a face from the card, a button beside the title does it (`que=abrir`, or
  `esfera=` to `/api/ajustes`), and reads "open on the watch" while it is. The
  page does not write it: `/api/paginas` says whose each page is.
- **When the watch stops answering** (a restart, an update, out of the WiFi's
  reach) a notice comes down after the second failed poll and the page asks
  every 3 s instead of every 15; when it is back the notice goes, and if it
  came back with another build the page reloads itself.

## API

Form-encoded bodies for POST, JSON back. Off a trusted network the API
answers only a browser the watch let in, or the token (docs/SECURITY.md). Everything the pages use:

```
GET  /api/status                 the whole state; the menu polls it every 15 s
                                 (face, face_fps, face_busy: the watchface and
                                 the frame rate it is getting, docs/FACE-GUIDE.md)
GET  /api/ajustes                the settings, with the list of watchfaces
                                 ("modulo": true for one from the card)
POST /api/esferas/quitar         id=face.x: removes a watchface from the card,
                                 out of the flash and the card (docs/FACES.md)
POST /api/ajustes                any subset: nombre brillo volumen aod aod_brillo
                                 pant_activa aod_dura (screen timeouts, seconds; 0 =
                                 automatic / never) levantar (raise to wake) girada
                                 (picture upside down) dnd_prog
                                 dnd_desde dnd_hasta (do not disturb's schedule, minutes
                                 after midnight) esfera
                                 menu ahorro cuidar panel_slp chip_slp tz wifi bt
                                 notif notif_sonido llamadas mnoche (night mode: 0 no,
                                 1 by schedule, 2 always) mnoche_desde mnoche_hasta
                                 (minutes) mnoche_nivel (0-2) mnoche_brillo recientes
                                 avisar_ver; pin=0 removes the PIN (it cannot be set
                                 or read from here; GET says only whether there is one)
GET  /api/wifi   POST /api/wifi  "actual" and "redes", the remembered networks (never
                                 their passwords); usar=SSID joins one now, olvidar=SSID
                                 forgets it
POST /api/accion                 que=despertar|apagar|volver|inicio|menu|beep|
                                 sync_hora | hora&epoch=N | abrir&id=X | toast&texto=T |
                                 decir_hora (out loud, as two clicks of the power button do)
GET  /api/apps                   the launcher's apps, and which one is open
GET  /api/auth   POST /api/pedir   GET /api/pedir?id=   POST /api/salir   GET|POST /api/token
                                 who may use the API on this network, and the login
                                 (docs/SECURITY.md)
GET  /api/paginas                the apps' pages on the card: [{pagina, app, nombre}],
                                 nombre being the app's name in the watch's language
GET  /api/icons[?id=X]           every app with where its icon comes from (archivo|app|
                                 firmware|glifo), bytes and gradient; with id, the AIC blob
                                 that is drawn for that app (docs/ICONS.md)
GET  /api/menu                   menu.txt as text/plain, empty when there is none
GET  /api/respaldo[?wifi=1]      every preference as JSON ({"k","i"|"s"}); the WiFi
                                 credentials only with wifi=1. The page adds menu.txt
                                 and saves one file
POST /api/respaldo               lines "i|s<TAB>key<TAB>value"; skips what belongs to
                                 each watch (touch calibration, battery, steps, the
                                 paired watch). Restart to apply
POST /api/menu                   the whole new menu.txt as the body (validated with the
                                 launcher's parser; 400 says which line), empty = delete it
                                 (docs/MENU.md)
GET  /api/alarmas   POST /api/alarmas   i=N&minuto=M&on=0|1&dias=MASK  (minuto=-1 clears;
                                 dias is seven tm_wday bits, bit 0 Sunday, 0x7F every day);
                                 how they sound: tono=0-4 (4 = archivo) archivo volumen
                                 gradual posponer (minutes); GET also lists "archivos",
                                 the card's candidates
GET  /api/log?desde=N            the ring from offset N; X-Desde / X-Hasta headers
GET  /api/log?prev=1             the previous boot's last 64 KB, kept across the restart
                                 (not a power cut); X-Motivo says how it ended; 404 if none
GET  /api/captura[?sin_despertar=1]   the screen, as BMP
GET  /api/lang   POST /api/lang  language
GET  /api/list?dir=  POST /api/upload  GET /api/download  POST /api/delete  POST /api/mkdir
                                 dir is one of apps photos music videos recordings redes lang icons radio maps,
                                 or sd / sd/<path> for the explorer (validated piece by
                                 piece: no dot-files, plain ASCII, nothing FAT forbids);
                                 the list flags folders with "dir":true
GET  /api/radio   POST /api/radio   the Radio app's nine keys and what plays; do=set&k=N&name=&url=
                                 | clear&k= | swap&a=&b= | play&k= | test&name=&url= | pause | resume
                                 | stop | next | prev | vol&v= | art&on=  (docs/RADIO.md)
POST /api/ota    POST /api/ota/restart
GET  /api/update  POST /api/update   the next version from the latest release (docs/UPDATE.md):
                                 state, offered version, progress, the other slot's version;
                                 accion=buscar|instalar|cancelar|reiniciar|volver,
                                 fuente=<a test manifest's address> (empty: the official one)
GET  /api/store  POST /api/store   the Store (docs/STORE.md): its state, accion=refrescar|cancelar,
                                 fuente=<a test catalogue>; /api/store/catalog, and POST
                                 /api/store/install|verify|look|remove with a line per file
GET  /api/usb                    the USB port (docs/USB.md): mode, hid_ready, net_up,
                                 card_away, the devices seen in host mode, the pendrive,
                                 the OTG registers and the heap; ?mode=console|device|
                                 disk|host switches, ?key=name[,name] presses keys on the
                                 computer, ?type=text types, ?mouse=dx,dy[,wheel] moves
                                 its pointer, ?click=1|2 clicks, ?pad=x,y[,hat[,buttons]] a gamepad
                                 report, ?midi=note[,velocity] plays
                                 a note, ?cp=name&from=dir&to=dir
                                 copies a file between folders (usb included), timed;
                                 ?tusblog=1 TinyUSB's own log
GET  /api/coredump               the last panic's core dump (ELF); ?erase=1 clears it;
                                 ?info=1 {present, size, elf_sha, slot: running|other|none,
                                 version, task, pc}: which firmware made it (docs/BUILDING.md)
POST /api/coredump/test          a panic on purpose, to try the dump and ?prev=1;
                                 ?wdt=1 the task watchdog's, 5 s later
GET  /api/pmu?...                the power experiments (docs/POWER.md)
GET  /api/mem                    the RAM audit's report (docs/RAM-AUDIT.md): heaps by
                                 region, tasks with stack peaks, block histogram, the
                                 biggest blocks; ?bench=1 renders the screen 8 times,
                                 ?fps=N counts frames for N s, ?tap=x,y,ms injects a
                                 touch (?tap=x,y,ms,x2,y2 a drag: slow ones scroll),
                                 ?lvpsram=0|1 switches LVGL's allocations live,
                                 ?spin=N writes the brightness N times from the
                                 server's task (the SPI race of POWER.md 5.9)
```

## What it costs the board

The rule for this component: **the browser does the work.** A page is bytes in
flash sent as they are; the JSON answers are built on the server task's stack
in pieces of a few hundred bytes and streamed in chunks; no handler keeps a
static buffer in internal RAM. The one allocation the portal makes -the log
ring and its line buffer- is in PSRAM, so the whole feature set adds a mutex
and a few pointers to internal RAM. Moving the PM dump of `/api/pmu` from a
static array to PSRAM took 2 KB *off* the static internal footprint.

What is NOT free: the server itself (one task with an 8 KB stack and its
sockets) — that already existed, and it stops when there is no network. The
sockets are finite, too: a script that opens a few hundred connections
back-to-back (450 `curl` calls with no pause, 2026-09-15) leaves the server
refusing every new connection at the TCP level while the board goes on
running, until a restart. Space scripted requests out - `tools/spi_stress.sh`
uses 150 ms - or reuse one connection.
`/api/captura` borrows 322 KB of PSRAM while the capture is taken, and the
Screen page's automatic refresh asks for one every few seconds; cut it when
nobody is looking.

## Thread safety

The server runs in its own task. Anything that touches LVGL is **never** done
from a handler: it is written down through `aos_ui_request_*()` and applied by
`aos_ui_tick()` with the lock held (open an app, back / home / menu, watchface,
launcher style, toast, language). Settings that end in a panel command
(brightness) or in the HAL's state are applied under `aos_hal_lock()`.

## Working on it without the board

```bash
python3 tools/portal_dev_server.py        # http://localhost:8088
```

serves the same files with the same API against `sim/sim_fs`, with invented
values for what the board would measure and a log that grows on its own. The
settings it saves go to the same `prefs.txt` the simulator reads.

## The apps' own pages

Since 2026-10-14 (from P4OS, docs/PORTAL-PAGES.md there), an app on the card
brings its portal page the way it brings its `.so`: no firmware to build, no
OTA.

    apps/<app>/web/<app>.html  ->  /sdcard/apps/<app>.html  ->  http://<watch>.local/<app>

- **Next to the `.so`, named like it.** `tools/install_apps.sh` uploads it
  with the app; a release's `apps.zip` carries it for the same folder; taking
  an app off the card takes its page with it. The menu names it after the
  app of the `.so` with the same name, translated like the launcher's.
- **A whole HTML document** that loads `/aos.css` and `/aos.js`, like the
  firmware's own pages: the menu, the status chips, the language, the
  helpers. `apps/hello_app/web/hello_app.html` is the template.
- **Served from the 404 handler** (`not_found_handler` in `aos_web.c`): what no
  route of the firmware answers, for a name of `[a-z0-9_-]`, one level, read
  from `/sdcard/apps/<name>.html`. A route always wins, so a page cannot take
  `/ajustes`; and the addresses the apps print on the watch
  (`charlie.local/radio`) are what they were when the pages were in the
  firmware. `Cache-Control: no-cache`: a page updated on the card shows on a
  reload.
- **Updating one** needs no restart: `PAGES=1 tools/install_apps.sh <watch>
  <app>` uploads only the page; reload the browser.
- **A JSON API of its own is still firmware.** The ten pages that moved out
  (Weather, Rates, Cameras, Radio, Maps, Sensors, Remote, Pixel Art, Lua, 3D
  viewer; 238 KB of flash) kept their endpoints where they were (`/api/clima`,
  `/api/radio`...); four of them never had one and use only the generic file
  API. A new app's page should use the file API, and talk to its app through
  files and preferences (APP-GUIDE.md section 10).
- **The firmware's own pages stay in it**, and so do Pato goma's (an
  internal app), Icons' and the network scans' (`/red`, the Scanner's).
- **The development server** (`tools/portal_dev_server.py`) serves
  `apps/*/web/*.html` straight from the repo and answers `/api/paginas`.

### The watchfaces' pages (v0.15.0)

A watchface that is a module ([FACES.md](FACES.md)) brings its page the same
way, beside its `.so`: `faces/<face>/web/<face>.html`, delivered in the
card's `/faces`, installed into the flash with the face and served from there
at `/<face>` (`/face_casa`, Home's). The menu lists it under the face's
name, in the Watchfaces group. `dir=faces` is the flash's faces folder (`/spiffs/faces`): a face's page
writes its settings there (Home's list, `face_casa.cfg`), and a `face_*.so`
uploaded there is installed at the next boot. The development server maps it
to the simulator's `data/`, where the compiled-in faces look.
