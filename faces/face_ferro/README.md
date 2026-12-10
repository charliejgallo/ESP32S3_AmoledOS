# Ferrofluid (`face.ferro`)

<img src="../../docs/img/face-ferro.png" width="200" align="right" alt="Ferrofluid">

A drop of magnetic liquid, black and glossy, behind the time. It slides
towards wherever "down" is when you tilt the watch and sags into a teardrop
that way, lagging behind on a spring, so a turn of the wrist makes it wobble;
the light it reflects stays where the room's is, so the highlights slide over
it as the watch moves. The sound of the place makes it grow spikes, the way
ferrofluid does over a magnet: each one beats with the level and with its own
band of the sound, the bass at the bottom and the treble at the top. Silent
and still it is a smooth drop, and nothing is drawn.

A tap only wakes the watch; the colour of the shine, the shape and the
sensitivity are chosen on its page in the portal, `<watch>.local/face_ferro`.

<img src="../../docs/img/face-ferro-formas.png" width="760" alt="In silence, and the three shapes with sound: hedgehog, crown and drop">

## The three shapes

- **Hedgehog** (`erizo`, the default): eighteen thin spikes all round.
- **Crown** (`corona`): ten big ones.
- **Drop** (`gota`): no spikes; with sound its edge ripples in lobes, big
  ones for the bass, small ones for the treble, and they turn faster the
  louder it is.

In every shape the spikes rise quickly and sink slowly, each with a flicker
of its own; in silence they sink back into the drop.

<img src="../../docs/img/face-ferro-variantes.png" width="760" alt="Held upright in the hand, tilted sideways, the drop in silver, and dimmed">

Upright in the hand (a pocket watch, a wrist turned to read it) the drop sits
a little low and hangs into a teardrop; flat on a table it sits round in the
middle. Dimmed it is only the time, grey with a hint of the shine's colour:
no drop, no microphone, no frames.

## Its page

<img src="../../docs/img/face-ferro-pagina.png" width="560" alt="Its page in the portal">

The colour of the shine (seven, or any), the shape, the sensitivity, whether
the date shows, and "more fluid". The preview draws the face as the watch
does, in the same way, with an invented sound and the watch swaying in a
hand ("Still" stops it, "In silence" mutes it).

It writes `face_ferro.cfg` beside the face in the flash, `key=value` lines:
`brillo` (`#RRGGBB`), `forma` (`erizo`, `corona`, `gota`), `sensibilidad`
(`baja`, `media`, `alta`), `fecha` (`1`, `0`), `fluida` (`0`, `1`). The face
reads it when it is made, when the screen lights, and every 10 s while it is
lit. It keeps nothing else: no preference, no file on the card.

## The microphone

Everything is Eco's ([its README](../face_eco/README.md)): open only while the
face is what the screen shows, lit, with nothing over it; closed dimmed, off,
under an app, the launcher or the control centre (a timer of its own, only
while it is open, notices those); deaf 10 s after a toast or a notification
(the alarm rings with beeps the codec drops while the microphone holds it);
never opened while the music player or the streaming speaker plays. The same
hearing too: the RMS of what each frame drains, mapped to 0..1 by the
sensitivity (-50, -60 or -68 dBFS for 0, 40 dB more for 1), and 16 bands from
a 256-sample FFT, 125 Hz to 8 kHz. Each spike takes the band of where it is
round the drop.

## How it draws, cheaply

At half resolution (184x224), like the other animated faces, 12 frames a
second (20 with "more fluid"), straight into the scene; the time and the date
are masks at full resolution over it (`face_clock.h`).

- **The drop is a shape in polar coordinates** round its centre: its body's
  radius at 512 angles (the sag), and the spikes on top of it. Each frame
  works out those 512 radii, and with them what each angle's slope does with
  the two lights (a white one up and to the left of the room, one of the
  shine's colour from the other side). That is all the trigonometry there is.
- **A pixel is a lookup and a few multiplications.** A table made once, 43 KB
  in PSRAM, gives every pixel of a quarter of the scene its distance and angle
  from a centre at a pixel corner (the other three quarters are its mirror),
  so no `sqrtf` and no `atan2f` per pixel. The body is a flat dome, shaded
  from small tables by how far out the pixel is; a spike is a ridge, shaded by
  how far up it and across it, with a streak of light down the side the light
  comes from. The edge is antialiased across it, not along the radius, so the
  spikes' steep flanks are smooth too.
- **Only what changed is drawn.** The rows the drop is in now and the ones it
  was in last frame are drawn and presented, nothing else (the panel takes
  whole rows). A frame whose shape, place and light are the same as the last
  one's (a signature of the 512 radii, the centre and the light) draws
  nothing. The tilt goes through a dead band, the drop's place sticks for
  half a pixel, and the springs are stopped exactly when they settle, so a
  watch lying still in a quiet room draws no frames at all.

Its frame rate is the face's description, which the host reads when it mounts
the face: "more fluid" (`fluida=1`) is read there, as in Eco, and shows the
next time the face is mounted (back from an app, or chosen again).

For screenshots of a state without waiting for it, the simulator takes
`FERRO_FIXED="level,gx,gy"`: that sound and that tilt, every frame.

## Measured

### In the simulator

With its synthetic voice for a microphone: 12 frames a second, 55-62 % of
the scene's rows presented a frame with the hedgehog (the drop is about 130
rows tall with its spikes); still and silent, no frame drawn in 5 s. The
microphone, by the log: open as the face shows, closed on dimming and open
again on waking, closed under the picker. The portal's page, against
`tools/portal_dev_server.py`: saving writes the file, and the face, lit,
takes it within 10 s.

**To measure on the watch** (the simulator's times say nothing about the
board): `face_fps` and `face_busy` (`/api/status`) for each shape, with sound
and in silence, and at 20 fps with "more fluid"; the internal heap beside
them (everything is in PSRAM: the 43 KB table, the scene and the canvas);
what the open microphone costs the battery; whether the sensitivities sit
right in a real room; and whether a watch lying still really draws nothing
(the IMU's noise against the dead band).

`face_ferro.so`: 20 KB, face ABI 1, 73 symbols.

## For the general README

The paragraph, after Crono's (the version is the release's):

**v0.2x.0: Ferrofluid, a magnetic drop.** A black, glossy drop behind the
time. Tilt the watch and it slides and sags towards the ground, wobbling on a
spring, with its highlights sliding over it; the sound of the room makes it
grow spikes that beat, the bass at the bottom and the treble at the top.
Hedgehog, crown or a drop whose edge ripples, and the colour of its shine, on
its page in the portal. Still and silent it draws nothing; the microphone is
closed whenever the screen is dimmed or off. (Measured on the board: to fill
in, frames a second and `face_busy`.)

The table under it:

| | |
|---|---|
| <img src="docs/img/face-ferro.png" width="110"> | <img src="docs/img/face-ferro-formas.png" width="420" alt="Ferrofluid in silence, and its three shapes with sound: hedgehog, crown and drop"> |
| [ferrofluid](faces/face_ferro/README.md) | in silence; hedgehog, crown and drop |
