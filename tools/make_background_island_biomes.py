"""Author and export the background islands of one biome in Blender 5.

    blender --background --factory-startup -t 4 --python tools/make_background_island_biomes.py -- snow

builds the biome named after `--`, one a run; BIOMES at the end has the twelve. Runs of
different biomes write different files and can go side by side.

A biome is the kit of tools/make_background_islands.py dressed as another place. This
script imports that one, gives it another palette, other plants in its six tree slots
and another pond, lays details over the islands' bodies (snow, dunes, vines, lava) and
builds it again. The columns are not touched: every biome's islands have the outline,
the tree places and the pond places of BackgroundIslandCatalog.hpp, which this script
holds its islands against and never writes. So a level's islands stay where they are
whatever its biome is.

Outputs, under assets/custom:
  models/background_islands/<biome>/*.glb                 the kit's sixteen models, under its names
  source/background_islands/biomes/<biome>.json           how many triangles each has
  source/background_islands/previews/biomes/<biome>.jpg   one island, close by
The game knows the models by their names in assets/manifest.json: the biome's,
capitalised, before the kit's, such as SnowBackgroundIsland01.

Set BACKGROUND_ISLANDS_SKIP_PREVIEWS=1 to skip the preview.
Set BACKGROUND_ISLANDS_OUTPUT to a folder to write there instead of into assets/custom.
Blender's modifiers round differently on another number of threads: with `-t 4`, as
above, the same Blender builds the same files again.

A biome's plants have to keep to what the game expects of a tree. The origin is the foot
of the trunk. One that leans, leans toward +X, where the game puts the edge of the
column, and its roots, if it has any, go over that edge. Slots 1 to 3 are what mostly
grows, 4 stands on the rim and leans out over it, and 5 and 6 are the small growth
between them. The water of a pond that has any leaves toward +X.

Seen from the board an island is small, hazy and seen from above: what carries a biome
is the colour of its tops and the outline of its plants, not what is on its walls.
"""
from pathlib import Path
from types import SimpleNamespace
import importlib.util
import json
import math
import os
import random
import sys
import tempfile
import bpy
import bmesh
from mathutils import Matrix, Vector, noise as noise3

REPO = Path(__file__).resolve().parent.parent
OUTPUT = Path(os.environ.get('BACKGROUND_ISLANDS_OUTPUT') or REPO / 'assets/custom')

spec = importlib.util.spec_from_file_location('background_islands', REPO / 'tools/make_background_islands.py')
kit = importlib.util.module_from_spec(spec)
spec.loader.exec_module(kit)
lerp, mix, scaled, smoothstep, top_at = kit.lerp, kit.mix, kit.scaled, kit.smoothstep, kit.top_at

# What a face is made of. Kept apart from the kit's own names for them, because a biome may
# have the kit paint its tops or its ponds as something else: see palette().
ROCK, STONE_TOP, GRASS_TOP, BARK, LEAF = (
    kit.KIND_ROCK, kit.KIND_STONE_TOP, kit.KIND_GRASS_TOP, kit.KIND_BARK, kit.KIND_LEAF)
POWDER, GLOW = kit.KIND_POWDER, kit.KIND_GLOW
TAU = math.tau
UP = Vector((0, 0, 1))
FAR_MOST = 14000    # triangles in a far copy, about as many as the woodland ones have
SNOW, SNOW_SHADE = (0.80, 0.86, 0.94), (0.50, 0.62, 0.84)

R = random.Random()     # seeded by the biome's name before anything is built


def palette(**colours):
    """Changes the kit's colours, and what its tops and ponds are made of, by their names there."""
    for name, value in colours.items():
        assert hasattr(kit, name), name
        setattr(kit, name, value)


# ---- Pieces. `colour` is a colour, or a function of a corner's position and normal. ----

def emit(p, verts, faces, colour, kind=ROCK, smooth=True):
    verts = [p.bm.verts.new(v) for v in verts]
    made = []
    for face in faces:
        corners = [i for n, i in enumerate(face) if i != face[n - 1]]
        if len(set(corners)) >= 3:
            try:
                made.append(p.bm.faces.new([verts[i] for i in corners]))
            except ValueError:      # the same face twice
                pass
    bmesh.ops.recalc_face_normals(p.bm, faces=made)
    normals = {v: Vector() for v in verts}
    for face in made:
        face.normal_update()
        for v in face.verts:
            normals[v] += face.normal * face.calc_area()
    for face in made:
        face.smooth = smooth
        for loop in face.loops:
            normal = normals[loop.vert].normalized() if smooth and normals[loop.vert].length > 1e-9 else face.normal
            c = colour(loop.vert.co, normal) if callable(colour) else colour
            loop[p.colour] = (c[0], c[1], c[2], 1.0)
            loop[p.surface] = kind / 8


def rings(p, loops, colour, kind=ROCK, smooth=True, caps=(True, True)):
    """A skin over rings of as many points each, closed at both ends."""
    n = len(loops[0])
    faces = [(i * n + k, i * n + (k + 1) % n, (i + 1) * n + (k + 1) % n, (i + 1) * n + k)
             for i in range(len(loops) - 1) for k in range(n)]
    if caps[0]:
        faces.append(tuple(reversed(range(n))))
    if caps[1]:
        faces.append(tuple(range((len(loops) - 1) * n, len(loops) * n)))
    emit(p, [point for loop in loops for point in loop], faces, colour, kind, smooth)


def sweep(p, path, radii, colour, kind=BARK, sides=7, ribs=0.0, smooth=True):
    """A tube along `path`. `ribs` pushes every other side out and the rest in."""
    path = [Vector(point) for point in path]
    loops, u = [], None
    for i, centre in enumerate(path):
        along = (path[min(i + 1, len(path) - 1)] - path[max(i - 1, 0)]).normalized()
        flat = u - along * u.dot(along) if u is not None else None
        u = flat.normalized() if flat is not None and flat.length > 1e-4 else along.orthogonal().normalized()
        w = along.cross(u)
        loops.append([centre + (u * math.cos(k * TAU / sides) + w * math.sin(k * TAU / sides))
                      * radii[i] * (1 + (ribs if k % 2 else -ribs)) for k in range(sides)])
    rings(p, loops, colour, kind, smooth)


def ball(p, centre, radius, colour, kind=ROCK, rough=0.0, seg=10, ribs=0.0, rows=None):
    """A ball, or an egg with three radii. Small ones are made of less."""
    radius = (radius,) * 3 if isinstance(radius, (int, float)) else radius
    rows = rows or (7 if max(radius) > 0.12 else 3)
    centre, drift = Vector(centre), Vector((R.random() * 50, R.random() * 50, 3))
    loops = []
    for i in range(1, rows + 1):
        a = math.pi * i / (rows + 1)
        loop = []
        for k in range(seg):
            q = Vector((math.sin(a) * math.cos(k * TAU / seg), math.sin(a) * math.sin(k * TAU / seg), -math.cos(a)))
            q *= 1 + (ribs if k % 2 else -ribs)
            q = Vector((q.x * radius[0], q.y * radius[1], q.z * radius[2])) * (1 + rough * noise3.noise(q * 1.6 + drift))
            loop.append(centre + q)
        loops.append(loop)
    rings(p, loops, colour, kind)


def boulder(p, centre, size, colour, snow=None, squash=0.7):
    points = []
    for _ in range(12):
        d = Vector((R.gauss(0, 1), R.gauss(0, 1), R.gauss(0, 1))).normalized() * size * R.uniform(0.8, 1)
        d.z *= squash
        points.append(Vector(centre) + d)
    hull = bmesh.new()
    for point in points:
        hull.verts.new(point)
    bmesh.ops.convex_hull(hull, input=hull.verts)
    number = {v: i for i, v in enumerate(hull.verts)}
    verts = [v.co.copy() for v in hull.verts]
    faces = [tuple(number[v] for v in face.verts) for face in hull.faces]
    hull.free()
    emit(p, verts, faces, lambda q, n: snow if snow and n.z > 0.55 else scaled(colour, 0.8 + 0.25 * max(n.z, 0)),
         ROCK, False)


def box(p, foot, half, height, colour, turn=0.0, tilt=0.0):
    place = Matrix.Translation(foot) @ Matrix.Rotation(turn, 4, 'Z') @ Matrix.Rotation(tilt, 4, 'Y')
    verts = [place @ Vector((x * half[0], y * half[1], z * height))
             for z in (0, 1) for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    emit(p, verts, [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)],
         colour, ROCK, False)


def lit(dark, light, low=-0.3, high=0.9):
    """Darker under, lighter over."""
    return lambda q, n: mix(dark, light, smoothstep(low, high, n.z))


# ---- Plants, each from the foot of its trunk ----

def roots(p, *lengths):
    """The kit's own roots, over the edge toward +X: (length, how far to the side) each."""
    kit.add_tree_roots(p, R, dict(roots=list(lengths)))


def conifer(p, h=2.3, r=0.72, tiers=5, dark=(0.035, 0.11, 0.085), light=(0.12, 0.27, 0.16), snow=0.0, lean=0.0,
            base=0.32):
    """Skirts of needles, one over another; `snow` is how far down each its snow comes."""
    seg = 26

    def bend(z):
        return Vector((lean * (max(z, 0) / h) ** 1.4, 0, z))

    sweep(p, [bend(-0.1), bend(0.4 * h), bend(0.9 * h)], [0.13, 0.085, 0.03], kit.TRUNK, sides=8)
    for k in range(tiers):
        f = k / (tiers - 1)
        rad, z, tall = r * lerp(1, 0.30, f), base + (h - base) * f * 0.80, (h - base) * lerp(0.40, 0.24, f)
        spike = [1 + (0.13 if i % 2 else -0.11) + R.uniform(-0.07, 0.07) for i in range(seg)]
        turn = R.uniform(0, TAU)

        def skirt(i, u, reach, jag, lift):
            a = turn + i * TAU / seg
            z_at = z + tall * (1 - u) ** 1.25 - 0.10 * rad * u * u * (1 if i % 2 else 0.2) * jag + lift
            return bend(z_at) + Vector((math.cos(a) * reach, math.sin(a) * reach, 0))

        def needles(u, lift=0.0):
            return [skirt(i, u, rad * u * lerp(1, spike[i], u), 1, lift) for i in range(seg)]

        rings(p, [needles(0.03), needles(0.35), needles(0.7), needles(1), needles(0.45, -0.02 - tall * 0.38)],
              lit(dark, light, -0.3, 0.85), LEAF)
        if snow:
            cut = [snow * R.uniform(0.70, 1.06) for _ in range(seg)]
            cut = [(cut[i - 1] + cut[i] * 2 + cut[(i + 1) % seg]) / 4 for i in range(seg)]

            def cap(u, lift):
                return [skirt(i, u * cut[i], rad * u * cut[i] * lerp(1, spike[i], u * cut[i]), 1, lift)
                        for i in range(seg)]

            rings(p, [cap(0.03, 0.075), cap(0.45, 0.075), cap(0.85, 0.07), cap(1.0, 0.015), cap(0.97, -0.05)],
                  lit(SNOW_SHADE, SNOW, -0.2, 0.6), POWDER)


def saguaro(p, h=1.7, r=0.17, arms=2, hue=(0.10, 0.26, 0.11)):
    def limb(path, radius):
        end = (path[-1] - path[-2]).normalized()
        path = path + [path[-1] + end * radius * 0.55, path[-1] + end * radius * 0.92]
        sweep(p, path, [radius] * (len(path) - 2) + [radius * 0.80, radius * 0.25],
              lambda q, n: mix(hue, (0.24, 0.42, 0.17), smoothstep(-0.2, 0.9, n.z * 0.6 + 0.4 * math.sin(q.z * 2) + 0.2)),
              BARK, 20, 0.085)
        return path[-1]

    tip = limb([Vector((0.02 * math.sin(i), 0, -0.08 + i * h / 6)) for i in range(7)], r)
    start = R.uniform(0, TAU)
    for k in range(arms):
        a = start + k * TAU / arms + R.uniform(-0.3, 0.3)
        d = Vector((math.cos(a), math.sin(a), 0))
        z, up, o = h * R.uniform(0.34, 0.55), h * R.uniform(0.24, 0.42), r + 0.17
        end = limb([d * r * 0.4 + UP * z, d * (o - 0.10) + UP * (z + 0.01), d * (o - 0.02) + UP * (z + 0.05),
                    d * (o + 0.02) + UP * (z + 0.15), d * (o + 0.03) + UP * (z + 0.15 + up * 0.5),
                    d * (o + 0.03) + UP * (z + 0.15 + up)], r * 0.68)
        ball(p, end, 0.055, (0.85, 0.32, 0.38), LEAF, seg=6)
    for k in range(4):
        ball(p, tip + Vector((0.06 * math.cos(k * 1.6), 0.06 * math.sin(k * 1.6), 0)), 0.05, (0.88, 0.75, 0.55), LEAF, seg=6)


CACTUS = lit((0.10, 0.24, 0.10), (0.30, 0.44, 0.16), -0.2, 0.8)
RED_BLOOM, YELLOW_BLOOM = (0.90, 0.30, 0.28), (0.92, 0.62, 0.12)


def barrel(p, x, y, s, bloom):
    ball(p, (x, y, s * 0.72), (s, s, s * 0.86), CACTUS, BARK, 0, 20, ribs=0.075)
    for k in range(5):
        ball(p, (x + s * 0.28 * math.cos(k * 1.26), y + s * 0.28 * math.sin(k * 1.26), s * 1.55), s * 0.18, bloom, LEAF, seg=6)


def prickly_pear(p, x=0, y=0, s=1.0):
    def pad(foot, d, size, turn):
        centre, side = foot + d * size * 0.85, Vector((math.cos(turn), math.sin(turn), 0))
        side = (side - d * side.dot(d)).normalized()
        face, loops = d.cross(side), []
        for i in range(1, 8):
            a = math.pi * i / 8
            loops.append([centre - d * math.cos(a) * size
                          + (side * math.cos(k * TAU / 12) * 0.74 + face * math.sin(k * TAU / 12) * 0.20) * math.sin(a) * size
                          for k in range(12)])
        rings(p, loops, lit((0.12, 0.27, 0.13), (0.34, 0.48, 0.22), -0.2, 0.8), BARK)
        return centre, side

    for k in range(3):
        a = k * 2.1 + R.uniform(-0.3, 0.3)
        way = Vector((math.cos(a), math.sin(a), 0))
        d, size = (UP + way * 0.35).normalized(), 0.27 * s * R.uniform(0.9, 1.15)
        centre, side = pad(Vector((x, y, 0)) + way * 0.15 * s, d, size, a + 1.5)
        for w in (-1, 1):
            if R.random() < 0.85:
                d2 = (d + side * w * 0.8).normalized()
                upper, _ = pad(centre + d2 * size * 0.55, d2, size * 0.70, a + 1.5 + R.uniform(-0.5, 0.5))
                ball(p, upper + d2 * size * 0.72, 0.05 * s, (0.86, 0.22, 0.30), LEAF, seg=6)


def bare_tree(p, h=1.5, lean=0.2, dark=(0.10, 0.075, 0.06), light=(0.24, 0.18, 0.14), snow=None):
    """A tree without a leaf; with `snow`, what lies along its boughs. Returns the ends of its twigs."""
    ends, bark = [], lit(dark, light, -0.4, 0.8)
    paint = (lambda q, n: mix(bark(q, n), snow, smoothstep(0.30, 0.55, n.z))) if snow else bark
    levels = 4

    def grow(foot, d, length, radius, level):
        points, radii = [foot], [radius]
        for i in range(1, 4):
            d = (d + Vector((R.uniform(-0.28, 0.28), R.uniform(-0.28, 0.28), R.uniform(-0.08, 0.16)))).normalized()
            points.append(points[-1] + d * length / 3)
            radii.append(radius * (1 - 0.13 * i))
        last = level == levels - 1
        if last:
            radii[-1] = radius * 0.2
        sweep(p, points, radii, paint, BARK, 6)
        if last:
            ends.append(points[-1])
            return
        boughs, start = 3 if level == 0 else 2, R.uniform(0, TAU)
        for k in range(boughs):
            a = start + k * TAU / boughs + R.uniform(-0.4, 0.4)
            way = (d * 0.75 + Vector((math.cos(a), math.sin(a), 0)) * 0.85 + UP * 0.25).normalized()
            grow(points[-1] if k < boughs - 1 or level else points[-2], way, length * R.uniform(0.55, 0.78),
                 radii[-1] * 0.80, level + 1)

    grow(Vector((0, 0, -0.08)), Vector((lean, 0, 1)).normalized(), h * 0.5, 0.125, 0)
    return ends


def palm(p, h=1.9, lean=0.35, turn=0.0, at=(0, 0), fronds=9, size=1.0, green=((0.07, 0.22, 0.08), (0.36, 0.50, 0.14))):
    foot, way = Vector((*at, 0)), Vector((math.cos(turn), math.sin(turn), 0))
    points, radii = [], []
    for i in range(17):
        t = i / 16
        points.append(foot + way * lean * t ** 1.7 + UP * (h * t - 0.06))
        radii.append((0.115 * (1 - t) ** 2 + 0.062) * (1.14 if i % 2 else 0.92))
    sweep(p, points, radii, lambda q, n: scaled((0.36, 0.26, 0.17), 0.8 + 0.3 * max(n.z, 0)), BARK, 8)
    top = points[-1]
    for k in range(3):
        ball(p, top + Vector((0.09 * math.cos(k * 2.1), 0.09 * math.sin(k * 2.1), -0.08)), 0.075, (0.20, 0.11, 0.05), BARK, seg=7)
    steps = 12
    for k in range(fronds):
        a = k * TAU / fronds + R.uniform(-0.2, 0.2)
        out = Vector((math.cos(a), math.sin(a), 0))
        side = Vector((-out.y, out.x, 0))
        length, rise = size * R.uniform(0.85, 1.1), R.uniform(0.25, 0.75)
        verts, faces = [], []
        for i in range(steps + 1):
            t = i / steps
            spine = (top + out * length * t * (1 - 0.12 * t)
                     + UP * (rise * length * t * 0.9 - 1.05 * length * t * t * (0.6 + rise * 0.45)))
            w = 0.20 * size * math.sin(math.pi * min(1, 0.10 + t * 0.9)) ** 0.7 * (1.0 if i % 2 else 0.62) + 0.004
            droop = out * 0.05 * (i % 2) - UP * w * 0.55
            verts += [spine - side * w + droop, spine + UP * 0.012, spine + side * w + droop]
        for i in range(steps):
            faces += [(3 * i + q, 3 * i + q + 1, 3 * i + q + 4, 3 * i + q + 3) for q in (0, 1)]
        tone = R.uniform(0.85, 1.12)
        emit(p, verts, faces, lambda q, n: scaled(
            mix(green[0], green[1], smoothstep(-0.45, 0.35, q.z - top.z + 0.15 * abs(n.z))), tone), LEAF)


def strands(p, points, length, colour, width=0.05):
    """Leafy strands hanging from each of `points`: willow, moss, creepers."""
    for point in points:
        long, phase, a = length * R.uniform(0.55, 1.15), R.uniform(0, 9), R.uniform(0, math.pi)
        side, n, z = Vector((math.cos(a), math.sin(a), 0)), 7, point[2]
        sweep(p, [Vector(point) - UP * long * i / n + side * 0.05 * math.sin(i * 0.9 + phase) for i in range(n + 1)],
              [width * (1.25 if i % 2 else 0.8) * (1 - 0.75 * i / n) for i in range(n + 1)],
              lambda q, m: mix(colour[0], colour[1], smoothstep(-0.3, 0.9, m.z * 0.5 + (q.z - z + long) / long * 0.6)), LEAF, 5)


def grass(p, x, y, s, colour=((0.20, 0.26, 0.06), (0.55, 0.56, 0.20)), blades=9, z=0.0):
    for _ in range(blades):
        a = R.uniform(0, TAU)
        d = Vector((math.cos(a), math.sin(a), 0))
        foot, h, w = Vector((x, y, z)) + d * R.uniform(0, 0.13) * s, s * R.uniform(0.28, 0.52), Vector((-d.y, d.x, 0)) * 0.026 * s
        middle, tip = foot + d * h * 0.12 + UP * h * 0.55, foot + d * h * 0.45 + UP * h
        emit(p, [foot - w, foot + w, middle + w * 0.8, tip, middle - w * 0.8], [(0, 1, 2, 4), (4, 2, 3)],
             lambda q, n: mix(colour[0], colour[1], smoothstep(z, z + h, q.z)), LEAF)


def shrub(p, x, y, s, colour, z=0.0, blooms=None, bunches=4):
    for k in range(bunches):
        a, q = k * TAU / bunches + R.uniform(-0.4, 0.4), s * 0.42 if k else 0
        ball(p, (x + q * math.cos(a), y + q * math.sin(a), z + s * 0.30), (s * 0.42, s * 0.42, s * 0.36), lit(*colour), LEAF, 0.35)
    if blooms:
        for _ in range(int(14 * s) + 4):
            a, e, r = R.uniform(0, TAU), R.uniform(0.2, 1.2), s * 0.72
            ball(p, (x + r * math.cos(a) * math.cos(e), y + r * math.sin(a) * math.cos(e), z + s * 0.28 + s * 0.42 * math.sin(e)),
                 0.045, blooms, LEAF, seg=5)


def flowers(p, x, y, z, colours, count=7):
    for _ in range(count):
        foot, h = Vector((x + R.uniform(-0.33, 0.33), y + R.uniform(-0.33, 0.33), z)), R.uniform(0.10, 0.20)
        ball(p, foot + UP * h, (0.062, 0.062, 0.04), R.choice(colours), LEAF, seg=6)
        sweep(p, [foot - UP * 0.02, foot + UP * h], [0.012, 0.010], (0.12, 0.25, 0.07), LEAF, 3)


def mushroom(p, x, y, h, r, cap, z=0.0):
    foot = Vector((x, y, z))
    sweep(p, [foot - UP * 0.05, foot + UP * h * 0.5 + Vector((0.03, 0, 0)), foot + UP * h], [r * 0.26, r * 0.19, r * 0.17],
          (0.62, 0.55, 0.42), BARK, 8)
    profile = ((0.02, 0.50), (0.45, 0.44), (0.80, 0.24), (1, 0), (0.85, -0.05), (0.2, 0.03))
    rings(p, [[foot + Vector((r * a * math.cos(k * TAU / 14), r * a * math.sin(k * TAU / 14), h + r * b)) for k in range(14)]
              for a, b in profile], lambda q, n: cap if n.z > -0.1 else (0.55, 0.46, 0.34), BARK)
    for k in range(6):
        a, f = k * 1.05 + 0.3, 0.35 if k % 2 else 0.66
        ball(p, foot + Vector((r * f * math.cos(a), r * f * math.sin(a), h + r * (0.46 - 0.32 * f * f))), r * 0.10,
             (0.80, 0.74, 0.58), BARK, seg=6)


def crystal(p, x, y, h, r, colour, lean=0.0, turn=0.0, kind=POWDER, z=0.0):
    """A six-sided spike: ice, or volcanic glass."""
    d, foot = Vector((math.cos(turn) * lean, math.sin(turn) * lean, 1)), Vector((x, y, z - 0.08))
    loops = [[foot + d * h * t + Vector((math.cos(k * TAU / 6 + turn), math.sin(k * TAU / 6 + turn), 0)) * r * w for k in range(6)]
             for t, w in ((0, 0.8), (0.72, 1), (1, 0.06))]
    rings(p, loops, lambda q, n: scaled(mix(colour[0], colour[1], smoothstep(z, z + h, q.z)),
                                        0.80 + 0.28 * max(0, n.x * 0.5 + n.z * 0.7 + 0.2)), kind, False)


def pillar(p, x, y, h, r, stone, moss=None, z=0.0, broken=True):
    """A fluted column on its base: with a capital, or broken off short of one."""
    box(p, Vector((x, y, z - 0.05)), (r * 1.45, r * 1.45), 0.17, scaled(stone, 0.9))
    n, foot = 18, Vector((x, y, z))
    loops = [[foot + Vector((math.cos(k * TAU / n), math.sin(k * TAU / n), 0)) * r * w * (1 + (0.05 if k % 2 else -0.05))
              + UP * (t * h + (R.uniform(-0.10, 0.10) if broken and t == 1 else 0)) for k in range(n)]
             for t, w in ((0.05, 1.12), (0.12, 1), (0.5, 0.97), (1, 0.92))]
    rings(p, loops, (lambda q, m: mix(stone, moss, 0.85 * smoothstep(0.3, 0.9, m.z))) if moss else
          (lambda q, m: scaled(stone, 0.9 + 0.12 * max(m.z, 0))), ROCK)
    if not broken:
        box(p, foot + UP * h, (r * 1.4, r * 1.4), 0.13, stone)


def cypress(p, h=2.2, r=0.27, colour=((0.03, 0.10, 0.05), (0.13, 0.25, 0.10))):
    sweep(p, [Vector((0, 0, -0.08)), Vector((0, 0, 0.4))], [0.09, 0.07], kit.TRUNK, sides=7)
    n, drift, loops = 16, Vector((R.random() * 9, R.random() * 9, 0)), []
    for i in range(13):
        t = i / 12
        w = math.sin(math.pi * min(1, 0.10 + t * 0.90)) ** 0.62 * (1 - 0.50 * t) + 0.01
        loop = []
        for k in range(n):
            way = Vector((math.cos(k * TAU / n), math.sin(k * TAU / n), 0))
            loop.append(way * r * 1.25 * w * (1 + 0.22 * noise3.noise(way * 1.7 + UP * t * 7 + drift)) + UP * (0.18 + t * h))
        loops.append(loop)
    rings(p, loops, lambda q, m: mix(colour[0], colour[1], smoothstep(-0.5, 0.9, m.z + 0.35 * noise3.noise(q * 4))), LEAF)


class Broadleaf:
    """The kit's own broadleaf tree in other colours, with `hang` to hang something from its canopy."""

    def __init__(self, slot, leaves, hang=None, **style):
        _, usual, _, self.seed = kit.TREES[slot - 1]
        self.style, self.leaves, self.hang = dict(usual, **style), leaves, hang

    def build(self, name):
        tree = kit_build_tree(name, self.style, self.leaves, self.seed)
        if not self.hang:
            return tree
        under = [v.co.copy() for v in tree.data.vertices
                 if v.co.z > self.style['trunk'] * 0.8 and v.co.xy.length > self.style['spread'] * 0.45 and v.normal.z < 0.1]
        painter = kit.Painter()
        self.hang(painter, R.sample(under, min(44, len(under))))
        hung = painter.to_object(name + '_hung', kit.assets_collection, None)
        for obj in kit.scene.objects:
            obj.select_set(obj in (tree, hung))
        bpy.context.view_layer.objects.active = tree
        bpy.ops.object.join()
        return tree


# ---- Details over the islands' bodies ----

def pond_columns(island):
    return {key for key, _ in island.ponds}


def spot(column, fx=0.0, fy=0.0):
    """A point on a column's top, from -1 to 1 across it each way."""
    x, y = (column['centre'][i] + f * column['box'][2] / 2 for i, f in enumerate((fx, fy)))
    return Vector((x, y, top_at(column, x, y)))


def walls(island, least=1.0):
    """Every bare stretch of wall at least that high: its column, its two upper corners on the
    ground plane, the way out of it, and the heights of its top and its foot."""
    for column in island.columns.values():
        points = column['points']
        for i, a in enumerate(points):
            b, beside = points[(i + 1) % len(points)], island.cells.get(column['labels'][i])
            top, low = min(top_at(column, *a), top_at(column, *b)), column['bottom']
            if beside is not None:
                low = max(top_at(beside, *a), top_at(beside, *b), low)
            if top - low > least:
                yield (column, Vector((*a, 0)), Vector((*b, 0)), Vector((b[1] - a[1], a[0] - b[0], 0)).normalized(), top, low)


def blanket(p, island, thick, over, colour, kind=POWDER, wave=0.10, only=lambda column: True):
    """A soft layer over the tops and a little down their sides: snow, sand, deep moss.
    Where a pond may lie stays bare."""
    ponds, n = pond_columns(island), 24
    for column in island.columns.values():
        if column['key'] in ponds or not only(column):
            continue
        half, (cx, cy), phase = column['box'][2] / 2, column['centre'], R.uniform(0, 9)
        # Round a square with worn corners.
        ways = [(math.cos(k * TAU / n), math.sin(k * TAU / n)) for k in range(n)]
        ways = [(x / (abs(x) ** 7 + abs(y) ** 7) ** (1 / 7), y / (abs(x) ** 7 + abs(y) ** 7) ** (1 / 7)) for x, y in ways]

        def ring(grow, lift, hang=0.0):
            return [Vector((cx + x * (half + grow), cy + y * (half + grow), top_at(column, cx + x * half, cy + y * half) + lift
                            - hang * (0.5 + 0.5 * math.sin(k * 1.35 + phase)) * R.uniform(0.6, 1))) for k, (x, y) in enumerate(ways)]

        tone = lerp(0.95, 1.03, column['tone'] - 0.4)
        rings(p, [ring(over - 0.03, -0.13, wave * 1.6), ring(over, -0.05, wave * 0.5), ring(over * 0.8, thick * 0.45),
                  ring(-0.07, thick * 0.92), ring(-half * 0.55, thick * 1.12)],
              lambda q, m: scaled(mix(scaled(colour, 0.74), colour, smoothstep(-0.1, 0.75, m.z)), tone), kind, caps=(False, True))


def icicles(p, island, share, longest, colour=((0.42, 0.62, 0.86), (0.78, 0.90, 0.98))):
    for _, a, b, out, top, low in walls(island):
        if R.random() > share:
            continue
        for _ in range(R.randint(2, 5)):
            q = a.lerp(b, R.uniform(0.06, 0.94)) + out * 0.05
            long = min(R.uniform(0.18, 1) ** 1.7 * longest + 0.14, (top - low) * 0.7)
            r = 0.035 + long * 0.055
            sweep(p, [q - out * 0.12 + UP * (top + 0.02), q - out * 0.03 + UP * (top - 0.02), q + UP * (top - 0.12),
                      q + UP * (top - 0.12 - long * 0.5), q + UP * (top - 0.12 - long)], [0.004, r * 0.7, r, r * 0.6, 0.004],
                  lambda s, n: mix(colour[0], colour[1], smoothstep(top - long, top, s.z)), POWDER, 5)


def scatter(p, island, share, make, everywhere=False, salt=1):
    """Calls make(p, where, column) on that share of the tops: the lower ones, unless `everywhere`."""
    ponds, own = pond_columns(island), random.Random(island.seed * 31 + salt)
    for column in island.columns.values():
        if column['key'] in ponds or (not everywhere and column['level'] > island.peak * 0.6) or own.random() > share:
            continue
        make(p, spot(column, own.uniform(-0.5, 0.5), own.uniform(-0.5, 0.5)), column)


def vines(p, island, share, colour, longest=3.0, bloom=None):
    for _, a, b, out, top, low in walls(island, 1.4):
        if R.random() > share:
            continue
        along = (b - a).normalized()
        for _ in range(R.randint(1, 2)):
            q, phase = a.lerp(b, R.uniform(0.1, 0.9)) + out * 0.05, R.uniform(0, 9)
            long = min(R.uniform(0.6, longest), (top - low) * 0.85)
            n = max(4, int(long / 0.27))
            path = [q - out * 0.25 + UP * (top + 0.05), q + UP * (top + 0.03)]
            path += [q + along * 0.07 * math.sin(i * 0.8 + phase) + UP * (top - long * i / n) for i in range(1, n + 1)]
            sweep(p, path, [0.03] * 2 + [0.026] * n, colour[0], LEAF, 3)
            for i, point in enumerate(path[1:]):
                w = 0.17 * (1 - 0.55 * i / n) * R.uniform(0.6, 1.25)
                ball(p, point + along * R.uniform(-0.06, 0.06) + out * 0.02, (w, w, w * 0.75),
                     bloom if bloom and R.random() < 0.05 else mix(colour[0], colour[1], R.random()), LEAF, 0.2, 6, rows=3)


def cracks(p, island, share, colour):
    """Glowing seams that wander down the walls."""
    for _, a, b, out, top, low in walls(island, 2.0):
        if R.random() > share:
            continue
        side, x, z, w, verts = b - a, R.uniform(0.25, 0.75), top - R.uniform(0.05, 0.9), R.uniform(0.05, 0.09), []
        while z > low + 0.3 and len(verts) < 26:
            f = 1 - len(verts) / 30
            verts += [a + side * (x + s * w * f) + out * 0.012 + UP * z for s in (-1, 1)]
            x = min(0.9, max(0.1, x + R.uniform(-0.16, 0.16)))
            z -= R.uniform(0.18, 0.42)
        n = len(verts) // 2
        if n > 2:
            emit(p, verts, [(2 * i, 2 * i + 1, 2 * i + 3, 2 * i + 2) for i in range(n - 1)],
                 lambda q, m: mix(colour[0], colour[1], smoothstep(low, top, q.z)), GLOW, False)


def lava_runs(p, island, share, colour):
    """Molten rock that wells up on a top, runs over an edge of it and gathers on the terrace below.
    It is what makes an island read as volcanic from above, where its walls hardly show."""
    ponds = pond_columns(island)
    for column, a, b, out, top, low in walls(island, 0.35):
        if column['key'] in ponds or R.random() > share:
            continue
        along, half = (b - a).normalized(), column['box'][2] / 2
        w, x, bend = R.uniform(0.11, 0.18) * island.cell, R.uniform(0.35, 0.65), R.uniform(-0.25, 0.25) * half
        edge = a.lerp(b, x)
        foot = max(low + 0.02, top - R.uniform(2.5, 5.0))
        steps = 6
        path = []       # (point, half its width)
        for i in range(steps + 1):
            t = i / steps
            q = edge - out * half * 1.25 * (1 - t) + along * bend * math.sin(t * math.pi)
            path.append((Vector((q.x, q.y, top_at(column, q.x, q.y) + 0.035)), w * (1.5 - 0.5 * t)))
        path.append((edge + out * 0.035 + UP * (top - 0.10), w))
        for i in range(1, 5):
            t = i / 4
            path.append((edge + out * 0.03 + along * 0.06 * math.sin(i * 1.9 + x * 9) + UP * lerp(top - 0.10, foot, t), w * (1 - 0.35 * t)))
        verts = [q + along * s * half_width for q, half_width in path for s in (-1, 0, 1)]
        faces = [(3 * i + s, 3 * i + s + 1, 3 * i + s + 4, 3 * i + s + 3) for i in range(len(path) - 1) for s in (0, 1)]
        emit(p, verts, faces, lambda q, m: mix(colour[0], colour[1], smoothstep(foot - 0.5, top, q.z)), GLOW, False)
        ball(p, path[0][0], (w * 2.4, w * 2.0, 0.05), colour[1], GLOW, 0.3, 10)
        if foot < low + 0.1:        # it reached the terrace: a pool of it there
            ball(p, edge + out * w * 1.6 + UP * (low + 0.02), (w * 2.6, w * 2.2, 0.05), colour[1], GLOW, 0.3, 10)


def strata(bands, period=0.62):
    """The kit's walls in level bands of colour, the same all round an island: sandstone."""
    levels = [-24.0]
    while levels[-1] < 14:
        levels.append(levels[-1] + period * R.choice((0.35, 0.7, 1.0, 1.7)))
    shade = [bands[(k * 3 + R.randint(0, 1)) % len(bands)] for k in range(len(levels))]

    def piece(painter, island, column, a, b, za, zb, wa, wb):
        if za - wa < 1e-3 and zb - wb < 1e-3:
            return
        middle = (za + zb + wa + wb) / 4
        colour = shade[sum(z < middle for z in levels)]
        tone = lerp(0.52, 1.04, smoothstep(-island.keel_depth * 0.8, 1.5, middle)) * column['tone']
        over, under = scaled(colour, tone * 1.04), scaled(colour, tone * 0.9)
        painter.face([(*a, za), (*a, wa), (*b, wb), (*b, zb)], [over, under, under, over])

    def side(painter, island, column, a, b, top_a, top_b, low_a, low_b, band):
        za, zb = top_a, top_b
        for z in reversed([z for z in levels if min(low_a, low_b) < z < max(top_a, top_b)]):
            na, nb = max(min(z, za), low_a), max(min(z, zb), low_b)
            piece(painter, island, column, a, b, za, zb, na, nb)
            za, zb = na, nb
        piece(painter, island, column, a, b, za, zb, low_a, low_b)

    return side


# ---- Ponds nothing flows from ----

def frozen_over(p):
    """Over the kit's pond: pale cracks in the ice, the fall frozen where it hung, and snow on the kerb."""
    for _ in range(5):
        a, x, y = R.uniform(0, TAU), R.uniform(-0.35, 0.3), R.uniform(-0.3, 0.3)
        d = Vector((math.cos(a), math.sin(a), 0))
        s, c = Vector((-d.y, d.x, 0)) * 0.012, Vector((x, y, kit.POND_WATER + 0.004))
        m = c + d * 0.2 + s * 5
        emit(p, [c - s, c + s, m + s, m + d * 0.2, m - s], [(0, 1, 2, 4), (4, 2, 3)], (0.92, 0.97, 1), POWDER, False)
    for k in range(9):
        y, long = -0.24 + k * 0.06, R.uniform(1.2, 3.6) * (1 - abs(k - 4) * 0.13)
        r, x = R.uniform(0.06, 0.10), 1.03 + R.uniform(0, 0.05)
        sweep(p, [Vector((x - 0.05, y, 0.08)), Vector((x + 0.03, y, -0.06)), Vector((x + 0.03, y, -long * 0.35)),
                  Vector((x + 0.02, y + 0.02, -long * 0.7)), Vector((x, y, -long))], [r * 0.8, r, r * 1.05, r * 0.6, 0.005],
              lambda q, n: mix((0.40, 0.62, 0.86), (0.84, 0.94, 1), smoothstep(-long, 0, q.z) * (0.6 + 0.4 * abs(n.y))), POWDER, 6)
    for x, y, s in ((-0.62, -0.62, 0.20), (0.55, 0.72, 0.17), (-0.7, 0.62, 0.15), (0.45, -0.70, 0.14)):
        ball(p, (x, y, 0.08), (s * 1.3, s, s * 0.6), SNOW, POWDER, 0.2)


def dry_basin(p):
    """Instead of the kit's pond: boulders, and the ribs of something large that came here to drink."""
    bone = (0.78, 0.72, 0.58)
    for x, y, s in ((-0.45, 0.3, 0.30), (-0.1, 0.45, 0.20), (-0.55, -0.12, 0.18), (0.45, -0.4, 0.15)):
        boulder(p, (x, y, s * 0.35), s, kit.ROCK_HIGH)
    for k in range(5):
        x, h = -0.30 + k * 0.17, 0.36 - abs(k - 1.6) * 0.05
        for w in (-1, 1):
            sweep(p, [Vector((x, -0.30 + w * 0.05, 0.02)), Vector((x, -0.30 + w * 0.24, h * 0.55)), Vector((x + 0.02, -0.30 + w * 0.17, h)),
                      Vector((x + 0.03, -0.30 + w * 0.06, h * 1.06))], [0.03, 0.028, 0.02, 0.006], bone, BARK, 5)
    sweep(p, [Vector((-0.42, -0.30, 0.04)), Vector((0.55, -0.30, 0.04))], [0.035, 0.02], scaled(bone, 0.92), BARK, 5)
    grass(p, 0.55, 0.3, 0.7, ((0.36, 0.26, 0.08), (0.70, 0.54, 0.22)))


# ---- The biomes. Each sets the palette and returns its look:
#   plants      what stands in each of the six tree slots
#   dress       what is laid over an island's body
#   pond_over   what is added to the kit's pond, or pond_instead of it
#   light       the preview's sky and sun, and how bright the sky is ----

def look(plants, dress, light, pond_over=None, pond_instead=None):
    assert set(plants) == {1, 2, 3, 4, 5, 6}
    return SimpleNamespace(plants=plants, dress=dress, light=light, pond_over=pond_over, pond_instead=pond_instead)


def snow():
    palette(STONE=SNOW, MOSS=SNOW, GOLD=SNOW, ROCK_HIGH=(0.40, 0.43, 0.50), ROCK_LOW=(0.20, 0.23, 0.34),
            UNDERSIDE=(0.17, 0.19, 0.28), TRUNK=(0.20, 0.14, 0.11), WATER_DEEP=(0.42, 0.66, 0.84),
            WATER_SHALLOW=(0.62, 0.82, 0.93), WATER_FOAM=(0.86, 0.95, 1), KIND_WATER=POWDER)

    def dress(p, island):
        blanket(p, island, 0.17, 0.07, SNOW)
        icicles(p, island, 0.55, 0.9)
        scatter(p, island, 0.30, lambda p, q, c: boulder(p, q + UP * 0.15, R.uniform(0.16, 0.30), kit.ROCK_HIGH, snow=SNOW))

    def pine(h, r, tiers, cover, *hanging, lean=0.0):
        return lambda p: (conifer(p, h, r, tiers, snow=cover, lean=lean), roots(p, *hanging))

    return look({
        1: pine(2.2, 0.72, 5, 0.66, (1.6, 0)),
        2: pine(1.7, 0.78, 4, 0.70, (1.1, 0.1)),
        3: pine(2.9, 0.74, 6, 0.63, (2.2, 0), (1, -0.12)),
        4: pine(1.9, 0.66, 5, 0.66, (2.0, 0), (1.2, 0.13), lean=0.35),
        5: lambda p: conifer(p, 1.0, 0.5, 3, snow=0.85, base=0.15),
        6: lambda p: bare_tree(p, 1.9, 0.1, snow=SNOW),
    }, dress, ((0.50, 0.60, 0.80), (1, 0.86, 0.78), 0.75), pond_over=frozen_over)


def frozen():
    ice, frost = ((0.16, 0.40, 0.70), (0.72, 0.92, 1.0)), (0.92, 0.97, 1)
    palette(STONE=(0.66, 0.80, 0.92), MOSS=SNOW, GOLD=SNOW, ROCK_HIGH=(0.44, 0.60, 0.76), ROCK_LOW=(0.13, 0.27, 0.52),
            UNDERSIDE=(0.10, 0.22, 0.45), WATER_DEEP=(0.16, 0.44, 0.72), WATER_SHALLOW=(0.46, 0.76, 0.92),
            WATER_FOAM=(0.86, 0.95, 1), KIND_WATER=POWDER, KIND_STONE_TOP=POWDER)

    def shards(p, q, column):
        for k in range(3):
            crystal(p, q.x + 0.12 * k, q.y + 0.1 * (k % 2), R.uniform(0.3, 0.7), 0.09, ice, 0.3, k * 2.2, z=q.z)

    def dress(p, island):
        blanket(p, island, 0.11, 0.04, SNOW, only=lambda column: column['mossy'])
        icicles(p, island, 0.9, 2.2, ice)
        scatter(p, island, 0.22, shards, everywhere=True)

    def cluster(count, h, r):
        def grow(p):
            crystal(p, 0.02, 0, h, r, ice)
            for k in range(1, count):
                crystal(p, 0.02 + 0.16 * math.cos(k * 2.4), 0.16 * math.sin(k * 2.4), h * R.uniform(0.35, 0.7), r * 0.72, ice,
                        R.uniform(0.3, 0.75), k * 2.4)
        return grow

    def rimed(h, lean):
        return lambda p: bare_tree(p, h, lean, (0.28, 0.42, 0.60), (0.62, 0.80, 0.95), snow=frost)

    return look({
        1: cluster(6, 1.6, 0.20), 2: cluster(8, 1.1, 0.20), 3: rimed(1.9, 0.1),
        4: rimed(1.6, 0.5), 5: cluster(5, 2.3, 0.22), 6: cluster(4, 0.7, 0.15),
    }, dress, ((0.38, 0.42, 0.68), (1, 0.74, 0.78), 0.75), pond_over=frozen_over)


DRY_GRASS = ((0.34, 0.24, 0.08), (0.74, 0.58, 0.26))


def sand_country(sand, bands, rock_high, rock_low, underside, plants, light):
    """What the desert and the canyon have in common."""
    palette(STONE=sand, MOSS=sand, GOLD=sand, KIND_STONE_TOP=POWDER, KIND_GRASS_TOP=POWDER, ROCK_HIGH=rock_high,
            ROCK_LOW=rock_low, UNDERSIDE=underside, LOOSE_ROCK=(rock_high, mix(rock_high, rock_low, 0.55)), add_side=strata(bands))

    def dress(p, island):
        blanket(p, island, 0.10, 0.015, sand, wave=0.03)
        scatter(p, island, 0.26, lambda p, q, c: grass(p, q.x, q.y, 0.75, DRY_GRASS, z=q.z + 0.08))
        scatter(p, island, 0.22, lambda p, q, c: boulder(p, q + UP * 0.12, R.uniform(0.14, 0.28), rock_high), salt=2)
        scatter(p, island, 0.10, lambda p, q, c: ball(p, q + UP * 0.22, (0.16, 0.16, 0.14), CACTUS, BARK, 0, 20, ribs=0.07), salt=5)

    return look(plants, dress, light, pond_instead=dry_basin)


def barrels(p):
    barrel(p, 0, 0, 0.27, RED_BLOOM)
    barrel(p, 0.30, 0.22, 0.17, YELLOW_BLOOM)
    barrel(p, -0.12, 0.36, 0.14, RED_BLOOM)


def desert():
    rock = (0.66, 0.44, 0.26)
    return sand_country(
        (0.74, 0.50, 0.25),
        [(0.70, 0.48, 0.28), (0.62, 0.38, 0.21), (0.78, 0.60, 0.38), (0.66, 0.43, 0.25), (0.55, 0.32, 0.19), (0.84, 0.70, 0.48)],
        rock, (0.40, 0.25, 0.20), (0.30, 0.20, 0.17), {
            1: lambda p: saguaro(p, 1.8, 0.22, 3),
            2: lambda p: prickly_pear(p, 0, 0, 1.6),
            3: lambda p: (saguaro(p, 2.3, 0.23, 3), barrel(p, 0.36, 0.26, 0.20, RED_BLOOM)),
            4: lambda p: (prickly_pear(p, 0.05, 0, 1.3), barrel(p, -0.25, 0.32, 0.22, YELLOW_BLOOM)),
            5: barrels,
            6: lambda p: (grass(p, 0, 0, 1.6, DRY_GRASS, 18), boulder(p, (0.25, -0.2, 0.1), 0.2, rock)),
        }, ((0.62, 0.58, 0.56), (1, 0.82, 0.58), 0.75))


def canyon():
    rock = (0.55, 0.22, 0.11)
    return sand_country(
        (0.74, 0.40, 0.20),
        [(0.62, 0.24, 0.12), (0.50, 0.17, 0.09), (0.74, 0.40, 0.22), (0.58, 0.21, 0.11), (0.42, 0.14, 0.09), (0.84, 0.58, 0.38)],
        rock, (0.30, 0.11, 0.09), (0.24, 0.10, 0.08), {
            1: lambda p: bare_tree(p, 1.7, 0.2, (0.26, 0.17, 0.11), (0.52, 0.38, 0.26)),
            # A hoodoo: a broad stone left standing on a worn neck.
            2: lambda p: (boulder(p, (0, 0, 0.16), 0.30, rock), boulder(p, (0.02, 0, 0.50), 0.24, (0.74, 0.40, 0.22)),
                          boulder(p, (0, 0.02, 0.80), 0.34, rock, squash=0.45)),
            3: lambda p: (saguaro(p, 2.3, 0.23, 3), barrel(p, 0.36, 0.26, 0.20, RED_BLOOM)),
            4: lambda p: saguaro(p, 1.7, 0.22, 2),
            5: barrels,
            6: lambda p: (grass(p, 0, 0, 1.6, DRY_GRASS, 18), boulder(p, (0.25, -0.2, 0.1), 0.2, rock)),
        }, ((0.66, 0.40, 0.32), (1, 0.66, 0.42), 0.75))


def volcanic():
    # The game draws GLOW far brighter than its paint, and brighter red than green: keep the paint red.
    hot = ((0.80, 0.07, 0.010), (1.0, 0.24, 0.022))
    ash, rock = (0.115, 0.105, 0.11), (0.135, 0.12, 0.13)
    palette(STONE=(0.19, 0.17, 0.18), MOSS=ash, GOLD=ash, KIND_GRASS_TOP=STONE_TOP, ROCK_HIGH=rock, ROCK_LOW=(0.07, 0.055, 0.065),
            UNDERSIDE=(0.60, 0.10, 0.02), TRUNK=(0.06, 0.05, 0.05), LOOSE_ROCK=(rock, (0.10, 0.085, 0.095)),
            WATER_DEEP=(1, 0.30, 0.03), WATER_SHALLOW=(0.80, 0.11, 0.012), WATER_FOAM=(1, 0.42, 0.07), KIND_WATER=GLOW)

    def shard(p, x, y, h, r, lean, turn, z=0.0):
        crystal(p, x, y, h, r, ((0.05, 0.04, 0.06), (0.17, 0.15, 0.19)), lean, turn, ROCK, z)

    def shards(p, q, column):
        for k in range(3):
            shard(p, q.x + 0.13 * k, q.y + 0.1 * (k % 2), R.uniform(0.25, 0.6), 0.09, 0.35, k * 2.3, q.z)

    def vent(p, x=0.0, y=0.0, s=1.0, z=0.0):
        """A small cone with molten rock in its mouth and down its sides."""
        foot = Vector((x, y, z))
        profile = ((0.52, -0.05), (0.36, 0.28), (0.22, 0.60), (0.15, 0.62), (0.12, 0.50))
        rings(p, [[foot + Vector((math.cos(k * TAU / 12), math.sin(k * TAU / 12), 0)) * s * r * (1 + 0.1 * math.sin(k * 2.3)) + UP * h * s
                   for k in range(12)] for r, h in profile], lambda q, n: scaled(rock, 0.8 + 0.4 * max(n.z, 0)), ROCK, False, (True, False))
        ball(p, foot + UP * 0.58 * s, (0.17 * s, 0.17 * s, 0.06 * s), hot[1], GLOW, seg=8)
        for k in range(3):
            a = k * 2.2 + 0.4
            way = Vector((math.cos(a), math.sin(a), 0))
            sweep(p, [foot + way * s * r + UP * h * s for r, h in ((0.14, 0.62), (0.25, 0.59), (0.38, 0.29), (0.53, 0.0))],
                  [0.045 * s, 0.055 * s, 0.05 * s, 0.045 * s], hot[k == 0], GLOW, 5)

    def pool(p, q, column):
        w = column['box'][2]
        for a, b, k in ((0, 0, 1), (1, 0.7, 0.55)):
            ball(p, q + Vector((a * 0.2, b * 0.2, 0)), (0.34 * w * k, 0.28 * w * k, 0.05), hot[1], GLOW, 0.5, 12)

    def dress(p, island):
        cracks(p, island, 0.45, hot)
        lava_runs(p, island, 0.17, hot)
        scatter(p, island, 0.16, pool, salt=9)
        scatter(p, island, 0.30, shards, everywhere=True)
        scatter(p, island, 0.12, lambda p, q, c: vent(p, q.x, q.y, 0.55, q.z), salt=4)

    def charred(h, lean):
        def grow(p):
            bare_tree(p, h, lean, (0.035, 0.03, 0.03), (0.11, 0.095, 0.095))
            roots(p, (1.8, 0), (1, 0.12))
        return grow

    def glass(p):
        shard(p, 0, 0, 1.25, 0.19, 0, 0)
        for k in range(1, 7):
            shard(p, 0.18 * math.cos(k * 2.4), 0.18 * math.sin(k * 2.4), R.uniform(0.4, 0.85), 0.13, 0.5, k * 2.4)

    return look({
        1: charred(1.7, 0.15), 2: glass, 3: charred(2.1, 0.1), 4: charred(1.6, 0.55), 5: vent, 6: lambda p: vent(p, s=1.3),
    }, dress, ((0.30, 0.15, 0.14), (1, 0.56, 0.40), 0.8))


def beach():
    sand, lush, pink = (0.86, 0.75, 0.54), ((0.10, 0.28, 0.09), (0.36, 0.52, 0.16)), (0.90, 0.30, 0.36)
    rock, rock_low = (0.70, 0.62, 0.50), (0.42, 0.40, 0.42)
    palette(STONE=sand, MOSS=sand, GOLD=sand, KIND_STONE_TOP=POWDER, KIND_GRASS_TOP=POWDER, ROCK_HIGH=rock, ROCK_LOW=rock_low,
            UNDERSIDE=(0.34, 0.32, 0.36), LOOSE_ROCK=(rock, mix(rock, rock_low, 0.55)), WATER_DEEP=(0.03, 0.42, 0.52),
            WATER_SHALLOW=(0.22, 0.74, 0.74),
            add_side=strata([(0.74, 0.67, 0.54), (0.68, 0.60, 0.48), (0.80, 0.74, 0.62), (0.62, 0.55, 0.46)], 0.8))

    def shells(p, q, column):
        for _ in range(3):
            ball(p, q + Vector((R.uniform(-0.3, 0.3), R.uniform(-0.3, 0.3), 0.13)), (0.07, 0.055, 0.04),
                 R.choice([(0.90, 0.62, 0.52), (0.92, 0.88, 0.80), (0.85, 0.45, 0.38)]), BARK, seg=7)

    def dress(p, island):
        blanket(p, island, 0.11, 0.02, sand, wave=0.04)
        scatter(p, island, 0.30, lambda p, q, c: grass(p, q.x, q.y, 1.0, ((0.24, 0.34, 0.10), (0.62, 0.66, 0.28)), 11, q.z + 0.08))
        scatter(p, island, 0.22, lambda p, q, c: shrub(p, q.x, q.y, 0.38, lush, q.z + 0.05, pink), salt=3)
        scatter(p, island, 0.30, shells, salt=4)

    return look({
        1: lambda p: palm(p, 1.7, 0.35, 1.0),
        2: lambda p: (palm(p, 1.75, 0.40, 0.3), palm(p, 1.2, 0.40, 3.0, (-0.08, 0.08), 8, 0.85)),
        3: lambda p: palm(p, 2.3, 0.30, 4.0),
        4: lambda p: palm(p, 1.55, 0.95, 0.0),
        5: lambda p: shrub(p, 0, 0, 0.7, lush, 0, pink, 5),
        6: lambda p: (boulder(p, (0, 0, 0.2), 0.38, rock), grass(p, 0.3, 0.2, 1.2)),
    }, dress, ((0.46, 0.66, 0.80), (1, 0.86, 0.70), 0.75))


def bog():
    mud, willow, rock, rock_low = (0.17, 0.20, 0.08), ((0.10, 0.15, 0.05), (0.36, 0.42, 0.15)), (0.24, 0.20, 0.15), (0.11, 0.12, 0.12)
    leaves, scarlet, amber = ((0.06, 0.10, 0.04), (0.15, 0.22, 0.07), (0.30, 0.37, 0.13)), (0.52, 0.11, 0.07), (0.60, 0.34, 0.12)
    palette(STONE=(0.19, 0.16, 0.11), MOSS=mud, GOLD=(0.30, 0.27, 0.08), ROCK_HIGH=rock, ROCK_LOW=rock_low, UNDERSIDE=(0.09, 0.10, 0.10),
            TRUNK=(0.13, 0.10, 0.075), LOOSE_ROCK=(rock, mix(rock, rock_low, 0.55)), WATER_DEEP=(0.045, 0.085, 0.035),
            WATER_SHALLOW=(0.13, 0.19, 0.07), WATER_FOAM=(0.38, 0.44, 0.26))

    def cattails(p, x=0.0, y=0.0, z=0.0):
        for _ in range(4):
            foot, h = Vector((x + R.uniform(-0.2, 0.2), y + R.uniform(-0.2, 0.2), z)), R.uniform(0.55, 0.85)
            sweep(p, [foot, foot + UP * h], [0.014, 0.010], (0.28, 0.34, 0.12), LEAF, 3)
            sweep(p, [foot + UP * h * t for t in (0.72, 0.75, 0.95, 0.98)], [0.01, 0.04, 0.04, 0.01], (0.20, 0.09, 0.04), BARK, 6)
        grass(p, x, y, 1.3, ((0.10, 0.16, 0.05), (0.34, 0.42, 0.16)), 9, z)

    def toadstools(p, q, column):
        for k in range(3):
            mushroom(p, q.x + 0.16 * k, q.y + 0.1 * (k % 2), 0.16 + 0.07 * k, 0.13, scarlet if k % 2 else amber, q.z)

    def dress(p, island):
        vines(p, island, 0.30, ((0.08, 0.13, 0.04), (0.26, 0.33, 0.12)), 1.8)
        scatter(p, island, 0.34, lambda p, q, c: cattails(p, q.x, q.y, q.z))
        scatter(p, island, 0.22, toadstools, salt=3)

    def hang(p, points):
        strands(p, points, 1.25, willow, 0.06)

    def snag(p):
        ends = bare_tree(p, 2.0, 0.15, (0.13, 0.11, 0.09), (0.32, 0.28, 0.22))
        strands(p, ends[::2], 0.6, willow, 0.045)
        roots(p, (2.2, 0), (1.2, -0.12))

    return look({
        1: Broadleaf(1, leaves, hang, trunk=1.0, spread=0.8), 2: Broadleaf(2, leaves, hang, trunk=0.9), 3: snag,
        4: Broadleaf(4, leaves, hang, trunk=0.8),
        5: lambda p: (mushroom(p, 0, 0, 0.85, 0.42, scarlet), mushroom(p, 0.34, 0.22, 0.45, 0.25, amber),
                      mushroom(p, -0.2, 0.34, 0.30, 0.18, scarlet)),
        6: cattails,
    }, dress, ((0.34, 0.42, 0.34), (0.95, 0.88, 0.66), 0.85))


def jungle():
    ruin, mossy, rock, rock_low = (0.44, 0.43, 0.33), (0.12, 0.27, 0.06), (0.34, 0.33, 0.26), (0.13, 0.17, 0.15)
    leaves, creeper = ((0.02, 0.085, 0.04), (0.045, 0.19, 0.065), (0.17, 0.36, 0.09)), ((0.05, 0.17, 0.05), (0.20, 0.42, 0.10))
    floor = (0.13, 0.25, 0.06)
    palette(STONE=(0.38, 0.38, 0.28), MOSS=floor, GOLD=(0.22, 0.32, 0.07), ROCK_HIGH=rock, ROCK_LOW=rock_low, UNDERSIDE=(0.10, 0.13, 0.12),
            LOOSE_ROCK=(rock, mix(rock, rock_low, 0.55)), WATER_DEEP=(0.02, 0.24, 0.24), WATER_SHALLOW=(0.14, 0.52, 0.44))

    def fern(p, x, y, s):
        palm(p, 0.06, 0, 0, (x, y), 9, s, ((0.06, 0.24, 0.06), (0.28, 0.52, 0.12)))

    def hang(p, points):
        strands(p, points[:12], 1.4, creeper, 0.04)

    def ruined_wall(p, q, column):
        """A cut stone, or two, of whatever stood here."""
        turn = R.uniform(0, 0.5)
        box(p, q - UP * 0.05, (0.24, 0.20), 0.34, lambda s, n: mix(ruin, mossy, 0.9 if n.z > 0.5 else 0.15), turn)
        if R.random() < 0.5:
            box(p, q + UP * 0.28, (0.19, 0.17), 0.27, lambda s, n: mix(ruin, mossy, 0.9 if n.z > 0.5 else 0.1), turn + 0.3)

    def dress(p, island):
        blanket(p, island, 0.10, 0.05, floor, GRASS_TOP, 0.20, lambda column: column['mossy'])
        vines(p, island, 0.55, creeper, 3.8, (0.90, 0.28, 0.34))
        scatter(p, island, 0.20, ruined_wall, everywhere=True)
        scatter(p, island, 0.16, lambda p, q, c: pillar(p, q.x, q.y, R.uniform(0.5, 1.3), 0.16, ruin, mossy, q.z), salt=5)
        scatter(p, island, 0.30, lambda p, q, c: shrub(p, q.x, q.y, 0.40, creeper, q.z), salt=6)

    return look({
        1: Broadleaf(1, leaves, hang, trunk=1.3, size=0.56), 2: Broadleaf(2, leaves, hang, trunk=1.2, size=0.52),
        3: lambda p: (palm(p, 1.9, 0.3, 1, (0, 0), 10, 1.1, ((0.03, 0.20, 0.06), (0.24, 0.48, 0.11))), fern(p, 0.2, 0.15, 0.5)),
        4: Broadleaf(4, leaves, hang, size=0.52),
        5: lambda p: (pillar(p, 0, 0, 1.5, 0.21, ruin, mossy), fern(p, 0.32, 0.2, 0.5)),
        6: lambda p: fern(p, 0, 0, 0.9),
    }, dress, ((0.40, 0.56, 0.46), (1, 0.90, 0.68), 0.85))


def highland():
    heather, slate, slate_low = ((0.17, 0.09, 0.17), (0.44, 0.25, 0.42)), (0.33, 0.37, 0.43), (0.15, 0.18, 0.26)
    needles = dict(dark=(0.03, 0.10, 0.055), light=(0.14, 0.29, 0.11))
    palette(STONE=(0.38, 0.42, 0.46), MOSS=(0.19, 0.29, 0.13), GOLD=(0.40, 0.34, 0.14), ROCK_HIGH=slate, ROCK_LOW=slate_low,
            UNDERSIDE=(0.13, 0.15, 0.21), TRUNK=(0.22, 0.15, 0.12), LOOSE_ROCK=(slate, mix(slate, slate_low, 0.55)))

    def standing_stone(p, q, column=None):
        box(p, q - UP * 0.1, (0.16, 0.09), R.uniform(0.5, 0.95), lambda s, n: mix(slate, (0.26, 0.34, 0.15), 0.7 if n.z > 0.5 else 0),
            R.uniform(0, 3), R.uniform(-0.12, 0.12))

    def dress(p, island):
        scatter(p, island, 0.42, lambda p, q, c: shrub(p, q.x, q.y, 0.36, heather, q.z))
        scatter(p, island, 0.22, lambda p, q, c: boulder(p, q + UP * 0.12, R.uniform(0.16, 0.30), slate), salt=2)
        scatter(p, island, 0.14, standing_stone, salt=3)
        scatter(p, island, 0.25, lambda p, q, c: grass(p, q.x, q.y, 0.9, ((0.16, 0.24, 0.08), (0.44, 0.48, 0.20)), z=q.z), salt=4)

    def pine(h, r, tiers, *hanging, lean=0.0):
        return lambda p: (conifer(p, h, r, tiers, lean=lean, **needles), roots(p, *hanging))

    return look({
        1: pine(2.2, 0.68, 5, (2, 0)), 2: pine(1.7, 0.72, 4, (1.4, 0.1)), 3: pine(2.9, 0.70, 6, (2.8, 0), (1.3, -0.12)),
        4: pine(2.0, 0.62, 5, (3, 0), (1.6, 0.13), lean=0.6),
        5: lambda p: shrub(p, 0, 0, 0.8, heather, 0, None, 5),
        6: lambda p: [standing_stone(p, Vector((0.3 * math.cos(k * 1.6), 0.3 * math.sin(k * 1.6), 0))) for k in range(4)],
    }, dress, ((0.46, 0.54, 0.68), (1, 0.84, 0.70), 0.75))


def meadow():
    grass_green, bush, rose = (0.29, 0.46, 0.10), ((0.10, 0.24, 0.06), (0.36, 0.52, 0.14)), (0.94, 0.42, 0.52)
    blossom = ((0.44, 0.14, 0.22), (0.82, 0.40, 0.50), (0.98, 0.72, 0.76))
    petals = [(0.95, 0.82, 0.20), (0.95, 0.92, 0.88), (0.62, 0.36, 0.84), rose]
    palette(MOSS=grass_green, GOLD=(0.40, 0.50, 0.12))

    def on_grass(make):
        return lambda p, q, column: make(p, q) if column['mossy'] else None

    def dress(p, island):
        blanket(p, island, 0.08, 0.04, grass_green, GRASS_TOP, 0.14, lambda column: column['mossy'])
        scatter(p, island, 0.62, on_grass(lambda p, q: flowers(p, q.x, q.y, q.z + 0.06, R.sample(petals, 2), 9)))
        scatter(p, island, 0.18, on_grass(lambda p, q: shrub(p, q.x, q.y, 0.40, bush, q.z + 0.04, R.choice(petals))), salt=3)

    return look({
        1: Broadleaf(1, blossom), 2: Broadleaf(2, kit.LEAF_GREEN), 3: Broadleaf(3, kit.LEAF_GREEN), 4: Broadleaf(4, blossom),
        5: lambda p: shrub(p, 0, 0, 0.55, bush, 0, petals[1], 5), 6: lambda p: shrub(p, 0, 0, 0.7, bush, 0, rose, 5),
    }, dress, ((0.48, 0.60, 0.80), (1, 0.84, 0.68), 0.75))


def autumn():
    red = ((0.26, 0.05, 0.03), (0.62, 0.13, 0.05), (0.86, 0.32, 0.10))
    orange = ((0.34, 0.13, 0.03), (0.76, 0.32, 0.05), (0.95, 0.56, 0.14))
    pumpkin, fallen = (0.82, 0.30, 0.04), [(0.80, 0.28, 0.06), (0.88, 0.52, 0.10), (0.62, 0.14, 0.05)]
    palette(MOSS=(0.44, 0.33, 0.10), GOLD=(0.60, 0.36, 0.09), ROCK_HIGH=(0.42, 0.34, 0.28), ROCK_LOW=(0.22, 0.19, 0.24),
            LOOSE_ROCK=((0.42, 0.34, 0.28), mix((0.42, 0.34, 0.28), (0.22, 0.19, 0.24), 0.55)))

    def litter(p, q, column):
        for _ in range(9):
            s, a = R.uniform(0.05, 0.085), R.uniform(0, 3)
            x = q + Vector((R.uniform(-0.42, 0.42), R.uniform(-0.42, 0.42), 0.02))
            emit(p, [x + Vector((s * math.cos(a + k * TAU / 4) * (1.5 if k % 2 else 0.8), s * math.sin(a + k * TAU / 4) * (1.5 if k % 2 else 0.8),
                                 0.015 * (k % 2))) for k in range(4)], [(0, 1, 2, 3)], R.choice(fallen), LEAF, False)

    def pumpkins(p, q, column=None, s=0.12):
        for k in range(2):
            ball(p, q + Vector((s * (1.7 * k - 0.8), s * 0.8 * k, s * 0.75)), (s, s, s * 0.75), pumpkin, BARK, 0, 12, ribs=0.06, rows=5)

    def dress(p, island):
        scatter(p, island, 0.75, litter)
        scatter(p, island, 0.16, pumpkins, salt=5)
        scatter(p, island, 0.22, lambda p, q, c: grass(p, q.x, q.y, 0.9, ((0.34, 0.24, 0.07), (0.72, 0.54, 0.20)), z=q.z), salt=6)

    return look({
        1: Broadleaf(1, orange), 2: Broadleaf(2, red), 3: Broadleaf(3, kit.LEAF_GOLD), 4: Broadleaf(4, red),
        5: lambda p: pumpkins(p, Vector((0, 0, 0)), s=0.26), 6: lambda p: bare_tree(p, 1.8, 0.1),
    }, dress, ((0.56, 0.54, 0.64), (1, 0.76, 0.54), 0.75))


def marble():
    white, hedge, rose = (0.80, 0.78, 0.73), ((0.05, 0.16, 0.05), (0.20, 0.36, 0.10)), (0.95, 0.60, 0.68)
    lawn, rock, rock_low = (0.24, 0.38, 0.10), (0.74, 0.72, 0.70), (0.40, 0.42, 0.52)
    palette(STONE=(0.84, 0.82, 0.77), MOSS=lawn, GOLD=lawn, ROCK_HIGH=rock, ROCK_LOW=rock_low, UNDERSIDE=(0.34, 0.35, 0.44),
            LOOSE_ROCK=(rock, mix(rock, rock_low, 0.55)), WATER_DEEP=(0.03, 0.32, 0.46), WATER_SHALLOW=(0.24, 0.66, 0.72))

    def topiary(p, q, column):
        box(p, q - UP * 0.05, (0.2, 0.2), 0.26, scaled(white, 0.95))
        ball(p, q + UP * 0.42, 0.25, lit(*hedge), LEAF, 0.06, 12)

    def dress(p, island):
        scatter(p, island, 0.12, lambda p, q, c: pillar(p, q.x, q.y, 1.5, 0.15, white, None, q.z, R.random() < 0.5))
        scatter(p, island, 0.26, topiary, salt=2)
        vines(p, island, 0.22, hedge, 2.0, rose)
        scatter(p, island, 0.25, lambda p, q, c: flowers(p, q.x, q.y, q.z, [rose, (0.95, 0.92, 0.88)], 8) if c['mossy'] else None, salt=6)

    return look({
        1: lambda p: cypress(p, 2.0, 0.28), 2: lambda p: pillar(p, 0, 0, 1.7, 0.19, white, broken=False), 3: lambda p: cypress(p, 2.7, 0.30),
        4: lambda p: cypress(p, 1.6, 0.26), 5: lambda p: (pillar(p, 0, 0, 0.9, 0.19, white), pillar(p, 0.34, 0.3, 0.35, 0.17, white)),
        6: lambda p: shrub(p, 0, 0, 0.7, hedge, 0, rose, 5),
    }, dress, ((0.52, 0.60, 0.76), (1, 0.86, 0.74), 0.75))


BIOMES = dict(meadow=meadow, autumn=autumn, highland=highland, snow=snow, frozen=frozen, desert=desert, canyon=canyon,
              volcanic=volcanic, beach=beach, jungle=jungle, bog=bog, marble=marble)


# ---- Building ----

kit_build_tree, kit_build_pond, kit_build_body = kit.build_tree, kit.build_pond, kit.build_body
kit_to_object = kit.Painter.to_object


def dress_kit(biome):
    """Has the kit build this biome's plants and pond, and lay its details over the bodies."""
    details = []    # what goes over the body or pond being built, until its painter is finished

    def to_object(painter, name, collection, smooth=False):
        if details:
            for face in painter.bm.faces:
                face.smooth = False
            details.pop()(painter)
            smooth = None
        return kit_to_object(painter, name, collection, smooth)

    def build_tree(name, style, leaves, seed):
        plant = biome.plants[int(name[-1])]
        if isinstance(plant, Broadleaf):
            return plant.build(name)
        painter = kit.Painter()
        plant(painter)
        return painter.to_object(name, kit.assets_collection, smooth=None)

    def build_body(island):
        details.append(lambda painter: biome.dress(painter, island))
        return kit_build_body(island)

    def build_pond():
        if biome.pond_instead:
            painter = kit.Painter()
            biome.pond_instead(painter)
            return painter.to_object(kit.POND, kit.assets_collection, smooth=None)
        if biome.pond_over:
            details.append(biome.pond_over)
        return kit_build_pond()

    kit.Painter.to_object = to_object
    kit.build_tree, kit.build_body, kit.build_pond = build_tree, build_body, build_pond


def check_columns(catalog):
    """The game has one catalogue for every biome: nothing it says may differ here."""
    shipped = json.loads((REPO / 'assets/custom/source/background_islands/background_islands.json').read_text(encoding='utf-8'))
    for island, usual in zip(catalog['islands'], shipped['islands'], strict=True):
        for name in ('model', 'rocks', 'far', 'radius', 'peak', 'keelDepth', 'cell', 'anchors', 'ponds'):
            if island[name] != usual[name]:
                raise RuntimeError('%s of %s is not the woodland kit\'s' % (name, island['model']))


def preview(name, biome, catalog):
    """One island close by, wooded and with its pond, under the biome's own light."""
    scene, rng, record = kit.scene, random.Random(5), catalog['islands'][0]
    material = kit.paint_material()
    nodes, links = material.node_tree.nodes, material.node_tree.links
    shader = next(node for node in nodes if node.type == 'BSDF_PRINCIPLED')
    paint = next(node for node in nodes if node.type == 'VERTEX_COLOR')
    surface, glows, strength = nodes.new('ShaderNodeAttribute'), nodes.new('ShaderNodeMath'), nodes.new('ShaderNodeMath')
    surface.attribute_name = 'Surface'
    glows.operation, strength.operation = 'COMPARE', 'MULTIPLY'
    glows.inputs[1].default_value, glows.inputs[2].default_value, strength.inputs[1].default_value = GLOW / 8, 0.03, 2.0
    links.new(surface.outputs['Fac'], glows.inputs[0])
    links.new(glows.outputs[0], strength.inputs[0])
    links.new(strength.outputs[0], shader.inputs['Emission Strength'])
    links.new(paint.outputs['Color'], shader.inputs['Emission Color'])

    for obj in scene.objects:
        obj.hide_render = True
    world = Matrix.Rotation(math.radians(205), 4, 'Z')

    def show(model, local=Matrix()):
        obj = bpy.data.objects.new('Shown', bpy.data.objects[model].data)
        kit.display_collection.objects.link(obj)
        obj.matrix_world = world @ local

    show(record['model'])
    show(record['rocks'])
    number, side = record['ponds'][2]
    pond = record['anchors'][number]
    show(kit.POND, Matrix.Translation(pond[:3]) @ Matrix.Rotation(side * TAU / 4, 4, 'Z') @ Matrix.Scale(pond[3], 4))
    for index, anchor in enumerate(record['anchors']):
        near = max(abs(anchor[0] - pond[0]), abs(anchor[1] - pond[1])) - pond[3] < kit.POND_CLEAR
        if index == number or near or rng.random() > 0.46:
            continue
        leans = anchor[10] and max(anchor[6:10]) > kit.OPEN_DROP and rng.random() < 0.5
        slot, scale = '4' if leans else rng.choice('111222333356'), rng.uniform(1.05, 1.5) * record['cell']
        position, yaw = kit.stand_tree(anchor, scale, record['cell'], rng)
        show('BackgroundTree0' + slot, kit.tree_matrix(dict(position=position, yawDegrees=yaw, scale=scale)))

    sky_colour, sun_colour, fill = biome.light
    sun_data = bpy.data.lights.new('PreviewSun', 'SUN')
    sun_data.energy, sun_data.color, sun_data.angle = 3.6, sun_colour, 0.05
    sun = bpy.data.objects.new('PreviewSun', sun_data)
    kit.display_collection.objects.link(sun)
    sun.rotation_euler = Vector((-0.55, -0.50, 0.72)).to_track_quat('Z', 'Y').to_euler()
    scene.world = bpy.data.worlds.new('PreviewSky')
    scene.world.use_nodes = True
    sky = next(node for node in scene.world.node_tree.nodes if node.type == 'BACKGROUND')
    sky.inputs[0].default_value, sky.inputs[1].default_value = (*sky_colour, 1), fill
    scene.render.engine = 'CYCLES'
    scene.cycles.samples, scene.cycles.use_denoising = 32, True
    scene.render.resolution_x = scene.render.resolution_y = 720
    scene.view_settings.view_transform = 'Standard'
    scene.render.image_settings.file_format, scene.render.image_settings.quality = 'JPEG', 88
    raised, turned, middle = math.radians(42), math.radians(-78), Vector((0, 0, -0.9))
    away = Vector((math.cos(raised) * math.cos(turned), math.cos(raised) * math.sin(turned), math.sin(raised)))
    camera_data = bpy.data.cameras.new('Preview')
    camera_data.lens, camera_data.clip_end = 88, 500
    camera = bpy.data.objects.new('Preview', camera_data)
    kit.display_collection.objects.link(camera)
    camera.location = middle + away * 40
    camera.rotation_euler = (-away).to_track_quat('-Z', 'Y').to_euler()
    scene.camera = camera
    path = OUTPUT / 'source/background_islands/previews/biomes' / (name + '.jpg')
    path.parent.mkdir(parents=True, exist_ok=True)
    scene.render.filepath = str(path)
    bpy.ops.render.render(write_still=True, scene=scene.name)


def build(name):
    R.seed(name)
    biome = BIOMES[name]()
    dress_kit(biome)
    kit.FAR_MOST, kit.FAR_SMOOTH, kit.EXPORT_COLOURS = FAR_MOST, (LEAF, POWDER), 'NONE'
    kit.BIOME = name
    kit.MODELS = OUTPUT / 'models/background_islands' / name
    kit.MODELS.mkdir(parents=True, exist_ok=True)
    kit.write_game_catalog = lambda catalog: None
    skip_previews = os.environ.get('BACKGROUND_ISLANDS_SKIP_PREVIEWS')
    os.environ['BACKGROUND_ISLANDS_SKIP_PREVIEWS'] = '1'    # the kit's own
    with tempfile.TemporaryDirectory() as folder:
        kit.KIT = Path(folder)
        kit.build_everything()
        catalog = json.loads((kit.KIT / 'background_islands.json').read_text(encoding='utf-8'))
    check_columns(catalog)
    triangles = {entry['model']: entry['triangles'] for entry in catalog['trees'] + [catalog['pond']]}
    for island in catalog['islands']:
        triangles.update({island['model']: island['triangles']['body'], island['rocks']: island['triangles']['rocks'],
                          island['far']: island['triangles']['far']})
    report = OUTPUT / 'source/background_islands/biomes' / (name + '.json')
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps({'biome': name, 'triangles': dict(sorted(triangles.items()))}, indent=1) + '\n',
                      encoding='utf-8', newline='\n')
    if not skip_previews:
        preview(name, biome, catalog)
    print('Background islands built:', name)


if __name__ == '__main__':
    asked = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    if len(asked) != 1 or asked[0] not in BIOMES:
        raise SystemExit('Name one biome after --: ' + ' '.join(BIOMES))
    build(asked[0])
