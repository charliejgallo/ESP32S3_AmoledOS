#!/usr/bin/env python3
"""Builds the project page (site/) for GitHub Pages, against a release.

    python3 tools/gen_site.py --release v0.20.0 --store amoledos-store.json \\
        --fw <amoledos-firmware-files.zip, unzipped> --out _site

- `--store` is the release's catalogue (amoledos-store.json, docs/STORE.md).
  The page shows its watchfaces with their pictures and its apps by
  category, in English, and counts them. The lists are written into the HTML
  itself, so that a search engine reads them; a tap on one opens its card,
  from cards.json.
- The apps and watchfaces built into the firmware have their place too: the
  apps are read from their descriptors in components/aos_apps (id, colours,
  icon), their English name and line are BUILTIN_APPS below; the seven
  watchfaces of the firmware are BUILTIN_FACES.
- Each app's icon is drawn as the watch draws it: the circle with the app's
  two colours and on it the app's AIC blob, from the catalogue, or the
  firmware's own table for its `icon_vec` (components/aos_ui/aos_icon_tables.c,
  assembled with tools/aic.py), or its LVGL symbol. The page interprets the
  blobs with the portal's own components/aos_web/aic.js, copied as it is.
- The pictures (the Store's, and those the page names as `img/<name>`) are
  copied from docs/img; a Store picture missing there is downloaded from the
  address the catalogue gives. JPEGs are made smaller for the web (Pillow).
- `--fw` is amoledos-firmware-files.zip unpacked. Its parts are copied to
  firmware/ at the offsets its `flash_args` gives, and an ESP Web Tools
  manifest is written. The binaries have to be on the page's own site:
  GitHub's release downloads send no CORS headers, so a page cannot fetch
  them from there. The zip keeps its files flat although `flash_args` names
  `bootloader/bootloader.bin`: they are looked up by name.

.github/workflows/pages.yml runs it when a release is published. Locally, the
same with the release's files downloaded, and
`python3 -m http.server --bind 127.0.0.1 -d _site` to look at it (the install
button needs HTTPS or localhost).
"""
import argparse
import base64
import datetime
import html
import json
import os
import re
import shutil
import sys
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import aic  # noqa: E402  the C macros -> AIC bytes

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "site")
IMG = os.path.join(ROOT, "docs", "img")
APPS_C = os.path.join(ROOT, "components", "aos_apps")
AIC_JS = os.path.join(ROOT, "components", "aos_web", "aic.js")
TABLES = os.path.join(ROOT, "components", "aos_ui", "aos_icon_tables.c")
APP_H = os.path.join(ROOT, "components", "aos_ui", "include", "aos_app.h")
REPO = "https://github.com/charliejgallo/ESP32S3_AmoledOS"
BASE = "https://charliejgallo.github.io/ESP32S3_AmoledOS/"

# The firmware's apps that draw an LVGL symbol rather than an AIC icon. LVGL's
# symbols are Font Awesome 5 Free (icons under CC BY 4.0); the page needs
# their outline: (the width of the 512-high box, the SVG path).
SYMBOLS = {
    "LV_SYMBOL_AUDIO": (512, "M470.38 1.51L150.41 96A32 32 0 0 0 128 126.51v261.41A139 139 0 0 0 96 384c-53 0-96 28.66-96 64s43 64 96 64 96-28.66 96-64V214.32l256-75v184.61a138.4 138.4 0 0 0-32-3.93c-53 0-96 28.66-96 64s43 64 96 64 96-28.65 96-64V32a32 32 0 0 0-41.62-30.49z"),  # solid/music
    "LV_SYMBOL_BELL": (448, "M224 512c35.32 0 63.97-28.65 63.97-64H160.03c0 35.35 28.65 64 63.97 64zm215.39-149.71c-19.32-20.76-55.47-51.99-55.47-154.29 0-77.7-54.48-139.9-127.94-155.16V32c0-17.67-14.32-32-31.98-32s-31.98 14.33-31.98 32v20.84C118.56 68.1 64.08 130.3 64.08 208c0 102.3-36.15 133.53-55.47 154.29-6 6.45-8.66 14.16-8.61 21.71.11 16.4 12.98 32 32.1 32h383.8c19.12 0 32-15.6 32.1-32 .05-7.55-2.61-15.27-8.61-21.71z"),  # solid/bell
    "LV_SYMBOL_IMAGE": (512, "M464 448H48c-26.51 0-48-21.49-48-48V112c0-26.51 21.49-48 48-48h416c26.51 0 48 21.49 48 48v288c0 26.51-21.49 48-48 48zM112 120c-30.928 0-56 25.072-56 56s25.072 56 56 56 56-25.072 56-56-25.072-56-56-56zM64 384h384V272l-87.515-87.515c-4.686-4.686-12.284-4.686-16.971 0L208 320l-55.515-55.515c-4.686-4.686-12.284-4.686-16.971 0L64 336v48z"),  # solid/image
    "LV_SYMBOL_USB": (640, "M641.5 256c0 3.1-1.7 6.1-4.5 7.5L547.9 317c-1.4.8-2.8 1.4-4.5 1.4-1.4 0-3.1-.3-4.5-1.1-2.8-1.7-4.5-4.5-4.5-7.8v-35.6H295.7c25.3 39.6 40.5 106.9 69.6 106.9H392V354c0-5 3.9-8.9 8.9-8.9H490c5 0 8.9 3.9 8.9 8.9v89.1c0 5-3.9 8.9-8.9 8.9h-89.1c-5 0-8.9-3.9-8.9-8.9v-26.7h-26.7c-75.4 0-81.1-142.5-124.7-142.5H140.3c-8.1 30.6-35.9 53.5-69 53.5C32 327.3 0 295.3 0 256s32-71.3 71.3-71.3c33.1 0 61 22.8 69 53.5 39.1 0 43.9 9.5 74.6-60.4C255 88.7 273 95.7 323.8 95.7c7.5-20.9 27-35.6 50.4-35.6 29.5 0 53.5 23.9 53.5 53.5s-23.9 53.5-53.5 53.5c-23.4 0-42.9-14.8-50.4-35.6H294c-29.1 0-44.3 67.4-69.6 106.9h310.1v-35.6c0-3.3 1.7-6.1 4.5-7.8 2.8-1.7 6.4-1.4 8.9.3l89.1 53.5c2.8 1.1 4.5 4.1 4.5 7.2z"),  # brands/usb
    "LV_SYMBOL_BLUETOOTH": (320, "M196.48 260.023l92.626-103.333L143.125 0v206.33l-86.111-86.111-31.406 31.405 108.061 108.399L25.608 368.422l31.406 31.405 86.111-86.111L145.84 512l148.552-148.644-97.912-103.333zm40.86-102.996l-49.977 49.978-.338-100.295 50.315 50.317zM187.363 313.04l49.977 49.978-50.315 50.316.338-100.294z"),  # brands/bluetooth-b
    "LV_SYMBOL_SETTINGS": (512, "M487.4 315.7l-42.6-24.6c4.3-23.2 4.3-47 0-70.2l42.6-24.6c4.9-2.8 7.1-8.6 5.5-14-11.1-35.6-30-67.8-54.7-94.6-3.8-4.1-10-5.1-14.8-2.3L380.8 110c-17.9-15.4-38.5-27.3-60.8-35.1V25.8c0-5.6-3.9-10.5-9.4-11.7-36.7-8.2-74.3-7.8-109.2 0-5.5 1.2-9.4 6.1-9.4 11.7V75c-22.2 7.9-42.8 19.8-60.8 35.1L88.7 85.5c-4.9-2.8-11-1.9-14.8 2.3-24.7 26.7-43.6 58.9-54.7 94.6-1.7 5.4.6 11.2 5.5 14L67.3 221c-4.3 23.2-4.3 47 0 70.2l-42.6 24.6c-4.9 2.8-7.1 8.6-5.5 14 11.1 35.6 30 67.8 54.7 94.6 3.8 4.1 10 5.1 14.8 2.3l42.6-24.6c17.9 15.4 38.5 27.3 60.8 35.1v49.2c0 5.6 3.9 10.5 9.4 11.7 36.7 8.2 74.3 7.8 109.2 0 5.5-1.2 9.4-6.1 9.4-11.7v-49.2c22.2-7.9 42.8-19.8 60.8-35.1l42.6 24.6c4.9 2.8 11 1.9 14.8-2.3 24.7-26.7 43.6-58.9 54.7-94.6 1.5-5.5-.7-11.3-5.6-14.1zM256 336c-44.1 0-80-35.9-80-80s35.9-80 80-80 80 35.9 80 80-35.9 80-80 80z"),  # solid/cog
}

# The apps built into the firmware, by id: the English name and a line, and
# the picture of docs/img. Their colours and icon come from their descriptor.
BUILTIN_APPS = {
    "aos.activity": ("Activity", "Steps against a goal, the week as bars, and the raw accelerometer reading. The detector is tuned on recorded, counted walks.", "int-activity.png"),
    "aos.stopwatch": ("Stopwatch", "Laps, and it keeps counting with the screen off.", "int-stopwatch.png"),
    "aos.timer": ("Timer", "A countdown with presets, and it rings through the speaker.", "int-timer.png"),
    "aos.pomodoro": ("Pomodoro", "Work and break cycles, with the day's tally kept across restarts.", "int-pomodoro.png"),
    "aos.worldclock": ("World clock", "Several cities at once, each with its own offset.", "int-worldclock.png"),
    "aos.alarm": ("Alarms", "Up to six, each on its own days of the week, with Snooze and Stop, four tones or a song from the card; also editable from the portal.", "int-alarm.png"),
    "aos.calendar": ("Calendar", "The month, with the week starting on Monday.", "int-calendar.png"),
    "aos.notifs": ("Notifications", "The iPhone's notifications over Bluetooth (ANCS): history, a filter per category, and actions.", "int-notifs.png"),
    "aos.remote": ("BT remote", "The phone's music over Bluetooth (AMS): title, artist, album and the transport keys.", "int-btremote.png"),
    "aos.music": ("Music", "MP3 and WAV from the card, folder by folder, and it keeps playing with the app closed.", "int-music.png"),
    "aos.photos": ("Photos", "JPEG, PNG and BMP from the card, decoded and scaled to the screen.", "int-photos.png"),
    "aos.flashlight": ("Flashlight", "The panel at full white, which on an AMOLED is the only way to make light.", "int-flashlight.png"),
    "aos.level": ("Level", "A spirit level off the accelerometer, with the bubble and the angle in degrees.", "int-level.png"),
    "aos.calc": ("Calculator", "Four operations, sized for a thumb rather than for density.", "int-calc.png"),
    "aos.convert": ("Converter", "Units across several families, with the calculator's keypad.", "int-convert.png"),
    "aos.life": ("Life", "Conway's Game of Life and Langton's ant on a 92x92 grid.", "app-life.png"),
    "aos.settings": ("Settings", "Quick tiles and the brightness up top, then a page per category: display, sound, notifications, menu style, time, language, battery, accessibility, PIN lock, USB, updates.", "settings-en.png"),
    "aos.pcremote": ("PC remote", "The watch as a keyboard with media keys, a mouse, a gamepad and a MIDI port for the computer on the USB cable.", "usb-pcremote-keys.png"),
    "aos.pato": ("Rubber duck", "Keyboard-and-mouse scripts played onto the computer over USB, picked and confirmed on the watch, written in the portal.", "usb-pato-list.png"),
    "aos.link": ("Link", "The other watches around, and the one this one is paired with. Pairing is bumping the two watches together.", "int-link.png"),
}

# The watchfaces built into the firmware, each with a dimmed always-on variant
BUILTIN_FACES = [
    ("digital", "Digital", "Large time, the date, the battery and the steps."),
    ("analog", "Analog", "Hands and a painted dial."),
    ("nixie", "Nixie", "Four glass tubes with the digits in amber, and the unlit eight behind them."),
    ("flip", "Flip", "Split-flap cards, the hour on top and the minutes below, like an airport board."),
    ("rings", "Rings", "Three rings: the battery, the steps and the hour's progress."),
    ("binary", "Binary", "A BCD binary clock, hours, minutes and seconds in columns of bits."),
    ("minimal", "Minimal", "Hours and minutes stacked, and the rest of the screen pure black."),
]

# A watchface's other pictures in docs/img, shown on its card under the one
# the Store has: the file and what it shows
FACE_EXTRAS = {
    "face.mascota": [("face-mascota-animales.png", "The six pets: cat, dog, rabbit, bear, frog and penguin")],
    "face.paisaje": [("face-paisaje-climas.png", "A clear noon, a dusk, rain, a storm, snow and a clear night"),
                     ("face-paisaje-lugares.png", "The same weather seen from a city or from a beach")],
    "face.luna": [("face-luna-hemisferios.png", "The same Moon seen from the north and from the south, and dimmed"),
                  ("face-luna-calendario.png", "The month's lunar calendar, a tap away")],
    "face.gecko": [("face-gecko-poses.png", "Walking, still, blinking, licking its eye, catching the fly, happy, asleep, clinging"),
                   ("face-gecko-pieles.png", "The four skins: day gecko, crested, tokay, leopard")],
    "face.foto": [("face-foto-variantes.png", "The time at the top, the middle and the bottom, and dimmed with and without the photo")],
    "face.eco": [("face-eco-estilos.png", "Its three styles: rings, waves and rays")],
    "face.crono": [("face-crono-fondos.png", "Six backgrounds, round and in the screen's shape"),
                   ("face-crono-variantes.png", "In gold, and dimmed")],
    "face.agujas": [("face-agujas-baile.png", "A change of minute in the swirl: circles, then rays, then the time"),
                    ("face-agujas-variantes.png", "In the hand, Wall with the seconds, Amber, Sky, Bare, the date, dimmed")],
    "face.ferro": [("face-ferro-formas.png", "In silence, and its three shapes with sound: hedgehog, crown and drop"),
                   ("face-ferro-variantes.png", "Upright in the hand, tilted sideways, in silver, and dimmed")],
    "face.ojos": [("face-ojos-tipos.png", "The five kinds: human, cat, robot, cartoon and owl"),
                  ("face-ojos-gestos.png", "Looking, startled, a loud noise, charging, low battery, a yawn, asleep, dimmed")],
    "face.horizonte": [("face-horizonte-estilos.png", "Analog and glass cockpit, in the Classic colours and in Night and Dusk"),
                       ("face-horizonte-variantes.png", "In the hand nose up, just levelled with a tap, and dimmed in both styles")],
    "face.sismografo": [("face-sismografo-papeles.png", "The four papers: classic, electrocardiogram, polygraph and night"),
                        ("face-sismografo-dia.png", "The whole day as a helicorder sheet, on the classic and the night paper, and dimmed")],
    "face.criatura": [("face-criatura-tipos.png", "The three creatures: Chispa, Pila and Oruga"),
                      ("face-criatura-estados.png", "Full, half, low (a yawn), nearly flat, eating, charged, hot, dimmed")],
    "face.esqueleto": [("face-esqueleto-metales.png", "The four metals: steel on black, gold on blue, rose gold on burgundy, black on smoked"),
                       ("face-esqueleto-tourbillon.png", "The tourbillon, six frames in a row: the balance sharp at the ends of its swing, blurred through the middle")],
    "face.pendulo": [("face-pendulo-estilos.png", "Antique wood in walnut and ebony, bronze, and modern"),
                     ("face-pendulo-variantes.png", "Turned in the hand, shaken, lying flat, and dimmed")],
    "face.lava": [("face-lava-colores.png", "The six classic pairs: orange in purple, red in yellow, white in blue, pink in teal, green in midnight blue, embers in black"),
                  ("face-lava-variantes.png", "Rising from the pool, a column stretching, tilted right and left, and dimmed")],
    "face.zen": [("face-zen-variantes.png", "Light, grey and dark sand with furrows of different ages, dimmed, and the waves, circles and squares"),
                 ("face-zen-surcos.png", "Two furrows raked with the finger, then furrows fading until the sand is clean")],
    "face.radar": [("face-radar-colores.png", "The six colour sets: sonar green, amber screen, ice blue, night red, WiFi blue and Bluetooth pink, phosphor white"),
                   ("face-radar-variantes.png", "WiFi only, Bluetooth only, while scanning, and dimmed")],
    "face.jardin": [("face-jardin-dia.png", "A day of the sunflower: seed, sprout, growing, wilted, bud, the goal, past 1.5 times the goal, asleep"),
                    ("face-jardin-plantas.png", "The bonsai and the cactus: growing, in flower, asleep")],
    "face.avisos": [("face-avisos-estilos.png", "The three styles: solar system, neon and minimal"),
                    ("face-avisos-variantes.png", "A tap on a planet, on the moon and on the sun; no notifications; dimmed")],
    "face.cielo": [("face-cielo-vistas.png", "The eastern horizon with Orion rising, the zenith, the north-east with the watch tilted, and the wide field"),
                   ("face-cielo-variantes.png", "Dusk, the afternoon with the Sun, all in red for the dark, and dimmed")],
    "face.mundo": [("face-mundo-estilos.png", "The three styles: realistic, minimal and neon"),
                   ("face-mundo-variantes.png", "The June solstice with New York and Sydney, the March equinox centred on Greenwich, and dimmed")],
    "face.glow": [("face-glow-desvanecido.png", "Three strokes fading over 15 s: white-hot, neon, dimmer and thinner, a faint trace"),
                  ("face-glow-variantes.png", "The rainbow, fine cyan, thick magenta, orange, and dimmed")],
    "face.lcd": [("face-lcd-modos.png", "The time, the light, the date, the stopwatch, the glass without the case, and dimmed"),
                 ("face-lcd-colores.png", "The four glasses, classic, negative, amber and blue, by day and with the light")],
    "face.navidad": [("face-navidad-variantes.png", "Standing, tilted left (the snow slides), just shaken, and dimmed"),
                     ("face-navidad-fechas.png", "The night of the 24th, Christmas Day, New Year's Eve, and the winter night after 6 January"),
                     ("face-navidad-luces.png", "The four lights: coloured, warm white, cold blue, red and gold")],
    "face.bloques": [("face-bloques-armado.png", "09:59 turning into 10:00: the old digits come apart, the new pieces fall, turn and lock"),
                     ("face-bloques-paletas.png", "Neon, pastel with the seconds, monochrome, retro, and dimmed")],
    "face.info": [("face-info-variantes.png", "Live data, the Moon and the seconds in cyan on graphite, a storm in orange on night blue, and dimmed")],
    "face.hablada": [("face-hablada-variantes.png", "Speaking, 12 hours with PM, all yellow, black on white, Portuguese in tones, and dimmed")],
    "face.terminal": [("face-terminal-colores.png", "The four phosphors: green, amber, white and blue"),
                      ("face-terminal-variantes.png", "Without the old-screen effect, in 12 hours with another prompt, and dimmed")],
    "face.generativo": [("face-generativo-estilos.png", "The five styles: spirograph, Lissajous, fractal, tree and flow"),
                        ("face-generativo-paletas.png", "The flow in the seven palettes: rainbow, neon, aurora, fire, ocean, pastel and gold"),
                        ("face-generativo-variantes.png", "Dissolving after a tap, deep in the Mandelbrot set, a gold tree, and dimmed")],
    "face.futbol": [("face-futbol-variantes.png", "A goal at the top, the night pitch with the keepers, GOAL! and TOR! in English and German with other shirts, and dimmed")],
    "face.partidas": [("face-partidas-giro.png", "10:59 turning into 11:00: the clock, then the cities' minutes and their statuses through the drum"),
                      ("face-partidas-variantes.png", "White letters, green letters at a train station, in German in July (summer time), and dimmed")],
    "face.tocadiscos": [("face-tocadiscos-variantes.png", "Red translucent on aluminium, a picture disc on matte black, and dimmed"),
                        ("face-tocadiscos-musica.png", "With the watch's music: the song on the label and the arm on it, paused, and a scratch")],
    "face.basquet": [("face-basquet-tiro.png", "A throw: rising in front of the backboard, over the scoreboard, onto the rim, in, and through the net under BASKET!"),
                     ("face-basquet-variantes.png", "The street court on hard with a streak, BASKET! and KORB! with other colours, and dimmed")],
    "face.lienzo": [("lienzo-editor.png", "The editor in the portal: the saved designs, the one being drawn and what can be changed in it"),
                    ("face-lienzo-variantes.png", "Hands over a gradient, a drawing with twelve-fold symmetry, digits drawn by hand, a digital one with rings, and dimmed"),
                    ("face-lienzo-gatito.png", "Captured on the watch: a kitten and the time in digits, all drawn by hand")],
}

# JPEG pictures: no wider than this on the page
MAX_W = 960


def en(d):
    if isinstance(d, dict):
        return d.get("en") or d.get("es") or ""
    return d or ""


def esc(s):
    return html.escape(s, quote=True)


def read_store(path):
    with open(path, encoding="utf-8") as f:
        d = json.load(f)
    cats = [(c["id"], en(c["name"])) for c in d.get("cats", [])]
    apps = [i for i in d["items"] if i.get("kind") == "app"]
    faces = [i for i in d["items"] if i.get("kind") == "face"]
    return d, cats, apps, faces


def builtin_icons():
    """AOS_ICON_* name -> its AIC bytes, from the firmware's tables."""
    text = open(TABLES, encoding="utf-8").read()
    arrays = {m.group(1): m.group(2) for m in
              re.finditer(r"static const uint8_t (ICON_\w+)\[\] = \{(.*?)\};", text, re.S)}
    out = {}
    for enum, arr in re.findall(r"\[(AOS_ICON_\w+)\]\s*=\s*\{\s*(ICON_\w+)\s*,", text):
        blob = bytes(aic.assemble(arrays[arr], arr))
        if len(blob) > 5:              # more than the header and END
            out[enum] = blob
    return out


def builtin_apps():
    """What each app of components/aos_apps says of itself in its descriptor."""
    out = []
    for name in sorted(os.listdir(APPS_C)):
        if not (name.startswith("aos_app_") and name.endswith(".c")):
            continue
        s = open(os.path.join(APPS_C, name), encoding="utf-8").read()
        m = re.search(r"\.desc\s*=\s*\{(.*?)\n\s*\}", s, re.S)
        if not m:
            continue
        d = m.group(1)

        def field(k):
            f = re.search(r"\." + k + r"\s*=\s*([^,\n]+)", d)
            return f.group(1).strip() if f else None
        app_id = (field("id") or "").strip('"')
        out.append({
            "id": app_id,
            "icon_vec": field("icon_vec"),
            "symbol": field("icon"),
            "colors": [(field("color_a") or "0x0A84FF")[2:], (field("color_b") or "0x003C8A")[2:]],
            "order": int(field("order") or 0),
        })
    return out


def icon_html(colors, blob=None, symbol=None):
    """The icon: a canvas the page draws on (site.js), with the gradient circle
    behind it in CSS so that it is an icon with no script too."""
    c1, c2 = colors[0], colors[1] if len(colors) > 1 else colors[0]
    attrs = f' data-a="{c1}" data-b="{c2}"'
    if blob:
        attrs += f' data-aic="{blob}"'
    elif symbol in SYMBOLS:
        w, path = SYMBOLS[symbol]
        attrs += f' data-w="{w}" data-path="{path}"'
    return (f'<canvas class="ico" width="48" height="48" style="background:linear-gradient(#{c1},#{c2})"'
            f'{attrs} aria-hidden="true"></canvas>')


def shot_name(url):
    return os.path.basename(url)


# What a release brings that is not an item of the Store: under "New in", after
# the apps and the watchfaces. (group, picture of docs/img, name, line).
# A patch release (v0.27.1) shows its own after those of its minor version.
NEW_FEATURES = {
    "v0.27.1": [
        ("The system", "boot-loading.png", "A loading screen", "When a start has faces to prepare, with a bar; and that start no longer gets stuck"),
    ],
    "v0.27.0": [
        ("The system", "alarm-snooze.png", "Snooze or stop", "An alarm has a screen of its own, four tones or a song of yours, and a volume that rises little by little"),
        ("The system", "wifi-saved.png", "Several Wi-Fi networks", "Up to six remembered, and the watch joins the strongest one it finds"),
        ("The system", "recent-apps.png", "Recent apps", "The last four at the top of the menu, in its three styles"),
        ("The system", "night-mode.png", "Night mode", "Warmer colours and less light on the whole screen, always or between two hours"),
        ("The system", "pin-lock.png", "PIN lock", "Four digits to get past the watchface"),
        ("The system", "app-nes-game.png", "Two thumbs in NES and Game Boy", "Run and jump at once, with three views to choose from in the game's menu"),
    ],
    "v0.26.0": [
        ("Watchfaces", "face-lienzo-gatito.png", "Canvas, by hand", "Captured on the watch: a kitten and the time in digits, all drawn by hand in the browser"),
        ("Watchfaces", "face-lienzo-simetria.png", "Canvas, with symmetry", "A few strokes repeated twelve times around the centre, under two hands"),
        ("Watchfaces", "face-lienzo-garabato.png", "Canvas, a doodle", "A paper background, a drawing, and digits of one's own"),
        ("Watchfaces", "face-lienzo-agujas.png", "Canvas, with hands", "Dial marks over a gradient, the Moon's phase, the date and the battery as a bar"),
        ("The system", "setup-language.png", "Setup assistant", "A new watch asks for the language, the touch calibration, the Wi-Fi and the time zone, and shows its gestures"),
        ("The system", "setup-wifi.png", "Wi-Fi by QR code", "Two codes for the phone's camera and nothing to type on the watch"),
        ("The system", "colour-filters-one.png", "Colour filters", "The menu through the six: normal, greyscale, inverted, and three for colour blindness. Apps, faces, games and video too"),
        ("The system", "settings-large.png", "Large text", "Settings, the menu, notifications and the control centre in larger letters"),
        ("The system", "screen-flip.png", "Upside-down screen", "The picture, the touch and the accelerometer turned together, for the other wrist or to hang it"),
    ],
}


def new_items(store_items, prev_path):
    """What this release's catalogue has that the previous release's did not:
    the apps first, then the watchfaces, each in the catalogue's order."""
    if not prev_path:
        return []
    with open(prev_path, encoding="utf-8") as f:
        before = {i["id"] for i in json.load(f)["items"]}
    new = [i for i in store_items if i["id"] not in before]
    return [i for i in new if i["kind"] == "app"] + [i for i in new if i["kind"] == "face"]


def new_html(items, release, title):
    """The section "New in <release>": what came with it, as the watch shows
    it. Nothing when there is nothing new, or no previous catalogue to tell."""
    if not items:
        return ""
    faces = sum(1 for i in items if i["kind"] == "face")
    apps = len(items) - faces
    what = " and ".join(x for x in (
        f"{faces} watchface{'s' if faces != 1 else ''}" if faces else "",
        f"{apps} app{'s' if apps != 1 else ''}" if apps else "") if x)
    lead = esc(title[0].upper() + title[1:]) + "." if title else f"{what.capitalize()}."
    out = [f'<section id="new" class="new-sec">',
           f'  <h2>New in {esc(release)}</h2>',
           f'  <p class="intro">{lead} <a href="{REPO}/releases/tag/{esc(release)}">The release notes</a>.</p>',
           ]
    first = release.rsplit(".", 1)[0] + ".0"
    more = NEW_FEATURES.get(first, []) + (NEW_FEATURES.get(release, []) if release != first else [])
    groups = [("Apps", [x for x in items if x["kind"] == "app"]),
              ("Watchfaces", [x for x in items if x["kind"] == "face"])]
    groups += [(g, []) for g in dict.fromkeys(m[0] for m in more) if g not in ("Apps", "Watchfaces")]
    groups = [(g, x) for g, x in groups if x or any(m[0] == g for m in more)]
    for label, group in groups:
        if label == "The system":
            out.append(f'  <h3 class="sub">{label}</h3>')
        elif len(groups) > 1:
            n = "" if any(m[0] == label for m in more) else f" · {len(group)}"
            out.append(f'  <h3 class="sub">{label}{n}</h3>')
        out.append('  <ul class="faces new-list">')
        for i in group:
            name, about = en(i["name"]), en(i.get("about"))
            shot = shot_name(i["shots"][0]) if i.get("shots") else ""
            kind = "watchface" if i["kind"] == "face" else "app"
            out.append(f'    <li><button type="button" class="face" data-id="{esc(i["id"])}">'
                       f'<span class="watch"><img loading="lazy" src="shots/{esc(shot)}" width="368" height="448" '
                       f'alt="The {esc(name)} {kind}"></span>'
                       f'<b>{esc(name)}</b><span>{esc(about)}</span></button></li>')
        for _, shot, name, about in (m for m in more if m[0] == label):
            out.append(f'    <li><div class="face"><span class="watch"><img loading="lazy" src="img/{esc(shot)}" '
                       f'width="368" height="448" alt="{esc(name)}"></span>'
                       f'<b>{esc(name)}</b><span>{esc(about)}</span></div></li>')
        out.append("  </ul>")
    out.append("</section>")
    return "\n".join(out)


def faces_html(faces, builtin):
    out = ['  <ul class="faces">']
    for f in faces:
        name, about = en(f["name"]), en(f.get("about"))
        shot = shot_name(f["shots"][0]) if f.get("shots") else ""
        out.append(f'    <li><button type="button" class="face" data-id="{esc(f["id"])}">'
                   f'<span class="watch"><img loading="lazy" src="shots/{esc(shot)}" width="368" height="448" '
                   f'alt="The {esc(name)} watchface"></span>'
                   f'<b>{esc(name)}</b><span>{esc(about)}</span></button></li>')
    out.append("  </ul>")
    out.append('  <h3 class="sub" id="builtin-faces">In the firmware · ' + str(len(builtin)) + '</h3>')
    out.append('  <p class="small">Seven faces come with the firmware, each with a dimmed always-on variant.</p>')
    out.append('  <ul class="faces small-faces">')
    for key, name, about in builtin:
        out.append(f'    <li><button type="button" class="face" data-id="fw.{key}">'
                   f'<span class="watch"><img loading="lazy" src="shots/face-{key}.png" width="328" height="400" '
                   f'alt="The {esc(name)} watchface"></span>'
                   f'<b>{esc(name)}</b><span>{esc(about)}</span></button></li>')
    out.append("  </ul>")
    return "\n".join(out)


def apps_html(cats, apps, fw_icons):
    by = {}
    for a in apps:
        by.setdefault(a["cat"], []).append(a)
    # What other people made is shown first, in a group of its own, and in its
    # category too (store/catalog.json, "by").
    theirs = [a for a in apps if a.get("by")]
    if theirs:
        by["comunidad"] = theirs
        cats = [("comunidad", "Community")] + cats
    chips, groups = [], []
    for cid, cname in cats:
        group = by.get(cid, [])
        if not group or cid == "esferas":
            continue
        chips.append(f'<a href="#cat-{cid}">{esc(cname)} <span>{len(group)}</span></a>')
        groups.append(f'  <div class="cat" id="cat-{cid}"><h3>{esc(cname)} · {len(group)}</h3>\n  <ul class="apps">')
        for a in sorted(group, key=lambda a: en(a["name"]).lower()):
            name, about = en(a["name"]), en(a.get("about"))
            shot = shot_name(a["shots"][0]) if a.get("shots") else ""
            groups.append(
                f'    <li><button type="button" class="app" data-id="{esc(a["id"])}">'
                + (f'<span class="thumb"><img loading="lazy" src="shots/{esc(shot)}" width="368" height="448" alt=""></span>'
                   if shot else '<span class="thumb"></span>')
                + f'<span class="row">{icon_html(a.get("colors") or ["0A84FF", "003C8A"], a.get("icon"))}'
                f'<b>{esc(name)}</b></span><span class="about">{esc(about)}'
                + (f' <em>By {esc(a["by"]["name"])}.</em>' if a.get("by") else "") + '</span></button></li>')
        groups.append("  </ul></div>")
    return '  <nav class="chips" aria-label="Categories">' + "".join(chips) + "</nav>\n" + "\n".join(groups)


def builtin_html(apps, fw_icons):
    out = ['  <ul class="fwlist">']
    for a in sorted(apps, key=lambda a: BUILTIN_APPS[a["id"]][0].lower()):
        name, about, _ = BUILTIN_APPS[a["id"]]
        blob = fw_icons.get(a["icon_vec"]) if a["icon_vec"] else None
        b64 = base64.b64encode(blob).decode() if blob else None
        out.append(f'    <li><button type="button" class="fwapp" data-id="{esc(a["id"])}">'
                   f'{icon_html(a["colors"], b64, a["symbol"])}'
                   f'<span class="t"><b>{esc(name)}</b><span>{esc(about)}</span></span></button></li>')
    out.append("  </ul>")
    return "\n".join(out)


def cards(release, cats, apps, faces, fw_apps):
    """The card of every app and face, for the page's detail view."""
    cname = dict(cats)
    out = {}

    def src(item, folder):
        d = os.path.join(ROOT, folder, item["file"])
        return f"{REPO}/tree/{release}/{folder}/{item['file']}" if item.get("file") and os.path.isdir(d) else ""

    for a in apps:
        out[a["id"]] = {"kind": "app", "name": en(a["name"]), "about": en(a.get("about")),
                        "meta": [cname.get(a["cat"], a["cat"]), "in the Store"], "size": a.get("size", 0),
                        "shots": ["shots/" + shot_name(u) for u in a.get("shots") or []],
                        "by": a.get("by"), "src": src(a, "apps")}
    for f in faces:
        out[f["id"]] = {"kind": "face", "name": en(f["name"]), "about": en(f.get("about")),
                        "meta": ["Watchface", "in the Store"], "size": f.get("size", 0),
                        "shots": ["shots/" + shot_name(u) for u in f.get("shots") or []],
                        "extras": [{"src": "shots/" + n, "cap": c} for n, c in FACE_EXTRAS.get(f["id"], [])],
                        "by": f.get("by"), "src": src(f, "faces")}
    for key, name, about in BUILTIN_FACES:
        out["fw." + key] = {"kind": "face", "name": name, "about": about,
                            "meta": ["Watchface", "in the firmware"], "size": 0,
                            "shots": [f"shots/face-{key}.png"],
                            "src": f"{REPO}/blob/{release}/components/aos_ui/aos_face_{key}.c"}
    for a in fw_apps:
        name, about, shot = BUILTIN_APPS[a["id"]]
        out[a["id"]] = {"kind": "app", "name": name, "about": about,
                        "meta": ["Built into the firmware"], "size": 0, "shots": ["shots/" + shot],
                        "src": f"{REPO}/blob/{release}/components/aos_apps/aos_app_{a['id'][4:]}.c"}
    return out


# The two templates the "Make your own" section shows, side by side: the
# file, the functions of it the page quotes, and its picture
TEMPLATES = [
    {"kind": "An app", "dir": "apps/hello_app", "file": "apps/hello_app/main/hello_app.c",
     "funcs": ["hello_create", "hello_init"], "entry": "AOS_APP_ENTRY", "shot": "app-hello.png",
     "what": "A screen of its own that counts taps, its own launcher icon drawn as data, strings marked "
             "for translation, and a page in the portal that reads and writes a file on the card.",
     "where": "the card's <code>/apps</code>, in the launcher"},
    {"kind": "A watchface", "dir": "faces/face_hello", "file": "faces/face_hello/main/face_hello.c",
     "funcs": ["frame", "hello_get"], "entry": "AOS_FACE_ENTRY", "shot": "face-hello.png",
     "what": "The time and the date, a ball that rolls to wherever “down” is (the accelerometer, "
             "in <code>frame()</code>), a tap that changes its colour, and a dimmed look.",
     "where": "the card's <code>/faces</code>, installed into the flash, in the picker"},
]

C_KEYWORDS = {"static", "const", "void", "bool", "int", "float", "char", "return", "if", "else", "for",
              "while", "struct", "typedef", "sizeof", "true", "false", "NULL", "uint8_t", "uint32_t",
              "int32_t", "unsigned", "switch", "case", "break"}
C_TOKEN = re.compile(r'(?P<com>/\*.*?\*/|//[^\n]*)|(?P<str>"(?:\\.|[^"\\])*")|(?P<pre>^[ \t]*#[^\n]*)'
                     r'|(?P<num>\b0x[0-9A-Fa-f]+\b|\b\d+(?:\.\d+)?f?\b)|(?P<word>\b[A-Za-z_]\w*\b)', re.S | re.M)


def highlight_c(src):
    """C source as HTML, with spans the stylesheet colours: comments, strings,
    the preprocessor, numbers, keywords, macros and the calls."""
    out, at = [], 0
    for m in C_TOKEN.finditer(src):
        out.append(esc(src[at:m.start()]))
        t, kind = m.group(0), m.lastgroup
        if kind == "word":
            follows = src[m.end():m.end() + 1] == "("
            kind = ("kw" if t in C_KEYWORDS else "mac" if t.isupper() and len(t) > 1
                    else "fn" if follows else None)
        if kind:
            out.append(f'<span class="{kind}">{esc(t)}</span>')
        else:
            out.append(esc(t))
        at = m.end()
    out.append(esc(src[at:]))
    return "".join(out)


def c_function(src, name):
    """One function of a C file, from its first line to the brace that closes
    it at the start of a line."""
    m = re.search(r"^[A-Za-z_][^\n;]*\b" + re.escape(name) + r"\([^;{]*\)\s*\{.*?^\}", src, re.S | re.M)
    if not m:
        raise SystemExit(f"gen_site: no function {name}() to quote")
    return m.group(0)


def make_html():
    out = ['  <div class="tpls">']
    for t in TEMPLATES:
        src = open(os.path.join(ROOT, t["file"]), encoding="utf-8").read()
        parts = [c_function(src, f) for f in t["funcs"]]
        entry = re.search(r"^" + t["entry"] + r"\(.*?\);", src, re.M)
        if entry:
            parts.append(entry.group(0))
        code = "\n\n".join(parts)
        url = f"{REPO}/blob/main/{t['file']}"
        out.append(
            f'    <article class="tpl">\n'
            f'      <div class="tpl-head"><span class="watch"><img loading="lazy" src="shots/{t["shot"]}" '
            f'width="328" height="400" alt="{esc(t["dir"])} running in the simulator"></span>\n'
            f'        <div><p class="kind">{t["kind"]}</p><h3><a href="{REPO}/tree/main/{t["dir"]}">'
            f'<code>{t["dir"]}</code></a></h3><p>{t["what"]}</p><p class="small">On the watch: {t["where"]}.</p></div></div>\n'
            f'      <div class="code"><div class="code-bar"><span>{esc(os.path.basename(t["file"]))}</span>'
            f'<a href="{url}">the whole file</a></div><pre><code>{highlight_c(code)}</code></pre></div>\n'
            f'    </article>')
    out.append("  </div>")
    return "\n".join(out)


def fetch(url, dst, tries=4):
    for n in range(tries):
        try:
            with urllib.request.urlopen(url, timeout=60) as r, open(dst + ".part", "wb") as f:
                shutil.copyfileobj(r, f)
            os.replace(dst + ".part", dst)
            return
        except OSError as e:
            if n == tries - 1:
                raise SystemExit(f"{url}: {e}")
            time.sleep(2 * (n + 1))


def picture(src, dst):
    """A picture of docs/img, no larger than the page shows it. JPEGs are
    encoded again, which also drops their EXIF; the rest go as they are."""
    if os.path.splitext(src)[1].lower() not in (".jpg", ".jpeg"):
        shutil.copyfile(src, dst)
        return
    from PIL import Image
    im = Image.open(src)
    if im.width > MAX_W:
        im = im.resize((MAX_W, round(im.height * MAX_W / im.width)), Image.LANCZOS)
    im.convert("RGB").save(dst, quality=82, optimize=True, progressive=True)


def copy_shots(out, urls, local):
    """The pictures the cards show, to out/shots/: from docs/img, or from the
    catalogue's address when this tree does not have one."""
    dst = os.path.join(out, "shots")
    os.makedirs(dst, exist_ok=True)
    fetched = 0
    for name, url in sorted(urls.items()):
        here = os.path.join(IMG, name)
        if os.path.exists(here):
            shutil.copyfile(here, os.path.join(dst, name))
        elif url:
            fetch(url, os.path.join(dst, name))
            fetched += 1
        else:
            raise SystemExit(f"docs/img/{name} is missing")
    for name in local:
        if not os.path.exists(os.path.join(IMG, name)):
            raise SystemExit(f"docs/img/{name} is missing")
    return len(urls), fetched


def firmware(fw_dir, out, version):
    with open(os.path.join(fw_dir, "flash_args")) as f:
        args = f.read().split()
    present = {}
    for dirpath, _, files in os.walk(fw_dir):
        for n in files:
            present.setdefault(n, os.path.join(dirpath, n))
    dst = os.path.join(out, "firmware")
    os.makedirs(dst, exist_ok=True)
    parts = []
    # "--flash_mode dio ... 0x0 bootloader/bootloader.bin 0x20000 amoledos.bin ..."
    for off, rel in zip(args, args[1:]):
        if not re.fullmatch(r"0x[0-9a-fA-F]+", off):
            continue
        name = os.path.basename(rel)
        if name not in present:
            raise SystemExit(f"{fw_dir}: {name} (flash_args: {rel}) is missing")
        shutil.copyfile(present[name], os.path.join(dst, name))
        parts.append({"path": name, "offset": int(off, 16)})
    offsets = {p["offset"] for p in parts}
    if not {0x0, 0x8000, 0x20000} <= offsets:
        raise SystemExit("flash_args lacks the bootloader, the partition table or the app")
    manifest = {
        "name": "AmoledOS",
        "version": version,
        "new_install_prompt_erase": True,
        "new_install_improv_wait_time": 0,
        "builds": [{"chipFamily": "ESP32-S3", "parts": sorted(parts, key=lambda x: x["offset"])}],
    }
    with open(os.path.join(dst, "manifest.json"), "w") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    return parts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--release", required=True, help="the release's tag, e.g. v0.20.0")
    ap.add_argument("--store", required=True, help="the release's amoledos-store.json")
    ap.add_argument("--fw", help="amoledos-firmware-files.zip, unpacked")
    ap.add_argument("--out", default="_site")
    ap.add_argument("--base", default=BASE, help="the page's address, ending in /")
    ap.add_argument("--prev-store", help="the previous release's amoledos-store.json: what is new is shown first")
    ap.add_argument("--title", default="", help="the release's title, after its tag: the line under \"New in\"")
    a = ap.parse_args()

    if os.path.exists(a.out):
        shutil.rmtree(a.out)
    shutil.copytree(SRC, a.out)

    store, cats, apps, faces = read_store(a.store)
    fw_icons = builtin_icons()
    fw_apps = builtin_apps()
    missing = [x["id"] for x in fw_apps if x["id"] not in BUILTIN_APPS]
    if missing:
        raise SystemExit(f"gen_site.BUILTIN_APPS has no English name for {missing}")
    for x in fw_apps:
        if not (x["icon_vec"] in fw_icons or x["symbol"] in SYMBOLS):
            print(f"{x['id']}: no icon the page can draw ({x['icon_vec']}, {x['symbol']})", file=sys.stderr)
    games = sum(1 for x in apps if x["cat"] == "juegos")

    page = os.path.join(a.out, "index.html")
    with open(page, encoding="utf-8") as f:
        s = f.read()
    fresh = new_items(apps + faces, a.prev_store)
    title = re.sub(r"^\s*v?\d+(\.\d+)*\s*[—–:-]\s*", "", a.title).strip()
    s = s.replace("<!-- @@NEW@@ -->", new_html(fresh, a.release, title))
    s = s.replace("<!-- @@FACES@@ -->", faces_html(faces, BUILTIN_FACES))
    s = s.replace("<!-- @@APPS@@ -->", apps_html(cats, apps, fw_icons))
    s = s.replace("<!-- @@BUILTIN@@ -->", builtin_html(fw_apps, fw_icons))
    s = s.replace("<!-- @@MAKE@@ -->", make_html())
    fill = {
        "@@APP_COUNT@@": str(len(apps)), "@@GAME_COUNT@@": str(games),
        "@@FACE_COUNT@@": str(len(faces) + len(BUILTIN_FACES)), "@@STORE_FACES@@": str(len(faces)),
        "@@FW_APPS@@": str(len(fw_apps)), "@@FW_FACES@@": str(len(BUILTIN_FACES)),
        "@@VERSION@@": esc(a.release), "@@BASE@@": a.base,
    }
    for k, v in fill.items():
        s = s.replace(k, v)
    left = re.findall(r"@@[A-Z_]+@@", s)
    if left:
        raise SystemExit(f"index.html: not filled: {sorted(set(left))}")
    with open(page, "w", encoding="utf-8") as f:
        f.write(s)

    shutil.copyfile(AIC_JS, os.path.join(a.out, "aic.js"))
    for name in sorted(set(re.findall(r'(?:src|href)="img/([^"]+)"', s))):
        os.makedirs(os.path.join(a.out, "img"), exist_ok=True)
        picture(os.path.join(IMG, name), os.path.join(a.out, "img", name))

    # the cards' pictures: the Store's (with their address), and the firmware's
    urls = {}
    for it in apps + faces:
        for u in it.get("shots") or []:
            urls[shot_name(u)] = u
    for key, _, _ in BUILTIN_FACES:
        urls.setdefault(f"face-{key}.png", None)
    for _, _, shot in BUILTIN_APPS.values():
        urls.setdefault(shot, None)
    for t in TEMPLATES:
        urls.setdefault(t["shot"], None)
    for extras in FACE_EXTRAS.values():
        for name, _ in extras:
            urls.setdefault(name, None)
    n_shots, fetched = copy_shots(a.out, urls, [])

    with open(os.path.join(a.out, "cards.json"), "w", encoding="utf-8") as f:
        json.dump(cards(a.release, cats, apps, faces, fw_apps), f, ensure_ascii=False, separators=(",", ":"))

    rob = os.path.join(a.out, "robots.txt")
    with open(rob) as f:
        r = f.read().replace("@@BASE@@", a.base)
    with open(rob, "w") as f:
        f.write(r)

    today = datetime.date.today().isoformat()
    with open(os.path.join(a.out, "sitemap.xml"), "w") as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?>\n'
                '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
                f"  <url><loc>{a.base}</loc><lastmod>{today}</lastmod></url>\n"
                "</urlset>\n")

    # the preview picture, with this release's counts; the committed one if
    # Pillow is missing
    try:
        import site_og
        site_og.draw(os.path.join(a.out, "og.png"), len(faces) + len(BUILTIN_FACES), len(apps) + len(fw_apps))
    except ImportError:
        print("no Pillow: og.png is the committed one", file=sys.stderr)

    # GitHub Pages would otherwise run Jekyll over it
    open(os.path.join(a.out, ".nojekyll"), "w").close()

    parts = firmware(a.fw, a.out, a.release) if a.fw else []
    print(f"{a.out}: release {a.release}, {len(apps)} apps ({games} games) and {len(faces)} watchfaces "
          f"from the Store ({len(fresh)} new), {len(fw_apps)} apps in the firmware, {n_shots} pictures"
          + (f" ({fetched} downloaded)" if fetched else "")
          + (", firmware " + ", ".join(f"{p['path']}@{p['offset']:#x}" for p in sorted(parts, key=lambda p: p["offset"]))
             if parts else ", no firmware"))


if __name__ == "__main__":
    main()
