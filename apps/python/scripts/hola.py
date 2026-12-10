# @name Hola Python
#
# The smallest thing that is still an app, as Lua's hola.lua: only draw(),
# and a variable that lives between frames because it is in the module.
import aos
import math

n = 0


def draw():
    global n
    n += 1
    aos.clear(0x10161F)
    aos.disc(aos.W // 2, aos.H // 2, 30 + int(math.sin(n * 0.05) * 20), 0xFFD43B)
    aos.text(10, 10, "HOLA DESDE PYTHON", 0xFFFFFF, 1)
    aos.text(10, aos.H - 14, "CUADRO %d" % n, 0x7F8C9F)


def touch(x, y, ev):
    if ev == "down":
        aos.beep(1200, 25)
