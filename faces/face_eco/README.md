# Echo (`face.eco`)

<img src="../../docs/img/face-eco.png" width="200" align="right" alt="Echo">

The time with lines round it that move with the sound of the place: the
watch listens with its microphone while the screen is lit and the face is in
view, and the lines answer the level of what it hears and its colour (the
bass, the middle, the treble). A tap only wakes the watch; everything else is
chosen on its page in the portal, `<watch>.local/face_eco`.

<img src="../../docs/img/face-eco-estilos.png" width="560" alt="The three styles: rings, waves and rays">

## The three styles

- **Rings** (`anillos`, the default): rounded rectangles round the time, the
  shape of the screen. The inner one hears now and each one further out hears
  100 ms later, so a sound travels outwards like an echo. The bass bends them
  in big lobes, the treble in fine ripples; louder, they move further, faster
  and brighter.
- **Waves** (`ondas`): lines above and below the time, flat at the screen's
  edges and rising in the middle like the peaks of a pulse, with the same
  echo outwards.
- **Rays** (`rayos`): short bars all round the time, a spectrum: the bass at
  the bottom, the treble at the top, the same on both sides. Each falls back
  slowly, like a meter's needle.

In silence nothing stops: the lines breathe a little and turn slowly, so the
face does not look dead in a quiet room.

## Its page

<img src="../../docs/img/face-eco-pagina.png" width="560" alt="Its page in the portal">

The style; the colours (six ready-made pairs, or any two: the inner and the
outer line, or for the rays the quiet and the loud), and the colour of the
time; how many lines (3 to 8; the rays are eight per line); how thick; the
sensitivity; whether the date shows; and what is left dimmed. The preview
draws the face as the watch does, with an invented sound.

It writes `face_eco.cfg` beside the face in the flash, `key=value` lines:
`estilo`, `color1`, `color2`, `hora`, `lineas`, `grosor`, `sensibilidad`,
`fecha`, `atenuada`. The face reads it when it is made, when the screen
lights, and every 10 s while it is lit. It keeps nothing else: no
preference, no file on the card.

## The microphone

It is open only while the face is what the screen shows, lit, with nothing
over it:

- **dimmed or off**, it is closed and nothing is drawn but the time (and,
  if the page asks for it, the lines still and faint);
- under an **app** the face does not exist; under the **launcher** or the
  **control centre** it closes it in its next `refresh()`;
- under a **toast or a notification** it closes it and stays deaf 10 s more.
  The microphone and the speaker are the same codec, and while the
  microphone holds it a beep is dropped: the alarm rings with beeps under its
  toast. On the watch anything over the face counts, the launcher sliding in
  too, so after a quick look at the launcher the lines only breathe for those
  10 s; in the simulator, whose dimming veil is always in the top layer, only
  a notification does;
- while the **music player** or the streaming speaker is playing it does not
  open it at all: opening it would pause the music. The lines then just
  breathe.

Each frame it drains what the microphone has (~800 samples at 16 kHz) with
`aos_hal_mic_read()`; their RMS in dBFS is the level, mapped to 0..1 by the
sensitivity (-50, -60 or -68 dBFS for 0, 40 dB more for 1). The last 256
samples go through an FFT (Hann window) into 16 bands from 125 Hz to 8 kHz,
tilted up 3 dB an octave, because the treble of a room is always weaker than
its bass. The first 300 ms after it opens are not heard: the tap that woke
the watch.

## How it draws

At half resolution (184x224), like the other animated faces, 20 frames a
second, with only the rows that changed going to the panel (`fk_show`), and
the time and the date as masks at full resolution over it.

Rings and waves are drawn per pixel from three tables made once, 206 KB in
PSRAM: how far out each pixel is from the box round the time, where along
it, and how many screen pixels a step of that distance is there (the rings
are measured with the vertical squeezed, so they fill the tall screen; the
table puts the thickness right). Each frame every line gets a table of how
far it is pushed out at each point along it, and each pixel asks the lines
near it how far it is from them, through a profile of a solid core and a
faint glow. So a line of any shape costs the same. The rays are thick lines
(`face_draw.h`).

## Measured

In the simulator, with its synthetic voice for a microphone: 19-20 frames a
second; a frame changes 180-190 of the scene's 224 rows with rings, 120-170
with waves, 90-110 with rays (`FK_BENCH=1`); on the Mac a frame takes ~1 ms,
which says nothing about the board. Dimmed, the mean light of the screen
(linear): 0.0056 the time alone, 0.0065 with the still lines (Digital
dimmed: 0.008); lit, 0.03-0.05.

The microphone checked in the simulator, by the log: open as the face shows,
closed on dimming and open again on waking, closed 0.3 s after the launcher
comes up and open again on going home, closed under a notification and open
again 10 s after it went, and never opened with the player playing. The
portal's page, against `tools/portal_dev_server.py`: saving writes the file,
and the face, lit, takes it within 10 s.

**Still to measure on the watch:** `face_fps` and `face_busy` in
`/api/status` for each style, the internal heap beside them (the face keeps
everything in PSRAM: 206 KB of tables, the scene and the canvas), what the
open microphone costs the battery, and whether the sensitivities sit right
in a real room (they are a guess from the ES8311's figures in `aos_hal.h`).

`face_eco.so`: 18 KB, face ABI 1, 72 symbols.
