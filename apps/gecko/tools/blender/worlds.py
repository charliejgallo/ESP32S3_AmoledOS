"""
GECKO - the three worlds, rendered from code (Blender 3.3.1, Cycles on Metal).

For each world (jungle, temple, desert):

    tex_pave.png     the lanes: flagstones of 0.6 m, one per cell, 1.2 m a tile
    tex_curb.png     the edge: a raised rim of long blocks running north-south
                     (the packer turns it for east-west), the same in each
                     half of the tile so it reads on either side
    tex_junc.png     a corner's square: a mosaic
    tex_face.png     the causeway's side walls: courses of stone, 2.4 m a tile
    tex_ground.png   the ground far below: canopy, abyss, dunes; 9.6 m a tile
    pano.png         the horizon all round (stage 4b)
    ob_*.png, scen*.png   obstacles and scenery (stage 4c)

Textures are rendered from straight above, lit by the game's sun, at twice
their size (the packer halves them); they tile: everything in them is a
function of the tile's UV through a torus (4D noise on (cos u, sin u, cos v,
sin v)), or of whole cells.

    /Applications/Blender.app/Contents/MacOS/Blender -b -P worlds.py -- --out ../../assets/world [--only jungle] [--part tex]
"""
import bpy
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gecko as G  # noqa: E402
from mathutils import Vector as V  # noqa: E402

ARGS = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []


def arg(name, default):
    return ARGS[ARGS.index(name) + 1] if name in ARGS else default


OUT = os.path.abspath(arg('--out', '/tmp/gecko_world'))
ONLY = arg('--only', '')
PART = arg('--part', 'tex,sprites,pano')
SAMPLES = int(arg('--samples', '48'))
TAU = 2 * math.pi

# colours of each world, sRGB
WORLD = {
    'jungle': dict(stone=0x8A7E64, stone2=0x6E6650, mortar=0x2E2A20, moss=0x5E8A30, moss2=0x9AC050,
                   curb=0x7E8466, accent=0xC8A040, accent2=0x3E7A3A, wall=0x6A6A52, ground=0x2E6A28,
                   ground2=0x7AB840, gap=0x0C2410, fog=0xB4D4C4),
    'temple': dict(stone=0x8E8694, stone2=0x6E6878, mortar=0x2A2630, moss=0x6A6A78, moss2=0x9A92A6,
                   curb=0x7A7486, accent=0xC06A3A, accent2=0xE8B860, wall=0x5E5868, ground=0x141A30,
                   ground2=0x4A5A80, gap=0x04060C, fog=0x86688E),
    'desert': dict(stone=0xC09468, stone2=0xA87A50, mortar=0x6A4A2C, moss=0xE2C08C, moss2=0xF0D8A8,
                   curb=0xB48A60, accent=0x3A8AB0, accent2=0xE8D8B0, wall=0xA87A52, ground=0xC88E48,
                   ground2=0xF4D494, gap=0x7A5024, fog=0xECD6AE),
}


def lin(c):
    return G.srgb(c)


# ---------------------------------------------------------------------------
# Node helpers
# ---------------------------------------------------------------------------

class NT:
    """a little wrapper to write node graphs as expressions"""

    def __init__(self, mat):
        mat.use_nodes = True
        self.t = mat.node_tree
        self.N = self.t.nodes
        self.L = self.t.links
        for n in list(self.N):
            if n.name != 'Material Output':
                self.N.remove(n)
        self.out = self.N['Material Output']
        tc = self.N.new('ShaderNodeTexCoord')
        sep = self.N.new('ShaderNodeSeparateXYZ')
        self.L.new(tc.outputs['UV'], sep.inputs[0])
        self.u, self.v = sep.outputs['X'], sep.outputs['Y']

    def link(self, a, b):
        self.L.new(a, b)

    def val(self, x):
        if isinstance(x, (int, float)):
            n = self.N.new('ShaderNodeValue')
            n.outputs[0].default_value = float(x)
            return n.outputs[0]
        return x

    def math(self, op, a, b=None, clamp=False):
        n = self.N.new('ShaderNodeMath')
        n.operation = op
        n.use_clamp = clamp
        for k, x in enumerate((a, b)):
            if x is None:
                continue
            if isinstance(x, (int, float)):
                n.inputs[k].default_value = float(x)
            else:
                self.L.new(x, n.inputs[k])
        return n.outputs[0]

    def add(self, a, b): return self.math('ADD', a, b)
    def sub(self, a, b): return self.math('SUBTRACT', a, b)
    def mul(self, a, b): return self.math('MULTIPLY', a, b)
    def mn(self, a, b): return self.math('MINIMUM', a, b)
    def mx(self, a, b): return self.math('MAXIMUM', a, b)
    def fract(self, a): return self.math('FRACT', a)
    def floor(self, a): return self.math('FLOOR', a)
    def lt(self, a, b): return self.math('LESS_THAN', a, b)
    def gt(self, a, b): return self.math('GREATER_THAN', a, b)
    def absv(self, a): return self.math('ABSOLUTE', a)

    def smooth(self, a, e0, e1):
        n = self.N.new('ShaderNodeMapRange')
        n.interpolation_type = 'SMOOTHSTEP'
        self.L.new(a, n.inputs['Value'])
        n.inputs['From Min'].default_value = e0
        n.inputs['From Max'].default_value = e1
        return n.outputs['Result']

    def torus(self, fu, fv, r):
        """(u, v) in 0..1 scaled by (fu, fv) turns, onto a torus of radius r:
        a 4D point whose noise tiles. Returns (vector, w)"""
        au = self.mul(self.u, TAU * fu)
        av = self.mul(self.v, TAU * fv)
        cu, su = self.math('COSINE', au), self.math('SINE', au)
        cv, sv = self.math('COSINE', av), self.math('SINE', av)
        comb = self.N.new('ShaderNodeCombineXYZ')
        self.link(self.mul(cu, r), comb.inputs[0])
        self.link(self.mul(su, r), comb.inputs[1])
        self.link(self.mul(cv, r), comb.inputs[2])
        return comb.outputs[0], self.mul(sv, r)

    def noise(self, fu, fv, r, scale=1.0, detail=4.0, rough=0.55):
        vec, w = self.torus(fu, fv, r)
        n = self.N.new('ShaderNodeTexNoise')
        n.noise_dimensions = '4D'
        self.link(vec, n.inputs['Vector'])
        self.link(w, n.inputs['W'])
        n.inputs['Scale'].default_value = scale
        n.inputs['Detail'].default_value = detail
        n.inputs['Roughness'].default_value = rough
        return n.outputs['Fac']

    def voronoi(self, fu, fv, r, scale=1.0, feature='F1', out='Distance'):
        vec, w = self.torus(fu, fv, r)
        n = self.N.new('ShaderNodeTexVoronoi')
        n.voronoi_dimensions = '4D'
        n.feature = feature
        self.link(vec, n.inputs['Vector'])
        self.link(w, n.inputs['W'])
        n.inputs['Scale'].default_value = scale
        return n.outputs[out]

    def white(self, a, b):
        """a random 0..1 per whole cell (a, b)"""
        comb = self.N.new('ShaderNodeCombineXYZ')
        self.link(a, comb.inputs[0])
        self.link(b, comb.inputs[1])
        n = self.N.new('ShaderNodeTexWhiteNoise')
        n.noise_dimensions = '3D'
        self.link(comb.outputs[0], n.inputs['Vector'])
        return n.outputs['Value']

    def mix(self, fac, a, b):
        n = self.N.new('ShaderNodeMixRGB')
        self.link(self.val(fac) if isinstance(fac, (int, float)) else fac, n.inputs['Fac'])
        for k, c in ((1, a), (2, b)):
            if isinstance(c, int):
                n.inputs['Color%d' % k].default_value = lin(c)
            else:
                self.link(c, n.inputs['Color%d' % k])
        return n.outputs[0]

    def scale_col(self, c, f):
        n = self.N.new('ShaderNodeMixRGB')
        n.blend_type = 'MULTIPLY'
        n.inputs['Fac'].default_value = 1.0
        self.link(c, n.inputs['Color1']) if not isinstance(c, int) else None
        if isinstance(c, int):
            n.inputs['Color1'].default_value = lin(c)
        comb = self.N.new('ShaderNodeCombineXYZ')
        for k in range(3):
            self.link(f, comb.inputs[k])
        self.link(comb.outputs[0], n.inputs['Color2'])
        return n.outputs[0]

    def finish(self, color, height, strength=1.0, rough=0.8):
        b = self.N.new('ShaderNodeBsdfPrincipled')
        self.link(color, b.inputs['Base Color'])
        b.inputs['Roughness'].default_value = rough
        b.inputs['Specular'].default_value = 0.2
        bump = self.N.new('ShaderNodeBump')
        bump.inputs['Strength'].default_value = strength
        bump.inputs['Distance'].default_value = 0.02
        self.link(height, bump.inputs['Height'])
        self.link(bump.outputs['Normal'], b.inputs['Normal'])
        self.link(b.outputs[0], self.out.inputs['Surface'])


# ---------------------------------------------------------------------------
# The textures
# ---------------------------------------------------------------------------

def edge_dist(nt, n_u, n_v, ofs_u=None):
    """per whole cell of an n_u x n_v grid over the tile: the distance to
    the cell's nearest edge (in tile units / cell size), and the cell id"""
    su = nt.mul(nt.u, n_u)
    if ofs_u is not None:
        su = nt.add(su, ofs_u)
    sv = nt.mul(nt.v, n_v)
    fu, fv = nt.fract(su), nt.fract(sv)
    e = nt.mn(nt.mn(fu, nt.sub(1.0, fu)), nt.mn(fv, nt.sub(1.0, fv)))
    return e, nt.floor(su), nt.floor(sv)


def mat_pave(w, theme):
    m = bpy.data.materials.new('pave')
    nt = NT(m)
    e, cu, cv = edge_dist(nt, 2, 2)
    stone_var = nt.white(cu, cv)
    n1 = nt.noise(1, 1, 1.0, scale=2.2)
    n2 = nt.noise(3, 3, 1.0, scale=3.0, detail=6)
    mortar = nt.lt(e, 0.04)
    bevel = nt.smooth(e, 0.03, 0.12)
    height = nt.add(nt.mul(bevel, 0.7), nt.mul(n2, 0.3))
    height = nt.mul(height, nt.sub(1.0, mortar))
    base = nt.mix(stone_var, w['stone2'], w['stone'])
    base = nt.scale_col(base, nt.add(0.72, nt.mul(n1, 0.55)))
    if theme == 'jungle':
        moss = nt.gt(nt.add(n1, nt.mul(nt.sub(0.2, e), 1.2)), 0.68)
        base = nt.mix(moss, base, nt.mix(n2, w['moss'], w['moss2']))
    elif theme == 'desert':
        sand = nt.gt(nt.add(nt.noise(2, 2, 1.0, scale=2.5), nt.mul(nt.sub(0.15, e), 2.0)), 0.72)
        base = nt.mix(sand, base, w['moss2'])
        height = nt.mix(sand, height, nt.val(0.35)) if False else height
    else:
        # temple: a carved groove round each slab
        groove = nt.math('MULTIPLY', nt.gt(e, 0.10), nt.lt(e, 0.125))
        height = nt.sub(height, nt.mul(groove, 0.4))
        base = nt.mix(groove, base, w['stone2'])
    base = nt.mix(mortar, base, w['mortar'])
    nt.finish(base, height, strength=0.9)
    return m


def mat_curb(w, theme):
    """north-south: across is u, along is v; two identical strips (cells)"""
    m = bpy.data.materials.new('curb')
    nt = NT(m)
    a = nt.fract(nt.mul(nt.u, 2))                       # across the strip, 0..1
    blk = nt.mul(nt.v, 3)                               # three blocks a tile along
    fb = nt.fract(blk)
    joint = nt.mn(fb, nt.sub(1.0, fb))
    rim = nt.mn(a, nt.sub(1.0, a))
    n1 = nt.noise(1, 1, 1.0, scale=2.5)
    height = nt.mul(nt.smooth(rim, 0.04, 0.22), nt.smooth(joint, 0.01, 0.06))
    height = nt.add(height, nt.mul(n1, 0.15))
    var = nt.white(nt.floor(nt.mul(nt.u, 2)), nt.floor(blk))
    base = nt.mix(var, w['curb'], w['stone'])
    base = nt.scale_col(base, nt.add(0.80, nt.mul(n1, 0.4)))
    # the top lighter, the sides falling away darker
    base = nt.scale_col(base, nt.add(0.55, nt.mul(nt.smooth(rim, 0.03, 0.2), 0.55)))
    if theme == 'jungle':
        moss = nt.gt(nt.add(nt.noise(2, 2, 1.0, scale=3.0), nt.mul(nt.sub(0.1, rim), 2.0)), 0.7)
        base = nt.mix(moss, base, w['moss'])
    nt.finish(base, height, strength=1.2)
    return m


def mat_junc(w, theme):
    m = bpy.data.materials.new('junc')
    nt = NT(m)
    # a medallion per tile: rings and rays round the tile's centre
    du, dv = nt.sub(nt.u, 0.5), nt.sub(nt.v, 0.5)
    r = nt.math('SQRT', nt.add(nt.mul(du, du), nt.mul(dv, dv)))
    ang = nt.math('ARCTAN2', dv, du)
    rays = nt.gt(nt.math('SINE', nt.mul(ang, 8.0)), 0.55)
    ring1 = nt.math('MULTIPLY', nt.gt(r, 0.30), nt.lt(r, 0.34))
    ring2 = nt.lt(r, 0.12)
    inlay = nt.mx(nt.mx(ring1, ring2), nt.math('MULTIPLY', rays, nt.math('MULTIPLY', nt.gt(r, 0.14), nt.lt(r, 0.28))))
    # small square tesserae everywhere
    e, cu, cv = edge_dist(nt, 16, 16)
    tess = nt.white(cu, cv)
    n1 = nt.noise(1, 1, 1.0, scale=2.0)
    base = nt.mix(tess, w['stone2'], w['stone'])
    base = nt.mix(inlay, base, nt.mix(tess, w['accent'], w['accent2']))
    base = nt.scale_col(base, nt.add(0.8, nt.mul(n1, 0.35)))
    base = nt.mix(nt.lt(e, 0.08), base, w['mortar'])
    height = nt.add(nt.mul(nt.smooth(e, 0.05, 0.2), 0.5), nt.mul(inlay, 0.2))
    nt.finish(base, height, strength=0.7, rough=0.6)
    return m


def mat_face(w, theme):
    """the side walls, seen from the side: 8 courses of 0.3 m, 4 blocks a
    course, running bond (the tile is 2.4 m)"""
    m = bpy.data.materials.new('face')
    nt = NT(m)
    row = nt.floor(nt.mul(nt.v, 8))
    par = nt.mul(nt.math('MODULO', row, 2.0), 0.5)
    e, cu, cv = edge_dist(nt, 4, 8, ofs_u=par)
    var = nt.white(nt.math('MODULO', nt.add(cu, 4.0), 4.0), cv)
    n1 = nt.noise(1, 1, 1.0, scale=2.5)
    n2 = nt.noise(2, 4, 1.0, scale=3.0, detail=6)
    height = nt.add(nt.mul(nt.smooth(e, 0.02, 0.12), 0.7), nt.mul(n2, 0.3))
    base = nt.mix(var, w['wall'], w['stone2'])
    base = nt.scale_col(base, nt.add(0.7, nt.mul(n1, 0.6)))
    if theme == 'jungle':
        # vines hanging: streaks down the wall
        vine = nt.gt(nt.noise(6, 1, 1.0, scale=2.0, detail=2), 0.62)
        base = nt.mix(vine, base, nt.mix(n2, w['moss'], w['accent2']))
    elif theme == 'desert':
        strata = nt.math('SINE', nt.add(nt.mul(nt.v, TAU * 5), nt.mul(n1, 3.0)))
        base = nt.scale_col(base, nt.add(0.9, nt.mul(strata, 0.12)))
    else:
        band = nt.math('MULTIPLY', nt.gt(nt.fract(nt.mul(nt.v, 2)), 0.44), nt.lt(nt.fract(nt.mul(nt.v, 2)), 0.56))
        base = nt.mix(nt.mul(band, 0.5), base, w['accent'])
    base = nt.mix(nt.lt(e, 0.03), base, w['mortar'])
    nt.finish(base, height, strength=1.0)
    return m


def mat_ground(w, theme):
    m = bpy.data.materials.new('ground')
    nt = NT(m)
    if theme == 'jungle':
        # crowns of trees: Voronoi cells as domes, leafy bumps, dark gaps
        d = nt.voronoi(1, 1, 1.0, scale=4.0)
        dome = nt.math('SQRT', nt.math('MAXIMUM', nt.sub(1.0, nt.mul(nt.mul(d, d), 3.2)), 0.0))
        leaf = nt.noise(4, 4, 1.0, scale=4.0, detail=8)
        cell = nt.voronoi(1, 1, 1.0, scale=4.0, out='Color')
        sepc = nt.N.new('ShaderNodeSeparateRGB')
        nt.link(cell, sepc.inputs[0])
        base = nt.mix(sepc.outputs['R'], w['ground'], w['ground2'])
        base = nt.mix(nt.mul(sepc.outputs['G'], 0.5), base, w['moss'])
        base = nt.scale_col(base, nt.add(0.55, nt.mul(leaf, 0.7)))
        base = nt.mix(nt.lt(dome, 0.12), base, w['gap'])
        height = nt.add(nt.mul(dome, 0.8), nt.mul(leaf, 0.35))
        nt.finish(base, height, strength=1.0, rough=0.7)
    elif theme == 'temple':
        mist = nt.noise(1, 1, 1.0, scale=1.6, detail=5)
        rub = nt.voronoi(3, 3, 1.0, scale=3.0)
        base = nt.mix(nt.smooth(mist, 0.45, 0.75), w['gap'], w['ground'])
        base = nt.mix(nt.mul(nt.smooth(mist, 0.6, 0.85), 0.8), base, w['ground2'])
        height = nt.mul(nt.sub(1.0, rub), 0.3)
        nt.finish(base, height, strength=0.4, rough=0.9)
    else:
        swell = nt.noise(1, 1, 1.0, scale=1.2, detail=2)
        rip = nt.math('SINE', nt.add(nt.mul(nt.add(nt.mul(nt.u, 9.0), nt.mul(nt.v, 3.0)), TAU),
                                     nt.mul(swell, 8.0)))
        height = nt.add(nt.mul(swell, 1.0), nt.mul(rip, 0.06))
        base = nt.mix(swell, w['ground'], w['ground2'])
        nt.finish(base, height, strength=1.6, rough=0.9)
    return m


TEXTURES = [('pave', 1.2, 256, mat_pave), ('curb', 1.2, 256, mat_curb), ('junc', 1.2, 256, mat_junc),
            ('face', 2.4, 256, mat_face), ('ground', 9.6, 512, mat_ground)]


def setup():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    ok = False
    try:
        pr = bpy.context.preferences.addons['cycles'].preferences
        pr.compute_device_type = 'METAL'
        pr.get_devices()
        for d in pr.devices:
            d.use = (d.type == 'METAL')
            ok = ok or d.use
    except Exception as e:  # noqa
        print('GPU setup failed:', e)
    sc.cycles.device = 'GPU' if ok else 'CPU'
    sc.cycles.samples = SAMPLES
    sc.cycles.use_denoising = True
    sc.cycles.denoiser = 'OPENIMAGEDENOISE'
    sc.view_settings.view_transform = 'Standard'
    sc.render.dither_intensity = 0.0
    sc.render.image_settings.file_format = 'PNG'
    w = bpy.data.worlds.new('sky')
    sc.world = w
    w.use_nodes = True
    w.node_tree.nodes['Background'].inputs['Color'].default_value = (0.75, 0.82, 0.95, 1)
    w.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.35
    sun = bpy.data.lights.new('sun', 'SUN')
    sun.energy = 2.6
    sun.angle = math.radians(5)
    so = G.link(bpy.data.objects.new('sun', sun))
    so.rotation_mode = 'QUATERNION'
    return sc, so


def aim_sun(so, el_deg, az_deg):
    el, az = math.radians(el_deg), math.radians(az_deg)
    d = V((math.cos(el) * math.cos(az), math.cos(el) * math.sin(az), math.sin(el)))
    so.rotation_quaternion = (-d).to_track_quat('-Z', 'Y')


def clear():
    for o in list(bpy.data.objects):
        if o.type not in ('LIGHT',):
            bpy.data.objects.remove(o)


def render_texture(sc, so, theme, name, size_m, px, fn):
    clear()
    me = bpy.data.meshes.new(name)
    h = size_m / 2
    me.from_pydata([(-h, -h, 0), (h, -h, 0), (h, h, 0), (-h, h, 0)], [], [(0, 1, 2, 3)])
    uv = me.uv_layers.new()
    for k, c in enumerate(((0, 0), (1, 0), (1, 1), (0, 1))):
        uv.data[k].uv = c
    o = G.link(bpy.data.objects.new(name, me))
    o.data.materials.append(fn(WORLD[theme], theme))
    cd = bpy.data.cameras.new('cam')
    cd.type = 'ORTHO'
    cd.ortho_scale = size_m
    co = G.link(bpy.data.objects.new('cam', cd))
    co.location = (0, 0, 5)
    sc.camera = co
    sc.render.resolution_x = sc.render.resolution_y = px
    sc.render.film_transparent = False
    sc.render.image_settings.color_mode = 'RGB'
    # the walls are lit across them; the ground from the game's sun
    if name == 'face':
        aim_sun(so, 40, 135)
    else:
        aim_sun(so, 55, 225)
    sc.render.filepath = os.path.join(OUT, theme, 'tex_%s.png' % name)
    bpy.ops.render.render(write_still=True)


# ---------------------------------------------------------------------------
# Sprites: obstacles, scenery, coins (final colour, alpha)
# ---------------------------------------------------------------------------

def obj_mat(name, c1, c2, scale=3.0, bump=0.6, rough=0.75, metal=0.0, moss=None, bands=None):
    """a material in the object's own space: two colours mixed by noise, a
    bump, moss on top, horizontal bands"""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    N, L = m.node_tree.nodes, m.node_tree.links
    b = N['Principled BSDF']
    b.inputs['Roughness'].default_value = rough
    b.inputs['Metallic'].default_value = metal
    tc = N.new('ShaderNodeTexCoord')
    nz = N.new('ShaderNodeTexNoise')
    nz.inputs['Scale'].default_value = scale
    nz.inputs['Detail'].default_value = 6
    L.new(tc.outputs['Object'], nz.inputs['Vector'])
    mix = N.new('ShaderNodeMixRGB')
    L.new(nz.outputs['Fac'], mix.inputs['Fac'])
    mix.inputs['Color1'].default_value = lin(c1)
    mix.inputs['Color2'].default_value = lin(c2)
    col = mix.outputs[0]
    if bands:
        sep = N.new('ShaderNodeSeparateXYZ')
        L.new(tc.outputs['Object'], sep.inputs[0])
        s = N.new('ShaderNodeMath')
        s.operation = 'SINE'
        mul = N.new('ShaderNodeMath')
        mul.operation = 'MULTIPLY'
        mul.inputs[1].default_value = bands[0]
        L.new(sep.outputs['Z'], mul.inputs[0])
        L.new(mul.outputs[0], s.inputs[0])
        mb = N.new('ShaderNodeMixRGB')
        L.new(s.outputs[0], mb.inputs['Fac'])
        L.new(col, mb.inputs['Color1'])
        mb.inputs['Color2'].default_value = lin(bands[1])
        mb.inputs['Fac'].default_value = 0.3
        col = mb.outputs[0]
    if moss:
        geo = N.new('ShaderNodeNewGeometry')
        sep = N.new('ShaderNodeSeparateXYZ')
        L.new(geo.outputs['Normal'], sep.inputs[0])
        add = N.new('ShaderNodeMath')
        add.operation = 'ADD'
        L.new(sep.outputs['Z'], add.inputs[0])
        L.new(nz.outputs['Fac'], add.inputs[1])
        gt = N.new('ShaderNodeMath')
        gt.operation = 'GREATER_THAN'
        gt.inputs[1].default_value = 1.05
        L.new(add.outputs[0], gt.inputs[0])
        mm = N.new('ShaderNodeMixRGB')
        L.new(gt.outputs[0], mm.inputs['Fac'])
        L.new(col, mm.inputs['Color1'])
        mm.inputs['Color2'].default_value = lin(moss)
        col = mm.outputs[0]
    L.new(col, b.inputs['Base Color'])
    bp = N.new('ShaderNodeBump')
    bp.inputs['Strength'].default_value = bump
    L.new(nz.outputs['Fac'], bp.inputs['Height'])
    L.new(bp.outputs['Normal'], b.inputs['Normal'])
    return m


def put(o, mat):
    o.data.materials.clear()
    o.data.materials.append(mat)
    for p in o.data.polygons:
        p.use_smooth = True
    return o


def cyl(r, depth, loc, rot=(0, 0, 0), verts=32, r2=None):
    if r2 is None:
        bpy.ops.mesh.primitive_cylinder_add(vertices=verts, radius=r, depth=depth, location=loc, rotation=rot)
    else:
        bpy.ops.mesh.primitive_cone_add(vertices=verts, radius1=r, radius2=r2, depth=depth, location=loc, rotation=rot)
    return bpy.context.active_object


def box(sx, sy, sz, loc, bevel=0.04):
    bpy.ops.mesh.primitive_cube_add(size=1, location=loc)
    o = bpy.context.active_object
    o.scale = (sx, sy, sz)
    bpy.ops.object.transform_apply(scale=True)
    if bevel:
        m = o.modifiers.new('bev', 'BEVEL')
        m.width = bevel
        m.segments = 3
    return o


def blob(r, loc, scale=(1, 1, 1), rough=0.25, seed=0, sub=3):
    """a lumpy sphere: rocks, crowns"""
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=sub, radius=r, location=loc)
    o = bpy.context.active_object
    o.scale = scale
    tex = bpy.data.textures.new('lump%d' % seed, 'CLOUDS')
    tex.noise_scale = r * 0.6
    tex.noise_depth = 2
    d = o.modifiers.new('lump', 'DISPLACE')
    d.texture = tex
    d.strength = r * rough
    d.mid_level = 0.5
    o.modifiers.new('sub', 'SUBSURF').levels = 1
    return o


def flutes(o, n=12, depth=0.04):
    """a column's flutes: a wave round it, by a displace of a stripes texture"""
    tex = bpy.data.textures.new('flute', 'WOOD')
    tex.wood_type = 'RINGS'
    tex.noise_basis_2 = 'SIN'
    d = o.modifiers.new('flute', 'DISPLACE')
    d.texture = tex
    d.strength = depth
    return o


def obstacle_set(theme):
    """name -> (builder, width m, height m, elevation deg)"""
    w = WORLD[theme]
    S = {}
    if theme == 'jungle':
        bark = obj_mat('bark', 0x4A3220, 0x7A5A3A, scale=6, bump=0.8, moss=0x5E8A30)
        rock = obj_mat('rock', 0x5A5A4A, 0x8A8A70, scale=3, bump=0.6, moss=0x5E8A30)
        leaf = obj_mat('leaf', 0x2E6A22, 0x6AA83A, scale=4, bump=0.9)
        vine = obj_mat('vine', 0x2E5A1E, 0x5E8A30, scale=8)
        S['log'] = (lambda: [put(cyl(0.27, 3.3, (0, 0, 0.27), rot=(0, math.pi / 2, 0)), bark)], 3.6, 0.8)
        S['rock'] = (lambda: [put(blob(0.42, (0, 0, 0.22), (1.2, 0.9, 0.62), seed=1), rock)], 1.2, 0.8)

        def beam():
            out = [put(cyl(0.2, 1.5, (s * 2.0, 0, 0.75), verts=24, r2=None), bark) for s in (-1, 1)]
            out.append(put(cyl(0.2, 4.4, (0, 0, 1.25), rot=(0, math.pi / 2, 0)), bark))
            for k, x in enumerate((-1.3, -0.5, 0.4, 1.2)):
                out.append(put(cyl(0.025, 0.35 + 0.1 * (k % 2), (x, -0.05, 1.0), verts=8), vine))
            return out
        S['beam'] = (beam, 4.6, 1.7)

        def block():
            out = [put(blob(0.48, (0, 0, 0.95), (1.0, 0.85, 2.0), rough=0.15, seed=2), rock)]
            out.append(put(blob(0.25, (0.1, -0.2, 1.75), (1.2, 1.0, 0.6), seed=3), leaf))
            return out
        S['block'] = (block, 1.3, 2.1)
    elif theme == 'temple':
        st = obj_mat('stone', 0x6E6878, 0xA8A0B0, scale=5, bump=0.5)
        st2 = obj_mat('stone2', 0x5A5466, 0x8E8696, scale=3, bump=0.6, moss=0x6E8A50)
        gold = obj_mat('gold', 0xB8862A, 0xF0C860, scale=8, bump=0.2, rough=0.3, metal=0.9)
        S['log'] = (lambda: [put(flutes(cyl(0.3, 3.3, (0, 0, 0.3), rot=(0, math.pi / 2, 0), verts=48)), st)], 3.6, 0.8)
        S['rock'] = (lambda: [put(box(0.8, 0.6, 0.45, (0, 0, 0.225), bevel=0.06), st2),
                              put(box(0.4, 0.35, 0.25, (0.25, -0.1, 0.55), bevel=0.04), st2)], 1.1, 0.9)

        def beam():
            out = [put(flutes(cyl(0.24, 1.45, (s * 2.0, 0, 0.72), verts=40)), st) for s in (-1, 1)]
            out.append(put(box(4.6, 0.45, 0.4, (0, 0, 1.25)), st2))
            out.append(put(box(1.0, 0.05, 0.16, (0, -0.24, 1.25), bevel=0.01), gold))
            return out
        S['beam'] = (beam, 4.8, 1.7)

        def block():
            out = [put(box(0.8, 0.7, 0.4, (0, 0, 0.2)), st2)]
            out.append(put(blob(0.32, (0, 0, 0.85), (1.0, 0.8, 1.4), rough=0.1, seed=4), st))
            out.append(put(blob(0.24, (0, 0, 1.55), (1.0, 1.0, 1.1), rough=0.08, seed=5), st))
            out.append(put(box(0.5, 0.05, 0.08, (0, -0.24, 1.6), bevel=0.01), gold))
            return out
        S['block'] = (block, 1.1, 2.0)
    else:
        wood = obj_mat('wood', 0x6A4A2C, 0xA07850, scale=9, bump=0.6)
        sand = obj_mat('sandstone', 0x9A6A44, 0xD0A070, scale=3, bump=0.6, bands=(9.0, 0x8A5A38))
        cact = obj_mat('cactus', 0x3E7A3A, 0x6AA84A, scale=10, bump=0.4)
        S['log'] = (lambda: [put(box(3.3, 0.6, 0.5, (0, 0, 0.25), bevel=0.08), sand)], 3.6, 0.8)
        S['rock'] = (lambda: [put(blob(0.45, (0, 0, 0.24), (1.15, 0.9, 0.6), seed=6), sand)], 1.2, 0.8)

        def beam():
            out = [put(box(0.22, 0.22, 1.5, (s * 2.0, 0, 0.75), bevel=0.02), wood) for s in (-1, 1)]
            out.append(put(box(4.4, 0.24, 0.3, (0, 0, 1.25), bevel=0.02), wood))
            return out
        S['beam'] = (beam, 4.6, 1.7)

        def block():
            out = [put(cyl(0.22, 1.9, (0, 0, 0.95), r2=0.2), cact)]
            out.append(put(cyl(0.1, 0.5, (0.32, 0, 1.05), verts=16), cact))
            out.append(put(cyl(0.1, 0.4, (-0.3, 0, 1.25), verts=16), cact))
            out.append(put(cyl(0.11, 0.24, (0.19, 0, 0.82), rot=(0, math.pi / 2, 0), verts=16), cact))
            out.append(put(cyl(0.11, 0.2, (-0.17, 0, 1.06), rot=(0, math.pi / 2, 0), verts=16), cact))
            return out
        S['block'] = (block, 1.0, 2.1)
    return S


def scenery_set(theme):
    """three tall things standing on the ground, ~20-25 m"""
    S = {}
    if theme == 'jungle':
        bark = obj_mat('bark', 0x3A2818, 0x6A4A2E, scale=2, bump=0.8, moss=0x4E7A2A)
        leaf = obj_mat('leaf', 0x1E5218, 0x5E9A32, scale=1.2, bump=1.0)
        for k in range(3):
            def tree(k=k):
                h = 20 + 2.5 * k
                out = [put(cyl(0.9 + 0.15 * k, h, (0, 0, h / 2), r2=0.5), bark)]
                for j in range(3):
                    a = j * 2.1 + k
                    out.append(put(cyl(0.6, 3.0, (math.cos(a) * 1.0, math.sin(a) * 1.0, 1.2), r2=0.1), bark))
                for j, (dx, dz, r) in enumerate(((0, 0, 4.2), (-2.6, -1.4, 3.0), (2.6, -1.0, 3.2), (0.8, 1.6, 2.6))):
                    out.append(put(blob(r, (dx, 0, h + dz), (1.0, 0.9, 0.75), rough=0.45, seed=10 + j + 4 * k), leaf))
                return out
            S['scen%d' % k] = (tree, 12.0, 27.0 + 2.5 * k)
    elif theme == 'temple':
        st = obj_mat('stone', 0x5E5868, 0x9A92A6, scale=1.5, bump=0.6, moss=0x5E7A4A)
        for k in range(3):
            def column(k=k):
                h = 17 + 3 * k
                out = [put(flutes(cyl(1.1, h, (0, 0, h / 2), verts=48), depth=0.12), st)]
                out.append(put(box(2.8, 2.8, 0.8, (0, 0, h + 0.4), bevel=0.1), st))
                if k != 1:
                    out.append(put(box(1.6, 1.4, 1.2, (0.3, 0, h + 1.3), bevel=0.15), st))   # a broken lintel
                return out
            S['scen%d' % k] = (column, 4.0, 22.0 + 3 * k)
    else:
        sand = obj_mat('sandstone', 0x8A5232, 0xD08C5C, scale=0.8, bump=0.7, bands=(1.8, 0x6A3A22))
        for k in range(3):
            def spire(k=k):
                # a hoodoo: a lumpy banded column narrowing up, a cap on top
                h = 16 + 3 * k
                col = cyl(1.9 - 0.2 * k, h, (0, 0, h / 2), verts=32, r2=0.9)
                sub = col.modifiers.new('sub', 'SUBSURF')
                sub.subdivision_type = 'SIMPLE'
                sub.levels = 4
                tex = bpy.data.textures.new('hood%d' % k, 'CLOUDS')
                tex.noise_scale = 1.2
                dsp = col.modifiers.new('lump', 'DISPLACE')
                dsp.texture = tex
                dsp.strength = 0.7
                dsp.mid_level = 0.5
                out = [put(col, sand)]
                out.append(put(blob(1.5, (0.2, 0, h - 0.3), (1.3, 1.1, 0.55), rough=0.2, seed=28 + k), sand))
                return out
            S['scen%d' % k] = (spire, 6.0, 20.0 + 3 * k)
    return S


def coin_frames():
    gold = obj_mat('coin', 0xE8A830, 0xFFE070, scale=12, bump=0.15, rough=0.35, metal=0.25)
    b = gold.node_tree.nodes['Principled BSDF']
    b.inputs['Emission'].default_value = lin(0xFFC830)
    b.inputs['Emission Strength'].default_value = 0.35
    out = []
    for i in range(8):
        def coin(i=i):
            a = i * math.pi / 8
            o = put(cyl(0.28, 0.06, (0, 0, 0.28), rot=(math.pi / 2, 0, a), verts=40), gold)
            bev = o.modifiers.new('bev', 'BEVEL')
            bev.width = 0.015
            bev.segments = 2
            s = put(cyl(0.16, 0.08, (0, 0, 0.28), rot=(math.pi / 2, 0, a), verts=5), gold)
            return [o, s]
        out.append(('coin%d' % i, coin, 0.7, 0.7))
    return out


def render_sprite(sc, so, theme, name, fn, width_m, height_m, ppm, elev, meta):
    clear()
    objs = fn()
    bpy.context.view_layer.update()
    cd = bpy.data.cameras.new('cam')
    cd.type = 'ORTHO'
    cd.sensor_fit = 'HORIZONTAL'
    cd.ortho_scale = width_m
    co = G.link(bpy.data.objects.new('cam', cd))
    e = math.radians(elev)
    # looking along +Y, pitched down by 'elev'; the frame's centre at half
    # the height above the foot
    tgt = V((0, 0, height_m * 0.45))
    d = V((0, math.cos(e), -math.sin(e)))
    co.location = tgt - d * 60
    co.rotation_mode = 'QUATERNION'
    co.rotation_quaternion = d.to_track_quat('-Z', 'Y')
    sc.camera = co
    vis_h = height_m * math.cos(e) + 1.2 * math.sin(e)
    sc.render.resolution_x = max(8, int(round(width_m * ppm)))
    sc.render.resolution_y = max(8, int(round(vis_h * ppm)))
    sc.render.film_transparent = True
    sc.render.image_settings.color_mode = 'RGBA'
    aim_sun(so, 55, 225)
    from bpy_extras.object_utils import world_to_camera_view
    bpy.context.view_layer.update()         # the camera's matrix, before projecting
    p = world_to_camera_view(sc, co, V((0, 0, 0)))
    ax = p.x * sc.render.resolution_x
    ay = (1.0 - p.y) * sc.render.resolution_y
    path = os.path.join(OUT, theme, '%s.png' % name) if theme else os.path.join(OUT, '%s.png' % name)
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    meta[(theme + '/' if theme else '') + name] = dict(ax=round(ax, 1), ay=round(ay, 1), ppm=ppm,
                                                      w=width_m, h=height_m)


# ---------------------------------------------------------------------------
# The horizon all round: 1536 x 72, 360 degrees wide and 16.9 up from the
# horizon (the game's 0.23 degrees a pixel, near its own 0.19 at the
# centre); the sky stays the game's gradient (alpha 0 here)
# ---------------------------------------------------------------------------

PANO_W, PANO_H = 1536, 72


def far_mat(name, c1, c2, fog, scale=0.01, near=150.0, far=2600.0, bands=None):
    """a far thing's material: shaded, then lost in the world's haze with
    the distance from the camera"""
    m = obj_mat(name, c1, c2, scale=scale, bump=0.3, bands=bands)
    N, L = m.node_tree.nodes, m.node_tree.links
    b = N['Principled BSDF']
    out = N['Material Output']
    cam = N.new('ShaderNodeCameraData')
    mr = N.new('ShaderNodeMapRange')
    L.new(cam.outputs['View Distance'], mr.inputs['Value'])
    mr.inputs['From Min'].default_value = near
    mr.inputs['From Max'].default_value = far
    mr.inputs['To Min'].default_value = 0.0
    mr.inputs['To Max'].default_value = 0.9
    em = N.new('ShaderNodeEmission')
    em.inputs['Color'].default_value = lin(fog)
    em.inputs['Strength'].default_value = 1.0
    mx = N.new('ShaderNodeMixShader')
    L.new(mr.outputs['Result'], mx.inputs['Fac'])
    L.new(b.outputs[0], mx.inputs[1])
    L.new(em.outputs[0], mx.inputs[2])
    L.new(mx.outputs[0], out.inputs['Surface'])
    return m


def terrain(name, inner, outer, height, mat, seed, scale=0.004, sharp=1.0):
    """a ring of mountains: a disc subdivided, its height a noise that grows
    from the inner radius out"""
    import bmesh
    me = bpy.data.meshes.new(name)
    bm = bmesh.new()
    rings, segs = 40, 256
    verts = []
    tex = bpy.data.textures.new('t' + name, 'CLOUDS')
    tex.noise_scale = 1.0
    tex.noise_depth = 4
    from mathutils import noise
    for i in range(rings + 1):
        r = inner + (outer - inner) * (i / rings) ** 1.3
        row = []
        for j in range(segs):
            a = TAU * j / segs
            x, y = math.cos(a) * r, math.sin(a) * r
            n = noise.noise(V((x * scale + seed, y * scale - seed, seed * 0.37)))
            n2 = noise.noise(V((x * scale * 3.1 + seed, y * scale * 3.1, 1.7 + seed)))
            hgt = max(0.0, (0.55 + 0.6 * n + 0.25 * n2)) ** sharp * height * min(1.0, (r - inner) / (outer * 0.15))
            row.append(bm.verts.new((x, y, hgt - 3.0)))
        verts.append(row)
    for i in range(rings):
        for j in range(segs):
            a, b = verts[i][j], verts[i][(j + 1) % segs]
            c, d = verts[i + 1][(j + 1) % segs], verts[i + 1][j]
            bm.faces.new((a, b, c, d))
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = True
    o = G.link(bpy.data.objects.new(name, me))
    o.data.materials.append(mat)
    return o


def pano_scene(theme):
    w = WORLD[theme]
    import random
    rnd = random.Random(7 + len(theme))
    if theme == 'jungle':
        terrain('far', 900, 4000, 520, far_mat('mtn', 0x2E5A36, 0x5E8A5A, w['fog'], near=600, far=3600), 3.1)
        terrain('near', 250, 900, 130, far_mat('hill', 0x1E4A1E, 0x3E7A2E, w['fog'], near=150, far=1100), 8.4)
    elif theme == 'temple':
        terrain('far', 900, 4000, 420, far_mat('mtn', 0x2A2238, 0x4A3A5A, w['fog'], near=500, far=3600), 5.2, sharp=1.6)
        st = far_mat('ruin', 0x3E3448, 0x6A5A76, w['fog'], near=200, far=1400)
        for k in range(26):
            a = rnd.uniform(0, TAU)
            r = rnd.uniform(260, 1100)
            h = rnd.uniform(40, 150)
            x, y = math.cos(a) * r, math.sin(a) * r
            put(box(rnd.uniform(12, 30), rnd.uniform(12, 30), h, (x, y, h / 2 - 3), bevel=0), st)
            if rnd.random() < 0.6:
                put(cyl(rnd.uniform(4, 9), h * 0.5, (x, y, h + h * 0.25 - 3), verts=8, r2=0.5), st)
    else:
        terrain('far', 900, 4000, 180, far_mat('dune', 0xC08A50, 0xE8C088, w['fog'], near=500, far=3400), 2.3)
        mesa = far_mat('mesa', 0x9A5232, 0xC87A4A, w['fog'], near=200, far=2400, bands=(0.12, 0x7A3A22))
        for k in range(14):
            a = rnd.uniform(0, TAU)
            r = rnd.uniform(380, 1800)
            h = rnd.uniform(50, 160)
            x, y = math.cos(a) * r, math.sin(a) * r
            o = put(cyl(rnd.uniform(40, 140), h, (x, y, h / 2 - 3), verts=24, r2=None), mesa)
            o.scale = (1.0, rnd.uniform(0.5, 1.0), 1.0)


def render_pano(sc, so, theme):
    clear()
    pano_scene(theme)
    cd = bpy.data.cameras.new('pano')
    cd.type = 'PANO'
    try:
        cd.panorama_type = 'EQUIRECTANGULAR'          # 4.x
    except Exception:
        cd.cycles.panorama_type = 'EQUIRECTANGULAR'   # 3.x
    top = math.radians(PANO_H * 360.0 / PANO_W)
    for tgt in (cd, getattr(cd, 'cycles', None)):
        if tgt is None:
            continue
        for k, v in (('latitude_min', 0.0), ('latitude_max', top), ('longitude_min', -math.pi), ('longitude_max', math.pi)):
            try:
                setattr(tgt, k, v)
            except Exception:
                pass
    co = G.link(bpy.data.objects.new('cam', cd))
    co.location = (0, 0, 2.5)
    co.rotation_euler = (math.radians(90), 0, 0)
    sc.camera = co
    sc.render.resolution_x, sc.render.resolution_y = PANO_W, PANO_H
    sc.render.film_transparent = True
    sc.render.image_settings.color_mode = 'RGBA'
    aim_sun(so, 35, 225)
    sc.render.filepath = os.path.join(OUT, theme, 'pano.png')
    bpy.ops.render.render(write_still=True)


def main():
    sc, so = setup()
    meta = {}
    import json
    mpath = os.path.join(OUT, 'sprites.json')
    if os.path.exists(mpath):
        meta = {k: v for k, v in json.load(open(mpath)).items()}
    for theme in WORLD:
        if ONLY and theme not in ONLY.split(','):
            continue
        os.makedirs(os.path.join(OUT, theme), exist_ok=True)
        if 'tex' in PART:
            for name, size_m, px, fn in TEXTURES:
                render_texture(sc, so, theme, name, size_m, px, fn)
                print('TEX', theme, name)
        if 'sprites' in PART:
            for name, (fn, wm, hm) in obstacle_set(theme).items():
                render_sprite(sc, so, theme, 'ob_' + name, fn, wm, hm, 64, 14, meta)
                print('SPRITE', theme, name)
            for name, (fn, wm, hm) in scenery_set(theme).items():
                render_sprite(sc, so, theme, name, fn, wm, hm, 9, 10, meta)
                print('SPRITE', theme, name)
        if 'pano' in PART:
            render_pano(sc, so, theme)
            print('PANO', theme)
    if 'sprites' in PART and (not ONLY or 'coin' in ONLY):
        for name, fn, wm, hm in coin_frames():
            render_sprite(sc, so, '', name, fn, wm, hm, 64, 14, meta)
        print('SPRITE coins')
    os.makedirs(OUT, exist_ok=True)
    json.dump(meta, open(mpath, 'w'), indent=1, sort_keys=True)


main()
