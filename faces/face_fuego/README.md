# Fire (`face.fuego`)

<img src="../../docs/img/face-fuego.png" width="200" align="right" alt="Fire">

The time, large, with the demoscene's fire licking up it. Every cell of heat
is the mean of the cells under it, a little cooler; how much cooler comes from
a map of smooth noise that scrolls up with the flames, which is what makes
tongues instead of a blur. The embers are two hidden rows under the screen,
and the digits burn too, so small flames lick up off them. **Tilting** the
watch leans the flames away from gravity.

**A tap** changes the flame: orange, the blue of gas, green (the preference
`fuego_color`). Dimmed: the time in grey and the embers along the bottom,
still and dark.

25 steps a second (`frame_ms` 40); the rows that change are sent, which is
most of them, all but the black above the flames.

It is one of three made the same way, with [Rain](../face_lluvia) and
[Plasma](../face_plasma): how they draw, what they keep in PSRAM, what the
simulator measured and what to measure on the watch are in
[Rain's README](../face_lluvia/README.md).
