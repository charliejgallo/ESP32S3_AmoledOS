# QR

QR codes on the watch for **somebody else's phone** to scan: your Wi-Fi
without reading the password out, your contact, and up to five links. A
dynamic app: it produces a `qr.so` that goes to `/sdcard/apps/`, and its
portal page `qr.html` goes next to it.

```bash
./tools/build_apps.sh qr
./tools/install_apps.sh <board-ip> qr      # the .so and the page
```

<img src="../../docs/img/app-qr.png" width="200"> <img src="../../docs/img/app-qr-wifi.png" width="200"> <img src="../../docs/img/app-qr-contacto.png" width="200"> <img src="../../docs/img/app-qr-enlace.png" width="200">

## How it works

A stack of full-screen cards, one under the other: **swipe up** for the next
one (a swipe right is still "back"), with page dots down the right edge.

1. **Mi WiFi**, always first. The card shows the network's name and a
   *Mostrar QR* button that opens the firmware's own "share this network"
   screen (`aos_ui_wifi_share_open()`, `aos_wifi_share.h`): the firmware
   reads the saved network and draws its QR itself, so **the password never
   reaches the app** nor its page. Back (swipe or the side button) closes
   that screen first and leaves you on the card. If the watch has no network
   saved, the card says so.
2. **Mi contacto**, when the page has a name, a phone or an email: a vCard
   3.0 (`BEGIN:VCARD ... END:VCARD`) that the phone's camera offers to save.
   The name is split at its last space for the `N` field (family; given), and
   `\ , ;` are escaped as vCard asks.
3. **Up to five links**, each with its title above and the address below.

With no contact and no links, the Wi-Fi card is alone and says where to add
them: `http://<watch>.local/qr`.

**For the camera.** Black modules on white, never inverted (many phones do not
read an inverted code). Each code is sized to whole pixels per module: the
app asks LVGL's QR library which version the text needs
(`qrcodegen_getMinFitVersion`, exported), takes the largest scale that fits a
328 px square with a quiet zone of two to four modules, and sizes the
`lv_qrcode` to exactly modules x scale, so LVGL adds no margin of its own. A
short link is 9-11 px a module; the vCard of the screenshots is version 8 at
6 px. While the app is open the screen stays on (`KEEP_AWAKE`) and the
brightness goes to 100 %; it goes back to what it was on the way out (and
when the app is hidden), the way the flashlight does it.

## Where the data lives

The app's own preferences, `<card>/data/qr.prefs` (since v0.20.0, through
`aos_hal_pref_*`): `qr_name`, `qr_tel`, `qr_mail`, `qr_n` (how many links),
`qr_t0..4` / `qr_u0..4` (title and address of each), and `qr_gen`, which the
page changes on every save.

**The page writes them through `POST /api/respaldo`**, the backup's restore,
with lines `@qr<TAB>s<TAB>key<TAB>value` (and `x` to erase). Those go through
the HAL's copy of the file in memory (`aos_hal_app_pref_set_*`), so the app
sees them at once. Uploading the file with `/api/upload` would **not** work
on the watch: the HAL keeps the last apps' files cached and would never read
it again. The page reads the file itself with `/api/download?dir=sd/data`
(aos_kvfile's text format). No firmware of its own, no key in `SYSTEM_KEYS`.

The app re-reads `qr_gen` every two seconds and rebuilds its cards when it
moves, staying on the card it was showing: a link saved on the computer shows
on the watch while it is open.

The page trims every field to one line (no tabs or newlines, which the
restore lines cannot carry), to the lengths the watch keeps (name 60, phone
30, email 80, title 40, address 400), adds `https://` to an address without a
scheme, and warns about characters the watch's fonts lack (beyond Latin-1).

| | |
| --- | --- |
| `main/qr.c` | the app: the cards, the vCard, the code's sizing, the brightness |
| `web/qr.html` | the portal page: contact and links, read as a file, saved through `/api/respaldo` |

Translations: `sim/sim_fs/lang/{en,de}/aos.qr.lang` (9 strings); the name,
*QR*, is the same in every language (an identical line in `_sistema.lang`).

## Development switches

Simulator only (`getenv()` is NULL on the board):

- `QR_CARD=n` opens on card n (0 is the Wi-Fi).
- `QR_POKE=s` fakes a save from the page after s seconds (renames the first
  link to *Cambiado* and bumps `qr_gen`), to see the rebuild. It writes the
  prefs file: keep a copy.

```bash
QR_CARD=1 AOS_SIM_VIEW=aos.qr ./build/amoledos_sim
```

The Wi-Fi screen opens in the simulator when `sim_fs/prefs.txt` has a
`wifi_ssid=` line. `tools/portal_dev_server.py` takes `POST /api/respaldo`'s
`@<app>` lines and writes `data/<app>.prefs`, so the page works against it;
the simulator, another process, reads the file when it starts.

## What to try on the watch

- **Scan every code with a phone** (iPhone and Android if there is one at
  hand): the Wi-Fi (joins the network), the contact (offers to save it, with
  the accents right), a short link and a long one. From how far, and whether
  the long link (small modules) needs the phone close.
- That the brightness rises on opening and goes back to its old value on the
  way out, by back, by the side button and by the long press to the clock.
- That a swipe back with the Wi-Fi QR open closes the QR and not the app.
- The page: save with the app open and see the cards change within 2 s.

## For the general README

**QR** shows codes for another phone to scan: the watch's Wi-Fi through the
firmware's own share screen, so the password never reaches the app; your
contact as a vCard; and up to five links, set up from its portal page `/qr`.

A row for the apps table, after Sorteos:

| <img src="docs/img/app-qr.png" width="200"><br>**QR** — codes for somebody else's phone to scan: your Wi-Fi without reading out the password, your contact as a vCard and up to five links. One card each, swiped up, at full brightness with the screen held on. | <img src="docs/img/app-qr-wifi.png" width="200"><br>The Wi-Fi's code is the firmware's own "share this network" screen: the app opens it and never sees the password. | <img src="docs/img/app-qr-contacto.png" width="200"><br>The contact and the links come from the app's portal page, `/qr`, and land in its preferences file on the card; the app redraws by itself. More in [apps/qr/README.md](apps/qr/README.md). |
