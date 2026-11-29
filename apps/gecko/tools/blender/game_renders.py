"""
GECKO - the gecko of the game: its cycles, rendered from the game's camera
(2.5 m up, 4 m behind, F = 300 px, the horizon at row 132 by lens shift),
the gecko's feet at the world's origin. The model is gecko.py's (its build()
and its approved shapes); here are only the poses, frame by frame, and the
passes. gecko.py is not changed, so the watchface's frames are not either.

Per frame, 368 x 448 (the packer crops):

    <anim><n>_light.png   RGBA: light on neutral grey (0.8), lit back ~196
    <anim><n>_id.png      L: region id * 16, no antialiasing

The ids are the watchface's (pack_face.py): 1 back, 2 belly, 3 spots, 4 eye,
5 pupil and shut-eye lines, 6 mouth, 7 tongue, 8 toe pads, 9 glint.

    /Applications/Blender.app/Contents/MacOS/Blender -b -P game_renders.py -- --out ../../assets/gecko [--only run_c] [--preview]
"""
import bpy
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gecko as G  # noqa: E402
from mathutils import Matrix, Vector as V  # noqa: E402

ARGS = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []


def arg(name, default):
    return ARGS[ARGS.index(name) + 1] if name in ARGS else default


OUT = os.path.abspath(arg('--out', '/tmp/gecko_game'))
ONLY = arg('--only', '')
SAMPLES = int(arg('--samples', '64'))
PREVIEW = '--preview' in ARGS
HIP = V((0, -0.04, 0.48))
TAU = 2 * math.pi


# ---------------------------------------------------------------------------
# Poses. Arms, hands, the tail, eyes and mouth are parented to the hip and
# turned by 'lean' (gecko.py); legs and feet are not. pre() takes a point
# written where it should END UP and gives what to hand build() for it.
# ---------------------------------------------------------------------------

def pre(p, lean):
    """a point where it should end up, as build() wants it before the lean"""
    r = Matrix.Rotation(math.radians(-lean), 3, 'X')
    q = r @ (V(p[:3]) - HIP) + HIP
    return (q.x, q.y, q.z) + tuple(p[3:])


def pre_list(pts, lean):
    return [pre(p, lean) for p in pts]


def foot_fan(forward=1.0, down=0.25, spread=1.0, side=1):
    """five toe directions fanned round 'forward', the outer one sideways"""
    out = []
    for a in (-0.45, -0.12, 0.22, 0.6, 0.9):
        a *= spread
        x = a * side if side else a
        out.append((x, forward * (1.0 - 0.6 * max(0.0, abs(a) - 0.6)), -down))
    return out


def leg(side, foot, knee_fwd=0.12, knee_up=0.03, hip_z=0.48):
    H = V((side * 0.15, 0.0, hip_z))
    F = V(foot)
    K = V((side * 0.22, (H.y + F.y) / 2 + knee_fwd, (H.z + F.z) / 2 + knee_up))
    A = F + V((0, -0.02, 0.05))
    return [(*H, 0.105), (*K, 0.08), (*A, 0.055)]


def arm(side, elbow, hand):
    S = V((side * 0.15, 0.11, 0.85))
    return [(*S, 0.055), (*elbow, 0.045), (*hand, 0.036)]


def hand_fan(dirs_side, side):
    return [(d[0] * side, d[1], d[2]) for d in dirs_side]


HAND_FWD = [(0.35, 0.6, -0.7), (0.05, 0.8, -0.6), (-0.25, 0.75, -0.6), (0.6, 0.2, -0.8)]
HAND_UP = [(0.1, 0.3, 1), (0.45, 0.3, 0.9), (0.8, 0.3, 0.6), (-0.3, 0.4, 0.9)]
HAND_OUT = [(1, 0.2, 0.3), (0.9, 0.3, 0.6), (0.8, 0.3, -0.2), (0.6, 0.6, 0.6)]

RUN_TAIL = [(0, -0.30, 0.50, 0.12), (0, -0.62, 0.44, 0.095), (0.05, -0.98, 0.40, 0.07),
            (0.18, -1.30, 0.40, 0.045), (0.32, -1.48, 0.48, 0.028), (0.36, -1.50, 0.58, 0.012)]


# the tail lifted and curled up at its end, written where it ends up (pre()
# turns it back through each pose's lean)
TAIL_UP = [(0, -0.30, 0.48, 0.12), (0, -0.60, 0.44, 0.095), (0.06, -0.92, 0.42, 0.07),
           (0.18, -1.18, 0.48, 0.045), (0.28, -1.30, 0.62, 0.028), (0.30, -1.28, 0.76, 0.012)]


def tail_up(lean, amount=0.0, lift=0.0):
    return pre_list(sway_tail(TAIL_UP, amount, lift), lean)


def sway_tail(base, amount, lift=0.0):
    out = []
    n = len(base)
    for k, (x, y, z, r) in enumerate(base):
        t = k / (n - 1)
        out.append((x + amount * t ** 1.5, y, z + lift * t ** 2, r))
    return out


def run_pose(phi):
    sr = math.sin(phi)
    lift_r, lift_l = max(0.0, math.cos(phi)), max(0.0, -math.cos(phi))
    P = dict(lean=-14, eyes='open', mouth='smile')
    for side, s, lift, key in ((1, sr, lift_r, 'r'), (-1, -sr, lift_l, 'l')):
        F = (side * 0.21, 0.04 + 0.25 * s, 0.05 + 0.17 * lift)
        P['leg_' + key] = leg(side, F, knee_fwd=0.12 + 0.06 * lift, knee_up=0.03 + 0.06 * lift)
        down = 0.25 if lift > 0.1 else (0.7 if s < -0.3 else 0.25)
        P['foot_' + key] = ((F[0], F[1] + 0.02, F[2] + 0.0), foot_fan(1.0, down, 1.0, side), 0.15)
        a = -s                          # the arm swings against its leg
        E = (side * 0.25, 0.02 + 0.10 * a, 0.73)
        Hd = (side * 0.27, 0.12 + 0.15 * a, 0.62 + 0.07 * a)
        P['arm_' + key] = arm(side, E, Hd)
        P['hand_' + key] = (Hd, hand_fan(HAND_FWD, side), 0.08)
    P['tail'] = sway_tail(RUN_TAIL, 0.12 * math.sin(phi), 0.04 * math.cos(2 * phi))
    bob = 0.035 * (1.0 - abs(math.sin(phi)))
    return P, dict(dz=bob)


def stand_legs(P, spread=0.27, hip_z=0.48, crouch=0.0):
    for side, key in ((1, 'r'), (-1, 'l')):
        F = (side * spread, 0.05, 0.05)
        P['leg_' + key] = leg(side, F, knee_fwd=0.08 + crouch * 0.2, knee_up=0.0, hip_z=hip_z)
        P['foot_' + key] = ((F[0] + side * 0.01, 0.07, 0.04),
                            [(-0.3 * side, 1, -0.2), (0.05 * side, 1, -0.2), (0.4 * side, 0.9, -0.2),
                             (0.75 * side, 0.6, -0.2), (1.0 * side, 0.0, -0.2)], 0.15)


def jump_pose(i):
    P = dict(eyes='open', mouth='smile')
    if i in (0, 5):                     # crouch to leap, crouch to land
        lean = -24 if i == 0 else -18
        P['lean'] = lean
        stand_legs(P, spread=0.24, hip_z=0.42, crouch=1.0)
        for side, key in ((1, 'r'), (-1, 'l')):
            E, Hd = (side * 0.27, -0.10, 0.70), (side * 0.30, -0.12, 0.56)
            P['arm_' + key] = arm(side, E, Hd)
            P['hand_' + key] = (Hd, hand_fan([(0.3, -0.6, -0.6), (0, -0.8, -0.5), (-0.3, -0.7, -0.5),
                                              (0.6, -0.2, -0.7)], side), 0.08)
        P['tail'] = tail_up(lean, 0.0, 0.05)
        return P, dict(dz=-0.06)
    if i == 1:                          # off the ground: one leg pushing, one knee up
        P['lean'] = -16
        F = (0.21, -0.30, 0.10)
        P['leg_r'] = leg(1, F, knee_fwd=0.06)
        P['foot_r'] = ((F[0], F[1] - 0.02, F[2] - 0.02), foot_fan(-0.2, 0.9, 1.0, 1), 0.15)
        F = (-0.21, 0.26, 0.34)
        P['leg_l'] = leg(-1, F, knee_fwd=0.16, knee_up=0.12)
        P['foot_l'] = ((F[0], F[1] + 0.02, F[2]), foot_fan(1.0, 0.4, 1.0, -1), 0.15)
        for side, key in ((1, 'r'), (-1, 'l')):
            E, Hd = (side * 0.26, 0.18, 0.92), (side * 0.30, 0.30, 1.08)
            P['arm_' + key] = arm(side, E, Hd)
            P['hand_' + key] = (Hd, hand_fan(HAND_UP, side), 0.08)
        P['tail'] = tail_up(P['lean'], 0.05, -0.05)
        return P, dict(dz=0.0)
    if i in (2, 3):                     # rising, then spread at the top like on a window
        spread = 0.30 if i == 2 else 0.38
        P['lean'] = -8 if i == 2 else -4
        P['mouth'] = 'open' if i == 3 else 'smile'
        for side, key in ((1, 'r'), (-1, 'l')):
            F = (side * spread, 0.02, 0.22 if i == 2 else 0.18)
            P['leg_' + key] = leg(side, F, knee_fwd=0.10, knee_up=0.06)
            P['foot_' + key] = ((F[0] + side * 0.02, F[1], F[2] - 0.02), foot_fan(0.6, 0.6, 1.3, side), 0.15)
            E = (side * (0.30 if i == 2 else 0.34), 0.10, 0.94)
            Hd = (side * (0.40 if i == 2 else 0.48), 0.12, 1.06)
            P['arm_' + key] = arm(side, E, Hd)
            P['hand_' + key] = (Hd, hand_fan(HAND_OUT, side), 0.085)
        P['tail'] = tail_up(P['lean'], 0.0, 0.12 if i == 3 else 0.06)
        return P, dict(dz=0.0)
    # 4: coming down, legs reaching for the ground
    P['lean'] = -10
    for side, key in ((1, 'r'), (-1, 'l')):
        F = (side * 0.24, 0.16, 0.08)
        P['leg_' + key] = leg(side, F, knee_fwd=0.10)
        P['foot_' + key] = ((F[0], F[1] + 0.02, F[2] - 0.02), foot_fan(1.0, 0.3, 1.1, side), 0.15)
        E, Hd = (side * 0.32, 0.06, 0.86), (side * 0.40, 0.10, 0.94)
        P['arm_' + key] = arm(side, E, Hd)
        P['hand_' + key] = (Hd, hand_fan(HAND_OUT, side), 0.085)
    P['tail'] = tail_up(P['lean'], 0.0, 0.08)
    return P, dict(dz=0.0)


def slide_pose(i):
    """ducking under: squatting low and skating on its feet, knees wide,
    leaning forward, arms ahead for balance, the tail flat behind. The
    beams are at 1.05 m; this is ~0.75 m tall"""
    lean = -38
    dz = -0.27
    w = math.sin(TAU * i / 4)
    P = dict(lean=lean, eyes='open', mouth='smile')
    g = -dz                                     # the ground, in the root's space

    def tw(pts):
        return pre_list([(x, y, z + g) + tuple(r) for (x, y, z, *r) in pts], lean)
    for side, key in ((1, 'r'), (-1, 'l')):
        H = (side * 0.15, 0.0, 0.48)
        K = (side * 0.40, 0.14, 0.50 + 0.01 * w * side)
        F = (side * 0.30, 0.16, g + 0.05)
        P['leg_' + key] = [(*H, 0.105), (*K, 0.08), (F[0], F[1] - 0.02, F[2] + 0.05, 0.055)]
        P['foot_' + key] = ((F[0], F[1] + 0.02, F[2] - 0.01), [(-0.3 * side, 1, -0.2), (0.05 * side, 1, -0.2),
                            (0.4 * side, 0.9, -0.2), (0.75 * side, 0.6, -0.2), (1.0 * side, 0.0, -0.2)], 0.15)
        S, E, Hd = (side * 0.15, 0.30, 0.52), (side * 0.30, 0.46, 0.42), (side * 0.34, 0.62, 0.40 + 0.02 * w * side)
        P['arm_' + key] = tw([(*S, 0.055), (*E, 0.045), (*Hd, 0.036)])
        P['hand_' + key] = (pre((Hd[0], Hd[1], Hd[2] + g), lean),
                            [pre_dir(d, lean) for d in hand_fan(HAND_OUT, side)], 0.08)
    P['tail'] = tw([(0, -0.24, 0.30, 0.12), (0, -0.60, 0.14, 0.095), (0.04 * w, -0.98, 0.08, 0.07),
                    (0.10 * w, -1.30, 0.07, 0.045), (0.18 + 0.05 * w, -1.52, 0.10, 0.028), (0.24, -1.62, 0.18, 0.012)])
    return P, dict(dz=dz)


def pre_dir(d, lean):
    r = Matrix.Rotation(math.radians(-lean), 3, 'X')
    q = r @ V(d)
    return (q.x, q.y, q.z)


def flail(P, i, up=True):
    for side, key in ((1, 'r'), (-1, 'l')):
        a = math.sin(TAU * i / 6 + (0 if side > 0 else math.pi))
        E = (side * 0.32, 0.06 + 0.08 * a, 0.95 + 0.06 * a)
        Hd = (side * 0.42, 0.10 + 0.12 * a, 1.10 + 0.10 * a)
        P['arm_' + key] = arm(side, E, Hd)
        P['hand_' + key] = (Hd, hand_fan(HAND_UP, side), 0.085)


def fall_pose(i):
    """off the edge: pitching forward, arms flailing, legs kicking"""
    P = dict(lean=-10 - 6 * i, eyes='open', mouth='open')
    flail(P, i)
    for side, key in ((1, 'r'), (-1, 'l')):
        k = math.sin(TAU * i / 6 + (0 if side > 0 else math.pi))
        F = (side * 0.26, 0.10 * k, 0.12 + 0.12 * max(0, k))
        P['leg_' + key] = leg(side, F, knee_fwd=0.10, knee_up=0.05)
        P['foot_' + key] = ((F[0], F[1] + 0.02, F[2]), foot_fan(0.8, 0.5, 1.2, side), 0.15)
    P['tail'] = tail_up(P['lean'], 0.15 * math.sin(TAU * i / 6), 0.1)
    return P, dict(dz=0.0, rot=-14.0 * i)


def crash_pose(i):
    """hit: thrown back, eyes squeezed shut, arms up"""
    back = (12, 24, 20, 14)[i]
    P = dict(lean=back, eyes='happy', mouth='open')
    flail(P, i)
    stand_legs(P, spread=0.26)
    P['tail'] = tail_up(back, 0.06 * (1 if i % 2 else -1), 0.0)
    return P, dict(dz=(0.0, 0.05, 0.03, 0.0)[i])


def cheer_pose(i):
    """the approved happy gecko, waving, hopping"""
    P = dict(G.POSES['happy'])
    up = (0.0, 0.5, 1.0, 0.5, 0.0, -0.3)[i]
    for side, key in ((1, 'r'), (-1, 'l')):
        a = math.sin(TAU * i / 6 + (0 if side > 0 else math.pi))
        E = (side * 0.30, 0.12, 1.00 + 0.04 * a)
        Hd = (side * (0.40 + 0.05 * a), 0.14, 1.17 + 0.08 * a)
        P['arm_' + key] = arm(side, E, Hd)
        P['hand_' + key] = (Hd, hand_fan(HAND_UP, side), 0.085)
    P['tail'] = tail_up(P['lean'], 0.12 * math.sin(TAU * i / 6), 0.04)
    return P, dict(dz=0.05 * up)


def idle_pose(i):
    """standing, breathing, the tail moving"""
    P = dict(lean=2, eyes='open', mouth='smile')
    stand_legs(P, spread=0.25)
    b = math.sin(TAU * i / 4)
    for side, key in ((1, 'r'), (-1, 'l')):
        E, Hd = (side * 0.26, 0.10, 0.72 + 0.01 * b), (side * 0.26, 0.20, 0.62 + 0.01 * b)
        P['arm_' + key] = arm(side, E, Hd)
        P['hand_' + key] = (Hd, hand_fan(HAND_FWD, side), 0.08)
    P['tail'] = tail_up(P['lean'], 0.08 * b, 0.03 * b)
    return P, dict(dz=0.008 * b)


def anims():
    """(name, frames, pose function, yaw degrees)"""
    run = lambda i: run_pose(TAU * i / 8)  # noqa: E731
    return [
        ('run_c', 8, run, 0.0),
        ('run_l', 8, run, -18.0),
        ('run_r', 8, run, 18.0),
        ('jump', 6, jump_pose, 0.0),
        ('slide', 4, slide_pose, 0.0),
        ('fall', 6, fall_pose, 0.0),
        ('crash', 4, crash_pose, 0.0),
        ('cheer', 6, cheer_pose, 0.0),
        ('idle', 4, idle_pose, 0.0),
    ]


# ---------------------------------------------------------------------------
# Passes: the materials build() made, swapped per region
# ---------------------------------------------------------------------------

REGION = {'pad': 8, 'eye': 4, 'pupil': 5, 'glint': 9, 'mouth': 6, 'tongue': 7}
_mats = {}


def pass_mat(mode, region):
    key = (mode, region)
    if key in _mats:
        return _mats[key]
    m = bpy.data.materials.new('P_%s_%s' % key)
    m.use_nodes = True
    N, Lk = m.node_tree.nodes, m.node_tree.links
    for n in list(N):
        if n.name != 'Material Output':
            N.remove(n)
    out = N['Material Output']
    if mode == 'id':
        em = N.new('ShaderNodeEmission')
        if isinstance(region, str):
            Lk.new(skin_ids(N, Lk, region), em.inputs['Color'])
        else:
            v = region * 16 / 255.0
            em.inputs['Color'].default_value = (v, v, v, 1)
        Lk.new(em.outputs[0], out.inputs['Surface'])
    else:
        b = N.new('ShaderNodeBsdfPrincipled')
        b.inputs['Base Color'].default_value = (0.8, 0.8, 0.8, 1)
        b.inputs['Roughness'].default_value = {4: 0.15, 5: 0.1, 7: 0.3}.get(region, 0.5)
        b.inputs['Specular'].default_value = 0.6 if region in (4, 5) else 0.4
        b.inputs['Clearcoat'].default_value = 1.0 if region in (4, 5) else 0.15
        if region == 9:
            b.inputs['Emission'].default_value = (1, 1, 1, 1)
            b.inputs['Emission Strength'].default_value = 1.0
        Lk.new(b.outputs[0], out.inputs['Surface'])
    _mats[key] = m
    return m


def skin_ids(N, Lk, region):
    """the skin's regions, hard-edged, as the colour version draws them:
    the body's belly where it faces forward, the limbs' and tail's
    underneath; spots from a Voronoi in the object's own space on the body
    and the tail. The legs and arms go plain: they move too much between
    frames, and spots in their space would slide over them (Blender 3.3
    has no UVs on curves to pin them)"""
    body = region == 'skin_body'
    spots = region in ('skin_body', 'skin_tail')
    tc = N.new('ShaderNodeTexCoord')
    sep = N.new('ShaderNodeSeparateXYZ')
    Lk.new(tc.outputs['Normal'], sep.inputs[0])
    sub = N.new('ShaderNodeMath')
    sub.operation = 'SUBTRACT'
    if body:
        Lk.new(sep.outputs['Y'], sub.inputs[0])
    else:
        sub.inputs[0].default_value = 0.0
    Lk.new(sep.outputs['Z'], sub.inputs[1])
    belly = N.new('ShaderNodeMath')
    belly.operation = 'GREATER_THAN'
    Lk.new(sub.outputs[0], belly.inputs[0])
    belly.inputs[1].default_value = 0.53 if body else 0.65
    vor = N.new('ShaderNodeTexVoronoi')
    vor.inputs['Scale'].default_value = 7.0
    vor.inputs['Randomness'].default_value = 0.8
    Lk.new(tc.outputs['Object'], vor.inputs['Vector'])
    spot = N.new('ShaderNodeMath')
    spot.operation = 'LESS_THAN'
    Lk.new(vor.outputs['Distance'], spot.inputs[0])
    spot.inputs[1].default_value = 0.24 if spots else -1.0
    m1 = N.new('ShaderNodeMixRGB')
    Lk.new(spot.outputs[0], m1.inputs['Fac'])
    m1.inputs['Color1'].default_value = (16 / 255.0,) * 3 + (1,)
    m1.inputs['Color2'].default_value = (48 / 255.0,) * 3 + (1,)
    m2 = N.new('ShaderNodeMixRGB')
    Lk.new(belly.outputs[0], m2.inputs['Fac'])
    Lk.new(m1.outputs[0], m2.inputs['Color1'])
    m2.inputs['Color2'].default_value = (32 / 255.0,) * 3 + (1,)
    return m2.outputs[0]


def region_of(m, o):
    base = m.name.split('.')[0]
    if base == 'skin_limb' and o.name.startswith('tail'):
        return 'skin_tail'
    if base.startswith('skin_'):
        return base
    return REGION.get(base)


def swap(mode, originals):
    for o, mats in originals:
        for k, m in enumerate(mats):
            r = region_of(m, o)
            if r is not None:
                o.data.materials[k] = pass_mat(mode, r)


# ---------------------------------------------------------------------------
# Scene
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
    sc.render.dither_intensity = 0.0
    sc.render.image_settings.file_format = 'PNG'
    w = bpy.data.worlds.new('sky')
    sc.world = w
    w.use_nodes = True
    w.node_tree.nodes['Background'].inputs['Color'].default_value = (1, 1, 1, 1) if not PREVIEW else (0.55, 0.68, 0.85, 1)
    w.node_tree.nodes['Background'].inputs['Strength'].default_value = float(arg('--ambient', '0.26'))
    # the game's sun: from the south-west, behind-left of a gecko running north
    sun = bpy.data.lights.new('sun', 'SUN')
    sun.energy = float(arg('--sun', '1.9'))
    sun.angle = math.radians(6)
    so = G.link(bpy.data.objects.new('sun', sun))
    el, az = math.radians(55), math.radians(225)
    d = V((math.cos(el) * math.cos(az), math.cos(el) * math.sin(az), math.sin(el)))
    so.rotation_mode = 'QUATERNION'
    so.rotation_quaternion = (-d).to_track_quat('-Z', 'Y')
    if '--side' in ARGS:
        o = G.camera('cam', (3.6, -0.3, 0.7), (0, 0, 0), 50, 368, 448)
        G.look_at(o, (0, -0.3, 0.5))
    else:
        G.camera('cam', (0, -4.0, 2.5), (90, 0, 0), 36 * 300 / 368, 368, 448, shift_y=-(224 - 132) / 368)
    return sc


def build_frame(fn, i, yaw):
    for o in list(bpy.data.objects):
        if o.type not in ('CAMERA', 'LIGHT'):
            bpy.data.objects.remove(o)
    P, root = fn(i)
    G.POSES['_frame'] = P
    G.POSE = '_frame'
    G.build(G.SKINS['leopard'])
    # the root: the hop, the pitch of a fall, the turn of a lane change, all
    # about the feet
    r = G.link(bpy.data.objects.new('root', None))
    bpy.context.view_layer.update()
    for o in list(bpy.context.scene.objects):
        if o is r or o.parent is not None or o.type in ('CAMERA', 'LIGHT'):
            continue
        o.parent = r
    r.location = (0, 0, root.get('dz', 0.0))
    r.rotation_euler = (math.radians(root.get('rot', 0.0)), 0, math.radians(-yaw))
    return [(o, list(o.data.materials)) for o in bpy.context.scene.objects
            if o.type in ('MESH', 'CURVE', 'META') and o.data and hasattr(o.data, 'materials')]


def render(sc, path, mode):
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
    os.makedirs(OUT, exist_ok=True)
    sc = setup()
    for name, n, fn, yaw in anims():
        if ONLY and name not in ONLY.split(','):
            continue
        for i in range(n):
            originals = build_frame(fn, i, yaw)
            if PREVIEW:
                render(sc, os.path.join(OUT, '%s%d_color.png' % (name, i)), 'color')
            else:
                swap('light', originals)
                render(sc, os.path.join(OUT, '%s%d_light.png' % (name, i)), 'light')
                swap('id', originals)
                render(sc, os.path.join(OUT, '%s%d_id.png' % (name, i)), 'id')
            print('FRAME', name, i)


main()
