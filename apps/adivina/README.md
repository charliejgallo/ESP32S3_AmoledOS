# Adiviná quién soy

A party game with one watch. The player whose turn it is holds the watch to
the forehead with the screen facing the others, who make them guess the word
on it with mime and clues. **Nod** (the screen to the floor) when you get it:
the screen turns green. **Tilt your head back** (the screen to the ceiling) to
pass: orange. Rounds of 30, 60 or 90 seconds, eight categories, and from one
to eight players taking turns, each with a running total.

<p align="center">
  <img src="../../docs/img/app-adivina.png" width="200" alt="A word to mime, huge, with the time and the hits">
  <img src="../../docs/img/app-adivina-bien.png" width="200" alt="A nod: green, ¡BIEN! and the word that was guessed">
  <img src="../../docs/img/app-adivina-paso.png" width="200" alt="A pass: orange">
  <img src="../../docs/img/app-adivina-girada.png" width="200" alt="The word turned for a watch held on its side">
</p>
<p align="center">
  <img src="../../docs/img/app-adivina-menu.png" width="200" alt="The menu: players, length of the round, settings, the eight categories">
  <img src="../../docs/img/app-adivina-turno.png" width="200" alt="Whose turn it is, and how to hold it">
  <img src="../../docs/img/app-adivina-cuenta.png" width="200" alt="The countdown to put it on">
  <img src="../../docs/img/app-adivina-resultado.png" width="200" alt="A round's words, hit and passed">
</p>
<p align="center">
  <img src="../../docs/img/app-adivina-puntos.png" width="200" alt="The totals between turns">
  <img src="../../docs/img/app-adivina-final.png" width="200" alt="The end of a game and its winner">
  <img src="../../docs/img/app-adivina-ajustes.png" width="200" alt="Settings: which way up, the voice, the records">
</p>

## Playing

- **The menu**: the number of players (tap to go 1, 2 ... 8), the length of
  a round (30, 60, 90 s), the settings, and the eight categories. A category
  starts a turn.
- **A turn**: the screen says whose it is and how to hold it; **¡Listo!**
  starts a three-second countdown to put it on the forehead. The countdown is
  drawn for the others already, the way the round will be.
- **The round**: the word, as large as it fits, on the category's colour, the
  time left and the hits at the top, a bar of the time along the bottom. A
  nod is a hit (green, two rising beeps, or "¡Bien!" with the voice on); a
  tilt back passes (orange, a low beep). The next word comes once the colour
  has shown (0.65 s) and the head is back up. The last five seconds tick; at
  the end, red, "¡TIEMPO!", three falling notes.
- **The result**: the score and every word in the order it came, ✓ hit or
  ▶| passed, scrollable. With one player, **Otra** plays another round of the
  same category, with the record per length of round (a trophy when it is
  beaten). With more, **Seguir** goes to the table.
- **The table**: everyone's total, the leader's trophy, whose turn is next
  and which round it is for them. **▶ Jugador N** plays it in the same
  category, **Otra categoría** goes back to the menu keeping the game, and
  **Terminar** ends it: the ranking and the winner, or a tie.
- **Words do not repeat** in a game until the category is used up, and a word
  seen in earlier games waits until the rest of its category has come out
  (the history is kept per language in the prefs).
- **Going back**: a swipe to the right, or a click of the button, goes one
  screen back (from a round: the round is dropped and the same player starts
  again). During a round the swipe and the click do nothing, because the hand
  holding the case against the forehead touches the glass and the button; a
  **long press** drops the round.

## The words

Eight categories with 60 words each, written for this game in every
language, not translated word by word: **Animales**, **Profesiones**,
**Objetos**, **Comidas**, **Deportes**, **Personajes** (generic characters
of fiction and folk tales only: a pirate, a witch, a vampire, Santa Claus,
nothing with an owner), **Mímica** (actions to act out: "Ordeñar una vaca",
"Enhebrar una aguja") and **De todo un poco** (places, vehicles,
instruments, weather, parties; this one also draws from all the others).

They are in `words/<code>.txt`, one per line as `cat|word`, in es, en, de,
fr, it and pt. Spanish is the reference; the others follow it line by line
and swap what does not travel (Alfajor, Pochoclo, Calesita become Brezel,
Popcorn, Karussell...). A `~` inside a word marks where it may break with a
hyphen when it does not fit on one line: German compounds,
`Rettungs~schwimmer`.

`tools/mk_pack.py` checks them (two fields, a known category, only what the
watch's font has, at most 30 characters, no word twice, 50 or more per
category) and packs them into `assets/adivina.pak`, one section per
language. The pak goes on the card next to the .so (`install_apps.sh` and
the Store carry it); the app reads only the watch's language, or Spanish when
the pack has not got it. Without the pak the menu says so and greys the
categories.

```bash
python3 apps/adivina/tools/mk_pack.py          # check and write the pak
python3 apps/adivina/tools/mk_pack.py --check  # check only
```

## On the forehead

**The nod.** `ad_tilt.c`. The board's axes (measured in 2026-08): +ax points
to the bottom of the screen, +ay to its left, +az out of the glass, the
reading being where gravity pulls. On the forehead the glass stands about
vertical, facing the others. Nodding turns it to the floor and az grows
towards +1; tilting the head back turns it to the ceiling and az falls
towards -1. So the gesture is the pitch of the glass, `asin(az / |a|)`,
against the pitch it had during the last 0.7 s of the countdown:

- past **35 degrees**, held **70 ms** (a jolt does not count), is a nod;
- then nothing until the head is back within **15 degrees** for 120 ms and
  **0.6 s** have passed, so one nod never counts twice;
- the neutral follows the head slowly (about three seconds) while nobody is
  nodding, and if the head settles still for a second a little further off
  (less than 25 degrees from where it started) that becomes the new neutral;
  bowed further than that, it waits, so that coming back up is not a pass.

Because only the pitch counts, the nod reads the same however the watch is
turned in its own plane.

**Which way up.** The others must read the word upright, and the pocket-watch
case is held by hand, so the watch may be upright, upside down or on its
side. The turn of the glass in its plane, `atan2(ay, ax)`, says which: the
word is drawn turned by quarter turns to match (it changes only past 55
degrees, so it does not flicker), live during the countdown and fixed for
the round. Settings can fix it instead: **Normal** or **Invertida**. If the
watch is lying flat when the countdown ends ("Ponelo de pie en la frente"),
it waits at "1" for up to five seconds for it to stand.

`tools/ad_test.c` runs the detector against a synthetic head on the Mac:
still, a nod, a tilt back, two hits and a pass, a jolt, a nod too small,
bowed for three seconds after a hit, 20 degrees of drift, a head that
settles lower, two quick nods, the watch upside down and on either side, and
heavy tremor. 14 of 14.

```bash
cd apps/adivina/tools
cc -O2 -I../main ad_test.c ../main/ad_tilt.c -lm -o /tmp/ad_test && /tmp/ad_test
```

## The picture

During a round the screen is one RGB565 canvas (`ad_draw.c`). Everything is
drawn upright in a logical buffer, 368x448 or 448x368 on its side, and
copied onto the screen turned (in 32x32 tiles for the side turns, which read
the buffer by columns). Only when something changes: the word, the colour,
the second.

The word is larger than the biggest font (48 px). It is laid out in up to
four lines, trying every choice of breaks at spaces and `~` and keeping the
one that lets it be drawn largest (with a small price per extra line), drawn
once at 48 px into a mask, thickened (the max over three pixels across and
two down: about what the Bold adds to the Medium), and scaled up to 3x with
a bilinear filter and a steepened edge, so big letters come out sharp. The
countdown's digit goes up to 4x.

Memory, all PSRAM (`malloc`): the screen canvas and the logical buffer
(330 KB each), the mask (550 KB) and its alpha (275 KB), the words of the
language (a 7 KB section split in place).

## Files

| File | What |
| --- | --- |
| `adivina.c` | the screens, the game, the players, the prefs |
| `ad_tilt.c` | the nod and the quarter turn, from the accelerometer |
| `ad_draw.c` | the round's screen: the big word, the turn |
| `ad_words.c` | the pack, the next word, the history |
| `words/*.txt` | the words, one file per language |
| `tools/mk_pack.py` | checks the words and writes `assets/adivina.pak` |
| `tools/ad_test.c` | the nod detector on the Mac |

Preferences: `adv_best30`, `adv_best60`, `adv_best90` (the record of a
round), `adv_time`, `adv_np`, `adv_voice`, `adv_rot` and `adv_seen_<lang>`
(the history, against a hash of the words).

## The voice

With **Voz** on in the settings (v0.25, `aos_hal_say_lang`, PicoTTS from the
card): "¡Bien!" on a hit instead of the beeps, "¡Tiempo!" at the end and the
score on the result. The voice is loaded during the countdown
(`aos_hal_say_prepare`) so the first "¡Bien!" does not wait for the card.
Without a voice for the language (there is no Portuguese one) the switch is
greyed and says so.

## In the simulator

Use posture 3, **in the hand** (`i`, or `pose:3` in `AOS_SIM_KEYS`): flat on
the table the glass faces the ceiling, the game waits for it to stand, and
no nod can happen. In posture 3 the mouse's height is the pitch: the middle
of the window is neutral, up is a tilt back, down a nod; across, the turn of
the glass (up to a quarter turn each way). The mouse overrides a script's
`tilt:`, so a scripted round repeats `tilt:0x0` before the countdown ends:

```bash
AOS_SIM_VIEW=demo.adivina ADV_SCREEN=play ADV_TIME=20 \
AOS_SIM_KEYS="pose:3,tilt:0x0,ms:800,tilt:0x0,ms:800,tilt:0x0,ms:1100,tilt:0x-30,ms:300,tilt:0x0,ms:1100,tilt:0x30,ms:300,tilt:0x0" \
./build/amoledos_sim
```

Development switches (`getenv`, nothing on the board):

| Variable | Does |
| --- | --- |
| `ADV_SCREEN=s` | open on `settings`, `turn`, `play`, `result`, `board` or `final` (the last three with made-up scores) |
| `ADV_CAT=n` | the category, 0..7 (default 7, a bit of everything) |
| `ADV_PLAYERS=n` | players, 1..8 |
| `ADV_TIME=s` | rounds of s seconds (no record is kept) |
| `ADV_AUTO=p` | nods by itself every 1.4 s, a hit p % of the time |
| `ADV_QUARTER=k` | the word turned k quarter turns, whatever gravity says |
| `ADV_HOLD=ms` | the round stops that far in, for a picture |
| `ADV_LANG=xx` | the words in this language, whatever the watch's is |
| `ADV_SEED=n` | the same words every run |
| `ADV_TRACE=1` | log every change of screen |

The log has a line per round (player, category, length), the neutral and
the turn at the start, every nod with its angle, and the score at the end.

## To check on the watch

- **The nod on the forehead**, in the pocket-watch case held by hand: that
  35 degrees is a natural nod and a tilt back, not a strain; that walking,
  laughing or turning to look at someone does not count; that one nod never
  counts twice; and that the axes are right: a nod must be green, not
  orange. The log prints every nod with its angle from neutral, and the
  neutral at the start: on the forehead it should be within some 20 degrees
  of 0.
- **Which way up**: held upright, upside down and on either side, the word
  reads right for the others (and stays so while nodding).
- **Fingers on the glass**: that the hand on the case does not leave the
  round (the swipe is off during a round; the button's click too).
- The word's drawing time (about a frame's worth on the Mac) and the internal
  heap with the app open: everything big is in PSRAM.
- The voice: "¡Bien!" fast enough after a nod, with the voice prepared in the
  countdown.

## For the general README

| <img src="docs/img/app-adivina.png" width="200"><br>**Adiviná quién soy** — a party game with one watch: hold it to your forehead, screen out, and the others make you guess the word with mime or clues. Nod when you get it and the screen turns green; tilt your head back to pass. | <img src="docs/img/app-adivina-girada.png" width="200"><br>Eight categories with 60 words each written for the game in six languages, rounds of 30, 60 or 90 s, one to eight players taking turns with their totals and a winner at the end. | <img src="docs/img/app-adivina-resultado.png" width="200"><br>The nod is the pitch of the glass against the start of the round, so it reads the same however the watch is held, and the word is turned by quarter turns from gravity so the others always read it upright. More in [apps/adivina/README.md](apps/adivina/README.md). |
