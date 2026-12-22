# Glossary: Italian (`it`)

How AmoledOS is translated into Italian, so one thing never gets two names.
The Spanish string is the catalog key; English (`lang/en`) is the reference
for meaning and German (`lang/de`) for "a longer text that still fits".
Anything not listed here is translated the way an iPhone or an Apple Watch
would say it in Italian.

Adapted from P4OS's `lang/GLOSSARY-it.md`: most of the catalogs come from
P4OS (`tools/import_p4os_lang.py`), so its choices hold here too.

> **Not reviewed by native speakers.** A model made this translation with
> this glossary and it may have mistakes. If you find one, please report it
> as an issue on AmoledOS's GitHub.

## Tone

- **Tu**, as usual in Italian software: "Tocca Salva", "Collega il cavo",
  "Scegli una rete". Never *Lei*.
- **Short.** The screen is 368 px wide: one-word buttons ("Salva",
  "Annulla"), labels without articles, errors as "Impossibile…" or straight
  to the point ("Nessuna microSD"). If Spanish cuts with a colon, so does
  Italian. If it does not fit, rephrase; do not invent abbreviations.
- **Capitals as in Spanish:** only the first word ("Portale web", "Data e
  ora"). What the original writes in CAPITALS stays in capitals; a final
  accented vowel keeps its accent (È, PIÙ), never an apostrophe (E').
- Numbers: what the code prints (`%d`, `%.1f`) is untouched; numbers written
  in the text take a decimal comma, except technical values (IPs, versions).

## Terms

| Spanish | English | **Italian** | note |
|---|---|---|---|
| reloj (the device) | watch | **orologio** | "l'orologio" |
| Reloj (the clock app) | Clock | **Orologio** | |
| esfera | watch face | **quadrante** | "il quadrante", "Quadranti" in menus |
| tarjeta (microSD) | card | **microSD** | "la microSD", "sulla microSD"; never "scheda" alone |
| portal (web) | (web) portal | **portale (web)** | "il portale" |
| Tienda | Store | **Store** | app name, as in German |
| Ajustes | Settings | **Impostazioni** | as in iOS |
| inicio / pantalla de inicio | home / home screen | **Home / schermata Home** | |
| pantalla | screen / display | **schermo** | |
| siempre encendido | always on | **sempre acceso** | |
| tocar / tocá | tap | **toccare / tocca** | "Tocca Salva" |
| mantener apretado | hold | **tenere premuto** | |
| deslizar | swipe | **scorrere / scorri** | |
| inclinar | tilt | **inclinare / inclina** | |
| botón (físico) | button | **tasto** | |
| computadora | computer | **computer** | |
| teléfono | phone | **telefono** | |
| red / redes | network(s) | **rete / reti** | |
| Wi-Fi | Wi-Fi | **Wi-Fi** | |
| emparejar | pair | **abbinare** | "abbinato" |
| notificación | notification | **notifica** | plural "notifiche" |
| actualizar / actualización | update | **aggiornare / aggiornamento** | button: "Aggiorna" |
| Obtener (Tienda) | Get | **Ottieni** | |
| instalar / desinstalar | install / uninstall | **installare / disinstallare** | |
| archivo / carpeta | file / folder | **file / cartella** | |
| captura (de pantalla) | screenshot | **screenshot** | |
| contraseña | password | **password** | |
| reiniciar | restart | **riavviare** | |
| registro (log) | log | **log** | |
| batería / carga | battery / charge | **batteria / carica** | |
| pasos | steps | **passi** | |
| app / apps | app / apps | **app / app** | "l'app", invariable |
| partida | game (a round) | **partita** | |
| récord | best / high score | **record** | |
| nivel | level | **livello** | |

Day abbreviations (context `dia`): DOM LUN MAR MER GIO VEN SAB.
Initials (context `lun`…`dom`): L M M G V S D.
Months (context `mes`): GEN FEB MAR APR MAG GIU LUG AGO SET OTT NOV DIC.

## App and watch face names

Names that English leaves alone (proper names, brands, acronyms) stay as
they are: Pato goma, Truco, Generala, Mila, Chatarra, Claudito, Claude Jump,
ARKANOS, 2043, Doom, Flappy, Monster Hop, Neon Snakes, Pixel Art, Pomodoro,
Blackjack, Golf, Simon, Turbo, Pong, Lua, Python, BLE, QR, NES, Game Boy,
Walkie, Vitral, Lumbre, Plasma, Touch glow.

The full list, as the home screen shows it, is in the table at the end of
this file (generated from `_sistema.lang`).

## Characters

- Latin-1 (à è é ì ò ù), plus the symbols the original already has (… • →
  ° µ, the system's glyphs).
- Straight apostrophe `'` ("l'app", "un'ora") and straight quotes `"`, not
  the typographic ones.
- 2043, ARKANOS, Claudito and Chatarra draw with their own ASCII-only font:
  in their catalogs, **no accents** ("citta", "e" for "è") and as long as
  the original.

## Name table

The names of the apps and watch faces in `_sistema.lang`, as the home
screen and the watch face picker show them. Their own catalogs and portal
pages use the same names.

| Spanish | English | **Italian** |
|---|---|---|
| 2043 | 2043 | 2043 |
| Actividad | Activity | Attività |
| Acuario | Aquarium | Acquario |
| Afinador | Tuner | Accordatore |
| Agua | Water | Acqua |
| Ajustes | Settings | Impostazioni |
| Alarmas | Alarms | Sveglie |
| Arena | Sand | Sabbia |
| ARKANOS | ARKANOS | ARKANOS |
| Arte generativo | Generative art | Arte generativa |
| Asteroides | Asteroids | Asteroidi |
| Atasco | Traffic Jam | Ingorgo |
| Blackjack | Blackjack | Blackjack |
| BLE | BLE | BLE |
| Bloques | Blocks | Blocchi |
| Bolos | Bowling | Bowling |
| Burbujas | Bubbles | Bolle |
| Buscaminas | Minesweeper | Campo minato |
| Calculadora | Calculator | Calcolatrice |
| Caleidoscopio | Kaleidoscope | Caleidoscopio |
| Calendario | Calendar | Calendario |
| Casa | Home | Casa |
| Caños | Pipes | Tubi |
| Chatarra | Chatarra | Chatarra |
| Cielo de hoy | Sky tonight | Cielo stasera |
| Claude Jump | Claude Jump | Claude Jump |
| Claudito | Claudito | Claudito |
| Clima | Weather | Meteo |
| Control BT | BT Control | Controllo BT |
| Control PC | PC Control | Controllo PC |
| Conversor | Converter | Convertitore |
| Cotizaciones | Currencies | Valute |
| Criatura | Creature | Creatura |
| Criaturas | Creatures | Creature |
| Cronometro | Stopwatch | Cronometro |
| Cámaras | Cameras | Telecamere |
| Dados | Dice | Dadi |
| Doom | Doom | Doom |
| Eco | Echo | Eco |
| Enlace | Link | Link |
| Escaner | Scanner | Scanner |
| Espectros | Specters | Spettri |
| Esqueleto | Skeleton | Scheletro |
| Ferrofluido | Ferrofluid | Ferrofluido |
| Flappy | Flappy | Flappy |
| Flipper | Pinball | Flipper |
| Foto | Photo | Foto |
| Fotos | Photos | Foto |
| Fuego | Fire | Fuoco |
| Game Boy | Game Boy | Game Boy |
| Gemas | Gems | Gemme |
| Generala | Generala | Generala |
| Golf | Golf | Golf |
| Grabadora | Recorder | Registratore |
| Hola | Hello | Ciao |
| Horizonte | Horizon | Orizzonte |
| Hábitos | Habits | Abitudini |
| Jardín de pasos | Step garden | Giardino dei passi |
| Jardín zen | Zen garden | Giardino zen |
| Laberinto | Maze | Labirinto |
| LCD retro | Retro LCD | LCD retrò |
| Linterna | Flashlight | Torcia |
| Lluvia | Rain | Pioggia |
| Lua | Lua | Lua |
| Luna | Moon | Luna |
| Lámpara de lava | Lava lamp | Lampada lava |
| Mapas | Maps | Mappe |
| Marcador | Scorekeeper | Segnapunti |
| Marejada | Marejada | Marejada |
| Mascota | Pet | Cucciolo |
| Mate en dos | Mate in two | Matto in due |
| Metrónomo | Metronome | Metronomo |
| Mila | Mila | Mila |
| Monster Hop | Monster Hop | Monster Hop |
| Mundo | World | Mondo |
| Musica | Music | Musica |
| Neon Snakes | Neon Snakes | Neon Snakes |
| NES | NES | NES |
| Nivel | Level | Livella |
| Notas | Notes | Note |
| Notificaciones | Notifications | Notifiche |
| Ojos | Eyes | Occhi |
| Paisaje | Landscape | Paesaggio |
| Palabra | Word | Parola |
| Palabras | Words | Parole |
| Pato goma | Pato goma | Pato goma |
| Pixel Art | Pixel Art | Pixel Art |
| Plasma | Plasma | Plasma |
| Pomodoro | Pomodoro | Pomodoro |
| Pong | Pong | Pong |
| Péndulo | Pendulum | Pendolo |
| Radar | Radar | Radar |
| Radar de redes | Network radar | Radar di rete |
| Radio | Radio | Radio |
| Reloj mundial | World Clock | Ora mondiale |
| Remoto | Remote | Telecomando |
| Respirar | Breathe | Respira |
| Sensores | Sensors | Sensori |
| Simon | Simon | Simon |
| Sismógrafo | Seismograph | Sismografo |
| Solitario | Solitaire | Solitario |
| Sorteos | Draws | Sorteggi |
| Tablero | Board games | Giochi da tavolo |
| Temporizador | Timer | Timer |
| Tocadiscos | Turntable | Giradischi |
| Topos | Whack-a-Mole | Talpe |
| Touch glow | Touch glow | Touch glow |
| Truco | Truco | Truco |
| Turbo | Turbo | Turbo |
| Vida | Life | Vita |
| Video | Video | Video |
| Visor 3D | 3D Viewer | Visore 3D |
| Vitral | Vitral | Vitral |
| Vuelos | Flights | Voli |
| Walkie | Walkie | Walkie |
| Órbita de notificaciones | Notification orbit | Orbita notifiche |
| Órbitas | Orbits | Orbite |
