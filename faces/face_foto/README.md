# Photo (`face.foto`)

<img src="../../docs/img/face-foto.png" width="200" align="right" alt="The Photo face: a photo behind the time">

A photo from the card behind the time. The photo is cropped round its centre
to fill the 368x448 screen, and the time and the date go over it at the top,
the middle or the bottom, with a dark halo round the digits and, unless the
page turns it off, a veil: the photo darkened in a soft band behind them, so
the time reads over snow as well as over a night sky.

<br clear="right">

<img src="../../docs/img/face-foto-variantes.png" width="600" alt="The time at the top, the middle and the bottom of the photo">

## Choosing the photos

Its page in the portal (`<watch>.local/face_foto`, under Watchfaces) does
everything:

- **The folder** it takes photos from: `photos/esfera` on the card unless the
  page chooses another (and `photos` when that one is empty).
- **Uploading photos:** the browser cuts each one to 368x448 before sending
  it, so what reaches the card is already the size of the screen.
- **When it changes photo:** every hour, every day, every time the wrist is
  raised, only with a tap, or **never**. With "never" it keeps the photo
  chosen on the page and a tap does nothing; with any of the others a tap
  also changes it.
- Where the time goes, and whether the veil is drawn.

The settings are `face_foto.cfg` beside the face, written by the page; the
photo on the screen and when it was chosen are preferences, so it is the same
photo when the face comes back after an app.

## How it draws

Nothing moves, so the face has no `frame()`. Decoding uses only what the
firmware lends a module:

- **JPEG** with `esp_new_jpeg`, the decoder of Radio's covers. A big photo is
  decoded at 1/2, 1/4 or 1/8 by the decoder itself, so a camera's 12 MP
  fits; a photo from the page is decoded 1:1.
- **PNG and BMP**, and any JPEG the first one refuses (a progressive one):
  LVGL's decoders, drawn once into a canvas of the photo's own size, as the
  Photos app does.

Then a box filter crops and shrinks it into one RGB565 picture in PSRAM
(330 KB). A new photo redraws the whole screen; a new minute, only the rows
of the text.

**Dimmed:** the time in grey on black and, if the page asks for it, the photo
very dark behind.

Tried on the watch on 2026-11-29, with the "never" option.
