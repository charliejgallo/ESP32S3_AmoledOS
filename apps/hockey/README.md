# Hockey

Table air hockey (`demo.hockey`), against the watch or across two watches.
Matches to 7.

<img src="../../docs/img/app-hockey.png" width="200"> <img src="../../docs/img/app-hockey-goal.png" width="200"> <img src="../../docs/img/app-hockey-link.png" width="200"> <img src="../../docs/img/app-hockey-menu.png" width="200">

- **Against the watch.** The whole table is on the screen: your mallet at the
  bottom follows the finger, the watch plays the top at one of four levels
  (Easy, Normal, Hard, Ace). Wins and losses are kept per level.
- **Two watches.** Each screen is one half of a long table, as in Pong: the
  puck leaves the top of one screen and comes down the other's. A glow at the
  top edge shows where the puck is coming from and where the other mallet is.
  Rematch when both ask for it; a pause on either watch pauses both.

The physics and the computer's hand come from P4OS's 3D hockey
(`P4OS/apps/hockey`), with the table's length and the speeds as parameters:
the puck rides on air (it hardly slows down), bounces off the rails, the round
corners and the posts, and a mallet hands it its own speed. Mallet and puck
are swept against each other at every substep of a 240 Hz simulation, so a
fast mallet never passes through the puck. The finger's samples are turned
into a mallet that glides at the finger's speed instead of jumping, so a flick
is a hard shot.

## The picture

`hy_draw.c`. The table is painted once into a PSRAM buffer: a deep blue
surface lit from the middle with a sheen and air holes, neon rails, the centre
line and circle, a crease in each player's colour, and the score painted under
the ice as seven-segment digits. Everything that moves (the puck with its
trail, the mallets, the sparks, the goal light) is a sprite composed on the
canvas's own buffer by MAX per channel, which on a dark table is what light
does, order-free. Per frame the last frame's rectangles are restored from the
table and the new ones drawn; LVGL repaints the union and nothing else, about
a tenth of the screen. While a match is on, LVGL's refresh and the touch read
run every 15 ms instead of 33 (put back when the match pauses or the app
closes).

`tools/hy_harness.c` (`cc -O2 -Imain tools/hy_harness.c main/hy_game.c
main/hy_draw.c -lm`) plays the computer against itself on both tables and
draws 20,000 frames, each compared pixel by pixel with a full redraw.

## Two watches

`docs/LINK.md`. The lower MAC is the host and simulates the match; 30 times a
second it sends the whole state on the fast channel (send and forget). The
guest runs the same physics on its own copy, so between states the puck keeps
flying: each state is brought up to now (half a round trip) and the
difference is smoothed away over a few frames. The guest plays its own hits:
in the host's copy its mallet is not solid, and for a quarter second after it
touches the puck its input carries the puck as it sees it, which the host
takes (unless the puck is already on the host's side, or the host's mallet
has just touched it). A puck past the guest's line waits a quarter second on
the host before it counts, the time for a save to arrive. Each screen only
ever shows its own half, where its own watch knows best, so the corrections
happen off screen.

A hello with a nonce every second (a new nonce means the other watch came
back), a BYE when leaving, "no signal" after 1.5 s without frames and "the
link dropped" after 8 s.

Measured in two simulators linked over UDP on one Mac: 31-33 frames a second
each way, round trip ~15 ms, the puck on the guest's screen corrected by 6-10
mm on average per state (up to ~50, smoothed), full matches with rematches, a
cut in the middle and a clean exit. Not yet tried between two boards.

## Development switches (simulator)

| Variable | |
| --- | --- |
| `HOCKEY_START=solo\|link` | straight into a match |
| `HOCKEY_AUTO=1` | the computer plays your side too; `2` also asks for the rematch |
| `HOCKEY_AUTO_LEVEL=0..3` | its level (default 2) |
| `HOCKEY_LEVEL=0..3` | the opponent's level |
| `HOCKEY_SCORE=6:5` | start at that score (side 0 first) |
| `HOCKEY_FREEZE_GOAL=1` | freeze the picture a third of a second into a goal |

None of them saves anything. Two simulators:

```bash
cd sim
AOS_SIM_VIEW=demo.hockey HOCKEY_START=link HOCKEY_AUTO=2 \
  AOS_SIM_LINK_PORT=47000 AOS_SIM_LINK_PARTNER=47001 AOS_SIM_POS=0,40 ./build/amoledos_sim &
AOS_SIM_VIEW=demo.hockey HOCKEY_START=link HOCKEY_AUTO=2 \
  AOS_SIM_LINK_PORT=47001 AOS_SIM_LINK_PARTNER=47000 AOS_SIM_POS=420,40 ./build/amoledos_sim &
```

The log says every 5 s: frames per second, the share of the screen pushed,
the internal heap, and on the link the frame rates, the round trip and how
much the guest corrects.
