# Palabra

Guess the five-letter word in six tries, in Spanish, English or German. The
word of the day is the same on every watch that day; free games are as many
as you like. Green: the letter is there. Yellow: it is in the word, somewhere
else. Grey: it is not in the word. The keyboard keeps the colours. On the
menu it is **Palabra** ("Word", "Wort").

<p align="center">
  <img src="../../docs/img/app-palabra.png" width="220" alt="A game in Spanish: two rows played, the third being typed, the QWERTY keyboard with its colours">
  <img src="../../docs/img/app-palabra-lupa.png" width="220" alt="A finger on G: the key lights and shows big above the finger">
  <img src="../../docs/img/app-palabra-fin.png" width="220" alt="Solved in three: ÁLAMO, with its accent, and the buttons for the records and another game">
</p>
<p align="center">
  <img src="../../docs/img/app-palabra-de.png" width="220" alt="A game in German on the QWERTZ keyboard with Ü, Ö and Ä">
  <img src="../../docs/img/app-palabra-menu.png" width="220" alt="The menu: the word of the day, a free game, the language and the keyboard">
  <img src="../../docs/img/app-palabra-stats.png" width="220" alt="The records: played, won, streak, best and the spread of the tries">
</p>

```bash
# in the simulator (the pack must be in sim/sim_fs/apps/palabra.pak)
cd sim && AOS_SIM_VIEW=demo.palabra ./build/amoledos_sim

# the .so and the pack for the card
./tools/build_apps.sh palabra          # apps/palabra/build/palabra.so
#   apps/palabra/assets/palabra.pak goes next to it, in /sdcard/apps/
#   (install_apps.sh and the Store take it from assets/ by themselves)
```

## How it plays

- **The menu:** the word of the day (green until it is played, then with ✓
  or ✕), a free game (or *Seguir* one left halfway), the language, the
  keyboard and the records. The line under the title says the language and
  the streak.
- **A game:** type a word on the keyboard, ✓ sends it, ⌫ takes a letter
  back. A word that is not in the dictionary, or a row that is short, shakes
  and says so in the line at the bottom; it costs no try. A row is turned
  over one tile at a time, then the keyboard takes its colours. Repeated
  letters are scored as in the original game: a letter is yellow only as many
  times as the word has it left after the greens.
- **The end:** a card over the keyboard with how it went, the word **with
  its accent** when it has one (Spanish is played without them: ARBOL is typed,
  ÁRBOL is shown), the streak, and *Estadísticas* / *Otra libre*.
- **The word of the day** is number *n* since 2026-12-01 (#1). Every watch
  takes the same one from the same list in the same language. Without the time
  set there is no word of the day, and the menu says so.
- **Leaving:** the button, or a swipe to the right that does not start on the
  keyboard (a slide on the keyboard is choosing a letter). From the game or
  the records it goes back to the menu, from the menu out of the app. ☰, to
  the left of the grid, is the menu too. A game half played is kept, the
  day's and the free one, in each language.
- **Language:** *Del reloj* (the watch's: English and German as such, any
  other as Spanish), or Español, English, Deutsch. Each language has its own
  word of the day, its own game and its own records.

**The records** are the word of the day's only, as in the original: played,
% won, the streak (days in a row with it solved; a day missed or lost puts
it back to 0), the best one, and how many tries each win took, the last one
in green. Free games keep a line of their own, won of played.

## The keyboard: what was tried and why this one

The screen is 368 × 448, but the touch only works well between y = 56 and
390, and the 6 × 5 grid has to be on top and legible. With tiles of 28 px
(the letters at 20 px) the grid takes y 6..192, which leaves the keyboard
**360 × 190 px**, y 200..390. Under it, in the strip the touch does not reach,
goes the line of text. Into that box go 26 letters (English), 27 (Spanish,
with Ñ) or 29 (German, with Ä, Ö and Ü), plus send and delete.

Three keyboards were built and tried in the simulator (`PALABRA_KB=0/1/2`):

| | Keys | Letters a tap | |
|---|---|---|---|
| **QWERTY** (QWERTZ in German), three rows | 36 × 63 px (32.7 × 63 in German, 11 a row) | 1 | where everyone already has the letters |
| **ABC**, eight columns in alphabetical order, four rows | 45 × 47 px, all three languages | 1 | squarer keys, the letters to be found |
| **Groups** of three (ABC, DEF, ...), a tap opens the group as three keys of 90 × 190 | 90 × 63, then 90 × 190 | ½ | huge keys, two taps a letter |

<p align="center">
  <img src="../../docs/img/app-palabra.png" width="200" alt="QWERTY">
  <img src="../../docs/img/app-palabra-teclado-abc.png" width="200" alt="ABC, eight columns, a finger on M">
  <img src="../../docs/img/app-palabra-teclado-grupos.png" width="200" alt="Groups: GHI open as three big keys">
</p>

**What makes small keys usable is choosing on release, not the size.** A key
is not typed when the finger lands: the key under the finger lights and is
shown big above it (the *lupa*), and the finger can slide to the next one
before lifting; what is typed is the key lit when it lifts. Sliding up off the
keyboard types nothing. Every touch goes
to the nearest key, so the gaps between them catch nothing. With that, a
finger that lands a key off costs a slide, not a delete. All three
keyboards use it.

**Why QWERTY is the default.** The keys of QWERTY and ABC have nearly the
same area (2,270 against 2,115 px²); ABC's are squarer, which suits a touch
whose error is about the same in both axes. Taking the error of a finger on a
watch as a normal of σ = 10 px, the first touch lands on the key aimed at
93 % of the time on QWERTY (90 % on QWERTZ's narrower keys) and 96 % on ABC;
at σ = 19 px (1.5 mm, a careless finger) 59 %, 55 % and 60 %. The
difference is small, and the lupa absorbs it. What is not small is finding
the letter: QWERTY is where every phone has had it for years, ABC has to be
read. So QWERTY by default, and **ABC as an option** in the menu (*Teclado*),
for whoever finds it easier, or for the watch to say which one works.

**Groups were dropped.** Their keys are huge, but every letter takes two
taps, ten for a word, and the first level cannot show which letters are
green, yellow or grey, which is half of the game. It stays in the code as a
prototype behind `PALABRA_KB=2`, out of the menu.

**A dial** (a ring of letters turned with the finger) was not built: 27 to 29
letters around the edge leave about 13° each, and a letter takes a turn and
a tap. Slower than any of the three, with nowhere to show the colours.

### Ñ and the umlauts

- **Spanish: Ñ is a letter of its own** (it is in Spanish, the dictionary
  says so, and every Spanish word game does it), after L on QWERTY, as on a
  Spanish keyboard, and after N on ABC. **The accents are dropped**: a word
  is typed and scored without them (*arbol*, *cancion*), as every Spanish
  word game does, because a key for each accented vowel would leave no room
  and the accent is spelling, not another letter. The word is shown with its
  accent at the end. Ü (*pingüino*) is played as U.
- **German: Ä, Ö and Ü are letters**, on QWERTZ where a German keyboard has
  them (Ü after P, Ö and Ä after L) and after Z on ABC. The font has them
  (Latin-1), and writing them AE/OE/UE would change the words: *Hände*
  would be six letters and leave the game, *MUELL* would be a word. **ß is
  written SS**, as German writes it in capitals: WEISS, SPASS, HEISS, GRUSS
  are five letters and are in the game.

## The words

Each language has two lists: the **solutions**, common words, and the
**accepted guesses**, every five-letter form the language has.

| | Accepted | Solutions | Days before one repeats |
|---|---|---|---|
| Español | 8,798 | 700 | 700 |
| English | 5,157 | 1,000 | 1,000 |
| Deutsch | 6,580 | 850 | 850 |

### Where they come from (checked 2026-12-04)

| | Source | Licence |
|---|---|---|
| Spanish, what a word is | `es_ES` Hunspell dictionary of the RLA-ES project (Santiago Bosio et al.), as LibreOffice ships it: [LibreOffice/dictionaries/es](https://github.com/LibreOffice/dictionaries/tree/master/es) | **GPLv3+, LGPLv3+ or MPL 1.1+**, at the user's choice (its `LICENSE.md`) |
| English, what a word is | `en_US` Hunspell dictionary, made from **SCOWL** size 60 (Kevin Atkinson, wordlist.sourceforge.net), version 2020.12.07, same repository | the SCOWL licence: free use, copy, modification and distribution, with its copyright notice (`README_en_US.txt`) |
| German, what a word is | `de_DE_frami` Hunspell dictionary, igerman98 by Björn Jacke plus the frami additions by Franz Michael Baumann, same repository | **GPL v2 or v3** (`README_de_DE_frami.txt`; the OASIS licence it also offers covers only the unmodified files, which this is not) |
| all three, how common a word is | **FrequencyWords** by Hermit Dave, the 2018 lists of 50,000 words, counted on the OpenSubtitles 2018 corpus (OPUS): [hermitdave/FrequencyWords](https://github.com/hermitdave/FrequencyWords) | **CC BY-SA 4.0** for the lists (MIT for its code) |

So `palabra.pak` is a work derived from those: its Spanish part may be used
under the GPL v3 (or the LGPL v3, or the MPL 1.1), its German part under the
GPL v2 or v3, its English part under SCOWL's licence; the choice of solutions
draws on the frequency counts of FrequencyWords, CC BY-SA 4.0, credited here
and on the app's menu. All of them are free licences. The project's code is
MIT; the pack is data the app reads, a separate file, like Doom's GPL code
next to it in `apps/doom`. `tools/mk_pack.py` says where each piece comes
from and builds the pack from the downloaded files, so anyone can rebuild
it from the sources.

### How the lists are made (`tools/mk_pack.py`)

```bash
B=https://raw.githubusercontent.com/LibreOffice/dictionaries/master
F=https://raw.githubusercontent.com/hermitdave/FrequencyWords/master/content/2018
mkdir src && cd src
for f in es/es_ES en/en_US de/de_DE_frami; do curl -sO $B/$f.aff; curl -sO $B/$f.dic; done
for l in es en de; do curl -sO $F/$l/${l}_50k.txt; done
cd .. && python3 apps/palabra/tools/mk_pack.py src apps/palabra/assets/palabra.pak
#   --lists DIR also writes the lists as text, to read them
```

About 8 MB of download and twenty seconds. No dependencies: the script
expands the Hunspell dictionaries itself (prefixes and suffixes, a second
suffix by the continuation flags, circumfixes, `NEEDAFFIX` and
`ONLYINCOMPOUND` respected, no compounding).

- **Accepted:** every form of five letters the dictionary generates, after
  folding (Spanish accents dropped, German ß as SS), except names (capitalised
  entries in Spanish and English) and abbreviations. A word that only exists
  inside German compounds is not one. Two slurs are taken out.
- **Solutions:** a dictionary entry (the base form: a singular noun, an
  infinitive, an adjective as the dictionary lists it), **not also an
  inflection of another word** (no plurals, no *-ed*, no verb forms: *busca*
  and *llama* go, since they are forms of *buscar* and *llamar*), ranked by
  how often its own spelling appears in the subtitles. In Spanish an entry
  without flags is a verb form (*estoy*, *hazlo*) and goes, except a few
  adverbs; in German an entry with the conjugation flags and without those of
  an infinitive does too (*hatte*, *nimmt*), and so does a word the English
  dictionary only knows as a name. Then the most common 700 / 1,000 / 850,
  **after a list read by hand** (`BLOCK` in the script): names that are also
  words (*maría*, *frank*, *tokio*), English in German subtitles (*Party*,
  *Story*), irregular plurals (*Hände*), crude, sexual or offensive words,
  and words a daily puzzle should not be (*judío*, *gypsy*). Every list was
  read through before it went in.
- **The order of the days** is a shuffle with a fixed seed, so the word of a
  day does not depend on the watch. Rebuilding the pack with another list
  changes the days: once published, only append.

### The pack

**`palabra.pak`: 92 KB** (92,436 bytes) for the three languages. A header of
104 bytes (`PALB`, then per language where its two lists are and how many),
then each word as a `u32`: five letters of five bits (1..26 A-Z, 27 Ñ, 28 Ä,
29 Ö, 30 Ü) and, in Spanish solutions, three bits with the position of the
accented vowel. The solutions are in the order of the days; the accepted
guesses sorted, for a binary search. The app loads **only the language being
played**, into PSRAM (`malloc`): 38 KB for Spanish, 30 KB for German,
25 KB for English. Without the pack the menu says so and the games are off.

## Saved

One file, `palabra.dat` in the data folder (`aos_hal_path_data()`), 404
bytes, written whole to `.new` and renamed: the language and keyboard chosen,
the records of each language, and the game in progress of each language and
mode (the day's and the free one). **No preferences in the NVS.**

## Development switches (simulator)

`getenv()` is NULL on the watch. Any of them keeps the records from being
saved.

| | |
|---|---|
| `PALABRA_SCREEN=game\|stats` | straight to the game (a new one) or the records |
| `PALABRA_MODE=free` | the game is a free one (the day's by default) |
| `PALABRA_LANG=es\|en\|de` | the language |
| `PALABRA_KB=0\|1\|2` | QWERTY, ABC, the groups prototype |
| `PALABRA_GUESS=ARBOL,PERRO,*` | plays those rows (`*` the solution) |
| `PALABRA_TYPE=CA` | leaves those letters typed |
| `PALABRA_IDX=<n>` | the free game's solution |
| `PALABRA_DAY=<n>` | the day as if it were #n |
| `PALABRA_STATS=1` | made-up records, for the picture |
| `PALABRA_FRESH=1` | starts as if nothing were saved |

## To measure on the watch

- **The keyboard, with a finger.** How often the first touch lands on the
  letter aimed at on QWERTY (and QWERTZ, the narrowest keys) against ABC,
  whether the lupa is seen above the finger, and whether sliding to the
  neighbour feels natural. The bottom row (y 330..390) is near the edge of
  the touch: send and delete live there.
- **The swipe to leave** from the grid, and that a slide on the keyboard
  never leaves the app (the chip reports its own gestures: the app ignores a
  right swipe within 0.6 s of a touch on the keyboard).
- **Opening the app** reads up to 38 KB from the card (the language's lists)
  and the 404-byte save; changing language reads another.
- **The internal heap** (`/api/status` "heap") with the app open: everything
  of it is in PSRAM except LVGL's objects (about 150 in the game).
- The colours on the AMOLED: the grey of a key already ruled out against the
  grey of one not tried yet.
