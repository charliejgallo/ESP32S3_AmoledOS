"""A side-view figure: a pose turned into joint positions.

The figure faces right (+x); the game flips it to face left. Angles are in
radians, 0 pointing straight down, positive swinging forward (toward +x).
"near" limbs are on the viewer's side and drawn over the body, "far" ones
behind it and a little darker.
"""
import math

from px import polar


class Pose:
    def __init__(self, **kw):
        self.bob = 0.0       # the pelvis up (-) or down (+), in pixels
        self.dx = 0.0        # the whole figure forward (+) or back
        self.lean = 0.0      # the torso tips forward
        self.head = 0.0      # the head nods forward
        self.hipN = 0.0; self.kneeN = 0.0
        self.hipF = 0.0; self.kneeF = 0.0
        self.shN = 0.15; self.elN = 0.3
        self.shF = -0.1; self.elF = 0.3
        self.wpn = 0.0       # the weapon's angle against the forearm
        self.wpnF = 0.0      # the off hand's item
        self.cape = 0.0      # cape/hair trail: 0 still, 1 blown back
        self.squash = 0.0    # breathing: the chest widens a touch
        for k, v in kw.items():
            setattr(self, k, v)

    def copy(self, **kw):
        p = Pose(**self.__dict__)
        for k, v in kw.items():
            setattr(p, k, v)
        return p


class Body:
    """Joint positions for a pose. Proportions are a stocky, slightly heroic
    figure about 30 px tall: the head is a big part of it so a face reads."""

    def __init__(self, pose, ground=44.0, cx=21.0, thigh=6.0, shin=6.0, torso=8.5,
                 neck=1.6, upper=5.0, fore=4.6, head_r=4.6, hip_w=1.5, sh_w=2.0):
        p = pose
        self.p = p
        self.thigh, self.shin = thigh, shin
        self.upper, self.fore = upper, fore
        self.head_r = head_r
        leg = thigh + shin
        self.pelvis = (cx + p.dx, ground - leg - 1.0 + p.bob)
        # torso goes up, tipped forward by lean
        up = math.pi + p.lean          # pointing up, tipped toward +x
        self.chest = polar(self.pelvis, math.pi - p.lean * -1 if False else math.pi - p.lean, torso * 0.55)
        self.neck = polar(self.pelvis, math.pi - p.lean, torso)
        # polar(angle) with angle pi points up; subtracting lean tips forward
        self.head_c = polar(self.neck, math.pi - p.lean - p.head, neck + head_r * 0.85)
        # shoulders sit a bit below the neck, near one forward of far one
        sh = polar(self.pelvis, math.pi - p.lean, torso * 0.86)
        self.shN = (sh[0] - 0.3, sh[1])
        self.shF = (sh[0] + 0.6, sh[1] - 0.3)
        self.elbowN = polar(self.shN, p.shN, upper)
        self.handN = polar(self.elbowN, p.shN + p.elN, fore)
        self.elbowF = polar(self.shF, p.shF, upper)
        self.handF = polar(self.elbowF, p.shF + p.elF, fore)
        hipN = (self.pelvis[0] - 0.4, self.pelvis[1])
        hipF = (self.pelvis[0] + 0.6, self.pelvis[1] - 0.2)
        self.hipN, self.hipF = hipN, hipF
        self.kneeN = polar(hipN, p.hipN, thigh)
        self.footN = polar(self.kneeN, p.hipN - p.kneeN, shin)
        self.kneeF = polar(hipF, p.hipF, thigh)
        self.footF = polar(self.kneeF, p.hipF - p.kneeF, shin)
        self.fore_angN = p.shN + p.elN
        self.fore_angF = p.shF + p.elF
        self.torso_ang = math.pi - p.lean


# ---- the animations every figure has ------------------------------------

def idle(i, n=6, breath=0.6):
    t = i / n * 2 * math.pi
    b = (math.sin(t) * 0.5 + 0.5) * breath
    return Pose(bob=b * 0.9, shN=0.12 + b * 0.05, elN=0.35 - b * 0.1,
                shF=-0.08 - b * 0.04, elF=0.3, head=b * 0.03, cape=0.08 + b * 0.05,
                hipN=0.05, hipF=-0.05, kneeN=0.05, kneeF=0.05, squash=b)


def walk(i, n=6):
    t = i / n * 2 * math.pi
    s = math.sin(t)
    c = math.cos(t)
    return Pose(bob=-abs(math.cos(t)) * 1.0 + 0.6,
                hipN=s * 0.55, kneeN=max(0, -c) * 0.9 + 0.1,
                hipF=-s * 0.55, kneeF=max(0, c) * 0.9 + 0.1,
                shN=-s * 0.45 + 0.1, elN=0.45,
                shF=s * 0.45 - 0.05, elF=0.45,
                lean=0.06, cape=0.4 + abs(s) * 0.2, head=0.02)


def attack(i, n=5):
    """Wind up, strike, follow through, recover."""
    k = [(-1.6, 0.9, -0.10, 0), (-2.4, 0.6, -0.12, -0.5), (0.9, 0.2, 0.22, 2.5),
         (1.25, 0.1, 0.25, 2.0), (0.5, 0.3, 0.1, 0.8)][min(i, 4)]
    sh, el, lean, dx = k
    return Pose(shN=sh, elN=el, lean=lean, dx=dx * 0.6, hipN=0.35 if i >= 2 else 0.0,
                kneeN=0.3 if i >= 2 else 0.1, hipF=-0.35 if i >= 2 else 0.1, kneeF=0.2,
                shF=-0.3 + lean, elF=0.6, cape=0.5 if i >= 2 else 0.2, bob=0.8 if i >= 2 else 0.2)


def hurt(i, n=2):
    return Pose(lean=-0.2, dx=-1.2, head=-0.2, shN=-0.4, elN=0.9, shF=0.4, elF=0.8,
                hipN=-0.2, hipF=0.15, kneeN=0.3, kneeF=0.2, bob=0.5, cape=0.6)


def cast(i, n=4):
    up = [0.3, 0.8, 1.0, 0.7][min(i, 3)]
    return Pose(shN=-0.2 + up * 2.4, elN=0.3 - up * 0.1, lean=-0.06 * up, shF=0.5 * up,
                elF=0.6, cape=0.3 + up * 0.3, bob=-up * 0.6, head=-0.1 * up,
                hipN=0.1, hipF=-0.1)


def death(i, n=6):
    """Knees give, then the figure falls back. The renderer turns the whole
    sprite for the last frames (see fall())."""
    t = min(i / (n - 1), 1)
    return Pose(bob=t * 5, lean=-0.3 * t, head=-0.4 * t, shN=-0.5 - t, elN=0.8,
                shF=0.4 + t, elF=0.5, hipN=0.6 * t, kneeN=1.4 * t, hipF=0.3 * t,
                kneeF=1.1 * t, cape=0.2)
