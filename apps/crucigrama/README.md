# Crucigrama

A 5×5 mini crossword a day, in Spanish, English or German: the watch's
language, or one chosen in the app. On the menu it is **Crucigrama**
("Crossword", "Kreuzworträtsel").

<p align="center">
  <img src="../../docs/img/app-crucigrama.png" width="220" alt="A puzzle half done: the grid on top, the word chosen in blue and its square in yellow, the keyboard of four rows of seven keys, the clue at the bottom">
  <img src="../../docs/img/app-crucigrama-menu.png" width="220" alt="The menu: today's crossword, past days, the language of the puzzles and the streak">
  <img src="../../docs/img/app-crucigrama-fin.png" width="220" alt="Solved: the grid in green, the time and the streak">
</p>
<p align="center">
  <img src="../../docs/img/app-crucigrama-ayuda.png" width="220" alt="The hints over the keyboard: reveal the letter, reveal the word, check the grid">
  <img src="../../docs/img/app-crucigrama-dias.png" width="220" alt="The calendar of past days, coloured by what was done with each">
  <img src="../../docs/img/app-crucigrama-de.png" width="220" alt="A German puzzle, with the watch in German">
</p>

```bash
# in the simulator (the pack must be in sim/sim_fs/apps/crucigrama.pak)
cd sim && AOS_SIM_VIEW=demo.crucigrama ./build/amoledos_sim

# the .so and the pack for the card
./tools/build_apps.sh crucigrama          # apps/crucigrama/build/crucigrama.so
#   apps/crucigrama/assets/crucigrama.pak goes next to it, in /sdcard/apps/

# the pack, again (a few minutes; same seed, same pack)
python3 apps/crucigrama/tools/mk_pack.py build
python3 apps/crucigrama/tools/mk_pack.py show apps/crucigrama/assets/crucigrama.pak es 0 3

# the bench, on the Mac: every puzzle typed in through the cursor, and the save
cc -O2 -I apps/crucigrama/main -o /tmp/crh apps/crucigrama/tools/cr_harness.c \
   apps/crucigrama/main/cr_core.c
/tmp/crh pack apps/crucigrama/assets/crucigrama.pak
/tmp/crh save /tmp/crh.dat
```

## How it plays

- **The menu:** today's crossword with how it stands (not started, started
  and its time, solved and its time), **Días anteriores** (the calendar),
  the language of the puzzles, and the streak. A tap on the language goes
  round: the watch's, Español, English, Deutsch.
- **The grid** is on top, 36 px a square. A tap on a square chooses it and
  lights its word; another tap on the same square turns between across and
  down. The square under the finger lights while it is down, so a finger
  that landed one square off can slide there before lifting.
- **The clue** of the chosen word is in the band at the bottom (which the
  finger does not reach and does not need to), and its number and direction
  on the left of the grid: a tap there also turns the direction. **‹** and
  **›** go through the clues, across first, then down.
- **Typing:** the letter goes in the chosen square and the cursor moves on
  to the next empty square of the word; at the end of the word it jumps to
  the next word with a gap. Over a word that is already full it moves one
  square at a time. The erase key clears the square, or the one before if
  it is empty.
- **Hints (?):** *Revelar la letra* (the chosen square, or the first wrong
  one of the word), *Revelar la palabra*, *Revisar la grilla* (wrong
  letters turn red until changed). A revealed square has an orange corner
  and cannot be overwritten. Any hint marks the puzzle *with help*.
- **Solved:** the grid turns green, with the time, whether help was used,
  and the streak. A full grid with a mistake says so in the clue band.
- **The time** runs while the puzzle is on screen and stops when it is not.
- **The calendar** (*Días anteriores*): a month per page, Monday first.
  Green: solved; yellow: solved with help; an orange ring: started; a blue
  ring: today. A tap on a past day opens its puzzle. It goes back one year.
- **The streak** counts days in a row with the day's puzzle solved on that
  day, in any of the three languages; help is allowed. A puzzle of another
  day does not count for it.

## The keyboard

A QWERTY row is ten keys: on 368 px that is 34 px a key, under a finger
that covers 40, and Spanish needs a twenty-seventh letter. The keyboard is
the alphabet in **four rows of seven keys of 48 × 43 px**, letters in the
28 px font:

```
A B C D E F G
H I J K L M N
Ñ O P Q R S T        (O P Q R S T U in English and German)
U V W X Y Z ⌫        (V W X Y Z ⌫⌫)
```

In alphabetical order a letter is found by the alphabet, not by a layout
the eye cannot take in at that size. **Spanish** has its Ñ as a key of its
own; the answers have no accents, as Spanish crosswords write them.
**German** writes Ä Ö Ü ß as AE OE UE SS, the convention of German
crosswords, so it needs no more keys; the menu reminds it. The grid stays
in sight above the keyboard the whole time, which is what a crossword
needs: the crossing letters are the clue.

It is one `lv_buttonmatrix`; keys do not repeat when held, but erase does.

## The puzzles: written for this app

**The decision.** There were two roads: generate them from free word lists
with free definitions, or write them by hand. The first does not give good
clues. The free sources of definitions are Wiktionary (CC BY-SA, which the
pack would then inherit, with attribution) and, for English only, WordNet.
Their glosses are dictionary senses, not crossword clues: they name the
answer's own root ("plural of…", "the act of baking"), pick rare senses,
and say nothing a solver can use for a 3-letter word; and they would have
to be filtered for taste by hand anyway. Writing a few puzzles by hand
gives good clues but too few puzzles for a year of days.

So it is both: **a lexicon written for this project, and a generator that
fills grids only with its words.** Each language has a list of common
words of 3, 4 and 5 letters, each with a clue written for it
(`tools/lex/<lang>_5.tsv` and `<lang>_34.tsv`, word TAB clue, at most 45
characters so that it fits the band in two lines). The rules they were
written to are in `tools/lex/BRIEF.md`: everyday words, a quarter at most
of inflected forms clued in the same form, almost no proper nouns (a few
countries, capitals and rivers), nothing vulgar, sexual, about drugs,
violence or politics, no abbreviations or crosswordese, and a clue that
never contains its answer or a word of the same root. They were drafted
with an AI model (Claude) for this project, each list checked by script
and read through, and then sampled by hand per language (below). They are
original writing, under the project's MIT licence: no external word list
or dictionary is used, so there is no licence to inherit.

| | Words | 3 / 4 / 5 letters |
|---|---|---|
| Spanish | 2,307 | 199 / 741 / 1,367 |
| English | 2,999 | 426 / 1,218 / 1,355 |
| German  | 2,331 | 213 / 817 / 1,301 |

Spanish has few common 3-letter words that make clean clues (about 200);
the generator manages with them, using more 4 and 5.

**The generator** (`tools/mk_pack.py`): a grid is one of the twelve 5×5
shapes that are symmetric under a half turn, have every white square in an
across word and a down word (all crossed, as in a mini), no word shorter
than three letters, and all the white squares connected. The open ones are
tried more often (none to four black squares; six and eight are rarer, and
a shape with many three-letter words is tried less, because those words are
the scarce ones). It fills by backtracking, the most constrained word
first, over an index of only the words allowed at that moment, its
candidates at random with the less used a little ahead. A puzzle is kept
only if none of its words came up recently in its language (10 puzzles for
a 3-letter word, 30 for a 4, 90 for a 5), no word passes its yearly cap
(12, 5, 3), and no clue names another answer of 4 letters or more of the
same grid. When the end of the year gets stuck (300 grids in a row that do
not fill), the caps ease by a quarter and the build log says so: Spanish
and German needed it once or twice near the end. The same seed gives the
same pack; a build takes about 25 minutes.

**Reviewed by hand:** three whole puzzles per language (es #17, #140, #301; en and de #33, #190, #352) and random lexicon samples were read for correctness, clarity and taste. Taken out or rewritten after that review: VINOS (alcohol, `lex/es_drop.txt`), GRAPE and GABEN (clues). The rarest fill is verb forms such as ROÍ or REÍ, clued with "(yo)".

## The pack

`crucigrama.pak`: 148,201 bytes, **366 puzzles per language** (grids: es 1 open, 34 with two black squares, 183 with four, 109 with six, 39 with eight; en and de lean more to six), built by
`mk_pack.py build`. The format is at the top of the script: a header with
each language's count, its *edition* (a CRC-32 of its grids) and where its
parts are; then the puzzles, 48 bytes each (the 25 squares, the number of
words and a clue number per word); a clue index and the clue text. The app
keeps the header and reads one puzzle (48 bytes and its ten clues) when it
is opened; nothing else of the pack is in memory. Without it, the menu
says so.

**The day's puzzle** is `(days since 2026-12-01) mod 366`, the same on
every watch. The year is in an order the generator chose, so consecutive
days differ in shape and words.

## What is saved

- `aos_hal_path_data()/crucigrama.dat`, 38 KB, made whole the first time:
  the streak, best streak, puzzles solved and solved without help; the pack
  edition of each language; and per language 400 records of 32 bytes, one
  per puzzle (the letters put in, solved / with help / started, the time,
  the revealed squares). A record is written in place, 32 bytes, when you
  leave the puzzle, every 15 s while playing, and when it is solved. A new
  edition of a language's puzzles in the pack wipes that language's
  records (they are other puzzles now); the streak stays.
- One preference: `cru_lang` (0 the watch's, 1-3 es, en, de).

## Files

| | |
|---|---|
| `main/crucigrama.c` | the entry point and the icon |
| `main/cr_core.c` | the pack, the grid and its words, the cursor, the hints, the dates, the save; no LVGL |
| `main/cr_ui.c` | the menu, the puzzle and the calendar; the grid and the calendar are one object each, painted in their DRAW_MAIN |
| `tools/mk_pack.py` | the generator and the pack |
| `tools/lex/` | the lexicon and the brief it was written to |
| `tools/cr_harness.c` | the bench |
| `assets/crucigrama.pak` | the pack |

About forty LVGL objects in all; the state (2.5 KB) in PSRAM.

Development switches (simulator only): `CR_LANG=xx`, `CR_SCREEN=n` (1 the
puzzle, 2 the calendar, 3 the hints, 4 solved), `CR_FILL=k` (all but k
squares written), `CR_DAY=n` (today moved n days), `CR_PUZ=i` (today's is
puzzle i), `CR_HELP=1` (screen 4 solves it with help).

Checked in the simulator: a touch script through the whole app (typing,
erasing, the hints, the calendar, a past day, back to the menu and out of
the app to the launcher) runs clean under AddressSanitizer.

## To measure on the watch

- That a 36 px square is chosen at the first tap, in the top row too (y 20
  to 56 is above the comfortable touch window) and at the corners.
- That the keyboard's bottom row (y 346 to 390) takes every key, and the
  side keys (A, G, ⌫) at the edges.
- The time a puzzle takes to open (one seek of 48 bytes and ten clues) and
  the redraw of the grid after a key, with `heap` from `/api/status`.
- The legibility of the clue band at the bottom, at arm's length.
