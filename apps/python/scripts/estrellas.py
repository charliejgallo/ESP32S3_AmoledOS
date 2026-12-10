# @name Estrellas
#
# Made of functions, with gesture(): drag to steer the stars, pinch to
# change their speed, a double tap stops them. A script with gesture() takes
# every drag, so the back swipe is off; the side button still leaves.
import aos
import random

stars = []
vx, vy = 0.0, 0.0
speed = 1.0


def init():
    for _ in range(90):
        stars.append([random.uniform(0, aos.W), random.uniform(0, aos.H), random.uniform(0.3, 3)])


def gesture(ev, x, y, *a):
    global vx, vy, speed
    if ev == "drag":
        vx, vy = a[0] / 3, a[1] / 3
    elif ev == "pinch":
        speed = min(6.0, max(0.2, speed * a[0]))
    elif ev == "double":
        vx, vy = 0, 0


def tick(dt):
    k = dt / 16 * speed
    for s in stars:
        s[1] = (s[1] + (s[2] + vy) * k) % aos.H
        s[0] = (s[0] + vx * s[2] * k) % aos.W


def draw():
    aos.clear(0x05050C)
    for x, y, z in stars:
        g = int(80 + z * 58)
        big = 2 if z > 2 else 1
        aos.rect(x, y, big, big, g << 16 | g << 8 | min(255, g + 30))
    aos.text(4, aos.H - 10, "X%.1f" % speed, 0x3E4A63)
