# Hábitos

A log of habits, weight or mood for AmoledOS, with streaks and charts, and a
portal page to log any day and look at the long history. A dynamic app: it
produces a `habitos.so` (and its page, `habitos.html`) that go to
`/sdcard/apps/`.

```bash
./tools/build_apps.sh habitos
cp apps/habitos/build/habitos.so apps/habitos/web/habitos.html /Volumes/<sd>/apps/
```

<img src="../../docs/img/app-habitos.png" width="200"> <img src="../../docs/img/app-habitos-agua.png" width="200"> <img src="../../docs/img/app-habitos-peso.png" width="200"> <img src="../../docs/img/app-habitos-animo.png" width="200">

## How it works

Four kinds of habit, each with a name, a colour and, where it makes sense, a
unit and a goal:

| kind | in the file | a day counts for the streak when | one tap on the circle |
| --- | --- | --- | --- |
| yes or no (*Caminar*) | `si` | it is done | marks today done, or undoes it |
| a count (*Agua*, 8 glasses) | `cuenta` | it reaches the goal (1 without one) | adds one |
| a number (*Peso*, kg, step 0.1) | `valor` | there is a number | opens the habit, to set the number |
| a mood | `animo` | there is a face | opens the habit, to pick a face |

**The list** shows every habit as a row: the circle on the left is today (a
check, a ring that fills towards the goal, the number, or the face), the name,
the streak below it, and the last seven days as small bars on the right. A
tap on the circle marks today; a tap anywhere else on the row opens the
habit. More than three habits scroll.

**A habit** shows two weeks as a chart (bars, or a line for a number, with
the goal as a line across), the streak and the best streak, and an editor for
the day chosen. Tapping a column chooses that day, so yesterday's forgotten
glass of water or weight is one tap away. The editor is the kind's: *Marcar
como hecho*; − and + for a count; − and + for a number, which start from the
last number logged so a weight is a tap or two (a tap on the number writes it
down as it is, a long press erases the day); five faces for a mood (the same
face again erases it). Below, the last seven days in one line: how many were
done, the average, or the change over the two weeks. Back, the side button or
a swipe go back to the list.

**The streak** is the days in a row that count, ending today; a day not yet
done does not break it until it is over, so in the morning it still shows
yesterday's run.

Without the time set (before the first sync) the app shows the habits but
does not log anything, and says so at the bottom.

## The files, and why the watch and the page never overwrite each other

Everything is plain text in the card's data folder (`aos_hal_path_data()`,
which the portal reaches as `dir=sd/data`), so no firmware is involved: the
page uses the generic file API (`/api/download`, `/api/upload`, `/api/list`).

| file | written by | what |
| --- | --- | --- |
| `habitos.txt` | the page | the habits, one per line |
| `habitos-reloj.txt` | the watch only | what was logged on the watch |
| `habitos-web.txt` | the page only | what was logged on the page |

```
# habitos.txt: id|type|name|unit|goal|step|colour
caminar|si|Caminar|||1|0
agua|cuenta|Agua|vasos|8|1|1
peso|valor|Peso|kg|72|0.1|2
animo|animo|Ánimo|||1|6

# habitos-reloj.txt and habitos-web.txt: day id value stamp
2026-12-20 agua 5 20261220143012
2026-12-20 peso 72.4 20261220071500
2026-12-19 caminar - 20261220090000      <- "-" erases the day
```

**Each side writes only its own file, and for each habit and day the record
with the later stamp wins, wherever it is.** The stamp is the local time,
`YYYYMMDDhhmmss`. So the page never touches what the watch wrote and the
other way round, an edit on one side beats an older one on the other, and an
erase is just a later record. Both sides read all three files and merge them
with the same rules (`main/hb_core.c` and `web/habitos.html`); when the two
clocks disagree, a new record still takes a stamp one second past the one it
replaces, so it never loses to it. On the same second the page wins.

- **The watch appends.** Changes wait 0.8 s (a burst of taps on the water is
  one line) and go to the end of `habitos-reloj.txt`; also when the app
  closes or goes to the background. When the file holds more than twice as
  many lines as days it describes (plus 64), the watch rewrites it with only
  its latest record of each, through a temporary and a rename. It does not
  compact while a line names a habit the habits file does not have, so a cut
  `habitos.txt` cannot cost history.
- **The page rewrites its own file** after every change (0.6 s after the last
  click), with only its latest record of each day.
- **The habits file** is the page's. The watch only creates it, with four
  examples named in the watch's language (*Caminar*, *Agua*, *Peso*,
  *Ánimo*), when it does not exist. A habit's id stays when it is renamed, so
  its history follows it; a removed habit's records stay on the card and stop
  being shown, and a new habit never takes an id that has history.
- **Each notices the other.** The app looks at the date and size of
  `habitos.txt` and `habitos-web.txt` every 3 s and reloads when they change
  (the list is rebuilt only if the habits changed). The page looks at the
  sizes in `/api/list` every 5 s and reloads when the watch's file changes.

Limits: 16 habits, ids of 15 characters `[a-z0-9_-]`, names of 47 bytes, units
of 15; values with up to two decimals. Lines that do not parse (a line cut
short by a pulled card has a short stamp) are skipped.

## The page

**`http://<watch>.local/habitos`**, which the watch adds to the side menu by
itself:

<img src="../../docs/img/portal-habitos.png" width="420">

- **Anotar**: a day (◀ ▶, a date, *Hoy*) and every habit with its control: a
  button, − and +, a number field (with the last number as placeholder), or
  five faces. Saved as you click.
- **Las últimas tres semanas**: one row per habit, a coloured square per day;
  a click on a square takes the day above to it.
- **Historia**: one habit over 30 days, three months, a year or everything. A
  yes/no habit is a calendar (a column per week); a count or a mood are bars,
  a number is a line with its points; the goal is a dashed line. Under it the
  current and best streak, days done or logged, and for a number the average,
  lowest, highest and the change. *Bajar CSV* downloads everything merged.
- **Los hábitos**: name, kind, unit, goal, step and colour, order (↑ ↓),
  *Quitar* and *Agregar un hábito*; *Guardar los hábitos* writes
  `habitos.txt`. The page warns about names longer than the watch keeps and
  about characters its fonts cannot draw (beyond Latin-1, emoji for
  instance).

Texts in Spanish, English and German, by the watch's language.

## Drawing, and what it costs

Only LVGL objects, built once and refilled: a row is 20 objects (16 rows at
most), the habit screen about 90, all made when the app opens. Changing a day
moves a few bars and texts. A reload after the page saved rebuilds the rows
only when the habits themselves changed.

Memory, PSRAM (`heap_caps_malloc(MALLOC_CAP_SPIRAM)` on the board, also the
context): the context ~5 KB, the records 20 bytes each (a year of five habits
is ~36 KB), and the files' text only while they are parsed. Parsing sorts with
`qsort` and looks up days by binary search. Nothing is drawn by a timer: the
app's only timer (250 ms) flushes pending writes and every 3 s looks at the
page's files.

## Development

Simulator only (`getenv()` is NULL on the board):

- `HABITOS_OPEN=n` opens habit n (0 is the first) when the app starts;
- `HABITOS_SEL=k` with it chooses the day k days ago.

```bash
python3 apps/habitos/tools/hb_seed.py sim/sim_fs/data     # three months of invented history
AOS_SIM_VIEW=demo.habitos HABITOS_OPEN=2 ./sim/build/amoledos_sim
python3 tools/portal_dev_server.py                        # and http://localhost:8088/habitos
```

`hb_seed.py` overwrites the three files: never point it at a real card.
`tools/hb_harness.c` builds with plain `cc` (the command is at its top) and
checks dates, values, the habits file, the merge of both record files (the
later stamp wins, erases, lines cut short, unknown habits), clocks that
disagree, and the streaks.

## Files

| | |
| --- | --- |
| `main/habitos.c` | the screens, the timer, writing and noticing the files |
| `main/hb_core.c/.h` | the formats, the merge, days and streaks; no LVGL |
| `web/habitos.html` | the portal page |
| `tools/hb_harness.c` | the checks of `hb_core.c` |
| `tools/hb_seed.py` | invented history for the simulator |

The app keeps no preferences of its own: everything is in the three files.

## For the general README

**Hábitos** logs habits, weight or mood: one tap on the watch marks the day,
with the streak and two weeks in a chart, and its portal page, `/habitos`,
logs any day, shows the long history and sets up the habits. The watch and
the page each write only their own file on the card and the later entry wins,
so neither overwrites the other.

| <img src="docs/img/app-habitos.png" width="200"><br>**Hábitos** — a log of habits, weight or mood. A tap on a habit's circle marks today (done, one more glass, a number, a face); the row shows the streak and the last seven days. | <img src="docs/img/app-habitos-peso.png" width="200"><br>A habit opens to two weeks as a chart, with its goal; tap a day to change it, so yesterday is one tap away. A weight starts from the last one, so it is a tap or two. | <img src="docs/img/app-habitos-animo.png" width="200"><br>The page `/habitos` logs any day, draws a year as a calendar or a line, exports CSV and edits the habits. Watch and page each write their own file on the card and the later entry wins, so they never overwrite each other. More in [apps/habitos/README.md](apps/habitos/README.md). |
