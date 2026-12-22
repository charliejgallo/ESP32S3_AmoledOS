# Glossary: French (`fr`)

How AmoledOS is translated into French, so one thing never gets two names.
The Spanish string is the catalog key; English (`lang/en`) is the reference
for meaning and German (`lang/de`) for "a longer text that still fits".
Anything not listed here is translated the way an iPhone or an Apple Watch
would say it in French, but with *tu*.

Adapted from P4OS's `lang/GLOSSARY-fr.md`: most of the catalogs come from
P4OS (`tools/import_p4os_lang.py`), so its choices hold here too.

> **Not reviewed by native speakers.** A model made this translation with
> this glossary and it may have mistakes. If you find one, please report it
> as an issue on AmoledOS's GitHub.

## Tone

- **Tu**, as usual in hobby software: "Touche Enregistrer", "Branche le
  câble", "Choisis un réseau". Never *vous*.
- **Short.** The screen is 368 px wide and French runs long: one-word
  buttons ("OK", "Fermer", "Annuler"), labels without articles, errors as
  "Impossible de…" or straight to the point ("Pas de carte SD"). If it does
  not fit, rephrase; do not invent abbreviations.
- **Capitals as in Spanish:** only the first word ("Portail web", "Date et
  heure"). What the original writes in CAPITALS stays in capitals, with its
  accents (É, À).
- **Punctuation:** a no-break space (U+00A0) before `:` `;` `?` `!` and
  inside « ». « » where Spanish uses quotes.
- Numbers: what the code prints (`%d`, `%.1f`) is untouched; numbers written
  in the text take a decimal comma, except technical values (IPs, versions).

## Terms

| Spanish | English | **French** | note |
|---|---|---|---|
| reloj (the device) | watch | **montre** | "la montre"; never "horloge" for the device |
| Reloj (the clock app) | Clock | **Horloge** | |
| esfera | watch face | **cadran** | "le cadran", "Cadrans" in menus |
| tarjeta (microSD) | card | **carte SD** | always with "SD", it is the only card |
| portal (web) | (web) portal | **portail (web)** | "le portail" |
| Tienda | Store | **Boutique** | app name, capitalised |
| Ajustes | Settings | **Réglages** | as in iOS |
| inicio / pantalla de inicio | home / home screen | **Accueil / écran d'accueil** | |
| pantalla | screen / display | **écran** | |
| siempre encendido | always on | **toujours allumé** | |
| tocar / tocá | tap | **toucher / touche** | "Touche Enregistrer" |
| mantener apretado | hold | **maintenir appuyé** | |
| deslizar | swipe | **glisser / glisse** | |
| inclinar | tilt | **incliner / incline** | |
| botón (físico) | button | **bouton** | |
| computadora | computer | **ordinateur** | |
| teléfono | phone | **téléphone** | |
| red / redes | network(s) | **réseau / réseaux** | |
| Wi-Fi | Wi-Fi | **Wi-Fi** | |
| emparejar | pair | **jumeler** | "jumelé" |
| notificación | notification | **notification** | |
| actualizar / actualización | update | **mettre à jour / mise à jour** | |
| Obtener (Tienda) | Get | **Obtenir** | |
| instalar / desinstalar | install / uninstall | **installer / désinstaller** | |
| archivo / carpeta | file / folder | **fichier / dossier** | |
| captura (de pantalla) | screenshot | **capture d'écran** | |
| contraseña | password | **mot de passe** | |
| reiniciar | restart | **redémarrer** | |
| registro (log) | log | **journal** | |
| batería / carga | battery / charge | **batterie / charge** | |
| pasos | steps | **pas** | |
| app / apps | app / apps | **app / apps** | "l'app", feminine |
| partida | game (a round) | **partie** | |
| récord | best / high score | **record** | |
| nivel | level | **niveau** | |

Day abbreviations (context `dia`): DIM LUN MAR MER JEU VEN SAM.
Initials (context `lun`…`dom`): L M M J V S D.
Months (context `mes`): JAN FÉV MAR AVR MAI JUN JUL AOÛ SEP OCT NOV DÉC.

## App and watch face names

Names that English leaves alone (proper names, brands, acronyms) stay as
they are: Pato goma, Truco, Generala, Mila, Chatarra, Claudito, Claude Jump,
ARKANOS, 2043, Doom, Flappy, Monster Hop, Neon Snakes, Pixel Art, Pomodoro,
Blackjack, Golf, Simon, Turbo, Pong, Lua, Python, BLE, QR, NES, Game Boy,
Walkie, Vitral, Lumbre, Plasma, Touch glow.

The full list, as the home screen shows it, is in the table at the end of
this file (generated from `_sistema.lang`).

## Characters

- Latin-1 (à â ç é è ê ë î ï ô ù û ü ÿ « »), plus **œ / Œ** (AmoledOS's
  fonts have them since v0.25: "cœur", "nœud", "œil"), plus the symbols the
  original already has (… • → ° µ, the system's glyphs).
- Straight apostrophe `'`, not the typographic `’`.
- 2043, ARKANOS, Claudito and Chatarra draw with their own ASCII-only font:
  in their catalogs, **no accents or cedilla** ("Reglages", "Ecran") and no
  space before `:` `?` `!`.

## Name table

The names of the apps and watch faces in `_sistema.lang`, as the home
screen and the watch face picker show them. Their own catalogs and portal
pages use the same names.

| Spanish | English | **French** |
|---|---|---|
| 2043 | 2043 | 2043 |
| Actividad | Activity | Activité |
| Acuario | Aquarium | Aquarium |
| Afinador | Tuner | Accordeur |
| Agua | Water | Eau |
| Ajustes | Settings | Réglages |
| Alarmas | Alarms | Alarmes |
| Arena | Sand | Sable |
| ARKANOS | ARKANOS | ARKANOS |
| Arte generativo | Generative art | Art génératif |
| Asteroides | Asteroids | Astéroïdes |
| Atasco | Traffic Jam | Bouchon |
| Blackjack | Blackjack | Blackjack |
| BLE | BLE | BLE |
| Bloques | Blocks | Blocs |
| Bolos | Bowling | Bowling |
| Burbujas | Bubbles | Bulles |
| Buscaminas | Minesweeper | Démineur |
| Calculadora | Calculator | Calculette |
| Caleidoscopio | Kaleidoscope | Kaléidoscope |
| Calendario | Calendar | Calendrier |
| Casa | Home | Maison |
| Caños | Pipes | Tuyaux |
| Chatarra | Chatarra | Chatarra |
| Cielo de hoy | Sky tonight | Ciel ce soir |
| Claude Jump | Claude Jump | Claude Jump |
| Claudito | Claudito | Claudito |
| Clima | Weather | Météo |
| Control BT | BT Control | Contrôle BT |
| Control PC | PC Control | Contrôle PC |
| Conversor | Converter | Convertisseur |
| Cotizaciones | Currencies | Devises |
| Criatura | Creature | Créature |
| Criaturas | Creatures | Créatures |
| Cronometro | Stopwatch | Chronomètre |
| Cámaras | Cameras | Caméras |
| Dados | Dice | Dés |
| Doom | Doom | Doom |
| Eco | Echo | Écho |
| Enlace | Link | Liaison |
| Escaner | Scanner | Scanner |
| Espectros | Specters | Spectres |
| Esqueleto | Skeleton | Squelette |
| Ferrofluido | Ferrofluid | Ferrofluide |
| Flappy | Flappy | Flappy |
| Flipper | Pinball | Flipper |
| Foto | Photo | Photo |
| Fotos | Photos | Photos |
| Fuego | Fire | Feu |
| Game Boy | Game Boy | Game Boy |
| Gemas | Gems | Gemmes |
| Generala | Generala | Generala |
| Golf | Golf | Golf |
| Grabadora | Recorder | Enregistreur |
| Hola | Hello | Bonjour |
| Horizonte | Horizon | Horizon |
| Hábitos | Habits | Habitudes |
| Jardín de pasos | Step garden | Jardin des pas |
| Jardín zen | Zen garden | Jardin zen |
| Laberinto | Maze | Labyrinthe |
| LCD retro | Retro LCD | LCD rétro |
| Linterna | Flashlight | Lampe torche |
| Lluvia | Rain | Pluie |
| Lua | Lua | Lua |
| Luna | Moon | Lune |
| Lámpara de lava | Lava lamp | Lampe à lave |
| Mapas | Maps | Plans |
| Marcador | Scorekeeper | Marqueur |
| Marejada | Marejada | Marejada |
| Mascota | Pet | Compagnon |
| Mate en dos | Mate in two | Mat en deux |
| Metrónomo | Metronome | Métronome |
| Mila | Mila | Mila |
| Monster Hop | Monster Hop | Monster Hop |
| Mundo | World | Monde |
| Musica | Music | Musique |
| Neon Snakes | Neon Snakes | Neon Snakes |
| NES | NES | NES |
| Nivel | Level | Niveau |
| Notas | Notes | Notes |
| Notificaciones | Notifications | Notifications |
| Ojos | Eyes | Yeux |
| Paisaje | Landscape | Paysage |
| Palabra | Word | Mot |
| Palabras | Words | Mots |
| Pato goma | Pato goma | Pato goma |
| Pixel Art | Pixel Art | Pixel Art |
| Plasma | Plasma | Plasma |
| Pomodoro | Pomodoro | Pomodoro |
| Pong | Pong | Pong |
| Péndulo | Pendulum | Pendule |
| Radar | Radar | Radar |
| Radar de redes | Network radar | Radar réseau |
| Radio | Radio | Radio |
| Reloj mundial | World Clock | Horloge mondiale |
| Remoto | Remote | Télécommande |
| Respirar | Breathe | Respirer |
| Sensores | Sensors | Capteurs |
| Simon | Simon | Simon |
| Sismógrafo | Seismograph | Sismographe |
| Solitario | Solitaire | Solitaire |
| Sorteos | Draws | Tirages |
| Tablero | Board games | Jeux de société |
| Temporizador | Timer | Minuteur |
| Tocadiscos | Turntable | Platine vinyle |
| Topos | Whack-a-Mole | Taupes |
| Touch glow | Touch glow | Touch glow |
| Truco | Truco | Truco |
| Turbo | Turbo | Turbo |
| Vida | Life | Vie |
| Video | Video | Vidéo |
| Visor 3D | 3D Viewer | Visionneuse 3D |
| Vitral | Vitral | Vitral |
| Vuelos | Flights | Vols |
| Walkie | Walkie | Walkie |
| Órbita de notificaciones | Notification orbit | Orbite des notifs |
| Órbitas | Orbits | Orbites |
