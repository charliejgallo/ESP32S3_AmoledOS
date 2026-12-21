# Talking (`face.hablada`)

<img src="../../docs/img/face-hablada.png" width="200" align="right" alt="Talking: 10 above 15 in very large digits, white and cyan on black, Lunes and 21 de diciembre below">

The first of the accessibility faces: the time as large as the screen
allows, and **a tap anywhere says it out loud** in the watch's language. The
hours and the minutes are stacked, each pair of digits about 140 px tall
(Rubik Medium, carried in the `.so`: the firmware's largest font is 48 px,
and scaling it blurs the edges), white and cyan on black, with the day and
the date below in 32 px. A second tap while it speaks cuts it short; the
long press is still the picker and the swipes are still the system's.

It says the time **as a person says it**, not digit by digit: "Son las diez
y cuarto", "Es la una y cinco", "Son las ocho menos diez"; "It's a quarter
past ten", "It's ten twenty"; "Es ist Viertel nach zehn", "Es ist halb elf";
"Il est dix heures et quart", "Il est midi et demi"; "Sono le dieci e un
quarto", "È l'una". With the 12-hour clock the part of the day follows ("de
la tarde", "in the evening", "abends", "du soir", "di sera").

<br clear="right">

<img src="../../docs/img/face-hablada-variantes.png" width="760" alt="Speaking in German at 22:30 with the speaker shown; 12 hours with PM; all yellow; inverted, black on white; Portuguese, with no voice, the notice of the tones; dimmed">

*Speaking ("Es ist halb elf.", the speaker at the bottom while it talks);
12 hours, with PM; all yellow; inverted, black on white; Portuguese, which
has no voice: the time in tones and the notice; dimmed.*

## The voice

`aos_hal_say_lang()` (v0.25.0, PicoTTS) in the language the watch is in:
Spanish, English, German, French or Italian, with the voices the portal's
Store puts in the card's `/tts`. The voice is loaded ahead with
`aos_hal_say_prepare()` when the face is made, when the screen lights, and
every 20 s while the face is lit on the screen, so a tap is answered at
once instead of after the 2-3.5 s the card takes; dimmed or under an app it
is not asked for, and the firmware lets it go 30 s later (~2 MB of PSRAM).

**Without a voice** (Portuguese, which has none, or a card without `/tts`)
it gives the time **in tones**, as a minute repeater does: low ones (660 Hz)
for the hours, one to twelve, a pause, then high ones (1760 Hz) for every
five minutes; and a small line at the bottom says the voice comes from the
portal's Store (or, in a language with no voice at all, that the time comes
in tones). A second tap stops the tones too.

## The phrases

They are rules in code, in `main/hablada_phrase.h`, not strings in a
catalogue: a translator could change "y cuarto", but not that German says
the half towards the next hour. Header-only plain C, so it is tested on the
Mac:

```bash
cc -O2 -Wall -Wextra -I faces/face_hablada/main \
   faces/face_hablada/test/phrase_check.c -o /tmp/phrase_check && /tmp/phrase_check
/tmp/phrase_check --table de 24       # every minute of the day, in German
```

The test checks some 120 phrases written by hand (o'clock, the
quarters and the half, one o'clock in the singular, 0 and 12, noon and
midnight, the minutes either side of where a language turns to the next
hour, the part of the day, the dates), then every minute of the day in the
five languages and both clocks (nothing empty or malformed; with 12 hours no
two minutes alike, with 24 hours only the two twelve hours apart), and every
date of a leap year.

| | Turns to the next hour | One o'clock | 0 and 12 | Part of the day (12 h) |
| --- | --- | --- | --- | --- |
| es | from :35, "menos" | "Es la una" | "las doce" | madrugada (1-5), mañana, mediodía (12), tarde (13-20), noche |
| en | only "a quarter to"; the rest digital ("ten oh five") | "one" | "noon", "midnight" on the hour | morning (5-11), afternoon, evening (18-21), night |
| de | from :21, "vor halb", "nach halb", "vor" | "ein Uhr", "halb eins" | "zwölf"; "Mitternacht" at 0:00 | nachts, morgens, vormittags, mittags, nachmittags, abends |
| fr | from :35, "moins" | "une heure" | "midi", "minuit" ("et demi") | du matin, de l'après-midi, du soir; none after midi and minuit |
| it | from :40, "meno" | "È l'una" | "mezzogiorno", "mezzanotte" | di notte, di mattina, del pomeriggio, di sera; none after mezzogiorno and mezzanotte |

The part of the day is that of the hour it really is: 11:45 is "las doce
menos cuarto de la mañana", "a quarter to twelve in the morning". The date,
when its page asks for it, follows the time: "Hoy es lunes veintiuno de
diciembre.", "Today is Monday, December twenty-first.", "Heute ist Montag,
der einundzwanzigste Dezember.", "Nous sommes le lundi vingt et un
décembre.", "Oggi è lunedì ventuno dicembre."

The day and the date it writes come from the same tables, in the five
languages and Portuguese ("Segunda-feira", "21 de dezembro"); any other
language takes the firmware's short names.

## Its page

`/face_hablada` writes `face_hablada.cfg` beside the face, `key=value`
lines; the face reads it when it is made, when the screen lights and every
10 s while it is lit:

| | |
|---|---|
| `h24=1` / `0` | 24 hours, or 12 with AM and PM, and then the part of the day is said too |
| `hora=0` / `1` | say the time by itself on every hour, lit, dimmed or under an app; not while do not disturb is on (`aos_hal_notif_dnd_active()`: by hand or on its schedule), and with the tones of the hours when there is no voice |
| `fecha=0` / `1` | say the date after the time |
| `color=` | `normal` (white hours, cyan minutes), `amarillo` (all yellow on black), `blanco` (all white), `invertido` (black on white: brighter for those who need it, and it costs battery on an AMOLED) |

Without the file: 24 hours, nothing on the hour, no date, normal colours. It
keeps nothing in the NVS and needs no card: without one it has no voice,
and says the time in tones.

## How it draws

Six LVGL labels, changed only when the minute (or the language, or the
settings) changes; no `frame()`. The speaker symbol at the bottom shows
while it talks (polled from `refresh()`). The tones are an `lv_timer`, one
`aos_hal_beep()` a step, deleted in `destroy()`; what is being said is left
to finish when the face goes. Dimmed: only the hours and the minutes, in
grey, on black (also with `invertido`).

## In the simulator

```bash
cd sim && AOS_SIM_FACE=face.hablada ./build/amoledos_sim
```

The simulator has no voice: a tap prints what the watch would say,
`[say es] Son las diez y cuarto.`, and the tones as `[hablada] tones: ...`
(with `AOS_SIM_BEEP_LOG=1`, every beep). It pretends to the Spanish, English
and German voices only. Development switches, read with `getenv()` (NULL on
the board):

| | |
|---|---|
| `HABLADA_HORA=10:15:00` | show that time, then run from it |
| `HABLADA_VOCES=es,en,de,fr,it` | the voices the card has, instead of the simulator's three (`HABLADA_VOCES=` none: the tones) |
| `HABLADA_H24=0`, `HABLADA_HORARIA=1`, `HABLADA_FECHA=1`, `HABLADA_COLOR=amarillo` | a setting, over the file |

Checked there: a tap in the five languages (prefs `lang=`), with 24 and
12 hours and with the date; a second tap cutting it; the tones in
Portuguese and with no voice (`AOS_SIM_BEEP_LOG=1`), and a second tap
stopping them; the hour said by itself at 11:00 lit and, with tones, at
15:00 dimmed, and not with do not disturb (`nt_on=0`); the four palettes,
12 hours with AM/PM, dimmed; the notices in Spanish, English and German.

**Still to measure on the watch:** that a tap is answered at once with the
voice prepared, and how long the first word takes without it; that the
second tap cuts it (`aos_hal_say_busy()` is never true in the simulator);
that the tones sound clear on the speaker and keep their gaps dimmed (an
`lv_timer` with the screen dimmed); `face_busy` (it should be about nothing:
no frames), the internal heap; how long `create()` takes; the AMOLED's
battery with `invertido`.

`face_hablada.so`: 128 KB (the two fonts are ~105 KB of it: 70 the digits, 37 the date), face ABI 1,
57 symbols. The fonts are made by `tools/gen_font.py` from Rubik Medium
(SIL OFL 1.1, the TTF the Sudoku app carries).

## For the general README

- In the list of faces: **Talking** (`face.hablada`), the first
  accessibility face: the time very large, and a tap says it out loud in
  the watch's language, as a person says it ("Son las diez y cuarto", "Es
  ist halb elf"); without a voice, in tones like a minute repeater. On the
  hour by itself if asked, high-contrast colours on its page.
- In what's new for v0.25.0: the watch speaks, and Talking is the face
  that uses it.
