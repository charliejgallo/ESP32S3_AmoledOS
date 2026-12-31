# Watchfaces from the card

Since v0.15.0 a watchface can come as a module of its own, a `.so` like the
apps, instead of being compiled into the firmware. The firmware's seven are
still there; the releases bring fifteen more (five in v0.15.0, four in
v0.16.0, six in v0.19.0), on the card or from the portal's Store
([STORE.md](STORE.md)), and anyone can add one without building the
firmware: [FACE-GUIDE.md](FACE-GUIDE.md) is how, starting from the template
in `faces/face_hello`.

| | | | | | |
|---|---|---|---|---|---|
| <img src="img/face-agua.png" width="120"> | <img src="img/face-kaleido.png" width="120"> | <img src="img/face-casa.png" width="120"> | <img src="img/face-arena.png" width="120"> | <img src="img/face-orbitas.png" width="120"> | <img src="img/face-picker.png" width="120"> |
| Water | Kaleidoscope | Home | Sand | Orbits | the picker |

| | | | |
|---|---|---|---|
| <img src="img/face-palabras.png" width="120"> | <img src="img/face-mascota.png" width="120"> | <img src="img/face-acuario.png" width="120"> | <img src="img/face-paisaje.png" width="120"> |
| Words | Pet | Aquarium | Landscape |

<img src="img/face-mascota-animales.png" width="760" alt="The six pets">

<img src="img/face-paisaje-climas.png" width="760" alt="The landscape in six weathers">

<img src="img/face-paisaje-lugares.png" width="760" alt="The landscape's city and beach, three weathers each">

## The faces from the card
<img src="img/face-foto-variantes.png" width="760" alt="The photo face: the time at the top, the middle and the bottom, and dimmed with and without the photo">

## The seventeen

| Face | What it shows | What it does |
| --- | --- | --- |
| **Water** (`face.agua`) | the battery, as the level of water in a glass | The surface stays level with the ground wherever the watch points, and lags behind on a spring, so a flick of the wrist makes it slosh. A shake raises bubbles, the charger a stream of them; a tap drops a ripple where the finger was. |
| **Kaleidoscope** (`face.kaleido`) | the time, at the centre of twelve mirrors | Tilting turns the tile of colour behind the mirrors; **a tap** makes the colours flow into a new palette; **a shake** of the wrist drops a new tile into the chamber. Dimmed, only a dark ring of glass is left. |
| **Home** (`face.casa`) | the time and four things from Home Assistant | A sensor shows its value and unit, a light or a switch whether it is on, and **a tap on it toggles it**. Asked every 30 s while the screen is lit, never while it is dimmed. Its page is `/face_casa`. |
| **Sand** (`face.arena`) | an hourglass with no glass | Every minute a handful of sand falls in from wherever "up" is; every ten minutes the colour changes, so the bands of the heap read the minutes. The sand piles on the digits and pours around them, and slides when you tilt the watch. On the hour it drains away. |
| **Orbits** (`face.orbitas`) | the time as a small solar system | The hour is a ringed planet, the minute a blue one, the second a comet with its tail. The stars behind are three layers at different depths: tilting the watch slides them against each other. |
| **Words** (`face.palabras`) | the time written out, in Spanish, English or German | A grid of 11x10 letters with the ones that spell the time lit ("SON LAS DIEZ MENOS CUARTO", "IT IS A QUARTER TO TEN", "ES IST VIERTEL VOR ZEHN"), rounded down to five minutes with the minutes left over as four dots. It follows the watch's language; **a tap** goes through the three. The letters fade when the phrase changes. |
| **Pet** (`face.mascota`) | a small animal under the time | Six animals (cat, dog, rabbit, bear, frog, penguin) in nine colours. It breathes, blinks, and leans with the watch; **stroke it** (a tap on it) and it is happy, tap beside it and it looks there, shake the watch and it is dizzy. It sleeps at night and when the battery is under 15 %, and eats while the watch charges. **A tap on the time** changes it: the left half the animal, the right half the colour. Its page is `/face_mascota`. |
| **Aquarium** (`face.acuario`) | seven fish behind the time | Each fish wanders on its own; seaweed sways and bubbles rise towards wherever "up" is. **A tap on the water** drops food and the fish come for it; **a tap on a fish** makes it dart away; a shake scatters them all. At night the water is dark and they swim slowly. |
| **Landscape** (`face.paisaje`) | a valley, a city or a beach under today's weather | The sky is the hour's, from the place's real sunrise and sunset, with the sun or the moon on its arc; clouds, rain, snow, fog and lightning are the weather's, and the wind moves the clouds. **The valley**: the wind bends the tree and cold whitens the hills. **The city**: windows and street lamps light as the day goes, the street shines when it rains, the chimney smokes when it is cold, snow stays on the roofs and the cars slow down on it. **The beach**: the sea takes the sky's colour, its edge runs further up the sand in a wind, the parasol is open only on a fine calm day and the sailing boat stays in when it rains. Under the time, the temperature and the day's range. **A tap on the time** goes to the next place; **a tap below it** shows tomorrow's weather for a few seconds. The place is also chosen at `<watch>.local/face_paisaje`. |
| **Moon** (`face.luna`) | today's Moon, the time, the rising and setting of the Sun and the Moon | The phase drawn large, its terminator curved, the lit side where your hemisphere sees it (south of the equator the Moon is upside down, a waxing one lit on the left). Under it the phase's name, the lit percentage, the days to the next new or full Moon, and today's risings and settings. All worked out on the watch from the clock and the Clima app's place (Buenos Aires without one), no network; within a minute of timeanddate.com ([its README](../faces/face_luna/README.md)). **A tap** shows the month's lunar calendar. Dimmed, only the Moon, faint, and the time. |
| **Gecko** (`face.gecko`) | the Gecko game's gecko on the glass, round the time | Rendered frames from Blender, turned in real time to where it walks, with its shadow offset under it. **Tilt the watch** and it walks or slides to the low edge and clings there; **a tap** lets a fly go, which it catches with its tongue and is happy; still, it breathes, blinks and licks its eye; at night it sleeps curled up. **A tap on the time** changes its skin (four), as does its page, `/face_gecko`. Dimmed, a faint silhouette and the time. Its 147 KB of frames ride inside the `.so` ([its README](../faces/face_gecko/README.md)). |
| **Photo** (`face.foto`) | a photo from the card behind the time | The photo fills the screen, cut round its centre. The time and the date go at the top, the middle or the bottom, with a dark halo round the digits and a soft dark veil behind them, so they read over any photo. It changes photo every hour, every day, every time the screen lights, or only with a tap, and **a tap** goes to the next one; or never, and then it keeps the one chosen on its page and a tap does nothing. Its page is `/face_foto`. |
| **Rain** (`face.lluvia`) | the time amid falling code | Columns of characters fall at their own speed with a pale head, and light up where they cross the digits, which are made of the same characters. **A tap** changes the colour: green, amber, cyan. Paced at 15 steps a second ([its README](../faces/face_lluvia/README.md)). |
| **Fire** (`face.fuego`) | the time with the demoscene's fire licking up round it | The flames rise from the bottom and burn round the digits, and lean when you tilt the watch. **A tap** changes the colour. 24 fps on the board ([its README](../faces/face_fuego/README.md)). |
| **Plasma** (`face.plasma`) | the time over a plasma of colours | Sine waves of colour whose rings and palette follow the tilt; **a tap** changes the palette. 19 fps on the board ([its README](../faces/face_plasma/README.md)). |
| **Echo** (`face.eco`) | the time with lines round it that move with the sound of the place | The microphone listens while the screen is lit and the face is in view; the lines answer the level and its bass and treble: **rings** round the time, where a sound travels outwards like an echo, **waves** above and below it, or **rays**, a spectrum all round it. A tap only wakes the watch: the style, the colours, the lines and the sensitivity are chosen on its page, `/face_eco` ([its README](../faces/face_eco/README.md)). |
| **Crono** (`face.crono`) | the time on a dress chronograph's dial, the running seconds at 9, the date at 6 | The dial on the whole screen, round or in the screen's own shape: a tachymeter bezel, applied faceted indices and dauphine hands that catch the light as they turn. **The chronograph works:** a push on the mark at the right edge at 2 starts and stops it, the one at 4 sets it to zero (only stopped); a tap anywhere else does nothing. Its seconds beat eight times a second; it keeps running under an app and across a restart. Six backgrounds (white, blue, green, red, orange, black), steel or gold, and the shape on its page, `/face_crono`; white uses three to four times the battery lit. Dimmed, the hour and minute hands in grey ([its README](../faces/face_crono/README.md)). |
| **Hands** (`face.agujas`) | the time written by 24 small round clocks, whose hands are the strokes of the digits | When the minute changes every hand turns at once, in a wave, all together, in a swirl or at random (the swirl on the hour), and the new time settles out of it. The clocks a digit does not use are dimmed and **hang with gravity**, swinging when the watch moves; **a shake** undoes the time, **a tap** writes the date (the day above, the month below). Colours, dials, the dance and a seconds' dot on its page, `/face_agujas`. Dimmed, only the grey strokes ([its README](../faces/face_agujas/README.md)). |
| **Ferrofluid** (`face.ferro`) | the time over a black, glossy drop of magnetic liquid | **Tilt the watch** and the drop slides and sags towards the ground, wobbling on a spring, with its highlights sliding over it. The microphone listens while the screen is lit and the face is in view, and the sound makes it **grow spikes** that beat with the level, the bass at the bottom and the treble at the top; still and silent it is a smooth drop and nothing is drawn. A tap only wakes the watch: the shine's colour, the shape (hedgehog, crown, or a drop whose edge ripples) and the sensitivity are on its page, `/face_ferro`. Dimmed, only the time ([its README](../faces/face_ferro/README.md)). |
| **Eyes** (`face.ojos`) | the time under two big eyes: human, cat, robot, cartoon or owl | They **look where the watch tilts**, and glance about when it is still; **a tap on them** makes them blink, a tap beside them and they look at the finger. Lifting the watch startles them; **a loud noise** (the microphone, while the screen is lit) makes them squint; under 20 % battery they are sleepy, now and then they yawn, and **at night they sleep** with Zs rising (a tap wakes them a while). The kind, the two colours and which gestures are on are chosen on its page, `/face_ojos`. Dimmed, two grey closed lines and the time ([its README](../faces/face_ojos/README.md)). |
| **Horizon** (`face.horizonte`) | the attitude indicator of a cockpit, the time in the middle | Sky and ground lean with the watch as the horizon of a cockpit does: turn it in your hand and the horizon stays level with the real one, tip it and it climbs or dives. **Analog**, the round instrument with a turn coordinator under it, or **glass cockpit**, a flight display with the pitch ladder, the bank arc and a heading tape; the turn indicator reads the gyroscope. Level is a reading angle (35 degrees by default); **a tap** levels it wherever it is held. Style, colours and the angle on its page, `/face_horizonte`. Dimmed, the time and the wings in grey ([its README](../faces/face_horizonte/README.md)). |
| **Seismograph** (`face.sismografo`) | the time over a strip of paper on which a pen writes how the watch moves | The accelerometer, with gravity taken out, moves a pen on a damped spring, so a step or a jolt of the wrist leaves a trace and a knock rings and dies away; the minute is stamped on the paper as it runs. Four papers (classic, electrocardiogram, a polygraph with a pen per axis, a black one for the night), any ink, the scale (±0.05 to ±1 g) and the speed on its page, `/face_sismografo`. **A swipe sideways** (or a tap) shows the whole day as a helicorder sheet, one line an hour, from the steps the firmware counts and what the face measured, kept in the NVS. Dimmed, the time in grey and one faint line ([its README](../faces/face_sismografo/README.md)). |
| **Creature** (`face.criatura`) | a small creature under the time that lives on the battery | Its energy is the battery's: charged it bounds about and hops, under a quarter it crawls and yawns, under a tenth it sleeps. **On the charger it eats**: lightning bolts drift down and it bites them; charged, it sits content. When the battery, the board or the chip run warm it sweats, hot it pants, and the line under it shows the temperature. **A tap on it** makes it happy, beside it and it goes there; tilting sends it downhill. Chispa (a spark), Pila (a battery on legs) or Oruga (a caterpillar), each showing the charge in its body; the creature, two colours and how early it sweats on its page, `/face_criatura`. Dimmed, it sleeps in grey ([its README](../faces/face_criatura/README.md)). |
| **Skeleton** (`face.esqueleto`) | a skeletonised mechanical watch with a one-minute flying tourbillon at 6 | Through the open dial the going train turns at its real ratios: the barrel (its mainspring showing), the centre wheel under the hands, the third wheel, and the tourbillon's cage, which goes round once a minute and is the seconds hand, stepping 0.75 degree at each of its 8 beats a second. In the cage the **balance swings at 4 Hz**, drawn as a camera would see it (sharp at the ends of its swing, blurred through the middle), the hairspring breathes, the pallet fork flips and the escape wheel steps 12 degrees a beat. Bridges with polished chamfers and Geneva stripes, perlage, rubies, blued screws. Four metals (steel, gold, rose gold, black) and five backgrounds on its page, `/face_esqueleto`; 12.5 frames a second, or 25. Dimmed, the hands in grey and the aperture as a faint ring ([its README](../faces/face_esqueleto/README.md)). |
| **Pendulum** (`face.pendulo`) | the time on a pendulum clock's dial, the pendulum swinging behind the glass of its door | The pendulum is worked out every frame with the accelerometer's gravity, so it **hangs towards the real ground**: turn the watch in your hand and the case turns round it. An escapement's push at the bottom keeps it beating at 14 degrees; **shake the watch** and it is thrown against the sides of the case and calms down over ten seconds; flat on the table it stops. **A tap on the door** pushes it. Antique wood, bronze or modern, the colours, the seconds hand and an optional tick-tock on the speaker on its page, `/face_pendulo`. Dimmed, black, the hands and the still pendulum in grey ([its README](../faces/face_pendulo/README.md)). |
| **Lava lamp** (`face.lava`) | the time in front of a lava lamp | Blobs of wax rise slowly from a pool, stretch, melt into each other and sink again behind the digits, as the low end warms them and the top cools them. **Tilt the watch** and the pool slides to the low side, the heat goes with it and the blobs climb the other way; **a tap on a blob** warms it and sends it up. The colours of the wax and the liquid (six classic pairs, or any two) and the speed on its page, `/face_lava`; 12 frames a second, 25 with "smoother". Dimmed, the wax still and dark on black and the time in grey ([its README](../faces/face_lava/README.md)). |
| **Zen garden** (`face.zen`) | the time amid raked sand and stones: a karesansui | The rake's rings go round each stone and round the time, lines, waves, circles or a chequerboard across the rest, lit by a grazing light. **Drag a finger** and a rake follows it, cutting new furrows that fade by themselves over the hours (1 h to a day) until the sand is clean; they are kept in the flash. A quick swipe is still the launcher or the control centre, a finger held still the picker. The sand (light, grey, dark), the pattern, up to five stones placed by touch and how long a furrow lasts on its page, `/face_zen`. Dimmed, the time in grey ([its README](../faces/face_zen/README.md)). |
| **Network radar** (`face.radar`) | the time at the centre of a sonar whose sweep shows the WiFi networks and the Bluetooth devices around as blips | A blip's distance from the centre is its signal (-35 dBm near the time, -90 at the rim) and its shape what it is: a diamond a network, a dot a phone, a square a computer, a triangle headphones, a ring a watch or a band, a small dot a tag, a small square a sensor; the angle is the address's hash, so a device keeps its place. A blip lights up as the line crosses it and dims over the turn; a new one appears when the line first reaches it, one no longer heard goes out as the line passes. **It scans only lit and in view**: once on waking, then every 1, 2, 5 or 10 minutes while lit, the WiFi (`aos_hal_net_scan_start`, in a task of the firmware's own; v0.23.0 or later) and then 6 s of passive Bluetooth at a quarter duty, never both at once, never turning a radio on, never dimmed; **a tap** looks again. Six colour sets or any three, WiFi, Bluetooth or both and the interval on its page, `/face_radar`; 12 frames a second, or 25. Dimmed, the last blips still in grey and the time ([its README](../faces/face_radar/README.md)). |
| **Step garden** (`face.jardin`) | a plant in a pot that grows with the day's steps, under the time | A seed at midnight sprouts with the first steps and adds height and leaves as you walk; at the goal (the watch's, from Activity, or one of its own) it flowers, past half again a second flower opens. Still for an hour (by default) in the day's hours it wilts a little, and a few steps bring it back; at night it sleeps under the Moon. At the day's end it goes on a **shelf of the last six days**, kept in the NVS; **a tap** on a pot shows that day's steps, on the plant today's against the goal. A sunflower, a bonsai or a cactus, its colours, the goal, the wilting, the night and a gentle sway (4 fps) on its page, `/face_jardin`. Dimmed, the time in grey and the plant a dim silhouette ([its README](../faces/face_jardin/README.md)). |
| **Notification orbit** (`face.avisos`) | the time as a sun, and every iPhone notification still on the watch's list a planet going round it | One planet an app, in the app's colour (WhatsApp green, Mail blue, Calendar red...), bigger the more it has, each notification after the first a moon of its own; the planets keep their place and **turn slowly**, the inner ones faster. **The phone's battery is a moon** on the outer track, lit as much as it is full, red under 20 %. With nothing waiting it is a quiet system: the sun, the stars and that moon. **A tap on a planet** says what it is (the app, how many, the latest title), on the moon the battery, on the sun how many there are; it only reads the list, reading and deleting are still the notification centre's. Solar system, neon or minimal, the sun's and the orbits' colours and one colour for every planet on its page, `/face_avisos`; 12 frames a second, 24 with "smoother". Dimmed, the time in grey and a dim dot for each planet ([its README](../faces/face_avisos/README.md)). |
| **Sky tonight** (`face.cielo`) | the real sky over the watch's place right now, with the time | 840 stars from the Yale Bright Star Catalogue with their brightness and colour, the constellations' lines and names, Mercury, Venus, Mars, Jupiter and Saturn, and the Moon lit from where the Sun is, each where it really is, worked out on the watch from the clock and the Clima app's place with no network (within 0.03 degree of JPL Horizons). The watch has no compass, so it takes you to face the equator; **the tilt is the view**: upright the horizon ahead, flat the zenith, lower an edge to look that way; **a tap on a half** turns 45 degrees that way, kept in the NVS. By day a blue sky with the Sun, at dusk the brightest stars first; the ground hides what is set and carries the cardinal points. Drawn at full resolution into one buffer in PSRAM, only when the view moves or the minute turns, at most 12 frames a second. Lines, names, planets, the colours (the stars' own, white, or all red for the dark) and the field (100 or 150 degrees) on its page, `/face_cielo`. Dimmed, the time in grey and the brightest stars as faint points ([its README](../faces/face_cielo/README.md)). |
| **World** (`face.mundo`) | a map of the world with the day and the night on it, the time above, two other cities' under it | The night is drawn where it really is: the Sun worked out from the clock with no network (the Moon face's code) and every pixel's Sun height, so the line curves with the season, with a soft twilight and the city lights coming on along it; a small sun where it is overhead, and **your city**, the Clima app's place, a ring at the map's centre (none without a place, and then centred on Greenwich). **The two other cities** are dots in their colours, and under the map their time and how far from yours ("+4 h", "tomorrow"): each carries its own POSIX TZ rule from the page, summer time included, and the watch's time zone is never touched. The coasts, the land's colours and the lights are Natural Earth's (public domain), 45 KB in the `.so`. Realistic, minimal (a grid of dots) or neon, the sea's, the land's, the lights' and your ring's colours, the centre and the cities (70 on a list, or any with its rule) on its page, `/face_mundo`. Redrawn once a minute, no frames. Dimmed, no map, the times in grey ([its README](../faces/face_mundo/README.md)). |
| **Touch glow** (`face.glow`) | the time alone on black, and neon traces wherever a finger touches or drags | **Touch or drag a finger** and a neon trace lights under it, a white-hot core in a soft halo, that fades by itself like a mark a UV lamp leaves on photoreactive paper: quickly at first, then lingering dim until only the time is left. A stroke that sets off sideways is the face's at once; one that sets off up or down waits 120 ms, so the launcher and the control centre still open with a quick swipe; a finger held still is the picker. The neon (green, cyan, blue, violet, magenta, red, orange, or a rainbow that turns with time), the width and how long a trace lasts (5 s to 5 min) on its page, `/face_glow`; up to 25 frames a second while something glows, nothing at all once it is black. Dimmed, the time in grey ([its README](../faces/face_glow/README.md)). |
| **Retro LCD** (`face.lcd`) | a liquid-crystal digital watch of the eighties, of its own design: the time in big seven-segment digits, the day and the date, alarm, chime, Bluetooth and battery indicators | A grey-green glass in a printed resin case (AMOLED-OS, WATER RESIST and its buttons' names; no third party's brand), the segments that are off faintly there as on a real LCD, the lit ones casting a small shadow. Four zones are its buttons: **a tap** anywhere is LIGHT, the glass lit an even blue-green for three seconds; **MODE** (bottom left) goes to the date and a stopwatch with hundredths, which keeps running in the other modes, under an app and across a restart; **START/STOP** (bottom right) runs it; **ADJUST** (top right) sets it to zero, and in the time mode turns on the hourly chime (one short beep on the hour, 7 to 22 h). Four glasses (classic, negative, amber, blue), 12 or 24 hours, the seconds and the case on its page, `/face_lcd`. It draws only what changed, the seconds' two digits a second. Dimmed, the hour and the minutes in grey segments on black ([its README](../faces/face_lcd/README.md)). |
| **Christmas** (`face.navidad`) | a Christmas tree with twinkling lights on a snowy night, the time above it and a small countdown to Christmas and then to New Year | The snow falls, swaying, and **piles up** on the ground, the branches and the presents: a grid at the scene's resolution, worked like Sand's. **Tilt the watch** and the snow slides to the low side; **shake it** and it flies up and falls again. Under the date, "4 days to Christmas", on the night of the 24th the hours and minutes to midnight, "Merry Christmas!" on the 25th, then the same to New Year. From 1 December to 6 January the tree, the rest of the year a winter night with a cabin and pines. The lights (coloured, warm, cold, red and gold), how much snow, the scene and the countdown on its page, `/face_navidad`; 10 frames a second, the lights 4, and only the rows that changed drawn again. Dimmed, the tree still and dark with its lights off and the time in grey ([its README](../faces/face_navidad/README.md)). |
| **Blocks** (`face.bloques`) | the time built of pieces of four squares | When the minute turns, the digits that change come apart, their blocks pushed softly out and falling away (to the low side when the watch is tilted a lot), and the new digit's pieces fall in from above one after another, turning and sliding into line, and lock into place with a short glow; the change ripples from the minute's units. Every digit has four ways of being built, worked out offline so each piece can drop straight into its place; **a tap** builds the whole time again another way. Between changes nothing moves and nothing is drawn. Neon, pastel, monochrome or retro, the speed and a small row of seconds on its page, `/face_bloques`; up to 25 frames a second for the three to five seconds of a change. Dimmed, the blocks still at under half their colour ([its README](../faces/face_bloques/README.md)). |
| **Infographic** (`face.info`) | the time with six complications round it: the weather, the watch's and the iPhone's batteries, the steps, the next alarm, the notifications, the Moon or the seconds | Four round gauges in the corners (an arc, an icon, the figure, a word in the arc's gap) and two wide places between them at the top and the bottom. The weather is Open-Meteo's for the Clima app's place, asked every half hour at most, lit and with the WiFi on, the last one kept in the NVS; the next alarm is the Alarms app's; the Moon is worked out on the watch (the Moon face's code). The calendar's events are not there: nothing lends them to a module. What goes in each place, one colour per kind or one for all, five backgrounds and a ring of sixty ticks that fill with the seconds on its page, `/face_info`. Nearly still: no frames, the figures read every 3 s, and only a place whose text, arc or icon changed is drawn. Dimmed, the time and the two middle places in grey ([its README](../faces/face_info/README.md)). |
| **Terminal** (`face.terminal`) | a console that types the time and the watch's state as commands | The output of `date` stays at the top, the time large in JetBrains Mono; below, a terminal of nine rows where every few seconds a command is **typed letter by letter** at `<watch>@amoledos:~$` and its output appears: `battery` (an ASCII bar, charging, volts, temperature), `steps` (against the goal), `uptime`, `weather` (Clima's place, from Open-Meteo, at most every 30 minutes and only lit), `notif` (how many, by app) and `date`. The rows scroll up, the cursor blinks. The phosphor (green, amber, white, blue), scan lines and glow, which commands and in what order, the prompt's name and 12 hours on its page, `/face_terminal`. Drawn only where a letter is typed or the cursor blinks. Dimmed, the prompt and the time ([its README](../faces/face_terminal/README.md)). |
| **Generative art** (`face.generativo`) | the time over figures that draw themselves and change as it goes | Five styles: **spirograph**, hypotrochoids and epitrochoids traced by a pen, the next starting over the old one as it fades; **Lissajous**, two sines whose frequencies come from the time (1, 2 or 3 across as the hours go round, that plus one plus the quarter of the hour down), turning slowly, its trail as long as the figure; **fractal**, a slow dive into the Mandelbrot set, each view computed a few rows a frame from the middle out; **tree**, a fractal tree that grows a level at a time and blossoms; **flow**, threads left by particles on a field of smooth noise. Or all five taking turns. Every 30 s to 10 min (and on **a tap**) the drawing dissolves and a new one starts, with other parameters and, if it changes by itself, another palette. The style, seven palettes or "changing by itself", the speed and how often it renews on its page, `/face_generativo`. Dimmed, the last drawing very faint and still, the time in grey ([its README](../faces/face_generativo/README.md)). |
| **Talking** (`face.hablada`) | the time very large, the hours above the minutes, with the day and the date, and said out loud at a tap | The first accessibility face. Each pair of digits about 140 px tall, white and cyan on black (Rubik Medium, in the `.so`). **A tap anywhere** says the time in the watch's language, as a person says it, with each language's rules: "Son las diez y cuarto", "Es la una y cinco", "It's a quarter past ten", "Es ist halb elf", "Il est midi et demi", "È l'una"; with 12 hours, the part of the day too ("de la tarde", "in the evening"); a second tap cuts it short. The voice (`aos_hal_say_lang()`, v0.25.0) is loaded ahead while the face is lit, so the tap is answered at once. **Without a voice** for the language (Portuguese has none, or the card has no `/tts`) it gives the time in tones as a minute repeater does, low for the hours, high for every five minutes, and a small line says the voice comes from the Store. The time by itself on every hour (not in do not disturb), the date after the time, 12 or 24 hours and four colour sets (normal, all yellow, all white, black on white) on its page, `/face_hablada`. Still: labels changed once a minute, no frames. Dimmed, the hours and the minutes in grey ([its README](../faces/face_hablada/README.md)). |
| **Football** (`face.futbol`) | a pitch seen from above, the time on the stadium's scoreboard: the hours the home side's goals, the minutes the visitors' ("10 - 25" at 10:25), the two shirts and the date | **A tap kicks the ball** away from the finger, harder the nearer; **tilting the watch rolls it**, against the grass, off the boards and the posts; level is however the watch is held when the screen lights, so it works on the wrist and in the hand. In a goal "¡GOL!" blinks on the scoreboard in the watch's language, the crowd roars on the speaker and, with a voice on the card (v0.25.0), the watch shouts it; then the ball goes back to the centre spot. The two shirts (two colours and a pattern each), the pitch by day or at night under floodlights, a keeper walking in each goal, the sound and the commentator on its page, `/face_futbol`. The pitch is drawn once into a buffer; a frame sends only the ball's, a keeper's or the scoreboard's rows, and with everything still nothing. Dimmed, the scoreboard alone in grey ([its README](../faces/face_futbol/README.md)). |
| **Departures** (`face.partidas`) | the departures board of an airport or a station, in split-flap letters | The time in four big flaps and, under it, four to six departures to other cities: the local time there (worked out from its POSIX TZ string with World's code, summer time included, without touching the watch's zone), the city, a made-up flight or train number and its status (on time, boarding, delayed: each city leaves on the hour there, every one, two or three hours), sorted by time. When something changes its letters turn flap by flap through their drum, two frames a flap, a line left to right, with a short click on the speaker. Yellow, white or green letters, airport or train station, the click and the cities on its page, `/face_partidas`. Still it draws nothing; turning, only the flaps that turn. Dimmed, the time alone in grey ([its README](../faces/face_partidas/README.md)). |
| **Turntable** (`face.tocadiscos`) | a record turning on a turntable seen from above, the time and the date on its label | **The tonearm is the minute hand**: the stylus runs from the record's edge to the run-out across the hour and glides back at the next. The record turns at 10 rpm while the watch's music plays (the label then shows the song's title, the arm follows its position and the 33's lamp is lit) and stops while it is paused; without music it turns at 4 rpm for 20 s after the screen lights or a touch, then coasts to a stop. **A tap on the label** pauses, plays on or plays the last song heard. **Drag a finger on the record** to scratch it: it stops under the finger and turns with it either way, and with the player stopped the speaker plays what the groove holds at the finger's speed, backwards too. Black, red translucent or picture-disc vinyl, a walnut, aluminium or matte black plinth, the arm on the song or the minutes and the sound on its page, `/face_tocadiscos`. Nothing is rotated as an image: every pixel of the platter knows its radius and angle, and turning is a lookup in a polar texture. Dimmed, two faint rings, the arm as a line and the time ([its README](../faces/face_tocadiscos/README.md)). |
| **Basketball** (`face.basquet`) | a hoop seen from the front, the ball on the court's floor, the time on the arena's scoreboard: the hours the home side's points, the minutes the visitors' ("HOME 10 - 25 AWAY"), the date | **A swipe up that starts on the ball shoots it**: the swipe's speed and length are the power, its slant the aim; elsewhere a swipe up is still the launcher. The ball flies in three dimensions through the camera's projection, spins, bounces off the backboard, the rim (a torus) and the floor, and rolls back; a tap dribbles it, tilting rolls it sideways before a throw. In a basket "¡CANASTA!" blinks on the scoreboard in the watch's language, the net swings, the crowd cheers and, with a voice on the card (v0.25.0), the watch calls it; baskets in a row are counted. The teams' colours, an arena with a parquet or a street court at dusk, the difficulty (the rim's size and distance, and how much the watch forgives), the sound and the commentator on its page, `/face_basquet`. The court is drawn once; a frame sends only the ball's, the net's or the scoreboard's rows, and with the ball resting nothing. Dimmed, the scoreboard alone in grey ([its README](../faces/face_basquet/README.md)). |
| **Canvas** (`face.lienzo`) | a face of your own, drawn in the browser: a background painted by hand or a photo, the time in digits or with hands, and the watch's figures where you want them | The editor is its page, `/face_lienzo`, made for a phone as much as for a computer: brushes, shapes, bucket, symmetry and layers; any font of the device, with outline and shadow, or **digits and hands drawn by you**; date, battery, steps, weather, alarm, phone, notifications, Moon and seconds as text, with an icon, in a ring or as a bar; undo, a dimmed preview, several designs saved. Kept in the flash: **it needs no card**. A tap can go to the next design |

### Home's list

What Home shows is its own list, written by its page in the portal
(`<watch>.local/face_casa`): up to four entities, each with an optional name.
With no list it shows the four sensors chosen for the Sensores app. The
address and the token are Remoto's, the same connection every Home Assistant
thing on the watch uses; the page can set them too. The lights, switches,
`input_boolean`, fans and automations toggle with a tap
(`homeassistant.toggle`); anything else is read only, and a tap asks for
fresh values.

The list is `face_casa.cfg` beside the face in the flash, in the Sensores
format (`light.lamp|Lamp;sensor.temp`), and the face reads it again every
30 s: a change from the page shows without touching the watch.

### The Pet's file, and the Landscape's

The Pet is `face_mascota.cfg` beside the face, `animal|colour|name`: the taps
on the time write it, and so does its page (`<watch>.local/face_mascota`),
which is where its name is set. The face reads it again when the screen
lights.

The Landscape's is `face_paisaje.cfg`, one number: 0 the valley, 1 the city,
2 the beach. The tap on the time writes it and so does its page; the face
reads it again when the screen lights. Where the forecast is for is not in
it: that is the place chosen in the
Clima app (the preferences `clima_lat` and `clima_lon`), and with none it is
a clear day by the watch's clock, with a line saying where to choose it. It
asks Open-Meteo for one small forecast (now, today and tomorrow, sunrise and
sunset; under 1 KB) when the one it has is older than half an hour, only with
the screen lit and the face on it, and keeps it in a file, so it comes up
with the last one known.

### The Photo's folder, and how it decodes

The photos are a folder of the card: `photos/esfera` unless the page chose
another, and the Photos app's folder while that one has none. JPEG, PNG and
BMP, up to 200 of them, in the order of their names or at random. Its page
(`<watch>.local/face_foto`) chooses the folder from the card's tree, shows
the photos with a preview of the face, shows one now on the watch or deletes
it, and uploads new ones: the browser turns each the way the camera's EXIF
says, lets you drag it to frame it, cuts it to 368x448 and sends it as a
JPEG of about 50 KB, so the watch decodes it 1:1.

The face decodes with what the firmware already lends a module: JPEG with
esp_new_jpeg (`jpeg_dec_*`, the decoder of Radio's covers), which shrinks a
big photo by 1/2, 1/4 or 1/8 as it decodes, so a camera's 12 MP fits; PNG,
BMP and any JPEG it refuses (a progressive one) with LVGL's decoders, drawn
once into a canvas of the photo's size as the Photos app does. A file over
3 MB, or a photo still over 2 MB decoded, is skipped for the next one. Then
a box filter cuts and shrinks it into the screen's 368x448, in PSRAM, with
the canvas beside it (330 KB each). Nothing moves, so it has no `frame()`:
a new photo redraws the screen, a new minute only the rows of the time.

Its settings are `face_foto.cfg` beside the face, `key=value` lines written
by the page (`carpeta`, `lugar`, `cambio`, `orden`, `legible`, `atenuada`,
`fecha`, and `ver=<name>|<stamp>` to show one photo now); the face reads it
again every 10 s while the screen is lit and when it lights. The photo on the
screen and the hour or day it was chosen in are preferences (`foto_cur`,
`foto_per`), so the face mounted again after an app shows the same one. With
"every time you look" the next photo is decoded as the screen dims, and is
there when the wrist comes up.

Dimmed it is the time in grey on black, or, if the page asks for it, with
the photo behind at 40/255 of its brightness. Measured in the simulator as
the mean light of the screen (linear, 0 to 1, four photos): lit 0.10-0.15;
dimmed with the time alone 0.009, about what the Digital face costs dimmed
(0.008); with the photo at 40, 0.011; at 64, 0.014-0.016. The time alone is
the default; the faint photo adds a quarter to it.

### Echo's file, and its microphone

<img src="img/face-eco-estilos.png" width="760" alt="Echo: rings, waves, rays, and dimmed with the still lines">

Echo's settings are `face_eco.cfg` beside the face, `key=value` lines written
by its page (`estilo`, `color1`, `color2`, `hora`, `lineas`, `grosor`,
`sensibilidad`, `fecha`, `atenuada`, `fluida`); the face reads it when it is made,
when the screen lights and every 10 s while it is lit. It keeps no
preference. It draws 12 frames a second (at 19 it drained the battery
lit at 40-60 %/h against Digital's 34-35), and 20 with `fluida=1`: the frame rate
is the face's description, which the host reads when it mounts the face, so
that key is read there and shows the next time it is mounted.

It is the first face that uses the microphone (`aos_hal_mic_open`, the
tuner's and the walkie's). It opens it only while the face is live and
nothing is over it, and closes it dimmed, off, under an app, the launcher or
the control centre (a timer of its own, alive only while it listens,
notices the last two, since the face gets neither frames nor refreshes
there). The microphone and the speaker are one codec, so it also stays
closed while the music plays (opening it would pause it), and stays deaf for
10 s after a toast or a notification covered it: the alarm rings with beeps
under its toast, and a beep is dropped while the microphone holds the codec.
What it cannot avoid: a notification's own beep, played the moment the
notification arrives, is lost if the face was listening then.

Dimmed it is the time in grey, or with the lines still and faint if the page
asks for it; mean light of the screen in the simulator (linear, as for the
Photo): 0.0056 the time alone, 0.0065 with the lines; lit, 0.03-0.05.

### Eyes' file, and what they sense

<img src="img/face-ojos-gestos.png" width="760" alt="Eyes: looking, startled, a loud noise, charging, low battery, a yawn, asleep, dimmed">

Eyes' settings are `face_ojos.cfg` beside the face, `key=value` lines written
by its page (`tipo`, `color1`, `color2`, one key per gesture: `mirar`,
`tocar`, `ruido`, `bateria`, `noche`, `azar`, `bostezo`, `sorpresa`; and
`sensibilidad`, `desde`, `hasta`, `fecha`); the face reads it when it is made,
when the screen lights and every 10 s while it is lit. It keeps no
preference. The microphone is opened as Echo opens it (lit, live, nothing over
it, no music playing, deaf 10 s after a toast), and also not while the eyes
sleep or with the gesture off. The eyes are drawn at the screen's resolution,
and only when their pose changes: still eyes draw nothing.

### The Creature's file, and what it reads

<img src="img/face-criatura-estados.png" width="760" alt="Creature: full, half, low, nearly flat, eating, charged, hot, dimmed">

The Creature's settings are `face_criatura.cfg` beside the face, `key=value`
lines written by its page (`criatura`, `color1`, `color2`, `calor`, `fecha`,
`bateria`); the face reads it when it is made, when the screen lights and
every 10 s while it is lit. It keeps no preference. The battery, the
charger's stage and the three temperatures (the battery's, the board's NTC,
the chip's sensor) are read every three seconds lit and once a minute
dimmed, never per frame. It draws as the Pet does, half resolution, only the
rows it changed, and paces its frames by what it is doing: 15 a second while
it moves or eats, 7.5 at rest, 5 tired, under 4 asleep.
### Skeleton's file, and how it turns

<img src="img/face-esqueleto-metales.png" width="760" alt="Skeleton: steel on black, gold on blue, rose gold on burgundy, black on smoked">

Skeleton's settings are `face_esqueleto.cfg` beside the face, `key=value`
lines written by its page: `metal` (`acero`, `oro`, `rosa`, `negro`), `fondo`
(`negro`, `azul`, `gris`, `verde`, `burdeos`) and `fluida` (`1` for 25
frames a second); the face reads it when it is made, when the screen lights
and every 10 s while it is lit. It keeps no preference: the movement runs off
the clock. The still movement is drawn once into layers in PSRAM; the slow
wheels are drawn again only in their own box when they step; everything in
the tourbillon's aperture turns about one point and is a polar texture
(rows are radii, columns angles), so a frame recomposes only the aperture's
120x120 box with lookups.

### Notification orbit's file, and what it reads

<img src="img/face-avisos-estilos.png" width="760" alt="Notification orbit: solar system, neon and minimal">

Notification orbit's settings are `face_avisos.cfg` beside the face,
`key=value` lines written by its page: `estilo` (`realista`, `neon`,
`minimal`), `sol` and `orbitas` (`#RRGGBB`, none for the style's own),
`planetas` (`app` or `uno`) and `uno` (`#RRGGBB`), `luna`, `fecha` and
`fluida` (`1` for 24 frames a second, counted from the next mount); the face
reads it when it is made, when the screen lights and every 10 s while it is
lit. It keeps no preference. It reads the notification centre's list
(`aos_hal_notif_count`, `aos_hal_notif_at`) and the phone's battery
(`aos_hal_bt_phone_battery`) once a second lit and once a minute dimmed, and
never takes a notification off the list. The stars, the sun and the orbits
are drawn once into a buffer in PSRAM; a frame redraws only the bodies that
moved half a scene pixel, in their old and new boxes, so a still system
draws nothing.

### Sky tonight's file, and where it looks

<img src="img/face-cielo-vistas.png" width="760" alt="Sky tonight: the eastern horizon, the zenith, turned north-east, and the wide field">

Sky tonight's settings are `face_cielo.cfg` beside the face, `key=value`
lines written by its page: `lineas`, `nombres`, `estrellas`, `planetas` (`1`
or `0`), `colores` (`reales`, `blancos`, `rojo`) and `campo` (`normal`,
`amplio`); the face reads it when it is made, when the screen lights and
every 10 s while it is lit. The way you face is a preference, `cielo_rumbo`
(degrees from north), written by the taps; with none it is the equator's.
The place is Clima's (`clima_lat`, `clima_lon`); without one the face asks
for it. The stars are the Yale Bright Star Catalogue (public domain) and the
figures and names d3-celestial's (BSD 3-Clause), embedded in the `.so`; the
face's README has where they come from and the licence.
### Touch glow's file

<img src="img/face-glow-desvanecido.png" width="760" alt="Touch glow: three strokes fading over 15 s">

Touch glow's settings are `face_glow.cfg` beside the face, `key=value` lines
written by its page: `color` (`verde`, `cian`, `azul`, `violeta`, `magenta`,
`rojo`, `naranja`, `arcoiris`), `grosor` (`fino`, `medio`, `grueso`) and
`desvanecido` (seconds: `5`, `15`, `30`, `60`, `120`, `300`); the face reads
it when it is made, when the screen lights and every 10 s while it is lit.
It keeps nothing else: what glows is cleared when the screen dims. The glow
is a phase per half-resolution cell on one afterglow curve, in PSRAM; the
fade walks only the rows' lit spans and shows only the rows that changed,
so a black screen draws nothing.

### Retro LCD's file

<img src="img/face-lcd-colores.png" width="760" alt="Retro LCD: the four glasses, by day and with the light">

Retro LCD's settings are `face_lcd.cfg` beside the face, `key=value` lines
written by its page: `color` (`clasico`, `negativo`, `ambar`, `azul`), `h24`
(`1`, `0`), `segundos` (`1`, `0`) and `bisel` (`1`, `0`: the printed case,
or the glass over the whole screen); the face reads it when it is made,
when the screen lights and every 10 s while it is lit. The mode, the chime
and the stopwatch are kept in the NVS (`lcd_mode`, `lcd_chime`, `lcd_st`).
The case, the glass and every segment's ghost are drawn once into a
background in PSRAM; a change copies the boxes of what changed back from it
and draws their lit segments, so a second is two small boxes.
### Blocks' file

Blocks' settings are `face_bloques.cfg` beside the face, `key=value` lines
written by its page: `paleta` (`neon`, `pastel`, `mono`, `retro`),
`velocidad` (`lenta`, `normal`, `rapida`) and `segundos` (`1` for a small
row of block digits under the date, changing once a second); the face reads
it when it is made, when the screen lights and every 10 s while it is lit.
It keeps nothing else. The pieces of every digit come from a table worked
out offline (`faces/face_bloques/tools/gen_tilings.py`).
### Infographic's file

<img src="img/face-info-variantes.png" width="760" alt="Infographic: live data, the Moon and the seconds in cyan on graphite, a storm in orange on night blue, dimmed">

Infographic's settings are `face_info.cfg` beside the face, `key=value`
lines written by its page: `s1` to `s6` (top left, top middle, top right,
then the bottom row: `clima`, `bateria`, `pasos`, `alarma`, `iphone`,
`avisos`, `luna`, `segundos`, `nada`), `color` (`multi`, one per kind, or
`cian`, `verde`, `naranja`, `rosa`, `violeta`, `blanco`), `fondo` (`negro`,
`grafito`, `azul`, `verde`, `burdeos`) and `anillo` (`segundos`, `nada`); the
face reads it when it is made, when the screen lights and every 10 s while
it is lit. The one preference is the last weather, `info_wx` (with the
place it is for). Everything is LVGL objects: arcs, labels, sixty short
lines, and a small ARGB canvas per icon that is drawn again only when its
icon, colour or level changes.
### Terminal's file, and what it reads

<img src="img/face-terminal-colores.png" width="760" alt="Terminal: green, amber, white and blue phosphor">

Terminal's settings are `face_terminal.cfg` beside the face, `key=value`
lines written by its page: `color` (`verde`, `ambar`, `blanco`, `azul`),
`barrido` and `brillo` (`1` or `0`: the scan lines and the glow), `h12`,
`comandos` (the commands typed, in order: `date`, `battery`, `steps`,
`uptime`, `weather`, `notif`) and `nombre` (the prompt's user, or a whole
`user@host`; empty for the watch's name); the face reads it when it is made,
when the screen lights and every 10 s while it is lit. Each command reads
its data when it runs, never by polling. The weather is the Clima app's
place asked of Open-Meteo, lit only and at most every 30 minutes, and the
last answer is kept in the preference `term_wx`. It has no buffer of its
own: one LVGL object drawn by hand, and only the row a letter was typed in,
the cursor's cell or the time's box is redrawn. The font, JetBrains Mono
(SIL OFL 1.1), rides in the `.so`.
### Generative art's file

<img src="img/face-generativo-estilos.png" width="760" alt="Generative art: spirograph, Lissajous, fractal, tree and flow">

Generative art's settings are `face_generativo.cfg` beside the face,
`key=value` lines written by its page: `estilo` (`alternar`, `espirografo`,
`lissajous`, `fractal`, `arbol`, `flujo`), `paleta` (`auto`, `arcoiris`,
`neon`, `aurora`, `fuego`, `oceano`, `pastel`, `oro`), `velocidad` (`lenta`,
`normal`, `rapida`) and `renovar` (seconds a drawing lasts: `30` to `600`);
the face reads it when it is made, when the screen lights and every 10 s while
it is lit. Without it the styles take turns, the palette changes by itself,
normal, a new drawing every minute. The style it is on when they take turns is
the preference `gen_turno` (NVS). The canvas is an ink level and a tone per
half-resolution cell, in PSRAM; strokes fade a band of rows a frame and only
the rows that changed are shown, so a still drawing costs nothing.

### Talking's file

<img src="img/face-hablada-variantes.png" width="760" alt="Talking: speaking with the speaker shown, 12 hours with PM, all yellow, inverted, Portuguese with the tones' notice, dimmed">

Talking's settings are `face_hablada.cfg` beside the face, `key=value` lines
written by its page: `h24` (`1`, or `0` for 12 hours with AM and PM and the
part of the day said), `hora` (`1`: the time said by itself on every hour,
not while do not disturb is on), `fecha` (`1`: the date said after the time)
and `color` (`normal`, `amarillo`, `blanco`, `invertido`); the face reads it
when it is made, when the screen lights and every 10 s while it is lit. It
keeps nothing in the NVS. The phrases are rules in `hablada_phrase.h`, not
catalogue strings, tested for every minute of the day in the five languages
by `faces/face_hablada/test/phrase_check.c`.
### Football's file

<img src="img/face-futbol-variantes.png" width="760" alt="Football: a goal, the night pitch with the keepers, other shirts, and dimmed">

Football's settings are `face_futbol.cfg` beside the face, `key=value` lines
written by its page: `local`, `local2`, `visita`, `visita2` (`#rrggbb`, each
shirt's two colours), `local_d` and `visita_d` (`liso`, `rayas`, `franja`,
`banda`, `mitades`), `cancha` (`dia`, `noche`), and `arquero`, `sonido` and
`relator` (`0` or `1`); the face reads it when it is made, when the screen
lights and every 10 s while it is lit. Without it, sky blue and white stripes
against red, by day, no keepers, sound and commentator on. Where the ball was
left is the preference `futbol_pos` (NVS), written when the face goes or the
screen dims. The pitch, the stands and the scoreboard are a full-resolution
buffer in PSRAM drawn once; the ball, the keepers and the nets are drawn over
a copy of the rectangles that changed.
### Departures' file

<img src="img/face-partidas-variantes.png" width="760" alt="Departures: white letters, green letters at a station, in German in July, and dimmed">

Departures' settings are `face_partidas.cfg` beside the face, `key=value`
lines written by its page: `estilo` (`amarillo`, `blanco`, `verde`), `modo`
(`aeropuerto`, `tren`), `sonido` (`1`, `0`) and `c1` to `c6`, the
destinations as `Name|POSIX TZ` (four to six; with fewer than four, its six
defaults fill it up); the face reads it when it is made, when the screen
lights and every 10 s while it is lit. It keeps nothing in the NVS. The
cities' time comes from `faces/face_mundo/main/mundo_tz.h`, which it
includes. The board is a canvas in PSRAM; the empty flaps and each glyph
are drawn once, a turning flap is its empty flap and two halves, and only
the rows of the flaps that turn are shown.
### Turntable's file, and how it turns

<img src="img/face-tocadiscos-musica.png" width="760" alt="Turntable with music: the title on the label and the arm on the song, paused, and a scratch">

Turntable's settings are `face_tocadiscos.cfg` beside the face, `key=value`
lines written by its page: `vinilo` (`negro`, `rojo`, `picture`), `plato`
(`madera`, `aluminio`, `negro`), `brazo` (`cancion`, `minutos`: with music the
arm follows the song or keeps to the minutes) and `sonido` (`1` or `0`, the
scratch's); the face reads it when it is made, when the screen lights and
every 10 s while it is lit. The music is `aos_hal_player_status()`, read five
times a second. The record is never rotated as an image: a table made when
the face is mounted gives every pixel of the platter its radius, its angle,
the light's sheen there and its coverage, and the record is a polar texture
of 204 half-pixel rows by 512 angles, so a turn is one lookup a pixel; the
middle of the label (the time) does not turn and is a small picture of its
own, the tonearm and its shadow a layer drawn again only when the arm moves.
Most of the platter looks the same at any turn, so only the pixels that do
change (the label's printed ring, the etching, the grooves in the sheen's
narrow core: about 18 000 of 80 000, all of the picture disc) are drawn
again, 8 times a second (the picture disc 4), and only their windows are
pushed; the strobe dots stand still, as under a strobe lamp. Without music
the record turns 20 s after the screen lights or a touch and then coasts to
a stop, and nothing is drawn; about 1.6 MB in PSRAM. The scratch's sound
opens the streaming speaker at 16 kHz only when the player is stopped (no
song playing or paused), and lets it go 1.5 s after the finger lifts.

### Basketball's file

<img src="img/face-basquet-variantes.png" width="760" alt="Basketball: the street court on hard, BASKET! and KORB! with other colours, and dimmed">

Basketball's settings are `face_basquet.cfg` beside the face, `key=value`
lines written by its page: `local` and `visita` (`#rrggbb`, the two teams'
colours), `cancha` (`interior`, `calle`), `dificultad` (`facil`, `normal`,
`dificil`), and `sonido` and `relator` (`0` or `1`); the face reads it when it
is made, when the screen lights and every 10 s while it is lit. Without it,
blue against red in the arena, on normal, sound and commentator on. The
baskets in a row are the preference `basquet_racha` (NVS), written when the
face goes or the screen dims. The swipe is the face's only when it lands on
the resting ball, and then the system's swipes are held off
(`aos_ui_block_gestures`) until the finger lifts. The court, the stands, the
backboard and the scoreboard are a full-resolution buffer in PSRAM drawn
once; the ball, the rim and the net are drawn over a copy of the rectangles
that changed.

### Canvas's files

<img src="img/face-lienzo-variantes.png" width="760" alt="Canvas: hands over a gradient, a drawing with symmetry, digits drawn by hand, a digital one with rings, and dimmed">

<img src="img/face-lienzo-gatito.png" width="180" alt="Canvas on the watch: a kitten and the time, both drawn by hand">

Canvas's designs are files beside the face, `lienzo_<n>.lnz`, written by its
page and described in `faces/face_lienzo/main/lz_format.h`; `lienzo_idx.json`
has their names and thumbnails, for the page only; and `face_lienzo.cfg` says
which one is on the screen (`diseno=<n>`), carries a stamp that changes with
every save (`sello`) and whether a tap goes to the next one (`tocar`, `0` or
`1`). The face reads it when it is made, when the screen lights and every 4 s
while it is lit. The browser draws the fonts, the hands and the icons, and
flattens everything still into one picture; the watch puts the pieces
together, each thing that changes an LVGL object that redraws only itself.

## Choosing one

As always: a long press on the clock opens the picker, and so does Settings >
Display > Watchface and the portal's `/ajustes`; new in v0.15.0, **a double
tap on the clock opens it too**. The picker itself is bigger: the arrows and
the confirm are 70 px tall, the name is large, "3 / 12" says where you are
instead of a dot per face, and **a swipe sideways** anywhere goes to the next
or the previous face (left and right, as pages go).

The Kaleidoscope first kept the long press for itself (hold for the colours),
and on the wrist getting out of it was a fight over the same gesture: no face
here takes the long press any more.

## Where they live: the card delivers, the flash keeps

```
card    /faces/face_agua.so       delivered here (the release's apps.zip, faces/)
        /faces/face_casa.html     a face's portal page, if it has one
flash   /spiffs/faces/face_agua.so    installed here, and run from here
        /spiffs/faces/faces.idx       what is installed: sizes, dates, ids, names
        /spiffs/faces/face_casa.cfg   a face's own settings
```

At every boot, **before the UI exists**, `aos_dynapp_faces_init()`
(`components/aos_dynapp/aos_dynapp.c`):

1. reads `faces.idx`, the one file that says what the flash has installed;
2. copies into the flash every `face_*.so` and `face_*.html` of the card's
   `/faces` that the index does not have, or has older (the card's date is
   kept on the copy, so the next boot sees them equal and copies nothing),
   and opens a copied face once to learn its id and name;
3. registers every installed face with the watchface host, by its id and its
   name, from the index.

The index is there because SPIFFS answers every `stat()` and every open by
walking its pages: asking the flash about each face cost the boot 0.6 s with
nothing to do; with the index it is 34 ms. Whatever changes the folder behind
its back (an upload or a delete through the portal of a face or a page, a face
removed; a face's settings file does not count) adds a line `*<file>` to it,
and the next boot looks at those files alone: 0.66 s with one of 46 changed
(2026-12-31). Up to v0.27.1 a change deleted
the index, and the boot opened every face again: ~0.5 s with a few, 8.3 s with
46 (2026-12-30). That whole walk is still there for a watch with no index, or
with one a power cut left short (its first line says how many files it has),
under a loading screen with a bar (`aos_splash.c`).
`components/aos_dynapp/test/faces_idx_test.sh` tries the index on the Mac. The
walk pauses after each file: the boot runs on CPU 0, and a walk of over 5 s
without a pause is a watchdog restart, with the index never written and every
boot the same. That was v0.15.0 to v0.27.0.

So the face chosen is in the registry when the clock is mounted, and it is
mounted **from the flash**: with the card out, unreadable or half-mounted,
the watch still comes up on it. A face whose file has gone falls back to the
first one that loads, without forgetting the preference: it comes back on
the boot that finds it again.

Only the face on the screen takes memory: its module is opened when it is
mounted and closed when another face takes its place.

- **Updating** a face: a newer `.so` on the card, and a restart. Or
  straight into the flash through the portal (`dir=faces`), which is what
  `tools/install_apps.sh` does; a copy uploaded that way is newer than the
  card's and is not undone at boot.
- **Removing** one: the portal's `/ajustes`, *Watchfaces from the card*,
  *Remove* (`POST /api/esferas/quitar id=face.x`). It goes out of the
  registry and its files out of the flash **and** the card's `/faces`, or the
  next boot would install it again; its settings file stays, so putting it
  back finds them. If it was the face on the wrist, the first face takes its
  place. The firmware's seven cannot be removed.
- The flash keeps 512 KB free whatever faces come: a face that would go
  under that is not installed, and the log says so. A face is 10 to 12 KB.
- The file name is `face_<something>.so`, under 24 characters: SPIFFS names
  are 32 bytes with the `/faces/` in front.

## Writing one

The step by step, with the traps, is [FACE-GUIDE.md](FACE-GUIDE.md); this is
the shape of it. A face is a folder in `faces/`, laid out like an app
(`faces/face_hello` is the template, and is not among the release's faces):

```
faces/face_x/
  CMakeLists.txt         project(face_x), the apps' common.cmake, project_so
  sdkconfig.defaults
  main/face_x.c          the face
  web/face_x.html        its portal page, optional
```

```bash
./tools/build_apps.sh face_x            # builds face_x.so, checks ABI and symbols
./tools/install_apps.sh <watch> face_x  # into the flash; restart the watch
cd sim && AOS_SIM_FACE=face.x ./build/amoledos_sim   # on the Mac, compiled in
```

The contract is `components/aos_ui/include/aos_watchface.h`. A face fills an
`aos_watchface_t` and exports it with `AOS_FACE_ENTRY(get_fn)`:

```c
static bool x_get(aos_watchface_t *face)
{
    face->id       = "face.x";       /* with a dot: it names its catalogue */
    face->name     = N_("Equis");
    face->create   = create;         /* build inside the 368x448 root */
    face->refresh  = refresh;        /* 5 times a second lit, once a minute dimmed */
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->frame    = frame;          /* optional: an animated face */
    face->frame_ms = 33;
    face->flags    = AOS_FACE_FLAG_TOUCH;   /* optional: it takes the finger */
    face->touch    = touch;
    return true;
}
AOS_FACE_ENTRY(x_get);
```

What the host gives a face, new in v0.15.0:

- **`frame(ctx, dt_ms)`**, every `frame_ms`, only while the face is what the
  screen shows, lit: not dimmed, not under an app, the launcher or the
  control centre. The host owns the timer and it does not exist while the
  screen is dimmed, so an animated face costs nothing with the screen off and
  does not wake light sleep. A frame with nothing to move should draw
  nothing.
- **`touch(ctx, what, x, y)`**: press, move, release, tap and long press. A tap
  arrives ~300 ms after the finger goes up, because a second tap there is the
  double tap that opens the picker. A face that returns `true` for the long
  press keeps it; `false` and the picker opens.
- **`aos_watchface_gravity(&x, &y, &z)`**: gravity in the screen's axes, in g
  (x to the right edge, y to the bottom edge, z into the glass). The board's
  own axes (measured on 2026-08-28: +ax is down, the right is -ay, face up is
  -az) are known in that one place.
- **`aos_watchface_live()`**: what `frame()` already knows, for a face that
  animates from its `refresh()`.
- **`aos_watchface_path()`**: where a module face's file is, so a face finds
  its own settings beside it (Home does).
- **`aos_watchface_can_blit()`**: whether nothing is drawn over the face, so
  it may push its pixels straight to the panel (`face_common.h` does).

A face's texts are marked like an app's (`_()` and `N_()`); `tools/gen_lang.py`
files its name in `_sistema.lang` (the picker and Settings draw it without
the face loaded) and the rest in `face.x.lang`, which the host loads while
the face is mounted.

**`destroy()` must leave nothing of the face behind**: timers, animations,
HTTP requests. The module is unloaded right after it, and a timer of the face
left running would call into code that is no longer there.

### Drawing fast: `faces/common/face_common.h`

The animated faces share one way of drawing, the one 2043 and Arkanos
measured on the board: the scene at half resolution (184x224), doubled by
hand into the canvas' 368x448 RGB565 buffer with 32-bit writes (letting LVGL
stretch it cost 129 ms a frame), and only the rectangle that changed
presented and invalidated. The time and the date are masks at full
resolution, rendered once when they change and blended over the scene in the
same pass, so the digits stay sharp while the water moves behind them; a soft
dark halo makes them readable over a bright scene.

When nothing is drawn over the face, the frames go straight to the panel
(`aos_hal_display_blit`) instead of through LVGL, a strip of 20 rows at a
time, and the canvas is brought up to date just before LVGL next draws it. Water and Orbits render the whole
scene and compare it row by row with what is on the screen; Sand redraws only
the cells that changed; the Kaleidoscope changes every pixel every frame, so
it asks for 20 fps instead of 30. The first three stop drawing when nothing
moves.

The faces that draw a scene (the Pet, the Aquarium, the Landscape) add
`faces/common/face_draw.h`: soft-edged ellipses, thick lines and triangles
into the same half-resolution buffer, and `fd_show()`, which presents only
the rows that differ from what is on the screen. The Pet is a figure made of
a dozen of those shapes drawn every frame from a pose, not a sprite: that is
what lets it squash, lean and blink. Words draws its 110 letters into one
canvas and only the ones that change again; it was once written with an LVGL
object per letter, and taken out of the firmware for the RAM that cost.

## What is verified, and what is not yet

On the board (a v2, the home watch; 2026-11-01, and 2026-11-10 for the four
later faces and the frame rates):

- **The picker**, by hand: the long press and the double tap, the arrows and
  the swipe sideways, on every face and the Kaleidoscope's too.

- **Installing from the card**: the five faces and Home's page copied into
  the flash at the first boot (~0.45 s a file: SPIFFS writes slowly), and
  registered. A newer `.so` on the card replaced the flash's at the next
  boot; one uploaded to the flash through the portal (`install_apps.sh`) was
  newer than the card's and was left alone, as it should.
- **What it costs a boot**: 34 ms with nothing to copy (from the index);
  ~0.5 s, with the few faces of then, the one boot after the folder changed
  through the portal (up to v0.27.1, which walked it all again); ~0.45 s per file copied from the card. Before
  the index it was 0.6 s every boot: a `.desc` and a `stat()` per face, and
  SPIFFS answers each slowly.
- **Frame rates**, watch on the table, screen lit, from `/api/status`
  (`face_fps`, and `face_busy`: the share of the time spent in `frame()`):

  | Face | asks for | gets | busy |
  | --- | --- | --- | --- |
  | Water, still | 30 | 29 | 3 % (reading the IMU) |
  | Sand, settled | 30 | 28-29 | 0 % |
  | Words | 20 | 19 | 0 % |
  | Pet, sitting | 20 | 19 | 16 % |
  | Landscape, a cloudy night: valley, city | 20 | 19 | 18 % |
  | Landscape, a cloudy night: beach | 20 | 19-20 | 19-23 % |
  | Orbits | 25 | 24 | 22 % |
  | Aquarium | 22 | 21 | 65 % |
  | Kaleidoscope | 20 | 19 | 85 % |

  How the Kaleidoscope, which changes every pixel every frame, got there:
  9-10 fps through LVGL (a full-screen canvas costs ~95 ms there); 15-16
  with the whole frame built in a second buffer and pushed
  (`aos_hal_display_blit`); 19 with the frame made a strip of 20 rows at a
  time, in two small buffers, each made while the other is on its way to the
  panel. The strips were first in internal RAM (so the SPI could send them
  without a copy) and cost 29 KB of it while a face was up; in PSRAM, where
  everything else a face keeps is, the frame rate is the same and the
  internal heap stays at 142-157 KB (157 with a face that does not animate).

  What the first measurements taught, each fixed: the Pet spent 74 % of the
  time drawing an animal that was sitting still, and the Landscape 94 % on a
  cloudy night; both now draw seven or eight times a second unless something
  is happening. The Water fell to 14 fps with the charger's stream of
  bubbles: every pixel was asking the wave for its height, and now only the
  ones near the surface do (not measured again with the water moving: the
  watch had stopped charging).
- **The four later faces** (Words, Pet, Aquarium, Landscape): installed
  through the portal, on the firmware of v0.15.0's table; Words in the
  watch's English, the Pet with its bowl while the watch charged, the
  Aquarium in its night, and the Landscape with the real forecast of the
  Clima app's place (22 degrees and cloudy, at night, the window lit). Their
  taps by hand on the wrist: stroking the Pet, feeding the fish, tomorrow's
  weather, the language of Words.
- **Removing** from the portal: a face out of the registry, the flash and
  the card, the firmware's refused, and the face on the wrist replaced by
  Digital at once, with no restart.
- In the simulator as well: the dimmed modes, tilting with the mouse,
  English and German (a language change now rebuilds the face), and Home
  against `fake_ha.py`: values, a light toggled by a tap and asked again,
  its page saving the list.

Home against a real Home Assistant (2026-11-10, v0.16.0): two lights, a
panel and a temperature sensor, configured from its page.

Not tried yet: a boot with the card out (the face comes from the flash, so it
should not notice), and the Water's frame rate while it moves since its last
change (it was 14 fps before it).
