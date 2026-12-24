# Canvas (`face.lienzo`)

<img src="../../docs/img/face-lienzo.png" width="200" align="right" alt="Canvas: a sunset painted by hand with the time, the day, the weather, the battery and the steps over it">

A watchface of your own, made from the browser. The background is painted by
hand or is a photo, the time goes in digits or with hands, and the watch's
figures are dragged to wherever they look right. Several designs can be kept
and one is on the watch.

Everything is done on its page, `/face_lienzo`, from a phone or a computer,
and it is kept in the watch's flash: no card is needed, neither to draw nor
to use it.

<br clear="right">

<img src="../../docs/img/lienzo-editor.png" width="760" alt="The editor: the saved designs on top, the design on the left with the time chosen, its settings on the right">

*The editor. What is shown is what the watch draws: both are made from the
same pieces.*

<img src="../../docs/img/face-lienzo-variantes.png" width="760" alt="Hands over a gradient, a drawing with twelve-fold symmetry, digits drawn by hand, a digital one with rings, and the sunset dimmed">

*In the simulator: hands with the Moon and a bar; a drawing with twelve-fold
symmetry; a doodle with its digits drawn by hand; digital with rings; the
sunset dimmed.*

<img src="../../docs/img/face-lienzo-gatito.png" width="200" alt="A kitten with yellow eyes and the time under it, everything drawn by hand">

*The first one made on a real watch, and a capture of it: a quick kitten, and
the time in digits drawn by the same hand.*

## What a design can have

| | |
| --- | --- |
| **Drawing** | pencil, marker, spray, eraser, line, rectangle, oval, bucket and picker, with colour, size and opacity; mirror or 2 to 12-fold symmetry; as many layers as wanted. Two fingers zoom and move the sheet. |
| **Photo** | any picture the browser opens, whole or round, moved, sized and turned with two fingers. A PNG keeps its transparency, to be used as a sticker. |
| **Time** | eight layouts, in any font the device has, with outline, shadow and spacing, **or in digits drawn by you**, each in its cell. |
| **Hands** | four styles, **or drawn by you** pointing at 12; second hand or not. |
| **Dial marks** | ticks, dots, numbers or Roman numerals, in a circle or along the screen's edge. |
| **Figure** | date, battery, steps, weather, next alarm, phone battery, notifications, Moon, seconds, week: the value alone, with its icon beside or above, a ring or a bar. |
| **Text** | free, with any figure inside it: `Hello, it is {diasemana}`. |

Undo and redo, duplicate, order, hide, opacity. A design can be saved as a
file and opened again on another watch. What was left unsaved is offered the
next time the page is opened in that browser.

**Dimmed**, the background is black and only the things marked for it stay,
at the brightness chosen. The seconds never do: the screen wakes once a
minute and a still second hand would lie. The *Dimmed* button shows it.

**A tap on the face** goes to the next design, if it is switched on.

Good to know:

- The fonts are the ones on the device that draws. The watch gets the
  letters already drawn, so it needs none of them; but a design made on a
  Mac and saved again from a phone may change its font. The page says so.
- The days and the months are written in the language the watch has when the
  design is saved.
- The weather is for the place chosen in the Clima app.

## How it works

The browser does the heavy work and the watch only puts pieces together:

- Everything that never changes is flattened into one 368 x 448 picture. If a
  drawing lies over something that changes (a flower over the hands), it
  travels apart, with its transparency, and is drawn on top.
- Each text brings its letters drawn, only those it can come to need, as
  alpha masks tinted with its colour (or with their own colours if they have
  an outline, a shadow or were drawn by hand).
- Each hand is a picture that turns about its pivot; the weather and the Moon
  are a picture for each state.

On the watch each thing that changes is one LVGL object that draws itself, so
when the minute turns only the minute is redrawn. There is no `frame()`:
nothing runs between one second and the next.

The file is described in [lz_format.h](main/lz_format.h). It is read
4 KB at a time from a timer, with the design that was there still on the
screen, and put together once it is whole: the flash gives some 50 to 300
KB/s, and read in one go the screen would stop for up to a second. Every size
in it is checked, since it can come from anywhere: a damaged one shows what
can be read of it.

## Files

In the flash, beside the face (`dir=faces`), written by the page:

| | |
| --- | --- |
| `lienzo_<n>.lnz` | a design: what the watch draws, and what the editor needs to open it again (the watch does not read that part). 20 to 170 KB. |
| `lienzo_idx.json` | the names and thumbnails, for the page only |
| `face_lienzo.cfg` | `diseno=<n>`, `sello=<changes with every save>`, `tocar=0` or `1` |

The page keeps 512 KB of the flash free, as the face installer does, and says
how much is left. The face reads its settings when it is made, when the
screen lights and every 4 s while it is lit.

## Trying it

```bash
python3 tools/portal_dev_server.py            # the editor: http://localhost:8088/face_lienzo
cd sim && AOS_SIM_FACE=face.lienzo ./build/amoledos_sim
LIENZO_DEMO=2,230 LIENZO_HORA=10:09:36 AOS_SIM_FACE=face.lienzo ./build/amoledos_sim
```

Both use the same folder (`sim/sim_fs/data`), so a design saved in the page
appears in the simulator. `LIENZO_DEMO` is a weather code and tenths of a
degree, with made-up figures; `LIENZO_HORA` the time to start from.
