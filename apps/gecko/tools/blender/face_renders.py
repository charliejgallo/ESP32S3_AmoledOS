"""
GECKO - the gecko for the watchface (stage S), seen from above, built from
the same shapes as gecko.py.

On the glass the gecko lies flat on four legs. The body (head, torso, tail)
is modelled once, straight along +Y, and bent along a SPINE with a Curve
modifier; each pose is a curvature along the body (a walk's wave, a curl to
sleep, a tail that wags), plus where the feet are, the eyes, the tongue. The
spots are painted in the undeformed coordinates, so they stay put on the
skin from frame to frame.

Per frame, two passes at 128 x 128 (orthographic from above, the head
towards +Y, the body's centre at the canvas's centre):

    <pose><n>_light.png   L + A: light on neutral grey (0.8), lit top ~196
    <pose><n>_id.png      L: region id * 16, no antialiasing

and the fly: fly<n>.png, RGBA in final colour, 24 x 24.

    /Applications/Blender.app/Contents/MacOS/Blender -b -P face_renders.py -- --out ../../assets/face [--only walk]
"""
import bpy
import bmesh
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gecko as G  # noqa: E402  (its helpers; its main() does not run on import)
from mathutils import Vector as V  # noqa: E402

ARGS = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []


def arg(name, default):
    return ARGS[ARGS.index(name) + 1] if name in ARGS else default


OUT = os.path.abspath(arg('--out', '/tmp/gecko_face'))
ONLY = arg('--only', '')
CANVAS = int(arg('--size', '128'))
PPM = float(arg('--ppm', '48'))         # pixels a metre
SAMPLES = int(arg('--samples', '64'))
DRY = '--dry' in ARGS
PREVIEW = '--preview' in ARGS          # final colours instead of the passes

L = 2.40                                # nose to tail tip, metres
U_PIVOT = 0.80                          # the body's centre, from the nose

# region ids (the game's and the watchface's palettes index these)
ID_BACK, ID_BELLY, ID_SPOT, ID_EYE, ID_PUPIL, ID_MOUTH, ID_TONGUE, ID_PAD, ID_GLINT = 1, 2, 3, 4, 5, 6, 7, 8, 9


# ---------------------------------------------------------------------------
# Materials: one per region and pass
# ---------------------------------------------------------------------------

MODE = 'light'
_mats = {}


def mat(region):
    key = (MODE, region)
    if key in _mats:
        return _mats[key]
    m = bpy.data.materials.new('%s_%s' % key)
    m.use_nodes = True
    nt = m.node_tree
    N, Lk = nt.nodes, nt.links
    for n in list(N):
        if n.name != 'Material Output':
            N.remove(n)
    out = N['Material Output']
    if MODE == 'id':
        em = N.new('ShaderNodeEmission')
        em.inputs['Strength'].default_value = 1.0
        if region == 'skin':
            col = skin_regions(N, Lk)
            Lk.new(col, em.inputs['Color'])
        else:
            v = region * 16 / 255.0
            em.inputs['Color'].default_value = (v, v, v, 1)
        Lk.new(em.outputs[0], out.inputs['Surface'])
    elif MODE == 'light':
        b = N.new('ShaderNodeBsdfPrincipled')
        b.inputs['Base Color'].default_value = (0.8, 0.8, 0.8, 1)
        rough = {ID_EYE: 0.15, ID_PUPIL: 0.1, ID_TONGUE: 0.3}.get(region, 0.5)
        b.inputs['Roughness'].default_value = rough
        b.inputs['Specular'].default_value = 0.45 if region in (ID_EYE, ID_PUPIL) else 0.35
        b.inputs['Clearcoat'].default_value = 1.0 if region in (ID_EYE, ID_PUPIL) else 0.12
        if region == ID_GLINT:
            b.inputs['Emission'].default_value = (1, 1, 1, 1)
            b.inputs['Emission Strength'].default_value = 1.0
        Lk.new(b.outputs[0], out.inputs['Surface'])
    else:   # preview: the leopard's colours, to look at
        sk = G.SKINS['leopard']
        cols = {ID_EYE: sk['eye'], ID_PUPIL: 0x080806, ID_MOUTH: 0x3A1A14, ID_TONGUE: 0xF07890,
                ID_PAD: sk['pad'], ID_GLINT: 0xFFFFFF}
        b = N.new('ShaderNodeBsdfPrincipled')
        if region == 'skin':
            col = skin_regions(N, Lk, preview=sk)
            Lk.new(col, b.inputs['Base Color'])
        else:
            b.inputs['Base Color'].default_value = G.srgb(cols.get(region, sk['back']))
        Lk.new(b.outputs[0], out.inputs['Surface'])
    _mats[key] = m
    return m


def skin_regions(N, Lk, preview=None):
    """the skin's three regions, hard-edged: belly where the surface faces
    down, spots (a Voronoi in the undeformed coordinates), the back"""
    tc = N.new('ShaderNodeTexCoord')
    # undeformed metres: Generated is 0..1 over the straight model's box
    scale = N.new('ShaderNodeVectorMath')
    scale.operation = 'MULTIPLY'
    scale.inputs[1].default_value = (0.6, L, 0.4)
    Lk.new(tc.outputs['Generated'], scale.inputs[0])
    vor = N.new('ShaderNodeTexVoronoi')
    vor.inputs['Scale'].default_value = 5.0         # bigger than the game's: 128 px
    vor.inputs['Randomness'].default_value = 0.8
    Lk.new(scale.outputs[0], vor.inputs['Vector'])
    spot = N.new('ShaderNodeMath')
    spot.operation = 'LESS_THAN'
    Lk.new(vor.outputs['Distance'], spot.inputs[0])
    spot.inputs[1].default_value = 0.30
    sep = N.new('ShaderNodeSeparateXYZ')
    Lk.new(tc.outputs['Normal'], sep.inputs[0])
    belly = N.new('ShaderNodeMath')
    belly.operation = 'LESS_THAN'
    Lk.new(sep.outputs['Z'], belly.inputs[0])
    belly.inputs[1].default_value = -0.55
    if preview:
        c_back, c_spot, c_belly = G.srgb(preview['back']), G.srgb(preview['spot']), G.srgb(preview['belly'])
    else:
        c_back, c_spot, c_belly = [(v * 16 / 255.0,) * 3 + (1,) for v in (ID_BACK, ID_SPOT, ID_BELLY)]
    m1 = N.new('ShaderNodeMixRGB')
    Lk.new(spot.outputs[0], m1.inputs['Fac'])
    m1.inputs['Color1'].default_value = c_back
    m1.inputs['Color2'].default_value = c_spot
    m2 = N.new('ShaderNodeMixRGB')
    Lk.new(belly.outputs[0], m2.inputs['Fac'])
    Lk.new(m1.outputs[0], m2.inputs['Color1'])
    m2.inputs['Color2'].default_value = c_belly
    return m2.outputs[0]


# ---------------------------------------------------------------------------
# The spine
# ---------------------------------------------------------------------------

def spine(kappa, shift=0.0):
    """the body's centre line as points from the tail tip to the nose: the
    curvature kappa(u) (u from the nose, radians a metre, + bends left
    going forward), the pivot at the origin heading +Y. 'shift' slides the
    whole body forward (a lunge). Returns (points, f) where f(u) gives
    (position, heading)"""
    du = 0.01
    n = int(round(L / du))
    th = [0.0] * (n + 1)
    pos = [None] * (n + 1)
    ip = int(round(U_PIVOT / du))
    th[ip] = math.pi / 2
    pos[ip] = V((0.0, shift))
    for i in range(ip, 0, -1):          # towards the nose
        u = i * du
        th[i - 1] = th[i] - kappa(u) * du
        pos[i - 1] = pos[i] + V((math.cos(th[i]), math.sin(th[i]))) * du
    for i in range(ip, n):              # towards the tail
        u = i * du
        th[i + 1] = th[i] + kappa(u) * du
        pos[i + 1] = pos[i] - V((math.cos(th[i]), math.sin(th[i]))) * du

    def at(u):
        i = max(0, min(n, int(round(u / du))))
        return pos[i], th[i]
    pts = [pos[i] for i in range(n, -1, -1)]
    return pts, at


def spine_object(pts):
    cu = bpy.data.curves.new('spine', 'CURVE')
    cu.dimensions = '3D'
    cu.twist_mode = 'Z_UP'
    sp = cu.splines.new('POLY')
    sp.points.add(len(pts) - 1)
    tilt = float(arg('--tilt', str(math.pi / 2)))
    for p, q in zip(sp.points, pts):
        p.co = (q.x, q.y, 0.0, 1.0)
        p.tilt = tilt          # Z_UP puts the section on its side; this rights it
    return G.link(bpy.data.objects.new('spine', cu))


def bend(o, sp):
    m = o.modifiers.new('spine', 'CURVE')
    m.object = sp
    m.deform_axis = 'POS_Y'
    return o


def to_mesh(o):
    """a curve or metaball object as a mesh object (so a modifier deforms
    its surface, and Generated is its own undeformed box)"""
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(o.evaluated_get(dg))
    mats = list(o.data.materials)
    n = G.link(bpy.data.objects.new(o.name + '_m', me))
    me.materials.clear()
    for m in mats:
        me.materials.append(m)
    for p in me.polygons:
        p.use_smooth = True
    data = o.data
    bpy.data.objects.remove(o)
    if isinstance(data, bpy.types.MetaBall):
        bpy.data.metaballs.remove(data)
    elif isinstance(data, bpy.types.Curve):
        bpy.data.curves.remove(data)
    return n


# ---------------------------------------------------------------------------
# The straight model (y = L - u: the tail tip at 0, the nose at L)
# ---------------------------------------------------------------------------

def Y(u):
    return L - u


def straight_body(P):
    sk = mat('skin')
    mb = bpy.data.metaballs.new('body')
    mb.resolution = 0.03
    mb.render_resolution = 0.012
    mb.threshold = 0.6
    o = G.link(bpy.data.objects.new('body', mb))
    o.data.materials.append(sk)
    flat = P.get('flat', 1.0)
    br = P.get('breath', 0.0)

    def el(u, hx, hy, hz, z):
        e = mb.elements.new(type='ELLIPSOID')
        e.co = (0, Y(u), z * flat)
        e.radius = 1.0
        e.size_x, e.size_y, e.size_z = hx / 0.575, hy / 0.575, hz * flat / 0.575
        e.stiffness = 2.0

    el(0.13, 0.19, 0.16, 0.11, 0.13)                        # snout
    el(0.31, 0.26, 0.21, 0.15, 0.15)                        # skull
    el(0.50, 0.14, 0.11, 0.11, 0.13)                        # neck
    el(0.67, 0.19 + br, 0.19, 0.14 + br, 0.14)              # chest
    el(0.85, 0.20 + br, 0.18, 0.13 + br, 0.13)              # middle
    el(1.03, 0.19, 0.18, 0.13, 0.12)                        # hips
    el(1.20, 0.12, 0.16, 0.10, 0.10)                        # the tail's root
    parts = [to_mesh(o)]
    t = G.tube('tail', [(0, Y(1.12), 0.10 * flat, 0.115), (0, Y(1.45), 0.08 * flat, 0.085),
                        (0, Y(1.80), 0.06 * flat, 0.055), (0, Y(2.12), 0.045 * flat, 0.03),
                        (0, Y(L), 0.035 * flat, 0.008)], sk, res=5)
    parts.append(to_mesh(t))
    return parts


def straight_head(P):
    """eyes, lids, nostrils: in the straight model, bent with the body"""
    parts = []
    flat = P.get('flat', 1.0)
    for s in (-1, 1):
        c = V((0.19 * s, Y(0.29), 0.24 * flat))
        shut = P.get('eyes', 'open') in ('shut', 'happy') or (P.get('eyes') == 'wink' and s > 0)
        if shut:
            parts.append(G.ball('eye%d' % s, c, 0.098, mat('skin')))
            if P.get('eyes') == 'happy':
                # shut with joy: an arc over the top, its ends down
                pts = [(c.x - 0.06, c.y - 0.035, c.z + 0.06, 0.013), (c.x, c.y + 0.01, c.z + 0.098, 0.016),
                       (c.x + 0.06, c.y - 0.035, c.z + 0.06, 0.013)]
            else:
                # a lid's line across, a little forward
                pts = [(c.x - 0.075, c.y + 0.01, c.z + 0.05, 0.011), (c.x, c.y + 0.03, c.z + 0.092, 0.012),
                       (c.x + 0.075, c.y + 0.01, c.z + 0.05, 0.011)]
            parts.append(to_mesh(G.tube('lidline%d' % s, pts, mat(ID_PUPIL), res=2)))
        else:
            parts.append(G.ball('eye%d' % s, c, 0.095, mat(ID_EYE)))
            # the slit on the eye's top, along the head
            d = V((0.42 * s, 0.30, 0.86)).normalized()
            p = G.ball('pupil%d' % s, c + d * 0.093, 0.03, mat(ID_PUPIL))
            p.rotation_mode = 'QUATERNION'
            p.rotation_quaternion = d.to_track_quat('Z', 'Y')
            p.scale = (0.33, 1.6, 0.25)
            parts.append(p)
            parts.append(G.ball('glint%d' % s, c + V((-0.03 * s, 0.03, 0.088)), 0.016, mat(ID_GLINT)))
        parts.append(to_mesh(G.tube('lid%d' % s, [(0.11 * s, Y(0.36), 0.25 * flat, 0.024),
                                                 (0.19 * s, Y(0.33), 0.29 * flat, 0.03),
                                                 (0.26 * s, Y(0.27), 0.25 * flat, 0.018)], mat('skin'), res=3)))
        parts.append(G.ball('nostril%d' % s, (0.045 * s, Y(0.02), 0.16 * flat), 0.012, mat(ID_MOUTH)))
    return parts


# ---------------------------------------------------------------------------
# Legs and the tongue, in the world, from the spine
# ---------------------------------------------------------------------------

def frame_of(at, u):
    p, th = at(u)
    f = V((math.cos(th), math.sin(th), 0))
    r = V((math.sin(th), -math.cos(th), 0))
    return V((p.x, p.y, 0)), f, r


def rot2(v, a):
    c, s = math.cos(a), math.sin(a)
    return V((v.x * c - v.y * s, v.x * s + v.y * c, v.z))


def leg(name, at, P, front, s, ph):
    """a sprawling leg: from the body's side out to a foot flat on the glass,
    the front elbows pointing back, the hind knees forward"""
    u = 0.67 if front else 1.03
    A0, f, r = frame_of(at, u)
    spread = P.get('spread', 1.0)
    tuck = P.get('tuck', 0.0)
    A = A0 + r * (s * 0.13) + V((0, 0, 0.12))
    out = (0.36 - 0.12 * tuck) * spread
    stride = P.get('stride', 0.0) * math.sin(ph)
    lift = max(0.0, -math.cos(ph)) * 0.05 * (1 if P.get('stride', 0) else 0)
    if front:
        F = A0 + r * (s * out) + f * (0.12 + stride + 0.06 * (spread - 1)) + V((0, 0, 0.025 + lift))
        K = A0 + r * (s * (out * 0.75)) + f * (-0.05 + stride * 0.4) + V((0, 0, 0.13))
    else:
        F = A0 + r * (s * out) + f * (-0.05 + stride - 0.08 * (spread - 1)) + V((0, 0, 0.025 + lift))
        K = A0 + r * (s * (out * 0.78)) + f * (0.10 + stride * 0.4) + V((0, 0, 0.14))
    sk = mat('skin')
    parts = [to_mesh(G.tube(name, [(*A, 0.085), (*K, 0.06), (*F, 0.042)], sk, res=4))]
    # toes fanned on the glass, pads at the tips
    base = rot2(r * s, math.radians(45 if front else -35) * s)
    fan = P.get('fan', 1.0)
    for i, a in enumerate((-64, -32, 0, 32, 64)):
        d = rot2(base, math.radians(a * fan)).normalized()
        tip = F + d * 0.12 + V((0, 0, -0.005))
        mid = F + d * 0.06 + V((0, 0, 0.01))
        parts.append(to_mesh(G.tube('%s_t%d' % (name, i), [(*F, 0.022), (*mid, 0.019), (*tip, 0.016)], sk, res=3)))
        parts.append(G.ball('%s_p%d' % (name, i), tip + d * 0.012, 0.028, mat(ID_PAD), scale=(1, 1, 0.6)))
    return parts


def tongue(at, P):
    t = P.get('tongue')
    if not t:
        return []
    N0, f, r = frame_of(at, 0.0)
    start = N0 + f * 0.0 + V((0, 0, 0.11))
    if t[0] == 'out':
        length = t[1]
        if length <= 0:
            return []
        end = start + f * length
        pts = [(*start, 0.022), (*(start + f * length * 0.5), 0.02), (*end, 0.022)]
        parts = [to_mesh(G.tube('tongue', pts, mat(ID_TONGUE), res=3))]
        parts.append(G.ball('tongue_tip', end + f * 0.012, 0.04, mat(ID_TONGUE), scale=(1, 1, 0.7)))
        return parts
    # 'lick': out, sideways and up to the right eye; reach 0..1
    reach = t[1]
    E, _, _ = frame_of(at, 0.29)
    eye = E + r * 0.2 + V((0, 0, 0.33))
    side = start + f * 0.02 + r * 0.27 + V((0, 0, 0.12))
    a = start.lerp(side, min(1.0, reach * 1.6))
    b = side.lerp(eye, max(0.0, reach * 1.6 - 0.6))
    pts = [(*start, 0.024), (*a, 0.022), (*b, 0.024)]
    parts = [to_mesh(G.tube('tongue', pts, mat(ID_TONGUE), res=3))]
    parts.append(G.ball('tongue_tip', b, 0.035, mat(ID_TONGUE), scale=(1, 1, 0.8)))
    return parts


# ---------------------------------------------------------------------------
# The poses
# ---------------------------------------------------------------------------

TAIL_CURL = 1.55       # the tail's resting curve, so it fits the canvas


def tail_k(u, wag=0.0):
    if u < 1.15:
        return 0.0
    return TAIL_CURL + wag


def pose(name, i):
    """(params) for frame i of a pose"""
    tau = 2 * math.pi
    if name == 'walk':
        ph = tau * i / 8
        return dict(
            kappa=lambda u: 0.7 * math.sin(ph - 3.2 * u) + tail_k(u, 0.3 * math.sin(ph - 3.2 * u)),
            stride=0.11, legs=(ph, ph + math.pi, ph + math.pi, ph))
    if name == 'idle':
        b = math.sin(tau * i / 4)
        return dict(kappa=lambda u: tail_k(u, 0.5 * b if u > 1.9 else 0.0), breath=0.012 * b,
                    eyes='shut' if i == 2 else 'open', legs=(0, 0, 0, 0))
    if name == 'catch':
        tl = (0.0, 0.10, 0.30, 0.40, 0.20, 0.0)[i]
        lunge = (0.01, 0.03, 0.05, 0.05, 0.03, 0.01)[i]
        return dict(kappa=lambda u: tail_k(u), shift=lunge, tongue=('out', tl), legs=(0, 0, 0, 0), stride=0.0)
    if name == 'happy':
        yaw = (0.0, 1.0, 0.0, -1.0)[i]
        return dict(kappa=lambda u: (yaw * 1.4 if u < 0.55 else 0.0) + tail_k(u, 0.55 * math.sin(tau * i / 4)),
                    eyes='happy', legs=(0, 0, 0, 0))
    if name == 'sleep':
        b = (0.0, 0.014)[i]
        return dict(kappa=lambda u: 1.3 if u < 1.15 else 3.0, eyes='shut', tuck=0.7, breath=b, legs=(0, 0, 0, 0))
    if name == 'cling':
        return dict(kappa=lambda u: tail_k(u), spread=1.28 + 0.03 * i, fan=1.25 + 0.1 * i,
                    flat=0.78, shift=-0.008 * i, legs=(0, 0, 0, 0))
    if name == 'lick':
        reach = (0.25, 0.7, 1.0, 0.35)[i]
        return dict(kappa=lambda u: (-0.6 if u < 0.55 else 0.0) + tail_k(u), tongue=('lick', reach),
                    eyes='wink' if i == 2 else 'open', legs=(0, 0, 0, 0))
    raise ValueError(name)


POSES = [('walk', 8), ('idle', 4), ('catch', 6), ('happy', 4), ('sleep', 2), ('cling', 2), ('lick', 4)]


def build_frame(name, i):
    for o in list(bpy.data.objects):
        if o.type not in ('CAMERA', 'LIGHT'):
            bpy.data.objects.remove(o)
    P = pose(name, i)
    pts, at = spine(P['kappa'], P.get('shift', 0.0))
    far = max(max(abs(p.x), abs(p.y)) for p in pts) * PPM
    print('EXTENT %s%d %.0f px from the centre (the canvas has %d)' % (name, i, far, CANVAS // 2))
    if DRY:
        return
    sp = spine_object(pts)
    for o in straight_body(P) + straight_head(P):
        bend(o, sp)
    fl, fr, hl, hr = P.get('legs', (0, 0, 0, 0))
    leg('leg_fl', at, P, True, -1, fl)
    leg('leg_fr', at, P, True, 1, fr)
    leg('leg_hl', at, P, False, -1, hl)
    leg('leg_hr', at, P, False, 1, hr)
    tongue(at, P)


# ---------------------------------------------------------------------------
# The fly
# ---------------------------------------------------------------------------

def build_fly(i):
    for o in list(bpy.data.objects):
        if o.type not in ('CAMERA', 'LIGHT'):
            bpy.data.objects.remove(o)
    body = G.principled('flybody', 0x22262A, rough=0.35, spec=0.6)
    eyes = G.principled('flyeye', 0xB0281C, rough=0.25, spec=0.6)
    wing = bpy.data.materials.new('wing')
    wing.use_nodes = True
    wb = wing.node_tree.nodes['Principled BSDF']
    wb.inputs['Base Color'].default_value = (0.85, 0.9, 1.0, 1)
    wb.inputs['Alpha'].default_value = 0.45
    wing.blend_method = 'BLEND'
    G.ball('thorax', (0, 0.0, 0.05), 0.05, body, scale=(1, 1.1, 0.9))
    G.ball('abdomen', (0, -0.08, 0.045), 0.05, body, scale=(0.9, 1.4, 0.8))
    G.ball('head', (0, 0.07, 0.05), 0.035, body)
    for s in (-1, 1):
        G.ball('eye%d' % s, (0.025 * s, 0.085, 0.06), 0.022, eyes)
        a = math.radians((20, 50, 80, 50)[i])
        w = G.ball('wing%d' % s, (0, 0, 0.09), 0.08, wing, scale=(0.45, 1.0, 0.08))
        w.location = (s * math.sin(a) * 0.075, -0.03 - math.cos(a) * 0.04, 0.09)
        w.rotation_euler = (0, 0, s * (math.pi / 2 - a) * 0.9)


# ---------------------------------------------------------------------------
# Rendering
# ---------------------------------------------------------------------------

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
    sc.render.film_transparent = True
    sc.render.dither_intensity = 0.0       # the id pass must be exact
    sc.render.image_settings.file_format = 'PNG'
    w = bpy.data.worlds.new('sky')
    sc.world = w
    w.use_nodes = True
    w.node_tree.nodes['Background'].inputs['Color'].default_value = (1, 1, 1, 1)
    w.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.27
    # the light from the screen's top left, high: the watchface turns the
    # sprite, so it should not tell much of a direction
    sun = bpy.data.lights.new('sun', 'SUN')
    sun.energy = 1.55
    sun.angle = math.radians(10)
    so = G.link(bpy.data.objects.new('sun', sun))
    el, az = math.radians(62), math.radians(135)
    d = V((math.cos(el) * math.cos(az), math.cos(el) * math.sin(az), math.sin(el)))
    so.rotation_mode = 'QUATERNION'
    so.rotation_quaternion = (-d).to_track_quat('-Z', 'Y')
    cd = bpy.data.cameras.new('cam')
    cd.type = 'ORTHO'
    cd.sensor_fit = 'HORIZONTAL'
    cd.ortho_scale = CANVAS / PPM
    co = G.link(bpy.data.objects.new('cam', cd))
    co.location = (0, 0, 8)
    sc.camera = co
    sc.render.resolution_x = sc.render.resolution_y = CANVAS
    return sc, cd


def render_pass(sc, path, mode):
    global MODE
    MODE = mode
    # swap every object's materials to this pass's
    for o in sc.objects:
        if o.type != 'MESH':
            continue
        for k, m in enumerate(o.data.materials):
            name = m.name.split('_', 1)
            region = name[1] if len(name) == 2 else None
            if region is None:
                continue
            region = 'skin' if region.startswith('skin') else int(region)
            o.data.materials[k] = mat(region)
    if mode == 'id':
        sc.view_settings.view_transform = 'Raw'
        sc.cycles.samples = 1
        sc.cycles.use_denoising = False
        sc.cycles.pixel_filter_type = 'BOX'
        sc.cycles.filter_width = 0.01
        sc.render.image_settings.color_mode = 'BW'
    else:
        sc.view_settings.view_transform = 'Standard'
        sc.cycles.samples = SAMPLES
        sc.cycles.use_denoising = True
        sc.cycles.denoiser = 'OPENIMAGEDENOISE'
        sc.cycles.pixel_filter_type = 'BLACKMAN_HARRIS'
        sc.cycles.filter_width = 1.5
        sc.render.image_settings.color_mode = 'RGBA'
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)


def main():
    global MODE
    os.makedirs(OUT, exist_ok=True)
    sc, cd = setup()
    for name, n in POSES:
        if ONLY and name not in ONLY.split(','):
            continue
        for i in range(n):
            MODE = 'preview' if PREVIEW else 'light'
            build_frame(name, i)
            if DRY:
                continue
            if PREVIEW:
                render_pass(sc, os.path.join(OUT, '%s%d_color.png' % (name, i)), 'preview')
            else:
                render_pass(sc, os.path.join(OUT, '%s%d_light.png' % (name, i)), 'light')
                render_pass(sc, os.path.join(OUT, '%s%d_id.png' % (name, i)), 'id')
            print('FRAME', name, i)
    if not ONLY or 'fly' in ONLY:
        # the fly, in final colour: rendered at 4x and reduced by the packer
        cd.ortho_scale = 0.36
        sc.render.resolution_x = sc.render.resolution_y = 96
        sc.view_settings.view_transform = 'Standard'
        sc.cycles.samples = SAMPLES
        sc.cycles.pixel_filter_type = 'BLACKMAN_HARRIS'
        sc.cycles.filter_width = 1.5
        sc.render.image_settings.color_mode = 'RGBA'
        for i in range(4):
            build_fly(i)
            sc.render.filepath = os.path.join(OUT, 'fly%d.png' % i)
            bpy.ops.render.render(write_still=True)
            print('FRAME fly', i)


main()
