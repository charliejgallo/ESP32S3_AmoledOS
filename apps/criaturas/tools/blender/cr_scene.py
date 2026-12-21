"""cr_scene.py - the sanctuary as a floating island, for the mock-up.

    Blender -b -P cr_scene.py -- --out DIR

Renders the island in final colour at 368 x 448, with the creatures' camera
(cr_creatures.py), and writes nests.json: the pixel where each nest's centre
lands, so that the creatures' sprites (anchored at their feet) can be put on
the nests exactly as the watch would.
"""
import json
import math
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import cr_creatures as K  # noqa: E402  (sets up the camera on mh_common)
from cr_creatures import C, V, ell, sweep, G  # noqa: E402
import bpy  # noqa: E402
import bmesh  # noqa: E402

NESTS = [(-1.0, -1.7), (1.0, -1.7), (-1.15, 0.0), (1.15, 0.0), (-1.0, 1.7), (1.0, 1.7)]


def island():
    C.mat('grass', base=(0.16, 0.42, 0.20), rough=0.9)
    C.mat('grass2', base=(0.22, 0.52, 0.24), rough=0.9)
    C.mat('rock', base=(0.36, 0.30, 0.30), rough=0.85)
    C.mat('rock2', base=(0.26, 0.21, 0.24), rough=0.85)
    C.mat('water', base=(0.20, 0.45, 0.75), rough=0.08, spec=0.9)
    C.mat('straw', base=(0.62, 0.45, 0.22), rough=0.8)
    C.mat('straw2', base=(0.45, 0.30, 0.14), rough=0.8)
    C.mat('trunk', base=(0.35, 0.22, 0.14), rough=0.8)
    C.mat('leaf', base=(0.12, 0.34, 0.22), rough=0.7)
    C.mat('flower', base=(0.95, 0.55, 0.75), rough=0.6)
    C.mat('crystal', base=(0.55, 0.85, 1.0), rough=0.1, emit=(0.4, 0.8, 1.0), emit_strength=1.2)
    G['objs'] = []
    G['scale'] = 1.0
    G['yaw'] = 0.0
    # the top of the island and its rocky underside
    ell((0, 0, -0.10), (2.25, 3.05, 0.12), 'grass', seg=(48, 16))
    ell((0, 0, -0.55), (2.15, 2.95, 0.55), 'rock', seg=(40, 16))
    ell((0.1, 0.2, -1.2), (1.4, 2.0, 0.8), 'rock2', seg=(32, 14))
    ell((0.2, 0.4, -1.9), (0.6, 0.9, 0.6), 'rock2', seg=(24, 12))
    rnd = random.Random(3)
    for i in range(26):
        a = rnd.uniform(0, 2 * math.pi)
        rx, ry = 2.05 * math.cos(a), 2.85 * math.sin(a)
        ell((rx, ry, -0.35 - rnd.uniform(0, 0.3)), (0.35, 0.35, 0.3), 'rock' if i % 2 else 'rock2',
            seg=(10, 8))
    # a pond in the middle
    ell((0, 0.05, 0.0), (0.55, 0.75, 0.045), 'water', seg=(32, 8))
    for i in range(10):
        a = 2 * math.pi * i / 10
        ell((0.6 * math.cos(a), 0.05 + 0.8 * math.sin(a), 0.0), (0.12, 0.10, 0.07), 'rock2',
            seg=(8, 6))
    # trees and tufts at the back and the sides
    for (x, y, h) in ((-1.75, 2.35, 1.0), (1.7, 2.45, 1.2), (0.0, 2.75, 0.9), (-1.9, 0.9, 0.7),
                      (1.95, 0.85, 0.75)):
        sweep([(x, y, 0), (x, y, h * 0.5)], [0.08, 0.06], 'trunk', n=4)
        ell((x, y, h * 0.75), (0.38 * h, 0.38 * h, 0.42 * h), 'leaf', seg=(16, 10))
        ell((x - 0.1, y - 0.15, h * 0.95), (0.25 * h, 0.25 * h, 0.28 * h), 'leaf', seg=(14, 8))
    for i in range(40):
        a = rnd.uniform(0, 2 * math.pi)
        r = rnd.uniform(0.3, 0.95)
        x, y = 2.0 * r * math.cos(a), 2.8 * r * math.sin(a)
        if any(abs(x - nx) < 0.55 and abs(y - ny) < 0.55 for nx, ny in NESTS) or (abs(x) < 0.8 and abs(y) < 1.0):
            continue
        ell((x, y, 0.0), (0.06, 0.06, 0.05), 'flower' if i % 5 == 0 else 'grass2', seg=(8, 6))
    for (x, y) in ((0.0, -2.55), (-1.75, -2.1), (1.8, -2.0)):
        for j in range(3):
            a = j * 2.1
            sweep([(x + 0.06 * math.cos(a), y + 0.06 * math.sin(a), 0),
                   (x + 0.12 * math.cos(a), y + 0.12 * math.sin(a), 0.32 - 0.06 * j)],
                  [0.05, 0.01], 'crystal', n=5)
    # the nests
    for (x, y) in NESTS:
        bm = bmesh.new()
        bmesh.ops.create_cone(bm, cap_ends=False, segments=24, radius1=0.30, radius2=0.42,
                              depth=0.14)
        for v in bm.verts:
            v.co = K.xf(V(v.co.x + x, v.co.y + y, v.co.z + 0.05))
        ob = K._obj(bm, 'straw', subsurf=1)
        m = ob.modifiers.new('thick', 'SOLIDIFY')
        m.thickness = 0.08
        ell((x, y, 0.0), (0.33, 0.33, 0.04), 'straw2', seg=(20, 8))
    return G['objs']


def main():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    out = os.path.abspath(argv[argv.index('--out') + 1])
    C.reset('neutral')
    objs = island()
    W, H = 368, 448
    anchor = C.cell(0, 0, 0)
    ax, ay = W // 2, 232
    C.render_sprite(out, 'island', objs, anchor, passes=('color',), size=(W, H, ax, ay),
                    samples=64, kind='scene')
    nests = []
    for (x, y) in NESTS:
        sx, sy = C.to_screen(K.xf(V(x, y, 0.02)), anchor)
        nests.append([round(ax + sx), round(ay + sy)])
    with open(os.path.join(out, 'nests.json'), 'w') as f:
        json.dump(nests, f)
    C.save_meta(out)
    print('nests', nests)


if __name__ == '__main__':
    main()
