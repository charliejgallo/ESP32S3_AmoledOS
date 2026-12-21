# Notas

Notes to read and lists to tick, on the wrist: the shopping list, the to-dos,
the packing list, a recipe. They are written in the app's portal page from the
phone or the computer, because the watch has no keyboard; on the watch a
touch ticks an item and another unticks it. A dynamic app: it produces a
`notas.so` that goes to `/sdcard/apps/`, and its portal page `notas.html`
goes next to it.

```bash
./tools/build_apps.sh notas
./tools/install_apps.sh <board-ip> notas      # the .so and the page
```

<img src="../../docs/img/app-notas.png" width="200"> <img src="../../docs/img/app-notas-lista.png" width="200"> <img src="../../docs/img/app-notas-nota.png" width="200">

## On the watch

- **The menu** has every note and list as a card: a blue circle for a list
  (green when everything is ticked) with how many items are left, an amber
  sheet for a note with its first line. **The last one opened comes first**,
  the rest in the page's order. Below, the page's address with the watch's
  own name.
- **A list** shows its items one per row, wrapped when long. A touch on a row
  ticks it (green circle, text struck through and dimmed) and another touch
  unticks it; a short high or low beep says which. Ticked items stay where
  they are, so nothing moves under the finger. Below the last one,
  **Limpiar tachados (N)** deletes the ticked items; it turns red and asks
  for a second touch within 3 s. The bottom strip says how many are left.
- **A note** is its text, scrolled with the finger.
- **Aa**, top right in both, switches between the 20 px and the 28 px font;
  it is remembered.
- **Back** (the arrow, the swipe or the side button) goes from a list or a
  note to the menu, and from the menu out of the app.

The first time it opens, with no file on the card, the app writes an example
list and a note that says how it works and where the page is, in the watch's
language.

## The page: `http://<watch>.local/notas`

Made to be used from the phone, which is where the shopping list gets
written. The watch adds it to the portal's side menu by itself.

<img src="../../docs/img/portal-notas.png" width="260">

(The picture is `docs/img/portal-notas.png`, outside the `app-notas` prefix on
purpose, so that it does not join the Store's gallery of watch screens.)

- **All of them**: a card per note or list with its summary; **+ Lista** and
  **+ Nota**; a touch opens one; dragging the **⠿** handle reorders them.
- **A list**: its name (rename by editing it), **Borrar**, and the items, each
  with its checkbox (ticking here works too), its text (edit it in place;
  empty deletes it), a **⠿** handle to drag it elsewhere and **✕** to delete
  it. The box below adds: **Enter** adds what was typed, and **pasting
  several lines adds one item per line** - with bullets (`-`, `*`, `•`),
  numbers (`1.`) and checkboxes taken off, and `[x]` kept ticked - so a list
  copied from a chat or a notes app goes in whole. **Limpiar tachados**
  clears the ticked ones.
- **A note**: its name and a big text box that saves by itself a moment after
  you stop typing, and when you leave it.

There is no Save button: every change is written at once. The page also
looks at the file every 3 s, so what is ticked on the watch shows up on the
page while it is open. The entry being edited is in the address (`/notas#2`),
so the phone's back button closes it. The page warns about characters the
watch cannot draw (anything beyond Latin-1, the euro and the bullet; dashes,
curly quotes and the ellipsis the watch replaces by itself) and about the
limits below.

## The file: `data/notas.txt`

Everything lives in one plain text file on the card, readable and editable by
hand. It reads as Markdown:

```
# list: Súper
- [ ] Leche
- [x] Pan
- [ ] Yerba

# note: Ideas para el viaje
Reservar el auto antes del viernes.

\# a line of a note that starts with '#' is written with a backslash
```

- A line that starts with `#` opens an entry and names it. `list:` or `note:`
  after it (any case; `lista:`/`nota:` and `liste:`/`notiz:` too) says which
  it is; without a tag, an entry with a checkbox line is a list and any other
  a note. Text before the first `#` is an entry with no title.
- In a list every non-blank line is an item: `- [ ] x`, `- [x] x`, `* [ ] x`,
  `[ ] x` (the x of a ticked one in either case), and any other line, with or
  without a `- ` bullet, is an item not ticked.
- A note is its lines as they are, blank lines between paragraphs included,
  minus the blank lines at both ends.
- A BOM and CRLF are fine.

The page writes it whole, always in that form (`# list:` / `# note:`, items
as `- [ ]`, one blank line between entries).

**The watch only touches the bytes it changes.** The parser
(`main/nt_doc.c`) keeps, for every item, where its line is in the text.
Ticking is one byte (`' '` ↔ `'x'`); an item written without a checkbox gets
`- [x] ` in front; clearing the ticked ones deletes their lines. The rest of
the file - spacing, notes, anything written by hand - is never rewritten by
the watch. It writes `notas.txt.tmp` and renames it over the file (FAT's
rename does not replace, so the old one is removed first); if the watch dies
between the two, the next open finds the `.tmp` and takes it.

### Two writers, one file

The page and the watch both write `notas.txt`, with no lock. What keeps them
from undoing each other is that **neither writes back what it read a while
ago; each applies one change to the file as it is at that moment**:

- **The page**, for every change (a tick, an edit, a move, a paste),
  downloads the file, applies that one change to it and uploads the result.
  The change finds its entry by its title (and its place, if two share a
  title) and its item by its text, so a tick made on the watch a second
  earlier is in what gets uploaded. Changes are queued, one at a time.
- **The watch** does not write on every touch. A touch changes the screen at
  once and queues an *intention* - "item 3 of Súper, which reads *Pan*,
  ticked" - and 0.4 s after the last touch the queue is applied to the file:
  if the page changed it meanwhile, it is read again first, and each item is
  found again by its text. A burst of ticks is one write.
- **The watch notices the page** by the file's date and size, every 2 s, as
  Sorteos does. A tick made on the page changes neither (one byte, and FAT
  dates go in steps of 2 s), so while the file's date is recent - and every
  10 s anyway, in case the clocks disagree - it also reads the file and
  compares its hash. When the file changed, the open list or note is found
  again by its title (or, renamed, by its place) and redrawn at the same
  scroll position; if it is gone, the watch goes back to the menu and says so.
- The only race left is both sides writing within the same fraction of a
  second, which a person ticking on the watch while typing on the phone does
  not do. Between the watch's remove and rename the file is missing for an
  instant: the page takes a missing file as empty only if it stays missing.

## Limits

| | |
| --- | --- |
| the file | 64 KB; a larger one is shown up to there and never written by the watch |
| notes and lists | 48 |
| items | 600 in all; the watch builds the first 200 rows of a list |
| an item | 159 bytes (cut on a UTF-8 boundary) |
| a title | 63 bytes |
| a note | 16 KB shown |

The page warns about each.

## Memory

All in PSRAM (`heap_caps_malloc(MALLOC_CAP_SPIRAM)` on the board, the context
too): the file's text 64 KB, the parsed form ~100 KB at the limits (titles
and items copied out for display), 16 KB for the text of the open note. The
screen is LVGL objects - a card per entry in the menu, four objects per row
in a list, one label for a note - built when a view opens and when the file
changes, nothing per frame. The timer runs every 40 ms and only reads the
clock unless a touch is pending or 2 s have passed.

## Files

| | |
| --- | --- |
| `main/notas.c` | the app: menu, list, note, the queue of touches, the file's watch |
| `main/nt_doc.c/.h` | the file: format, parser and the watch's edits, no LVGL |
| `web/notas.html` | the portal page |
| `tools/nt_test.c` | tests for the parser and the edits, plain `cc` (command at its top) |

Preferences (`data/notas.prefs` on the card), all with the app's own `nt_`
prefix: `nt_last` and `nt_last_list` (the entry opened last, for the menu's
order), `nt_big` (the larger font), `nt_seeded` (the example was written
once). Translations: `sim/sim_fs/lang/{en,de}/demo.notas.lang` (26 strings)
and the name in `_sistema.lang` (*Notes*, *Notizen*). The page carries its
own en/de.

## Development switches

Simulator only (`getenv()` is NULL on the board):

- `NOTAS_OPEN=n` opens the n-th entry of the file (from 0).
- `NOTAS_SCROLL=y` scrolls the open view to y.

```bash
NOTAS_OPEN=0 AOS_SIM_VIEW=demo.notas ./build/amoledos_sim
python3 tools/portal_dev_server.py      # and http://localhost:8088/notas beside it
```

## What to try on the watch

- Tick and untick quickly in a long list, scrolling between ticks: a drag
  must scroll and never tick, a touch must tick the row under the finger.
  The bottom rows end above the touch panel's limit (screen y 390).
- With the page open on the phone and the list open on the watch: add items
  on the phone and see them on the watch within ~2 s; tick on the watch and
  see it on the phone within ~3 s; tick on both at about the same time.
- *Limpiar tachados* with the page open: the items go on both.
- The log (`/api/log`): `notas: N entries, M items` on every read and
  `notas: the file changed, reloading` when the page saves.
- The internal heap of `/api/status` with the app open and closed, with a long
  list (200 rows) open.

## For the general README

**Notas** carries notes to read and lists to tick - the shopping list, the
to-dos - written in its portal page from the phone. A touch on the watch ticks
an item and the page shows it; what is added on the page shows on the watch
without closing anything. Everything is one Markdown text file on the card.

| <img src="docs/img/app-notas.png" width="200"><br>**Notas** — notes and lists on the wrist. The menu shows each with how many items are left, and the last one opened comes first. | <img src="docs/img/app-notas-lista.png" width="200"><br>A touch ticks an item and another unticks it; *Limpiar tachados* deletes the ticked ones. The watch changes only the bytes of what it ticks in `data/notas.txt`, a Markdown file you can also edit by hand. | <img src="docs/img/app-notas-nota.png" width="200"><br>Everything is written in the page `/notas`, made for the phone: paste a whole list and each line is an item, drag to reorder. Watch and page each apply their change to the file as it is at that moment, so neither undoes the other. More in [apps/notas/README.md](apps/notas/README.md). |
