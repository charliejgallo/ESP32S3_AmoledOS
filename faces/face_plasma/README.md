# Plasma (`face.plasma`)

<img src="../../docs/img/face-plasma.png" width="200" align="right" alt="Plasma">

The time, large, over colours that ripple: four sines (across, down, along the
diagonal, and in rings round a centre) summed into a palette that goes round,
so it turns without a seam. **Tilting** the watch moves the centre of the
rings and turns the colours; by itself the centre wanders and the colours
turn slowly.

**A tap** changes the palette: neon, ocean, lava (the preference
`plasma_paleta`). Dimmed: the time in grey and a thin band of still plasma
low on the screen.

Per pixel it is four table reads and an add. The rings come from a table of
distances twice the size of the scene (165 KB, PSRAM), read at an offset, so
moving their centre costs nothing. Every pixel changes every frame, so it is
drawn straight into the scene and presented whole, 20 times a second
(`frame_ms` 50), as the Kaleidoscope is.

It is one of three made the same way, with [Rain](../face_lluvia) and
[Fire](../face_fuego): how they draw, what the simulator measured and what to
measure on the watch are in [Rain's README](../face_lluvia/README.md).
