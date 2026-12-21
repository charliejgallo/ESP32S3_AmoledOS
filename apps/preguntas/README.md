# Preguntas

Trivia in the watch's language: a question, four big answers to tap, and
the right one shown when you miss. Seven categories and "a bit of
everything", three ways to play, a record for each. On the menu it is
**Preguntas** ("Quiz", "Quiz", "Quiz", "Quiz", "Perguntas").

<p align="center">
  <img src="../../docs/img/app-preguntas.png" width="220" alt="A question about art: the category's chip on top, the time bar, the question in a card of the category's colour and four answers marked A to D">
  <img src="../../docs/img/app-preguntas-acierto.png" width="220" alt="A right answer: the button turns green, swells for a moment and its points rise from it">
  <img src="../../docs/img/app-preguntas-error.png" width="220" alt="A miss: the answer tapped turns red and shakes, the right one blinks green">
</p>
<p align="center">
  <img src="../../docs/img/app-preguntas-menu.png" width="220" alt="The menu: Rápido, Contrarreloj and Racha with their records, and the read-aloud switch">
  <img src="../../docs/img/app-preguntas-categorias.png" width="220" alt="The eight categories as coloured tiles, the last one chosen framed in white">
  <img src="../../docs/img/app-preguntas-final.png" width="220" alt="The result: the score in a ring, the points, a new record with confetti, Otra vez and Menú">
</p>

```bash
# the pack, from questions/<code>.txt (checks every line first)
python3 apps/preguntas/tools/mk_pack.py          # apps/preguntas/assets/preguntas.pak

# in the simulator (the pack must be in sim/sim_fs/apps/preguntas.pak)
cd sim && AOS_SIM_VIEW=demo.preguntas ./build/amoledos_sim

# the .so for the card; the pack goes next to it, in /sdcard/apps/
./tools/build_apps.sh preguntas                   # apps/preguntas/build/preguntas.so
```

## How it plays

- **Menu → mode → category → questions.** The category screen frames the
  one played last; back (the swipe or the side button) goes from a game,
  the categories or the result to the menu, and from the menu out. A game
  left halfway counts for nothing.
- **Rápido** (quick): ten questions, 15 seconds each. A right answer is 100
  points plus up to 100 more for speed (the time left on the bar), so the
  record is out of 2000.
- **Contrarreloj** (time attack): as many as you can in 60 seconds. A miss
  costs 5 seconds; the clock stands still while an answer is being shown.
  The record is the count of right answers.
- **Racha** (streak): until the first miss, 20 seconds a question. Running
  out of time is a miss.
- **The answers** are shuffled every time. A right one turns green, swells
  and its points rise out of it, with a two-note chime; a wrong one turns red
  and shakes while the right one blinks green, with a low buzz. The last
  three seconds of a question (or of the 60) tick.
- **The categories** have a colour each, which the whole question takes: the
  chip, the time bar, the card, the letters. In "De todo un poco" (a bit of
  everything) the colour changes with every question.
- **A new record** pulses on the result, with a little confetti in the
  categories' colours and a fanfare.
- **Leer en voz alta** (read aloud), on the menu: each question is read with
  `aos_hal_say_lang()` in the language of the questions, and the voice stops
  when you answer. Without that language's voice on the card (or in
  Portuguese, which PicoTTS lacks) the row says so and the switch stays off.
- A game keeps the screen on (`aos_hal_activity()` once a second).

## Never the same question twice

- **In a game**, never: every question shown is marked used, and when a
  category has no more (Racha in one category can get there: 43 right in a
  row) the game ends there and the result says so.
- **Between games**, the questions not yet seen come first. The app keeps a
  bit per question of what has been shown, per language, in its preferences
  (`pq_seen_<code>`, "hash:hex bits"). Only when a category has been seen
  whole does its history start over, so a question comes back after the
  other 42 of its category. The history carries the hash of the language's
  questions: editing the file starts it over.

## The questions: written for this app

303 per language, 43 in each category (45 in nature), in Spanish, English,
German, French, Italian and (Brazilian) Portuguese. They were written for
Preguntas, from general knowledge, and are not taken from any existing
question bank; they are under the project's MIT licence like the rest of the
repository. No open trivia database was used.

The rules they were written to:

- Every language has the same questions in the same order: line N of
  `en.txt` is line N of `es.txt`, in English and with the names as English
  says them (Londres, London, Londra).
- **Nothing that depends on the year it is played**: no current champions,
  no records that may fall (fastest, tallest, most populous), no counts that
  change (members of the EU), no living people's posts. Sports are closed
  history: hosts and winners with their years, fixed rules.
- **One answer beyond dispute**: contested facts were left out (the longest
  river, who invented the telephone, the radio or the aeroplane), and
  questions were worded so a near-miss is not also right (Magellan "led the
  expedition that set out in 1519", the polar bear's skin "under its fur").
- Three wrong answers of the same kind as the right one.
- From every continent; easy, medium and a few hard ones.
- Only characters the watch's fonts have (ASCII and Latin-1): straight
  quotes, "H2O", "oe".

### The format

`questions/<code>.txt`, one question a line, the right answer first:

```
geo|¿Cuál es la capital de Australia?|Canberra|Sídney|Melbourne|Perth
```

Categories: `geo` geography, `sci` science, `his` history, `dep` sports,
`art` art and culture, `nat` nature, `tec` technology. `mk_pack.py` stops on
a line that is not six fields, an unknown category, a character the font
has not got, a question over 110 characters, an answer over 26, two equal
answers or a question twice; it reports (without stopping) a language whose
lines do not follow `es.txt`'s categories. **A new language** is one more
file: the pack takes every `<code>.txt` in the folder.

## The pack

`preguntas.pak`, 179 KB for the six languages:

```
0   "PRG1"
4   u8 languages, 3 bytes of zero
8   12 bytes a language: code[2], u16 questions, u32 offset, u32 size
    then each language's file as it is
```

The app opens it, reads the table and only the section of the watch's
language (`aos_i18n_current()`; Spanish when the pack has not got it) into
one block of PSRAM, ~30 KB, which it splits in place. One file holds them
all because the Store and `install_apps.sh` carry an app's `<name>.pak`; the
questions are still one file per language in the repository, where they are
written and edited.

## What is saved

In the app's preferences (`<card>/data/preguntas.prefs`):

| Key | What |
| --- | --- |
| `pq_best0` `pq_best1` `pq_best2` | the record of Rápido (points), Contrarreloj (right answers) and Racha (in a row) |
| `pq_voice` | read aloud, 1 or 0 |
| `pq_cat` | the category played last |
| `pq_seen_<code>` | the questions already shown, per language |

## Files

| File | What |
| --- | --- |
| `main/preguntas.c` | the icon, the screens, the game, the animations |
| `main/pq_bank.c/.h` | the pack, the choice of the next question, the history; no LVGL |
| `tools/mk_pack.py` | checks the question files and writes the pack |
| `questions/<code>.txt` | the questions, one file per language |
| `assets/preguntas.pak` | the pack the card carries |

## Development switches

`getenv()` returns NULL on the board, so these only act in the simulator.

| Variable | Does |
| --- | --- |
| `PQ_MODE=n` | opens straight on a game: 0 Rápido, 1 Contrarreloj, 2 Racha |
| `PQ_CAT=n` | its category, 0..6, 7 a bit of everything |
| `PQ_SCREEN=cats` | with `PQ_MODE`, opens on the categories instead |
| `PQ_AUTO=p` | answers by itself 1.2 s into each question, right p % of the time |
| `PQ_CLOCK=s` | Contrarreloj lasts s seconds |
| `PQ_HOLD=ms` | an answer's animation stops that far in, for a picture |
| `PQ_ENDHOLD=ms` | the result's animation (the record, the confetti) stops that far in |
| `PQ_LANG=xx` | the questions of that language, whatever the watch's is |
| `PQ_SEED=n` | the same questions every run |

## To try on the watch

- That the four answers are easy to hit with a finger and the bottom line
  (points, right answers, the record) reads whole past the corners.
- The animations of an answer (the swell, the shake, the blink) and the
  confetti of a record: smooth, and the heap from `/api/status` with a game
  open (the questions are ~30 KB of PSRAM, the rest is LVGL objects).
- Read aloud with the voices on the card, in Spanish, English and German:
  that it reads the question, stops when you answer, and that the chimes
  still sound after it.
- In French, Italian or Portuguese once the system has those languages: the
  questions follow the watch's language.

## For the general README

A row for the games table:

```
| <img src="docs/img/app-preguntas.png" width="200"><br>**Preguntas** — trivia in the watch's language: a question, four big answers to tap, and the right one shown when you miss. Seven categories with a colour each, and a bit of everything. | <img src="docs/img/app-preguntas-menu.png" width="200"><br>Rápido (ten questions, points for speed), Contrarreloj (as many as you can in 60 s) and Racha (until the first miss), each with its record. With "read aloud" on, the watch reads the question with its new voice. | <img src="docs/img/app-preguntas-final.png" width="200"><br>303 questions written for the app in Spanish, English, German, French, Italian and Portuguese, nothing that depends on the year; no question twice in a game, and one already seen waits for the rest of its category. More in [apps/preguntas/README.md](apps/preguntas/README.md). |
```
