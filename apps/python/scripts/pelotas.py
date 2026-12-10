# @name Pelotas Py
#
# Lua's pelota.lua (apps/lua/scripts), line for line in Python: the same
# init(), tick(dt), draw() and touch(), the same aos calls. What changed is
# the syntax, and that a ball is a list instead of a table.
#
# init() paints the world once -a grid- and freezes it with
# aos.background(): from then on each frame starts with the grid put back
# where the balls were, so draw() only ever draws.
import aos

BG = 0x05050C
GRID = 0x121A2A
TOP = 22
COLOURS = (0xFFD43B, 0x4B8BBE, 0xFF4081, 0x69F0AE)
balls = []


def init():
    aos.clear(BG)
    for y in range(TOP, aos.H, 16):
        aos.rect(0, y, aos.W, 1, GRID)
    for x in range(0, aos.W, 16):
        aos.rect(x, TOP, 1, aos.H - TOP, GRID)
    aos.rect(0, TOP - 1, aos.W, 1, 0x243046)
    aos.text(6, 7, "PELOTAS", 0x3E4A63)
    aos.background()
    for i in range(1, 5):
        # x, y, dx, dy, r, colour
        balls.append([20 + i * 30, TOP + 24 + i * 14,
                      0.9 if i % 2 == 0 else -1.1, 0.7 + i * 0.15,
                      6 + i, COLOURS[i - 1]])


def tick(dt):
    step = dt / 16          # so it moves the same on a slow frame
    for b in balls:
        b[0] += b[2] * step
        b[1] += b[3] * step
        r = b[4]
        if b[0] - r < 1:
            b[0], b[2] = 1 + r, -b[2]
        if b[0] + r > aos.W - 2:
            b[0], b[2] = aos.W - 2 - r, -b[2]
        if b[1] - r < TOP + 1:
            b[1], b[3] = TOP + 1 + r, -b[3]
        if b[1] + r > aos.H - 2:
            b[1], b[3] = aos.H - 2 - r, -b[3]


def draw():
    for b in balls:
        aos.disc(b[0], b[1], b[4], b[5])
    script, screen, frame, rows = aos.stats()
    aos.text(110, 7, "%3d/224" % rows, 0x5A6070)


# a tap sends them the other way
def touch(x, y, ev):
    if ev != "down":
        return
    for b in balls:
        b[2] = -abs(b[2]) if x < aos.W / 2 else abs(b[2])
        b[3] = -abs(b[3]) if y < aos.H / 2 else abs(b[3])
    aos.beep(820, 20)
