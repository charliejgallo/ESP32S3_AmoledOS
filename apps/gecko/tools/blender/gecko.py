"""
GECKO - the gecko, built from code (Blender 3.3.1, Cycles on Metal).

A cartoon gecko that sprints on its hind legs like a basilisk: a big flat
head, big amber eyes with slit pupils, a pale belly, spots, a long tail, and
the gecko's toes: splayed, each ending in a round pad. Metres, Z up, the
gecko runs along +Y with its feet on Z = 0 (the game's world: apps/gecko/
README.md, the camera 2.5 m up and 4 m behind, F = 300 px, horizon at row
132 by lens shift, no pitch).

This first version is the style sample: one running pose, final colours by
skin, rendered from three views. The game renders (a lighting pass and a
region pass per frame, the cycles) come after it is approved.

    /Applications/Blender.app/Contents/MacOS/Blender -b -P gecko.py -- --out DIR [--skin leopard] [--view all]
"""
import bpy
import math
import os
import sys
from mathutils import Vector as V

ARGS = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []


def arg(name, default):
    if name in ARGS:
        return ARGS[ARGS.index(name) + 1]
    return default


OUT = os.path.abspath(arg('--out', '/tmp/gecko'))
SKIN = arg('--skin', 'leopard')
VIEW = arg('--view', 'all')
SAMPLES = int(arg('--samples', '96'))

# the skins: back, belly, spots, eye, toe pads (the game's palettes, later)
SKINS = {
    'leopard': dict(back=0xF0BE48, belly=0xF8ECCE, spot=0x3A2614, eye=0xE89A1C, pad=0xF2D2AE),
    'day':     dict(back=0x52C83A, belly=0xE8EE9A, spot=0xD8301C, eye=0xE8B020, pad=0xC8E890),
    'crested': dict(back=0xD8782E, belly=0xF4DCB0, spot=0x7A3A16, eye=0xD86A18, pad=0xF0C090),
    'tokay':   dict(back=0x6A8CB8, belly=0xD8E2EE, spot=0xF08A30, eye=0xE8C030, pad=0xB8C8DC),
}


POSE = arg('--pose', 'run')

# poses: tubes as [(x, y, z, radius)], feet and hands as (base, toe directions,
# toe length); 'lean' turns all but the legs forward about the hips
POSES = {
    'run': dict(
        lean=-14, eyes='open', mouth='smile',
        tail=[(0, -0.30, 0.50, 0.12), (0, -0.62, 0.44, 0.095), (0.05, -0.98, 0.40, 0.07),
              (0.18, -1.30, 0.40, 0.045), (0.32, -1.48, 0.48, 0.028), (0.36, -1.50, 0.58, 0.012)],
        leg_r=[(0.15, 0.02, 0.48, 0.105), (0.21, 0.24, 0.34, 0.08), (0.21, 0.20, 0.10, 0.055)],
        foot_r=((0.21, 0.22, 0.05), [(-0.45, 1, -0.25), (-0.12, 1, -0.25), (0.22, 1, -0.25), (0.6, 0.75, -0.25),
                                     (0.9, 0.1, -0.2)], 0.15),
        leg_l=[(-0.15, -0.06, 0.48, 0.105), (-0.20, -0.16, 0.26, 0.08), (-0.22, -0.40, 0.16, 0.055)],
        foot_l=((-0.22, -0.43, 0.13), [(-0.55, -0.45, -0.7), (-0.2, -0.55, -0.8), (0.15, -0.55, -0.8),
                                       (0.5, -0.45, -0.75), (0.8, -0.1, -0.6)], 0.14),
        arm_r=[(0.15, 0.10, 0.84, 0.055), (0.24, -0.04, 0.72, 0.045), (0.26, 0.06, 0.60, 0.036)],
        hand_r=((0.26, 0.07, 0.58), [(0.35, 0.6, -0.7), (0.05, 0.8, -0.6), (-0.25, 0.75, -0.6), (0.6, 0.2, -0.8)], 0.08),
        arm_l=[(-0.15, 0.12, 0.84, 0.055), (-0.25, 0.28, 0.78, 0.045), (-0.24, 0.40, 0.90, 0.036)],
        hand_l=((-0.24, 0.41, 0.91), [(-0.25, 0.8, 0.5), (0, 0.9, 0.35), (0.25, 0.8, 0.5), (-0.55, 0.6, 0.4)], 0.08),
    ),
    # happy: standing on both feet, arms up in a V, the tail curled up, eyes
    # shut with joy, a big open smile
    'happy': dict(
        lean=6, eyes='happy', mouth='open',
        tail=[(0, -0.30, 0.50, 0.12), (0, -0.62, 0.50, 0.095), (0.06, -0.90, 0.66, 0.07),
              (0.20, -0.98, 0.90, 0.05), (0.30, -0.84, 1.04, 0.032), (0.24, -0.72, 0.98, 0.014)],
        leg_r=[(0.15, 0.02, 0.48, 0.105), (0.25, 0.08, 0.28, 0.08), (0.27, 0.05, 0.08, 0.055)],
        foot_r=((0.28, 0.07, 0.04), [(-0.3, 1, -0.2), (0.05, 1, -0.2), (0.4, 0.9, -0.2), (0.75, 0.6, -0.2),
                                     (1.0, 0.0, -0.2)], 0.15),
        leg_l=[(-0.15, 0.02, 0.48, 0.105), (-0.25, 0.08, 0.28, 0.08), (-0.27, 0.05, 0.08, 0.055)],
        foot_l=((-0.28, 0.07, 0.04), [(0.3, 1, -0.2), (-0.05, 1, -0.2), (-0.4, 0.9, -0.2), (-0.75, 0.6, -0.2),
                                      (-1.0, 0.0, -0.2)], 0.15),
        arm_r=[(0.15, 0.10, 0.86, 0.055), (0.30, 0.12, 1.00, 0.045), (0.40, 0.14, 1.17, 0.036)],
        hand_r=((0.41, 0.15, 1.19), [(0.1, 0.3, 1), (0.45, 0.3, 0.9), (0.8, 0.3, 0.6), (-0.3, 0.4, 0.9)], 0.085),
        arm_l=[(-0.15, 0.10, 0.86, 0.055), (-0.30, 0.12, 1.00, 0.045), (-0.40, 0.14, 1.17, 0.036)],
        hand_l=((-0.41, 0.15, 1.19), [(-0.1, 0.3, 1), (-0.45, 0.3, 0.9), (-0.8, 0.3, 0.6), (0.3, 0.4, 0.9)], 0.085),
    ),
}


def srgb(c):
    """0xRRGGBB to linear RGBA"""
    out = []
    for s in ((c >> 16) & 255, (c >> 8) & 255, c & 255):
        v = s / 255.0
        out.append(v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4)
    return (out[0], out[1], out[2], 1.0)


# ---------------------------------------------------------------------------
# Materials
# ---------------------------------------------------------------------------

def principled(name, color, rough=0.55, spec=0.35, coat=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes['Principled BSDF']
    b.inputs['Base Color'].default_value = srgb(color)
    b.inputs['Roughness'].default_value = rough
    b.inputs['Specular'].default_value = spec
    b.inputs['Clearcoat'].default_value = coat
    return m


def skin_material(sk, belly_front=True):
    """the back colour, the belly (on the body where the surface faces
    forward; on limbs and tail only underneath) and spots, a Voronoi"""
    m = bpy.data.materials.new('skin_body' if belly_front else 'skin_limb')
    m.use_nodes = True
    nt = m.node_tree
    N = nt.nodes
    L = nt.links
    b = N['Principled BSDF']
    b.inputs['Roughness'].default_value = 0.5
    b.inputs['Specular'].default_value = 0.4
    b.inputs['Clearcoat'].default_value = 0.15
    tc = N.new('ShaderNodeTexCoord')
    # the belly: the normal in object space pointing forward/down
    sep = N.new('ShaderNodeSeparateXYZ')
    L.new(tc.outputs['Normal'], sep.inputs[0])
    dot = N.new('ShaderNodeMath')
    dot.operation = 'MULTIPLY_ADD'
    L.new(sep.outputs['Y'], dot.inputs[0])
    dot.inputs[1].default_value = 1.0
    sub = N.new('ShaderNodeMath')
    sub.operation = 'SUBTRACT'
    if belly_front:
        L.new(sep.outputs['Y'], sub.inputs[0])
        L.new(sep.outputs['Z'], sub.inputs[1])
    else:
        sub.inputs[0].default_value = 0.0
        L.new(sep.outputs['Z'], sub.inputs[1])
    ramp_b = N.new('ShaderNodeValToRGB')
    ramp_b.color_ramp.elements[0].position = 0.45 if belly_front else 0.55
    ramp_b.color_ramp.elements[1].position = 0.62 if belly_front else 0.75
    L.new(sub.outputs[0], ramp_b.inputs[0])
    # spots
    vor = N.new('ShaderNodeTexVoronoi')
    vor.inputs['Scale'].default_value = 7.0
    vor.inputs['Randomness'].default_value = 0.8
    L.new(tc.outputs['Object'], vor.inputs['Vector'])
    ramp_s = N.new('ShaderNodeValToRGB')
    ramp_s.color_ramp.elements[0].position = 0.22
    ramp_s.color_ramp.elements[1].position = 0.26
    L.new(vor.outputs['Distance'], ramp_s.inputs[0])
    mix_s = N.new('ShaderNodeMixRGB')
    mix_s.inputs['Color1'].default_value = srgb(sk['spot'])
    mix_s.inputs['Color2'].default_value = srgb(sk['back'])
    L.new(ramp_s.outputs['Color'], mix_s.inputs['Fac'])
    mix_b = N.new('ShaderNodeMixRGB')
    L.new(ramp_b.outputs['Color'], mix_b.inputs['Fac'])
    L.new(mix_s.outputs['Color'], mix_b.inputs['Color1'])
    mix_b.inputs['Color2'].default_value = srgb(sk['belly'])
    L.new(mix_b.outputs['Color'], b.inputs['Base Color'])
    return m


# ---------------------------------------------------------------------------
# Shapes
# ---------------------------------------------------------------------------

def link(o):
    bpy.context.scene.collection.objects.link(o)
    return o


def body_meta(mat):
    """torso, neck and head as one metaball: the shapes melt into each other.
    Each element is given by its half-extents in metres (a ball of radius 1
    reaches 0.575 at this threshold and stiffness, measured)"""
    mb = bpy.data.metaballs.new('body')
    mb.resolution = 0.03
    mb.render_resolution = 0.012
    mb.threshold = 0.6
    o = link(bpy.data.objects.new('body', mb))
    o.data.materials.append(mat)
    from mathutils import Euler

    def el(co, hx, hy, hz, rot=None):
        e = mb.elements.new(type='ELLIPSOID')
        e.co = co
        e.radius = 1.0
        e.size_x, e.size_y, e.size_z = hx / 0.575, hy / 0.575, hz / 0.575
        e.stiffness = 2.0
        if rot:
            e.rotation = Euler([math.radians(a) for a in rot]).to_quaternion()
        return e

    el((0, -0.04, 0.56), 0.22, 0.22, 0.24, rot=(-20, 0, 0))     # hips: the pear's bottom
    el((0, 0.06, 0.76), 0.18, 0.17, 0.20, rot=(-25, 0, 0))      # chest
    el((0, 0.16, 0.93), 0.13, 0.13, 0.12)                       # neck
    el((0, 0.26, 1.10), 0.27, 0.25, 0.19)                       # the skull, wide and flat
    el((0, 0.44, 1.05), 0.20, 0.19, 0.13)                       # the snout
    el((0, -0.24, 0.50), 0.14, 0.20, 0.13)                      # the tail's root
    return o


def tube(name, pts, mat, res=4, caps=True):
    """a tapered tube along points [(x, y, z, radius)]"""
    cu = bpy.data.curves.new(name, 'CURVE')
    cu.dimensions = '3D'
    cu.bevel_depth = 1.0
    cu.bevel_resolution = res
    cu.use_fill_caps = caps
    cu.resolution_u = 10
    sp = cu.splines.new('BEZIER')
    sp.bezier_points.add(len(pts) - 1)
    for bp, (x, y, z, r) in zip(sp.bezier_points, pts):
        bp.co = (x, y, z)
        bp.radius = r
        bp.handle_left_type = bp.handle_right_type = 'AUTO'
    o = link(bpy.data.objects.new(name, cu))
    o.data.materials.append(mat)
    return o


def ball(name, co, r, mat, scale=(1, 1, 1), seg=32):
    me = bpy.data.meshes.new(name)
    import bmesh
    bm = bmesh.new()
    bmesh.ops.create_uvsphere(bm, u_segments=seg, v_segments=seg // 2, radius=r)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = True
    o = link(bpy.data.objects.new(name, me))
    o.location = co
    o.scale = scale
    o.data.materials.append(mat)
    return o


def toes(prefix, base, dirs, length, r, skin, pad):
    """splayed toes from 'base', each a short tube ending in a round pad"""
    for i, d in enumerate(dirs):
        d = V(d).normalized()
        tip = V(base) + d * length
        mid = V(base) + d * (length * 0.5) + V((0, 0, 0.01))
        tube('%s_toe%d' % (prefix, i), [(*base, r), (*mid, r * 0.8), (*tip, r * 0.7)], skin, res=3)
        ball('%s_pad%d' % (prefix, i), tip + d * 0.01, r * 1.55, pad, scale=(1, 1, 0.7))


def limb(prefix, pts, skin):
    tube(prefix, pts, skin, res=4)


def build(sk):
    skin_b = skin_material(sk, True)
    skin = skin_material(sk, False)
    pad = principled('pad', sk['pad'], rough=0.6)
    eye = principled('eye', sk['eye'], rough=0.15, spec=0.6, coat=1.0)
    black = principled('pupil', 0x080806, rough=0.1, spec=0.7, coat=1.0)
    white = bpy.data.materials.new('glint')
    white.use_nodes = True
    wb = white.node_tree.nodes['Principled BSDF']
    wb.inputs['Base Color'].default_value = (1, 1, 1, 1)
    wb.inputs['Emission'].default_value = (1, 1, 1, 1)
    wb.inputs['Emission Strength'].default_value = 3.0
    mouth = principled('mouth', 0x3A1A14, rough=0.6)

    body_meta(skin_b)

    P = POSES[POSE]
    tube('tail', P['tail'], skin, res=6)
    limb('leg_r', P['leg_r'], skin)
    toes('foot_r', *P['foot_r'], 0.024, skin, pad)
    limb('leg_l', P['leg_l'], skin)
    toes('foot_l', *P['foot_l'], 0.024, skin, pad)
    limb('arm_r', P['arm_r'], skin)
    toes('hand_r', *P['hand_r'], 0.017, skin, pad)
    limb('arm_l', P['arm_l'], skin)
    toes('hand_l', *P['hand_l'], 0.017, skin, pad)

    # the eyes: big, bulging from the top corners of the skull
    for s in (-1, 1):
        c = V((0.19 * s, 0.33, 1.19))
        look = V((0.62 * s, 0.75, 0.22)).normalized()
        if P['eyes'] == 'happy':
            # shut with joy: the lids down over the eyes, a curved line
            ball('eye%d' % s, c, 0.097, skin)
            a = c + look * 0.094
            side = V((-look.y, look.x, 0)).normalized() * 0.066
            tube('shut%d' % s, [(*(a - side - V((0, 0, 0.02))), 0.012), (*(a + V((0, 0, 0.03))), 0.015),
                                (*(a + side - V((0, 0, 0.02))), 0.012)], black, res=3)
        else:
            ball('eye%d' % s, c, 0.095, eye)
            p = ball('pupil%d' % s, c + look * 0.088, 0.03, black)
            p.rotation_mode = 'QUATERNION'
            p.rotation_quaternion = look.to_track_quat('Y', 'Z')
            p.scale = (0.32, 0.3, 1.5)          # a vertical slit
            ball('glint%d' % s, c + look * 0.075 + V((-0.025 * s, 0.0, 0.045)), 0.015, white)
        # the lid over each eye, in skin
        tube('lid%d' % s, [(0.11 * s, 0.27, 1.25, 0.025), (0.19 * s, 0.32, 1.285, 0.032),
                           (0.27 * s, 0.37, 1.24, 0.018)], skin, res=3)

    if P['mouth'] == 'open':
        # a big open smile, the corners up, a pink tongue
        tube('mouth', [(-0.21, 0.36, 1.07, 0.009), (-0.15, 0.52, 1.0, 0.01), (0.0, 0.615, 0.985, 0.01),
                       (0.15, 0.52, 1.0, 0.01), (0.21, 0.36, 1.07, 0.009)], mouth, res=2)
        # its top half is inside the snout: what shows is a D
        ball('maw', (0, 0.525, 0.975), 0.1, mouth, scale=(1.5, 0.85, 0.52))
        ball('tongue', (0, 0.578, 0.948), 0.06, principled('tongue', 0xF07890, rough=0.3), scale=(1.25, 0.8, 0.3))
    else:
        tube('mouth', [(-0.20, 0.34, 1.03, 0.008), (-0.15, 0.52, 1.0, 0.009), (0.0, 0.615, 0.99, 0.009),
                       (0.15, 0.52, 1.0, 0.009), (0.20, 0.34, 1.03, 0.008)], mouth, res=2)
    for s in (-1, 1):
        ball('nostril%d' % s, (0.045 * s, 0.615, 1.075), 0.011, mouth)

    # the run's lean: everything but the legs turns forward about the hips
    hip = link(bpy.data.objects.new('hip', None))
    hip.location = (0, -0.04, 0.48)
    bpy.context.view_layer.update()
    for o in list(bpy.context.scene.objects):
        if o is hip or o.name.startswith(('leg_', 'foot_')) or o.type not in ('MESH', 'CURVE', 'META'):
            continue
        o.parent = hip
        o.matrix_parent_inverse = hip.matrix_world.inverted()
    hip.rotation_euler = (math.radians(P['lean']), 0, 0)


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
    sc.cycles.samples = SAMPLES
    sc.cycles.use_denoising = True
    sc.cycles.denoiser = 'OPENIMAGEDENOISE'
    sc.view_settings.view_transform = 'Standard'
    sc.render.film_transparent = True
    sc.render.image_settings.file_format = 'PNG'
    sc.render.image_settings.color_mode = 'RGBA'
    w = bpy.data.worlds.new('sky')
    sc.world = w
    w.use_nodes = True
    w.node_tree.nodes['Background'].inputs['Color'].default_value = (0.55, 0.68, 0.85, 1)
    w.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.55
    # the game's sun: from the south-west (behind-left of a gecko running
    # north), 55 degrees up
    sun = bpy.data.lights.new('sun', 'SUN')
    sun.energy = 3.2
    sun.angle = math.radians(4)
    so = link(bpy.data.objects.new('sun', sun))
    el, az = math.radians(55), math.radians(225)
    d = V((math.cos(el) * math.cos(az), math.cos(el) * math.sin(az), math.sin(el)))
    so.rotation_mode = 'QUATERNION'
    so.rotation_quaternion = (-d).to_track_quat('-Z', 'Y')
    return sc


def look_at(o, target):
    d = (V(target) - o.location).normalized()
    o.rotation_mode = 'QUATERNION'
    o.rotation_quaternion = d.to_track_quat('-Z', 'Y')


def camera(name, loc, rot_deg, lens, w, h, shift_y=0.0, ortho=None):
    cd = bpy.data.cameras.new(name)
    cd.sensor_fit = 'HORIZONTAL'
    cd.sensor_width = 36
    if ortho:
        cd.type = 'ORTHO'
        cd.ortho_scale = ortho
    else:
        cd.lens = lens
    cd.shift_y = shift_y
    o = link(bpy.data.objects.new(name, cd))
    o.location = loc
    o.rotation_euler = [math.radians(a) for a in rot_deg]
    sc = bpy.context.scene
    sc.camera = o
    sc.render.resolution_x = w
    sc.render.resolution_y = h
    return o


def shadow_catcher():
    me = bpy.data.meshes.new('ground')
    me.from_pydata([(-6, -6, 0), (6, -6, 0), (6, 8, 0), (-6, 8, 0)], [], [(0, 1, 2, 3)])
    o = link(bpy.data.objects.new('ground', me))
    o.is_shadow_catcher = True
    return o


def render(path):
    bpy.context.scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    print('wrote', path)


def main():
    os.makedirs(OUT, exist_ok=True)
    sc = setup()
    build(SKINS[SKIN])
    shadow_catcher()
    views = VIEW.split(',') if VIEW != 'all' else ['front', 'game', 'top', 'side']
    for v in views:
        for o in [o for o in sc.objects if o.type == 'CAMERA']:
            bpy.data.objects.remove(o)
        if v == 'front':
            # three quarters from the front-left, a little above
            o = camera('cam', (-1.9, 2.6, 1.35), (0, 0, 0), 55, 600, 600)
            look_at(o, (0.0, -0.15, 0.68))
        elif v == 'face':
            # straight on, a little above: the watchface's portrait
            o = camera('cam', (0.0, 3.4, 1.5), (0, 0, 0), 60, 600, 600)
            look_at(o, (0.0, 0.0, 0.72))
        elif v == 'side':
            o = camera('cam', (3.6, -0.2, 0.75), (0, 0, 0), 55, 600, 600)
            look_at(o, (0, -0.2, 0.7))
        elif v == 'game':
            # the game's camera: 2.5 m up, 4 m behind, F = 300 px on 368
            # wide, the horizon at row 132 (lens shift, no pitch)
            camera('cam', (0, -4.0, 2.5), (90, 0, 0), 36 * 300 / 368, 368, 448, shift_y=-(224 - 132) / 368)
        elif v == 'top':
            camera('cam', (0, -0.4, 6), (0, 0, 0), 0, 448, 448, ortho=2.4)
        render(os.path.join(OUT, 'gecko_%s_%s_%s.png' % (POSE, SKIN, v)))


if __name__ == '__main__':
    main()
