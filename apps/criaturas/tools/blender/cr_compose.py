"""cr_compose.py - colour the creatures' renders the way the watch will.

A frame is rendered as `light` (shading on neutral grey) + `id` (region per
pixel) + `shadow`; the watch paints `palette[id] * light / 196` over the
ground, darkened by the shadow. This does the same in Python for sample
sheets and mock-ups:

    from cr_compose import sprite, PALETTES
    img = sprite(dir, 'fenix_2_s_00', PALETTES['fenix'])     # RGBA PIL image
    shadow = sprite_shadow(dir, 'fenix_2_s_00')              # L, 0..255
"""
import json
import os

import numpy as np
from PIL import Image


def hexrgb(h):
    h = h.lstrip('#')
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def mix(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


# The element of each species: body, second, accent, glow (as in gen_art.py).
ELEMENTS = {
    'fenix':     ['#E0482C', '#F29A2E', '#FFD04A', '#FFE9A0'],
    'dragon':    ['#34B06A', '#2A8C96', '#E2D27A', '#9CFFD0'],
    'kitsune':   ['#DDD4EE', '#9C8CE6', '#7C88FF', '#9FD8FF'],
    'grifo':     ['#D29A3C', '#F2E8D2', '#F0B020', '#FFF0A0'],
    'unicornio': ['#F6ECF6', '#F08CC8', '#7ED4F2', '#FFF0A0'],
    'kraken':    ['#7A3CB8', '#4A2E96', '#F07AC8', '#8AF0FF'],
    'hidra':     ['#2AA69E', '#1C6894', '#A8F0D0', '#D8FFF0'],
    'manticora': ['#7A6A80', '#2E2438', '#D83848', '#FF8898'],
    'basilisco': ['#A8B828', '#5A7020', '#F0DC58', '#D8FF40'],
    'yeti':      ['#E6F0FF', '#98BCE8', '#4C78C0', '#C8F4FF'],
}


def palette(elem):
    b = [hexrgb(c) for c in ELEMENTS[elem]]
    pal = np.zeros((16, 3), float)
    pal[1] = b[0]
    pal[2] = b[1]
    pal[3] = b[2]
    pal[4] = b[3]
    pal[5] = mix(b[0], (255, 248, 236), 0.62)      # belly: the body, lightened
    pal[6] = (22, 16, 34)
    pal[7] = (255, 255, 255)
    pal[8] = (238, 228, 208)                       # eggshell
    return pal


PALETTES = {k: palette(k) for k in ELEMENTS}


def sprite(d, name, pal):
    li = np.asarray(Image.open(os.path.join(d, name + '.png')).convert('RGBA')).astype(float)
    ids = np.asarray(Image.open(os.path.join(d, name + '_id.png')).convert('L')).astype(int) // 16
    light = li[..., :3].mean(axis=2)
    col = pal[np.clip(ids, 0, 15)] * (light / 196.0)[..., None]
    out = np.zeros(li.shape, np.uint8)
    out[..., :3] = np.clip(col, 0, 255).astype(np.uint8)
    out[..., 3] = li[..., 3].astype(np.uint8)
    return Image.fromarray(out, 'RGBA')


def sprite_shadow(d, name):
    p = os.path.join(d, name + '_sh.png')
    return Image.open(p).convert('L') if os.path.exists(p) else None


def meta(d):
    with open(os.path.join(d, 'meta.json')) as f:
        return json.load(f)


def place(canvas, d, name, pal, x, y, shadow=0.55):
    """put a sprite on an RGB(A) canvas with its anchor (ground point) at x, y"""
    m = meta(d)[name]
    ox, oy = x - m['ax'], y - m['ay']
    sh = sprite_shadow(d, name)
    if sh is not None and shadow:
        dark = Image.new('RGBA', sh.size, (0, 0, 0, 0))
        a = np.asarray(sh).astype(float) * shadow
        arr = np.zeros((sh.size[1], sh.size[0], 4), np.uint8)
        arr[..., 3] = a.astype(np.uint8)
        dark = Image.fromarray(arr, 'RGBA')
        canvas.alpha_composite(dark, (ox, oy))
    canvas.alpha_composite(sprite(d, name, pal), (ox, oy))
