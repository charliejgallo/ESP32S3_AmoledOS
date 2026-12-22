"""
MAREJADA - the plants, rendered to small pictures.

    Blender -b -P tools/blender/trees.py       -> assets/sprites/*.png

Modelled from code, seen from the side at eye height with a long lens, lit
from the upper left by a white sun: the watch tints them for the hour.
The picture's bottom row is the ground; its height in metres is in the name's
entry of SIZES (build.py reads sprites.json).
"""
import json
import math
import os
import sys

import bpy
import numpy as np

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'assets', 'sprites')
rng = np.random.default_rng(4)


def mat(name, col, trans=0.0, rough=0.7):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    n = m.node_tree.nodes
    b = n['Principled BSDF']
    lin = [((c / 255) / 12.92 if c / 255 < 0.04045 else ((c / 255 + 0.055) / 1.055) ** 2.4) for c in ((col >> 16) & 255, (col >> 8) & 255, col & 255)]
    b.inputs['Base Color'].default_value = (*lin, 1)
    b.inputs['Roughness'].default_value = rough
    b.inputs['Specular'].default_value = 0.25
    if trans:
        t = n.new('ShaderNodeBsdfTranslucent')
        t.inputs['Color'].default_value = (lin[0] * 1.3, lin[1] * 1.3, lin[2] * 0.7, 1)
        mix = n.new('ShaderNodeMixShader')
        mix.inputs[0].default_value = trans
        lk = m.node_tree.links
        lk.new(b.outputs[0], mix.inputs[1])
        lk.new(t.outputs[0], mix.inputs[2])
        lk.new(mix.outputs[0], n['Material Output'].inputs[0])
    return m


def mesh(name, v, f, mats, mi=None, smooth=False):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(p) for p in v], [], [tuple(q) for q in f])
    for m in mats:
        me.materials.append(m)
    if mi is not None:
        me.polygons.foreach_set('material_index', mi)
    if smooth:
        me.polygons.foreach_set('use_smooth', [True] * len(f))
    me.update()
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    return o


def trunk(path, rad, m, n=9):
    P = np.array(path, float)
    a = np.arange(n) * 2 * np.pi / n
    v, f = [], []
    for k, (p, r) in enumerate(zip(P, rad)):
        for t in a:
            v.append(p + (math.cos(t) * r, math.sin(t) * r, 0))
    for k in range(len(P) - 1):
        for i in range(n):
            j = (i + 1) % n
            f.append((k * n + i, k * n + j, (k + 1) * n + j, (k + 1) * n + i))
    mesh('trunk', v, f, [m], smooth=True)


def palm(h, lean, nf, seed):
    r = np.random.default_rng(seed)
    bark = mat('bark', 0x8A7458)
    leafs = [mat('leaf%d' % i, c, 0.35) for i, c in enumerate((0x4F8A35, 0x3C7530, 0x6B9A3A, 0x9A8F48))]
    t = np.linspace(0, 1, 14)
    path = np.stack([lean * t ** 1.7, 0.12 * np.sin(t * 3), h * t], 1)
    rad = 0.21 - 0.10 * t + 0.10 * np.exp(-t * 14) + 0.012 * (np.arange(14) % 2)
    trunk(path, rad, bark)
    top = path[-1]
    v, f, mi = [], [], []
    for i in range(nf):
        az = i * 2.399 + r.uniform(-0.2, 0.2)
        el = r.uniform(-0.25, 1.15)
        L = r.uniform(2.3, 3.1)
        d = np.array([math.cos(az), math.sin(az), 0])
        side = np.array([-d[1], d[0], 0])
        s = np.linspace(0, 1, 24)
        rib = [top + d * (L * q * math.cos(el * (1 - q) - 0.5 * q)) + np.array([0, 0, L * (math.sin(el) * q - 0.95 * q * q)]) for q in s]
        c = 3 if el < -0.12 else r.integers(0, 3)
        for k in range(1, 23):
            w = 0.62 * math.sin(math.pi * min(1, 0.12 + s[k] * 0.93)) ** 0.7
            tan = rib[k + 1] - rib[k - 1]
            tan /= np.linalg.norm(tan)
            for sg in (-1, 1):
                e = rib[k] + side * sg * w * 0.86 + tan * w * 0.55 + np.array([0, 0, -w * r.uniform(0.25, 0.6)])
                b = len(v)
                v += [rib[k] - tan * 0.055, rib[k] + tan * 0.055, e]
                f.append((b, b + 1, b + 2))
                mi.append(int(c))
    mesh('fronds', v, f, leafs, mi)
    nut = mat('nut', 0x7A5A2A)
    for i in range(5):
        a = i * 1.3
        bpy.ops.mesh.primitive_uv_sphere_add(radius=0.13, segments=10, ring_count=6, location=(top[0] + 0.2 * math.cos(a), 0.2 * math.sin(a), top[2] - 0.16))
        bpy.context.object.data.materials.append(nut)


def leaves(blobs, cols, n, size, seed, flat=0.0):
    r = np.random.default_rng(seed)
    ms = [mat('l%d' % i, c, 0.3) for i, c in enumerate(cols)]
    v, f, mi = [], [], []
    vol = np.array([b[3] * b[4] * b[5] for b in blobs])
    for _ in range(n):
        x, y, z, a, b, c = blobs[r.choice(len(blobs), p=vol / vol.sum())]
        d = r.normal(size=3)
        d /= np.linalg.norm(d)
        q = r.uniform(0.55, 1.0) ** 0.4
        p = np.array([x, y, z]) + d * (a, b, c) * q
        u = np.cross(d, r.normal(size=3))
        u /= np.linalg.norm(u)
        w = np.cross(d, u) * (1 - flat) + np.array([0, 0, -0.3])
        s = size * r.uniform(0.6, 1.3)
        k = len(v)
        v += [p - u * s, p - w * s * 0.6, p + u * s, p + w * s * 0.6]
        f.append((k, k + 1, k + 2, k + 3))
        mi.append(int(r.integers(0, len(cols))))
    mesh('leaves', v, f, ms, mi)


def broad(h, seed, cols):
    r = np.random.default_rng(seed)
    trunk([(0, 0, 0), (0.1, 0, h * 0.3), (0, 0, h * 0.6)], [0.28, 0.2, 0.12], mat('bark', 0x5E4A38))
    B = [(r.uniform(-1, 1) * h * 0.24, r.uniform(-1, 1) * h * 0.2, h * r.uniform(0.45, 0.80), h * 0.2, h * 0.2, h * 0.16) for _ in range(9)]
    B.append((0, 0, h * 0.66, h * 0.28, h * 0.28, h * 0.24))
    leaves(B, cols, 5200, h * 0.030, seed)


def bush(w, seed, cols, flowers=None):
    r = np.random.default_rng(seed)
    B = [(r.uniform(-1, 1) * w * 0.32, r.uniform(-0.5, 0.5) * w * 0.3, w * r.uniform(0.10, 0.24), w * 0.2, w * 0.2, w * 0.17) for _ in range(7)]
    leaves(B, cols + ([flowers] if flowers else []), 2600, w * 0.030, seed)


def pine(h, seed, cols, snow=False):
    r = np.random.default_rng(seed)
    trunk([(0, 0, 0), (0, 0, h * 0.95)], [0.24, 0.03], mat('bark', 0x4A3828))
    ms = [mat('n%d' % i, c, 0.12) for i, c in enumerate(cols)] + [mat('snow', 0xEEF4F8)]
    v, f, mi = [], [], []
    for lay in range(24):
        t = lay / 23
        z = h * (0.13 + 0.85 * t)
        R = h * 0.21 * (1 - t) ** 0.85 + 0.10
        for i in range(int(11 - 5 * t)):
            az = r.uniform(0, 2 * np.pi)
            d = np.array([math.cos(az), math.sin(az), 0])
            s = np.array([-d[1], d[0], 0])
            L = R * r.uniform(0.75, 1.12)
            for k in range(9):
                q = (k + 0.6) / 9
                p = np.array([0, 0, z]) + d * L * q + np.array([0, 0, -L * 0.42 * q * q])
                w = L * 0.34 * (1 - q * 0.65)
                b = len(v)
                j = r.uniform(-0.05, 0.05, 3) * h * 0.1
                v += [p + s * w + (0, 0, -w * 0.45) + j, p + d * L * 0.17 + (0, 0, -0.03 * h), p - s * w + (0, 0, -w * 0.45) + j, p - d * L * 0.05 + (0, 0, 0.012 * h)]
                f.append((b, b + 1, b + 2, b + 3))
                mi.append(len(cols) if snow and r.random() < 0.55 else int(r.integers(0, len(cols))))
    mesh('needles', v, f, ms, mi)


SHOTS = {
    # name: (builder, metres wide, metres high, pixels high)
    'palm1': (lambda: palm(7.2, 1.3, 24, 1), 7.4, 10.0, 176),
    'palm2': (lambda: palm(5.6, -1.9, 22, 2), 7.6, 8.2, 144),
    'palm3': (lambda: palm(8.8, 0.3, 26, 3), 7.2, 11.6, 200),
    'broad': (lambda: broad(7.0, 5, [0x3F7A33, 0x2F6A2C, 0x5A8E3C]), 6.4, 7.4, 128),
    'bush': (lambda: bush(3.4, 6, [0x3F7A33, 0x4F8A3A, 0x2F6A2C]), 3.8, 1.8, 48),
    'flor': (lambda: bush(3.0, 8, [0x3F7A33, 0x4F8A3A], 0xE0508A), 3.4, 1.7, 48),
    'pine1': (lambda: pine(11.0, 9, [0x2C5438, 0x234A32, 0x3A6344]), 5.8, 11.6, 184),
    'pine2': (lambda: pine(8.0, 10, [0x2C5438, 0x234A32, 0x3A6344]), 4.4, 8.4, 144),
    'snowpine': (lambda: pine(10.0, 11, [0x2C5438, 0x284C38], True), 5.4, 10.6, 168),
}


def render(name):
    fn, w, h, ph = SHOTS[name]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    fn()
    sc.render.engine = 'CYCLES'
    sc.cycles.samples = 48
    sc.cycles.use_denoising = False
    sc.render.film_transparent = True
    sc.view_settings.view_transform = 'Standard'
    sc.render.resolution_y = ph
    sc.render.resolution_x = int(round(ph * w / h))
    cam = bpy.data.cameras.new('c')
    cam.type = 'ORTHO'
    cam.ortho_scale = max(w, h)
    co = bpy.data.objects.new('c', cam)
    co.location = (0, -40, h / 2 - 0.02)
    co.rotation_euler = (math.pi / 2, 0, 0)
    sc.collection.objects.link(co)
    sc.camera = co
    sun = bpy.data.lights.new('s', 'SUN')
    sun.energy = 3.4
    sun.angle = 0.05
    so = bpy.data.objects.new('s', sun)
    so.rotation_euler = (math.radians(48), math.radians(-14), math.radians(-34))
    sc.collection.objects.link(so)
    wd = bpy.data.worlds.new('w')
    sc.world = wd
    wd.use_nodes = True
    wd.node_tree.nodes['Background'].inputs[0].default_value = (0.62, 0.74, 0.92, 1)
    wd.node_tree.nodes['Background'].inputs[1].default_value = 0.75
    sc.render.filepath = os.path.join(OUT, name + '.png')
    sc.render.image_settings.color_mode = 'RGBA'
    bpy.ops.render.render(write_still=True)


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    want = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else list(SHOTS)
    for n in want:
        render(n)
    json.dump({n: dict(w=s[1], h=s[2]) for n, s in SHOTS.items()}, open(os.path.join(OUT, 'sprites.json'), 'w'), indent=1)
