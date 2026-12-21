# Terminal (`face.terminal`)

<img src="../../docs/img/face-terminal.png" width="200" align="right" alt="Terminal: a green phosphor console with the time large at the top and the weather, notifications and battery typed below">

A console on the wrist. At the top, always there, the output of `date`: the
time in large digits and the date under it. Below a rule, a terminal of nine
rows: every few seconds a command is **typed at the prompt letter by
letter**, with a person's uneven rhythm, its output appears, and a new
prompt waits with the cursor blinking. The rows scroll up as on a real
terminal. Phosphor green, amber, white or blue, with scan lines and a glow
round the letters, all chosen on its page.

<br clear="right">

<img src="../../docs/img/face-terminal-colores.png" width="760" alt="The four phosphors: green, amber, white and blue">

<img src="../../docs/img/face-terminal-variantes.png" width="760" alt="Without the old-screen effect; in 12 hours with another prompt; and dimmed">

## The commands

The prompt is `<watch>@amoledos:~$`, where `<watch>` is the watch's name
(Settings, the same one `/ajustes` and `<watch>.local` use), unless the
page gives another. The commands stay in English, as on a real terminal;
what they print is in the watch's language.

| Command | Prints |
| --- | --- |
| `battery` | a bar of 20 cells and the percentage; charging, charged or discharging, the volts and the battery's temperature |
| `steps` | today's steps against the goal, a bar, and yesterday's |
| `date` | the day, the date, the time to the second and the time zone's abbreviation (from the POSIX rule: `CET`, or `CEST` in summer) |
| `uptime` | the time, how long the watch has been on (`up 2 days, 3:41`) and since when |
| `weather` | Clima's city, the temperature and the sky now, today's maximum and minimum, the wind and the humidity |
| `notif` | how many notifications are on the watch's list, and the three apps with most, `uniq -c` style |

The data are read when a command runs, never polled. They go round in the
page's order (by default battery, steps, date, uptime, weather, notif),
one every 6 to 9 s: 4.5 to 7.5 s at the prompt, then the typing (55-150 ms
a letter, now and then a pause), a beat for the Enter, and the output a line
every 45 ms. When the screen lights the next one comes within a second and
a bit, and the console is never empty: when the face is made, the last
command of the round is already there, done.

`weather` uses the Clima app's place (`clima_lat`, `clima_lon`,
`clima_city`) and asks Open-Meteo the way the Landscape does, but only while
the screen is lit, only when `weather` is among the commands, and at most
every 30 minutes (5 after a failed try). The last answer is kept in the
preference `term_wx`, with its place, so it shows at once after a restart and
without a card. With no place it says to choose one in Clima; before the
first answer, that there are no data yet.

## Its page

<img src="../../docs/img/face-terminal-pagina.png" width="560" alt="Its page in the portal">

`<watch>.local/face_terminal`, under Watchfaces: the phosphor (four
samples), the scan lines and the glow, the commands (on or off, and their
order with the arrows), the prompt's name and 12 or 24 hours, with a live
sketch of the face that types as the watch does. It writes
`face_terminal.cfg` beside the face:

```
color=verde|ambar|blanco|azul
barrido=1|0
brillo=1|0
h12=0|1
comandos=battery,steps,date,uptime,weather,notif
nombre=
```

`nombre` empty is the watch's name; a name alone replaces the user
(`ana@amoledos`), one with an `@` the whole `user@host`. Only `[A-Za-z0-9-_.@]`
is kept. The face reads the file when it is made, when the screen lights and
every 10 s while it is lit. With no commands the console stays at the prompt
with the cursor blinking; the time at the top is always there.

## How it draws

One LVGL object the size of the screen, drawn by hand in its `DRAW_MAIN`
event with `lv_draw_label` and `lv_draw_fill`. No canvas, no buffer of its
own: the face keeps nine rows of text (UTF-8 with one-byte colour marks:
dim, text, bright) and the top's strings, about 2 KB in all, and LVGL
redraws only what was invalidated.

- **A typed letter** invalidates its row, 368x30.
- **The cursor's blink** (530 ms) invalidates its cell, 16x26.
- **A scroll** invalidates the console, the nine rows.
- **A new minute** invalidates the time and the date.
- **Nothing else**: between commands only the cursor's cell changes, twice
  a second.

The event draws only what crosses the area being redrawn. `frame()` runs
every 50 ms (so `face_fps` reads 20: the calls, not the draws) and most
calls compare two numbers and return; a letter is drawn 7 to 18 times a
second while a command is typed, which is about a second in every seven.

**The old-screen effect** is drawn in the same pass. The scan lines are a
black line at 30 % every third row of pixels, over what was drawn (on black
they only show on the letters, which is what a CRT looks like). The glow is
each run of text drawn first twice more at 19 % opacity, a pixel to each
side (the time two pixels, four copies), a soft bloom of the phosphor. Both
cost only on redraws.

**The font** is JetBrains Mono (SIL Open Font License 1.1), carried in the
module because the firmware has no monospaced one: the Regular at 20 px
(ASCII, Latin-1, the rule's box-drawing line and the ellipsis; a cell is 12
px, a row 26, 28 columns) and the Bold at 96 px with the digits and the
colon only, for the time. `tools/gen_font.py` makes both with
`lv_font_conv` from the hashed TTFs (the Regular is the one the Python app
uses). They are most of the `.so`: 52 KB, against 10-28 KB for a face
without a font.

**Dimmed** it is the prompt with `date`, the time and the date in the
phosphor's dim shade: no console, no cursor, no effect. Refreshed once a
minute, only the time's box.

## In the simulator

```bash
cd sim && AOS_SIM_FACE=face.terminal ./build/amoledos_sim
```

Development switches, read only in the simulator (`getenv` answers NULL on
the board):

- `TERMINAL_COLOR=verde|ambar|blanco|azul`
- `TERMINAL_CRT=sg` (`s` scan lines, `g` glow, anything else neither)
- `TERMINAL_CMDS=weather,notif,...`
- `TERMINAL_WX="code,temp10,max10,min10,wind,hum"`: a forecast to look at,
  without Clima's place or the network (`2,124,161,92,12,80` is 12.4 °C,
  partly cloudy).

The key `N` dumps four notifications from the imaginary phone, a couple of
seconds after the start (`AOS_SIM_KEYS="ms:3000,N"`).

Checked there: every command in Spanish, English, German and the
pseudo-language `xx` (longer lines wrap to the next row, as a terminal
does); the four colours with and without the effect; 12 hours; a prompt
name and an `@` one; no commands; the page saving the file and the face
taking it; the dimmed look; the console scrolling for over a minute.

## On the watch

Not installed yet: the frame rate, `face_busy` and the internal heap are
for the firmware session to measure on the watch.

## For the general README

A row for the faces' table:

| **Terminal** (`face.terminal`) | a console that types the time and the watch's state as commands | The output of `date` stays at the top with the time large; below, every few seconds a command is typed letter by letter at `<watch>@amoledos:~$` and its output appears: the battery as an ASCII bar, the steps, the uptime, the weather of Clima's place, the notifications by app, the date. Phosphor green, amber, white or blue, scan lines and glow, the commands and their order, the prompt's name and 12 hours on its page, `/face_terminal`. Drawn only when a letter is typed or the cursor blinks. Dimmed, the prompt and the time ([its README](faces/face_terminal/README.md)). |
