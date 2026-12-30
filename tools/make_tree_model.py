#!/usr/bin/env python3
"""Deterministically author the tree of the Druid and its roots.

`tree.glb` is a clump of tall green stalks that open into curled lilac
flowers, with a pointed pod standing in each. `tree_roots.glb` is one layer of
the roots: a woven tube that closes in one tile, flat on its four sides and open
inside and between the roots. Every strand that leaves through the top of the
tube comes in at the bottom, at the same angle, so pieces stacked on each other
have no seam.

Coordinates use the engine's unit tile convention: x east, y south, z up. The
asset manifest must load both with preserveSourceScale.

Only Python's standard library is required. Re-running produces identical GLBs.
"""
from __future__ import annotations

import math
import random

from make_energy_plate_models import OUTPUT_DIRECTORY
from make_mirror_models import png, write_glb
from make_rotator_models import Primitive, _cross, _dot, _normalized, _sub

GENERATOR = "tools/make_tree_model.py"


class Painted(Primitive):
    """Smooth-shaded triangles with a texture coordinate at every corner."""

    def __init__(self):
        super().__init__()
        self.uvs = []

    def strip(self, rings, uvs, normals, closed=True):
        """Quads between neighboring rings of as many points each."""
        for row in range(len(rings) - 1):
            count = len(rings[row])
            for i in range(count if closed else count - 1):
                j = (i + 1) % count
                quad = [(row, i, i), (row, j, i + 1), (row + 1, j, i + 1), (row + 1, i, i)]
                for corners in ((quad[0], quad[1], quad[2]), (quad[0], quad[2], quad[3])):
                    points = [rings[r][p] for r, p, _ in corners]
                    facing = [normals[r][p] for r, p, _ in corners]
                    face = _cross(_sub(points[1], points[0]), _sub(points[2], points[0]))
                    if _dot(face, face) < 1e-16:
                        continue
                    if _dot(face, tuple(sum(n[k] for n in facing) for k in range(3))) < 0:
                        corners = (corners[0], corners[2], corners[1])
                    for r, p, u in corners:
                        self.positions.append(rings[r][p])
                        self.normals.append(_normalized(normals[r][p]))
                        self.uvs.append(uvs[r][u])


# ------------------------------------------------------------------ The paint
SIZE = 128


def mix(a, b, t):
    t = min(1.0, max(0.0, t))
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def ease(t):
    t = min(1.0, max(0.0, t))
    return t * t * (3 - 2 * t)


def paint(color_at):
    """Rows from the top. `color_at` takes u and v from 0 to 1, v upward."""
    return png([bytes(int(min(255, max(0, c))) for x in range(SIZE)
                      for c in color_at((x + .5) / SIZE, 1 - (y + .5) / SIZE)) for y in range(SIZE)])


# Across, the image holds the outside of a flower, its inside and the pod.
OUTSIDE, INSIDE, POD = (.02, .46), (.54, .70), (.78, .96)


def across(band, t):
    return band[0] + (band[1] - band[0]) * t


def flower_color(u, v):
    streak = .5 + .5 * math.sin(u * 2 * math.pi * 23) * math.sin(u * 2 * math.pi * 7 + 1.3)
    if u < .5:
        green = mix((92, 158, 104), (150, 216, 150), ease(v * 1.7))
        green = mix(green, (190, 236, 178), .45 * streak)
        lilac = mix((180, 138, 208), (226, 188, 240), ease((v - .6) / .4))
        lilac = mix(lilac, (158, 112, 196), .30 * streak)
        # The lilac runs down the stalk in long points.
        return mix(green, lilac, ease((v - .60 + .30 * (streak - .5)) / .24))
    if u < .74:
        return mix((120, 84, 150), (232, 202, 244), ease((v - .55) / .45))
    return mix((92, 172, 108), (186, 240, 172), ease(v) * .8 + .2 * streak)


def bark_color(u, v):
    """Eight strands' worth of bark beside each other. It repeats upward."""
    strand = int(u * 8)
    inner = u * 8 - strand
    tone = random.Random(strand + 5).uniform(-1, 1)
    base = mix((156, 108, 92), (204, 154, 130), .5 + .5 * tone)
    wave = math.sin(2 * math.pi * (inner * 3 + .35 * math.sin(2 * math.pi * (2 * v + strand * .37))))
    fine = math.sin(2 * math.pi * (inner * 7 + .3 * math.sin(2 * math.pi * (5 * v + strand * .61))))
    knot = math.sin(2 * math.pi * (3 * v + strand * .29)) * .5
    return tuple(c * (1 + .16 * wave + .09 * fine + .06 * knot) for c in base)


def surface(name, roughness, glow):
    """A little light of its own keeps the shaded side from going dark."""
    return {"name": name, "emissiveFactor": glow, "pbrMetallicRoughness": {
        "baseColorTexture": {"index": 0}, "metallicFactor": 0.0, "roughnessFactor": roughness}}


# ------------------------------------------------------------------- The tree
SIDES, ROWS = 18, 11

# x, y, height of the lip, radius, the way its flower opens (degrees from
# east, clockwise from above) and how tall its pod stands.
STALKS = [
    (.505, .400, .860, .150, 330, .990),
    (.265, .590, .660, .135, 170, .820),
    (.735, .565, .745, .140, 10, .900),
    (.500, .700, .560, .140, 95, .780),
    (.300, .300, .540, .120, 215, .660),
    (.715, .290, .600, .120, 320, .720),
]


def flower(petals, pods, stalk, index):
    x, y, height, radius, opens, pod_top = stalk
    opens = math.radians(opens)

    def lip(angle):
        return .055 * math.cos(angle - opens) + .016 * math.sin(3 * angle + index * 1.7)

    def outline(t, angle):
        """A stalk's radius from the ground, at 0, to its curled lip, at 1."""
        body = radius * (.70 + .20 * math.sin(math.pi * min(1.0, t * 1.25)))
        ribs = 1 + .035 * math.cos(6 * angle + index) * (1 - ease((t - .6) / .4))
        flare = ease((t - .62) / .38) ** 1.5
        towards = .5 + .5 * math.cos(angle - opens)
        wave = 1 + .10 * math.sin(5 * angle + index * 2.1) * flare
        return (body * ribs + flare * radius * (.22 + .52 * towards)) * wave

    def point(t, angle, inset=0.0):
        reach = max(.004, outline(t, angle) - inset)
        # The side that opens furthest curls over and down again.
        curl = ease((t - .9) / .1) * .030 * (.5 + .5 * math.cos(angle - opens))
        z = height * t + lip(angle) * ease((t - .45) / .55) - curl
        return (min(.965, max(.035, x + reach * math.cos(angle))),
                min(.965, max(.035, y + reach * math.sin(angle))), max(0.0, z))

    def shell(first, inset, side, band):
        rings, uvs, normals = [], [], []
        for row in range(ROWS + 1):
            t = first + (1 - first) * row / ROWS
            ring, facing = [], []
            for i in range(SIDES):
                angle = math.tau * i / SIDES
                step = .02
                along = _sub(point(min(1, t + step), angle, inset), point(max(0, t - step), angle, inset))
                around = _sub(point(t, angle + step, inset), point(t, angle - step, inset))
                ring.append(point(t, angle, inset))
                normal = _cross(around, along)
                facing.append(tuple(side * n for n in normal) if _dot(normal, normal) > 1e-16
                              else (side * math.cos(angle), side * math.sin(angle), 0.0))
            rings.append(ring)
            normals.append(facing)
            uvs.append([(across(band, abs(2 * i / SIDES - 1)), .99 - .98 * t) for i in range(SIDES + 1)])
        petals.strip(rings, uvs, normals)

    shell(0.0, 0.0, 1, OUTSIDE)
    shell(.55, .010, -1, INSIDE)
    # The edge between the two.
    edge = [[point(1, math.tau * i / SIDES, inset) for i in range(SIDES)] for inset in (0.0, .010)]
    rim = [(across(OUTSIDE, .5), .01)] * (SIDES + 1)
    petals.strip(edge, [rim, rim], [[(0, 0, 1)] * SIDES] * 2)

    rings, uvs, normals = [], [], []
    bottom = height * .52
    for row in range(ROWS + 1):
        t = row / ROWS
        reach = radius * .56 * math.sqrt(max(0.0, 1 - t ** 2.6)) * (1 - .25 * t)
        rings.append([(x + reach * (1 + .05 * math.cos(5 * a)) * math.cos(a),
                       y + reach * (1 + .05 * math.cos(5 * a)) * math.sin(a), bottom + (pod_top - bottom) * t)
                      for a in (math.tau * i / 14 for i in range(14))])
        normals.append([(math.cos(a), math.sin(a), .25 + 1.6 * t ** 4) for a in (math.tau * i / 14 for i in range(14))])
        uvs.append([(across(POD, abs(2 * i / 14 - 1)), .99 - .98 * t) for i in range(15)])
    pods.strip(rings, uvs, normals)


def tree():
    petals, pods = Painted(), Painted()
    for index, stalk in enumerate(STALKS):
        flower(petals, pods, stalk, index)
    return ({"Petals": petals, "Pods": pods},
            {"Petals": surface("Petals", .62, [.050, .060, .055]), "Pods": surface("Pods", .55, [.030, .070, .035])},
            {"uvs": {"Petals": petals.uvs, "Pods": pods.uvs}, "image": paint(flower_color)})


# ------------------------------------------------------------------ The roots
HALF = .440                 # from the middle of the tile to a side of the tube
ROUND = .085                # how round its corners are
THICK = .024                # how far a strand weaves in and out

# How far strands go around the tube in a layer, in sides of the tube, how
# many there are and how thick they are. The way has to be a whole number of
# the gaps between them, or the next piece would not meet them.
STRANDS = [
    (1.0, 8, .0265),
    (-1.0, 8, .0250),
    (.5, 8, .0205),
    (-.5, 8, .0190),
]


def around_tube(s, out):
    """The point `s` sides along the tube's outline, and the way out there."""
    side, t = int(s // 1) % 4, s % 1
    straight = HALF - ROUND
    length = 2 * straight + ROUND * math.pi / 2
    along = (t - .5) * length
    if abs(along) <= straight:
        x, y, normal = along, -HALF, (0.0, -1.0)
    else:
        turn = (abs(along) - straight) / ROUND
        sign = math.copysign(1, along)
        normal = (sign * math.sin(turn), -math.cos(turn))
        x = sign * straight + ROUND * normal[0]
        y = -straight + ROUND * normal[1]
    x, y = x + normal[0] * out, y + normal[1] * out
    for _ in range(side):
        x, y, normal = -y, x, (-normal[1], normal[0])
    return (.5 + x, .5 + y), normal


def waves(seed, count, strength):
    """A wavy field over the tube that repeats around it and each layer up."""
    source = random.Random(seed)
    parts = [(source.randint(1, 5) * source.choice((-1, 1)), source.randint(1, 2),
              source.uniform(0, math.tau), source.uniform(.5, 1)) for _ in range(count)]
    total = sum(part[3] for part in parts)
    return lambda s, z: strength / total * sum(
        size * math.sin(math.tau * (across_ * s / 4 + up * z) + phase) for across_, up, phase, size in parts)


def roots():
    bark = Painted()
    segments, sides = 11, 5
    for family, (slope, count, radius) in enumerate(STRANDS):
        bend = waves(100 + family, 5, .34)
        weave = waves(200 + family // 2, 4, 2.2 * THICK)
        swell = waves(300 + family, 3, .30)
        gap = 4 / count
        assert abs(slope / gap - round(slope / gap)) < 1e-9
        steps = max(segments, round(segments * math.hypot(1, slope)))
        for strand in range(count):
            def place(z):
                s = strand * gap + slope * z
                over = max(-THICK, min(THICK, weave(s, z))) * (1 if family % 2 else -1)
                (x, y), normal = around_tube(s + bend(s, z), over)
                return (x, y, z), (*normal, 0.0), s

            rings, uvs, normals = [], [], []
            shade = random.Random(family * 100).randrange(8)
            for step in range(steps + 1):
                z = step / steps
                center, out, s = place(z)
                tangent = _normalized(_sub(place(z + .01)[0], place(z - .01)[0]))
                side = _normalized(_cross(tangent, out))
                up = _cross(side, tangent)
                thick = radius * (1 + swell(s, z))
                facing = [tuple(math.cos(a) * side[k] + math.sin(a) * up[k] for k in range(3))
                          for a in (math.tau * i / sides for i in range(sides))]
                normals.append(facing)
                rings.append([tuple(center[k] + thick * n[k] for k in range(3)) for n in facing])
                uvs.append([((shade + .08 + .84 * i / sides) / 8, .995 - .99 * z) for i in range(sides + 1)])
            bark.strip(rings, uvs, normals)
    return {"Bark": bark}, {"Bark": surface("Bark", .82, [.045, .026, .018])}, {"uvs": {"Bark": bark.uvs}, "image": paint(bark_color)}


def main():
    write_glb(OUTPUT_DIRECTORY / "tree.glb", *tree(), GENERATOR)
    write_glb(OUTPUT_DIRECTORY / "tree_roots.glb", *roots(), GENERATOR)


if __name__ == "__main__":
    main()
