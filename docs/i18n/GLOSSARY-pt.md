# Glossary: Brazilian Portuguese (`pt`)

How AmoledOS is translated into Brazilian Portuguese, so one thing never
gets two names. The Spanish string is the catalog key; English (`lang/en`)
is the reference for meaning and German (`lang/de`) for "a longer text that
still fits". Anything not listed here is translated the way an iPhone or an
Apple Watch would say it in pt-BR.

Adapted from P4OS's `lang/GLOSSARY-pt.md`: most of the catalogs come from
P4OS (`tools/import_p4os_lang.py`), so its choices hold here too.

> **Not reviewed by native speakers.** A model made this translation with
> this glossary and it may have mistakes. If you find one, please report it
> as an issue on AmoledOS's GitHub.

## Tone

- **Você**, with the third-person imperative iOS uses: "Toque em Salvar",
  "Conecte o cabo", "Escolha uma rede". Never *tu*.
- **Short.** The screen is 368 px wide: one-word buttons ("Salvar",
  "Cancelar"), labels without articles, errors as "Não foi possível…" or
  straight to the point ("Sem cartão"). If it does not fit, rephrase; do not
  invent abbreviations.
- **Capitals as in Spanish:** only the first word and proper names ("Portal
  web", "Data e hora"). What the original writes in CAPITALS stays in
  capitals.
- **1990 spelling agreement** (pt-BR): "eletrônica", "ideia", "conexão".
- Numbers: what the code prints (`%d`, `%.1f`) is untouched; numbers written
  in the text take a decimal comma, except technical values (IPs, versions).

## Terms

| Spanish | English | **Portuguese** | note |
|---|---|---|---|
| reloj (the device) | watch | **relógio** | "o relógio" |
| Reloj (the clock app) | Clock | **Relógio** | |
| esfera | watch face | **mostrador** | "o mostrador", "Mostradores" in menus |
| tarjeta (microSD) | card | **cartão** | "o cartão", "cartão microSD" |
| portal (web) | (web) portal | **portal (web)** | "o portal" |
| Tienda | Store | **Loja** | app name, capitalised |
| Ajustes | Settings | **Ajustes** | as in iOS pt-BR |
| inicio / pantalla de inicio | home / home screen | **Início / tela de início** | |
| pantalla | screen / display | **tela** | |
| siempre encendido | always on | **sempre ligada** | (a tela) |
| tocar / tocá | tap | **tocar / toque em** | "Toque em Salvar" |
| mantener apretado | hold | **manter pressionado** | |
| deslizar | swipe | **deslizar / deslize** | |
| inclinar | tilt | **inclinar / incline** | |
| botón (físico) | button | **botão** | |
| computadora | computer | **computador** | |
| teléfono | phone | **telefone** | as P4OS: "Telefone pareado" |
| red / redes | network(s) | **rede / redes** | |
| Wi-Fi | Wi-Fi | **Wi-Fi** | |
| emparejar | pair | **parear** | "pareado" |
| notificación | notification | **notificação** | |
| actualizar / actualización | update | **atualizar / atualização** | |
| Obtener (Tienda) | Get | **Obter** | |
| instalar / desinstalar | install / uninstall | **instalar / desinstalar** | |
| archivo / carpeta | file / folder | **arquivo / pasta** | |
| captura (de pantalla) | screenshot | **captura de tela** | |
| contraseña | password | **senha** | |
| reiniciar | restart | **reiniciar** | |
| registro (log) | log | **registro** | |
| batería / carga | battery / charge | **bateria / carga** | |
| pasos | steps | **passos** | |
| app / apps | app / apps | **app / apps** | "o app" |
| partida | game (a round) | **partida** | |
| récord | best / high score | **recorde** | |
| nivel | level | **nível** | |

Day abbreviations (context `dia`): DOM SEG TER QUA QUI SEX SÁB.
Initials (context `lun`…`dom`): S T Q Q S S D (Monday to Sunday).
Months (context `mes`): JAN FEV MAR ABR MAI JUN JUL AGO SET OUT NOV DEZ.

## App and watch face names

Names that English leaves alone (proper names, brands, acronyms) stay as
they are: Pato goma, Truco, Generala, Mila, Chatarra, Claudito, Claude Jump,
ARKANOS, 2043, Doom, Flappy, Monster Hop, Neon Snakes, Pixel Art, Pomodoro,
Blackjack, Golf, Simon, Turbo, Pong, Lua, Python, BLE, QR, NES, Game Boy,
Walkie, Vitral, Lumbre, Plasma, Touch glow.

The full list, as the home screen shows it, is in the table at the end of
this file (generated from `_sistema.lang`).

## Characters

- Latin-1 (á à â ã ç é ê í ó ô õ ú ü), plus the symbols the original
  already has (… • → ° µ, the system's glyphs).
- Straight apostrophe `'` and straight quotes `"`, not the typographic ones.
- 2043, ARKANOS, Claudito and Chatarra draw with their own ASCII-only font:
  in their catalogs, **no accents or cedilla** ("Configuracoes", "Nao") and
  as long as the original.

## Name table

The names of the apps and watch faces in `_sistema.lang`, as the home
screen and the watch face picker show them. Their own catalogs and portal
pages use the same names.

| Spanish | English | **Portuguese** |
|---|---|---|
| 2043 | 2043 | 2043 |
| Actividad | Activity | Atividade |
| Acuario | Aquarium | Aquário |
| Afinador | Tuner | Afinador |
| Agua | Water | Água |
| Ajustes | Settings | Ajustes |
| Alarmas | Alarms | Alarmes |
| Arena | Sand | Areia |
| ARKANOS | ARKANOS | ARKANOS |
| Arte generativo | Generative art | Arte generativa |
| Asteroides | Asteroids | Asteroides |
| Atasco | Traffic Jam | Trânsito |
| Blackjack | Blackjack | Blackjack |
| BLE | BLE | BLE |
| Bloques | Blocks | Blocos |
| Bolos | Bowling | Boliche |
| Burbujas | Bubbles | Bolhas |
| Buscaminas | Minesweeper | Campo minado |
| Calculadora | Calculator | Calculadora |
| Caleidoscopio | Kaleidoscope | Caleidoscópio |
| Calendario | Calendar | Calendário |
| Casa | Home | Casa |
| Caños | Pipes | Canos |
| Chatarra | Chatarra | Chatarra |
| Cielo de hoy | Sky tonight | Céu esta noite |
| Claude Jump | Claude Jump | Claude Jump |
| Claudito | Claudito | Claudito |
| Clima | Weather | Clima |
| Control BT | BT Control | Controle BT |
| Control PC | PC Control | Controle PC |
| Conversor | Converter | Conversor |
| Cotizaciones | Currencies | Cotações |
| Criatura | Creature | Criatura |
| Criaturas | Creatures | Criaturas |
| Cronometro | Stopwatch | Cronômetro |
| Cámaras | Cameras | Câmeras |
| Dados | Dice | Dados |
| Doom | Doom | Doom |
| Eco | Echo | Eco |
| Enlace | Link | Link |
| Escaner | Scanner | Scanner |
| Espectros | Specters | Espectros |
| Esqueleto | Skeleton | Esqueleto |
| Ferrofluido | Ferrofluid | Ferrofluido |
| Flappy | Flappy | Flappy |
| Flipper | Pinball | Fliperama |
| Foto | Photo | Foto |
| Fotos | Photos | Fotos |
| Fuego | Fire | Fogo |
| Game Boy | Game Boy | Game Boy |
| Gemas | Gems | Gemas |
| Generala | Generala | Generala |
| Golf | Golf | Golf |
| Grabadora | Recorder | Gravador |
| Hola | Hello | Olá |
| Horizonte | Horizon | Horizonte |
| Hábitos | Habits | Hábitos |
| Jardín de pasos | Step garden | Jardim de passos |
| Jardín zen | Zen garden | Jardim zen |
| Laberinto | Maze | Labirinto |
| LCD retro | Retro LCD | LCD retrô |
| Linterna | Flashlight | Lanterna |
| Lluvia | Rain | Chuva |
| Lua | Lua | Lua |
| Luna | Moon | Lua |
| Lámpara de lava | Lava lamp | Lâmpada de lava |
| Mapas | Maps | Mapas |
| Marcador | Scorekeeper | Placar |
| Marejada | Marejada | Marejada |
| Mascota | Pet | Bichinho |
| Mate en dos | Mate in two | Mate em dois |
| Metrónomo | Metronome | Metrônomo |
| Mila | Mila | Mila |
| Monster Hop | Monster Hop | Monster Hop |
| Mundo | World | Mundo |
| Musica | Music | Música |
| Neon Snakes | Neon Snakes | Neon Snakes |
| NES | NES | NES |
| Nivel | Level | Nível |
| Notas | Notes | Notas |
| Notificaciones | Notifications | Notificações |
| Ojos | Eyes | Olhos |
| Paisaje | Landscape | Paisagem |
| Palabra | Word | Palavra |
| Palabras | Words | Palavras |
| Pato goma | Pato goma | Pato goma |
| Pixel Art | Pixel Art | Pixel Art |
| Plasma | Plasma | Plasma |
| Pomodoro | Pomodoro | Pomodoro |
| Pong | Pong | Pong |
| Péndulo | Pendulum | Pêndulo |
| Radar | Radar | Radar |
| Radar de redes | Network radar | Radar de redes |
| Radio | Radio | Rádio |
| Reloj mundial | World Clock | Relógio mundial |
| Remoto | Remote | Controle remoto |
| Respirar | Breathe | Respirar |
| Sensores | Sensors | Sensores |
| Simon | Simon | Simon |
| Sismógrafo | Seismograph | Sismógrafo |
| Solitario | Solitaire | Paciência |
| Sorteos | Draws | Sorteios |
| Tablero | Board games | Jogos de tabuleiro |
| Temporizador | Timer | Timer |
| Tocadiscos | Turntable | Toca-discos |
| Topos | Whack-a-Mole | Toupeiras |
| Touch glow | Touch glow | Touch glow |
| Truco | Truco | Truco |
| Turbo | Turbo | Turbo |
| Vida | Life | Vida |
| Video | Video | Vídeo |
| Visor 3D | 3D Viewer | Visor 3D |
| Vitral | Vitral | Vitral |
| Vuelos | Flights | Voos |
| Walkie | Walkie | Walkie |
| Órbita de notificaciones | Notification orbit | Órbita de notificações |
| Órbitas | Orbits | Órbitas |
