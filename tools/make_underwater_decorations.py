"""Author the underwater decorations in Blender 5.

blender -b --factory-startup -P tools/make_underwater_decorations.py -- [style ...]

Eighteen styles of four pieces each. A piece dresses one whole tile of a lake,
river or sea bed: its origin is the middle of the tile, the bed is Z = 0, and
it stays inside the tile and under .8 high, so that it is still below the
water a tile above. Pieces 1 and 2 of a style fill the tile, 3 leaves a side
of it open, and 4 is a small accent.

Every piece is one mesh of closed islands wearing the shared textures of
tools/paint_underwater_atlas.py. A vertex's V is how much light it should
hold (0 a root or an underside, 1 a tip or a crown) and U runs along the
brushwork of its swatch. Plants carry _WIND, which the game sways.

Writes assets/custom/models/underwater_decorations/*.glb and the editable
assets/custom/source/underwater_decorations.blend. The GLBs name the textures
in assets/custom/pbr/underwater_decorations/ rather than each holding a copy.
"""
import ast
import json
import math
from pathlib import Path
import random
import struct
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector, noise

ROOT = Path(__file__).resolve().parent.parent
MODELS = ROOT / 'assets/custom/models/underwater_decorations'
TEXTURES = ROOT / 'assets/custom/pbr/underwater_decorations'
BLEND = ROOT / 'assets/custom/source/underwater_decorations.blend'
TEXTURE_URI = '../../pbr/underwater_decorations/'
GRID, INSET = 8, .035
TAU = math.tau
V = Vector
UP = V((0, 0, 1))


def swatch_names():
    """The atlas's cells, in the order its painter lists them."""
    tree = ast.parse((ROOT / 'tools/paint_underwater_atlas.py').read_text(encoding='utf-8'))
    for node in tree.body:
        if isinstance(node, ast.Assign) and node.targets[0].id == 'SWATCHES':
            return [key.value for key in node.value.keys]
    raise RuntimeError('SWATCHES not found')


SWATCH = {name: index for index, name in enumerate(swatch_names())}


def clamp(x, low=0.0, high=1.0):
    return max(low, min(high, x))


def step(low, high, x):
    t = clamp((x - low) / (high - low))
    return t * t * (3 - 2 * t)


def wave(x):
    """0 to 1 and back over every whole x: paint that wraps without a seam."""
    return abs((x % 1) * 2 - 1)


def within(x, start=.41, end=.495):
    """Ease what reaches for the next tile back inside this one."""
    over = abs(x) - start
    return x if over <= 0 else math.copysign(start + (end - start) * math.tanh(over / (end - start)), x)


def lumps(p, seed, scale=1.0):
    return noise.noise(V(p) * scale + V((seed * 7.31, seed * 3.17, seed * 5.71)))


def spline(points, count):
    """`count` points evenly spread in parameter along a curve through points."""
    p = [V(q) for q in points]
    p = [p[0] * 2 - p[1]] + p + [p[-1] * 2 - p[-2]]
    out = []
    for k in range(count):
        f = k / (count - 1) * (len(p) - 3)
        i = min(int(f), len(p) - 4)
        t = f - i
        a, b, c, d = p[i:i + 4]
        out.append(.5 * ((b * 2) + (c - a) * t + (a * 2 - b * 5 + c * 4 - d) * t * t
                         + (b * 3 - a - c * 3 + d) * t ** 3))
    return out


def lerp(values, t):
    f = clamp(t) * (len(values) - 1)
    i = min(int(f), len(values) - 2)
    return values[i] + (values[i + 1] - values[i]) * (f - i)


class Piece:
    def __init__(self):
        self.lighter = False
        self.points, self.faces, self.cells, self.uvs = [], [], [], []
        self.winds, self.lifts, self.smooth = [], [], []

    def island(self, points, faces, swatch, us, vs, *, winds=None, lift=0.0, smooth=True):
        base = len(self.points)
        cell = [SWATCH[s] for s in swatch] if isinstance(swatch, list) else [SWATCH[swatch]] * len(faces)
        self.points += [V(p) for p in points]
        self.uvs += [(clamp(u), clamp(v)) for u, v in zip(us, vs)]
        self.winds += winds or [0.0] * len(points)
        self.lifts += [lift] * len(points)
        for face, c in zip(faces, cell):
            for k in range(1, len(face) - 1):   # triangles: tangents need them
                self.faces.append((face[0] + base, face[k] + base, face[k + 1] + base))
                self.cells.append(c)
                self.smooth.append(smooth)

    # ---------------------------------------------------------- shapes ---
    def tube(self, points, radii, swatch, *, sides=8, rings=None, light=(0, 1), top=.30, along=None,
             bump=None, wind=None, lift=0.0, flatten=1.0, close=(True, True)):
        """A round limb along a curve. Its paint runs up it from light[0] to
        light[1]; with `along`, down its length `along` times over instead and
        from its underside to its top, as bark lies on a log."""
        rings = rings or len(points)
        path = spline(points, rings)
        ps, us, vs, ws = [], [], [], []
        side = None
        for i, c in enumerate(path):
            f = i / (rings - 1)
            t = (path[min(i + 1, rings - 1)] - path[max(i - 1, 0)]).normalized()
            side = (t.orthogonal() if side is None else side - t * side.dot(t)).normalized()
            up = t.cross(side)
            for k in range(sides):
                q = k * TAU / sides
                r = lerp(radii, f) * (bump(f, q) if bump else 1)
                n = side * math.cos(q) + up * math.sin(q) * flatten
                ps.append(c + n * r)
                sky = .5 + .5 * n.normalized().z
                if along:
                    us.append(wave(f * along + .07 * math.sin(q)))
                    vs.append(light[0] + (light[1] - light[0]) * (sky * .75 + .25 * wave(q / TAU * 2)))
                else:
                    us.append(wave(q / TAU * 2 + f * .4))
                    vs.append(light[0] + (light[1] - light[0]) * f * (1 - top) + top * sky * light[1])
                ws.append(wind(f) if wind else 0.0)
        faces = [(i * sides + k, i * sides + (k + 1) % sides, (i + 1) * sides + (k + 1) % sides, (i + 1) * sides + k)
                 for i in range(rings - 1) for k in range(sides)]
        for end, ring, out in ((0, 0, -1), (1, rings - 1, 1)):
            c = path[ring]
            t = (path[-1] - path[-2] if end else path[1] - path[0]).normalized() * out
            r = radii[-1 if end else 0]
            ps.append(c + t * r * (.5 if close[end] else -.2))
            us.append(.5)
            vs.append(vs[ring * sides] if not end else max(vs[ring * sides:ring * sides + sides]))
            ws.append(wind(end) if wind else 0.0)
            tip = len(ps) - 1
            for k in range(sides):
                a, b = ring * sides + k, ring * sides + (k + 1) % sides
                faces.append((a, b, tip) if end else (b, a, tip))
        self.island(ps, faces, swatch, us, vs, winds=ws, lift=lift)
        return path

    def turned(self, profile, place, swatch, *, sides=20, bump=None, light=None, wobble=0.0, seed=0, lift=0.0, turns=2, flat=False, cap_light=None):
        """A pot-like form: (radius, height, light) rings from foot to lip and
        on down its inside if it has one. Both ends are closed flat. A `flat`
        form, a pool say, is painted straight across instead of round it."""
        ps, us, vs = [], [], []
        widest = max(p[0] for p in profile) * 1.3
        for i, (r, z, v) in enumerate(profile):
            for k in range(sides):
                q = k * TAU / sides
                m = (bump(i, q) if bump else 1) * (1 + wobble * lumps((math.cos(q), math.sin(q), z * 6), seed, 1.6))
                ps.append(place((math.cos(q) * r * m, math.sin(q) * r * m, z)))
                us.append(.5 + math.cos(q) * r * m / widest * .5 if flat else wave(q / TAU * turns))
                vs.append(v + math.sin(q) * r * m / widest * .22 if flat else v)
        n = len(profile)
        faces = [(i * sides + k, i * sides + (k + 1) % sides, (i + 1) * sides + (k + 1) % sides, (i + 1) * sides + k)
                 for i in range(n - 1) for k in range(sides)]
        for ring, flip in ((0, True), (n - 1, False)):
            ps.append(place((0, 0, profile[ring][1])))
            us.append(.5)
            vs.append(cap_light if ring and cap_light is not None else profile[ring][2])
            for k in range(sides):
                a, b = ring * sides + k, ring * sides + (k + 1) % sides
                faces.append((b, a, len(ps) - 1) if flip else (a, b, len(ps) - 1))
        self.island(ps, faces, swatch, us, vs, lift=lift)

    def rock(self, at, size, swatch, rng, *, detail=3, rough=.22, light=(.12, .95), sink=.25, flat=0.0, lift=.12, seed=None):
        """A water-worn stone: a sphere pushed about by broad soft noise and
        planed a little, sunk into the bed. size is its (x, y, z) radii."""
        seed = rng.uniform(0, 90) if seed is None else seed
        turn = Matrix.Rotation(rng.uniform(0, TAU), 3, 'Z')
        planes = [V((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(.2, .7))).normalized() for _ in range(6)]
        cuts = [rng.uniform(.74, .95) for _ in planes]
        bm = bmesh.new()
        bmesh.ops.create_icosphere(bm, subdivisions=detail, radius=1)
        ps, us, vs = [], [], []
        for vert in bm.verts:
            n = vert.co.normalized()
            r = 1 + rough * lumps(n, seed, 1.3) + rough * .45 * lumps(n, seed + 3, 2.9)
            p = n * r
            for plane, cut in zip(planes, cuts):
                over = p.dot(plane) - cut
                if over > 0:
                    p -= plane * over * .72
            if flat:
                p.z = min(p.z, 1 - flat + (p.z - 1 + flat) * .15)
            q = turn @ V((p.x * size[0], p.y * size[1], 0))
            z = p.z * size[2] + size[2] * (1 - 2 * sink)
            ps.append(V(at) + V((q.x, q.y, max(z, -.008))))
            sky = clamp(.5 + .5 * n.z + .30 * lumps(n, seed + 9, 2.2))
            us.append(wave(math.atan2(n.y, n.x) / TAU * 2 + .15 * n.z))
            vs.append(light[0] + (light[1] - light[0]) * sky)
        faces = [tuple(v.index for v in f.verts) for f in bm.faces]
        bm.free()
        self.island(ps, faces, swatch, us, vs, lift=lift)
        return ps

    def moss(self, at, radius, rng, swatch='moss', *, height=.05, squash=.8, normal=UP, lift=.3):
        """A cushion of moss, ragged at its rim, on whatever is under it."""
        turn = normal.to_track_quat('Z', 'Y').to_matrix() @ Matrix.Rotation(rng.uniform(0, TAU), 3, 'Z')
        seed, sides, rows = rng.uniform(0, 90), 15, ((1, -.35), (.96, .30), (.76, .74), (.42, .97))
        if self.lighter:
            sides = 7 if radius < .05 else 10
            if radius < .05:
                rows = (rows[0], rows[1], rows[3])
        ps, us, vs = [], [], []
        for s, z in rows:
            for k in range(sides):
                q = k * TAU / sides
                c, n = math.cos(q), math.sin(q)
                r = radius * s * (1 + .38 * lumps((c, n, 0), seed, 1.5) + .22 * lumps((c, n, 1), seed, 4))
                ps.append(V(at) + turn @ V((c * r, n * r * squash, height * (z + .2 * lumps((c * s, n * s, 2), seed, 4)))))
                us.append(wave(q / TAU * 2))
                vs.append(.18 + .62 * max(z, 0) + .2 * lumps((c * s, n * s, 3), seed, 3) + .1)
        ps.append(V(at) + turn @ V((0, 0, height)))
        us.append(.5)
        vs.append(.92)
        faces = [tuple(reversed(range(sides)))]
        faces += [(i * sides + k, i * sides + (k + 1) % sides, (i + 1) * sides + (k + 1) % sides, (i + 1) * sides + k)
                  for i in range(len(rows) - 1) for k in range(sides)]
        last = (len(rows) - 1) * sides
        faces += [(last + k, last + (k + 1) % sides, last + sides) for k in range(sides)]
        self.island(ps, faces, swatch, us, vs, lift=lift)

    def blade(self, root, heading, length, width, swatch, *, rise=1.0, droop=.4, twist=0.0, ripple=.0, phase=0.0,
              rows=6, thick=.10, shape=(.5, .95, 1, .8, .1), light=(.05, 1), wind=(0, 1), lift=.35, rng=None, samples=None):
        """A leaf: it leaves its root at slope `rise`, droops with its length,
        and may ripple from side to side. Never flat, so it catches light."""
        ps, us, vs, ws = [], [], [], []
        p, pitch, yaw = V(root), math.atan2(rise, 1), heading
        steps = length / rows
        for i in range(rows + 1):
            t = i / rows
            d = V((math.cos(yaw) * math.cos(pitch), math.sin(yaw) * math.cos(pitch), math.sin(pitch)))
            across = V((-math.sin(yaw), math.cos(yaw), 0))
            roll = twist * t + .5 * ripple * math.sin(t * 9 + phase)
            n = d.cross(across)
            across, n = across * math.cos(roll) + n * math.sin(roll), n * math.cos(roll) - across * math.sin(roll)
            w = width * lerp(shape, t)
            c = p + n * width * ripple * .5 * math.sin(t * 9 + phase)
            for a, b, u, v in ((-1, .35, 0, .10), (0, -thick * 2, .5, 0), (1, .35, 1, .10), (0, -thick * 5, .5, -.18)):
                ps.append(c + across * a * w * .5 - n * b * w * (.5 if a else 1) * (1 if a else -1))
                us.append(.06 + .88 * u)
                vs.append(light[0] + (light[1] - light[0]) * t + v)
                ws.append(clamp(wind[0] + (wind[1] - wind[0]) * t ** 1.4))
            p = p + d * steps
            pitch -= droop * steps / max(length, .001) * (1 + t)
            yaw += .22 * ripple * math.sin(t * 7 + phase)
        if samples:
            # Integrate the full curve first. Keep the original bend, edges,
            # root and sway at each chosen ring and close with a single tip.
            assert samples[0] == 0 and samples[-1] == rows
            tip = (ps[-4] + ps[-2]) * .5
            # At the tile edge within() shortens the last span. Keep the
            # point on a longer chord instead of folding a tiny tip inward.
            if len(samples) == 5 and max(abs(tip.x), abs(tip.y)) > .55:
                samples = samples[:-2] + (rows,)
            for i in samples[:-1]:
                mid = (ps[i * 4] + ps[i * 4 + 2]) * .5
                ps[i * 4 + 1] = mid.lerp(ps[i * 4 + 3], -.45)
                vs[i * 4 + 1] = max(.04, vs[i * 4 + 1])
            take = [i * 4 + j for i in samples[:-1] for j in range(4)]
            ps, us, vs, ws = [[values[k] for k in take] for values in (ps, us, vs, ws)]
            last = len(ps) - 4
            faces = [(3, 2, 1, 0)]
            for j in range(4):
                k = (j + 1) % 4
                faces += [(i + j, i + k, i + 4 + k, i + 4 + j) for i in range(0, last, 4)]
                faces.append((last + j, last + k, len(ps)))
            self.island(ps + [tip], faces, swatch, us + [.5], vs + [light[1]], winds=ws + [wind[1]], lift=lift)
            return p
        faces = [(i * 4 + j, i * 4 + (j + 1) % 4, i * 4 + 4 + (j + 1) % 4, i * 4 + 4 + j) for i in range(rows) for j in range(4)]
        faces += [(3, 2, 1, 0), tuple(rows * 4 + j for j in range(4))]
        self.island(ps, faces, swatch, us, vs, winds=ws, lift=lift)
        return p

    def slab(self, place, size, swatch, rng, *, bevel=.012, light=(.15, .9), grain=0, rough=.0, along=2.0):
        """A hewn block or plank with worn edges, its grain down axis `grain`."""
        bm = bmesh.new()
        bmesh.ops.create_cube(bm, size=1)
        for vert in bm.verts:
            vert.co = V((vert.co.x * size[0], vert.co.y * size[1], vert.co.z * size[2]))
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=1, affect='EDGES')
        longest = max(size)
        cuts = [e for e in bm.edges if abs((e.verts[0].co - e.verts[1].co)[size.index(longest)]) > longest * .5]
        if not self.lighter:
            bmesh.ops.subdivide_edges(bm, edges=cuts, cuts=2, use_grid_fill=True)
        bm.verts.index_update()
        seed = rng.uniform(0, 90)
        ps, us, vs = [], [], []
        other = [a for a in range(3) if a != grain]
        for vert in bm.verts:
            c = vert.co
            wear = V((lumps(c, seed, 7), lumps(c, seed + 1, 7), lumps(c, seed + 2, 7))) * rough
            ps.append(place(c + wear))
            us.append(wave(c[grain] / longest * along + .3 * c[other[0]] / longest + seed))
            vs.append(light[0] + (light[1] - light[0]) * clamp(.5 + c.z / size[2] * .8 + .25 * lumps(c, seed + 5, 6)))
        faces = [tuple(v.index for v in f.verts) for f in bm.faces]
        bm.free()
        self.island(ps, faces, swatch, us, vs)

    def crystal(self, at, radius, height, tilt, turn, swatch, rng):
        """An ice shard: uneven sides, a slanted broken point, sharp edges."""
        place = placed(at[0], at[1], at[2] if len(at) > 2 else 0, tilt, turn)
        n = rng.choice((5, 6, 6, 7))
        qs = [(k + rng.uniform(-.24, .24)) * TAU / n for k in range(n)]
        wide = [rng.uniform(.8, 1.15) for _ in range(n)]
        lean = V((rng.uniform(-.3, .3), rng.uniform(-.3, .3)))
        rows = ((.92, -.04, .08), (1.04, .30, .40), (.90, .66, .66), (.46, .88, .88))
        ring = [[(V((math.cos(q) * radius * w * s + lean.x * radius * z, math.sin(q) * radius * w * s + lean.y * radius * z,
                     height * (z + (rng.uniform(-.05, .05) if 0 < z else 0)))), v) for q, w in zip(qs, wide)] for s, z, v in rows]
        tip = (V((lean.x * radius * 1.6, lean.y * radius * 1.6, height)), 1.0)
        flat = []
        for i in range(3):
            for k in range(n):
                flat.append([ring[i][k], ring[i][(k + 1) % n], ring[i + 1][(k + 1) % n], ring[i + 1][k]])
        flat += [[ring[3][k], ring[3][(k + 1) % n], tip] for k in range(n)]
        flat.append(list(reversed(ring[0])))
        # One closed island per shard, its corners repeated so edges stay crisp.
        ps, us, vs, faces = [], [], [], []
        for j, face in enumerate(flat):
            faces.append(tuple(range(len(ps), len(ps) + len(face))))
            facet = rng.uniform(-.12, .12)
            for i, (p, v) in enumerate(face):
                ps.append(place(p))
                us.append(wave(j * .37 + (i in (1, 2)) * .35))
                vs.append(v + facet)
        self.island(ps, faces, swatch, us, vs, smooth=False)

    def bounds(self):
        return ([min(p[i] for p in self.points) for i in range(3)], [max(p[i] for p in self.points) for i in range(3)])


def placed(x, y, z=0.0, tilt=0.0, turn=0.0, roll=0.0):
    m = (Matrix.Translation((x, y, z)) @ Matrix.Rotation(turn, 4, 'Z') @ Matrix.Rotation(tilt, 4, 'Y')
         @ Matrix.Rotation(roll, 4, 'X'))
    return lambda p: m @ V(p)


def spread(rng, count, reach, gap, *, away=None, tries=900):
    """Loose places on the tile, at least `gap` apart. `away` keeps clear of
    the half of the tile that lies in that direction."""
    out = []
    for i in range(tries):
        p = V((rng.uniform(-reach, reach), rng.uniform(-reach, reach)))
        if away is not None and p.x * math.cos(away) + p.y * math.sin(away) > .04:
            continue
        if all((p - q).length > gap * (1 if i < tries / 2 else .75) for q in out):
            out.append(p)
        if len(out) == count:
            break
    return out


# How full each of a style's four pieces is, and which way 3 lies open.
FULL = (1.0, 1.0, .6, .3)
OPEN = 1.1


def places(rng, v, count, reach, gap):
    if v == 3:
        reach *= .5
    return spread(rng, max(round(count * FULL[v]), 1), reach, gap, away=OPEN if v == 2 else None)


# ------------------------------------------------------------- plants ---
def kelp(b, rng, v):
    for i, at in enumerate(places(rng, v, 11, .36, .15)):
        tall = rng.uniform(.52, .74)
        lean, ph = V((rng.uniform(-.09, .09), rng.uniform(-.09, .09))), rng.uniform(0, TAU)
        swatch = rng.choice(('kelp_olive', 'kelp_olive', 'kelp_gold', 'kelp_green'))
        bend = lambda t: V((at.x + lean.x * t + .025 * math.sin(t * 5 + ph), at.y + lean.y * t + .025 * math.cos(t * 4 + ph), tall * t))
        stem = b.tube([bend(t) for t in (0, .33, .66, .92)], [.014, .011, .009, .005], swatch, sides=5, rings=4 if v < 2 else 6, light=(.1, .7), wind=lambda f: .8 * f ** 1.4)
        for k in range(3):     # the holdfast grips the bed
            q = ph + k * 2.1
            foot = lerp(stem, .035 / (.92 * tall)) if v < 2 else V((at.x, at.y, .035))
            b.tube([foot, V((at.x + math.cos(q) * .03, at.y + math.sin(q) * .03, .015)),
                    V((at.x + math.cos(q) * .06, at.y + math.sin(q) * .06, .001))], [.012, .009, .004], swatch, sides=4, rings=2 if v < 2 else 3, light=(0, .4))
        n = round(tall / .075)
        for k in range(1, n + 1):
            t = .12 + .80 * k / n
            q = ph + k * 2.4 + rng.uniform(-.4, .4)
            root = bend(t)
            w = .8 * t ** 1.4
            tip_wind = min(w + .22, 1)
            size = rng.uniform(.17, .25) * (1.1 - .35 * t)
            rise, droop, phase = rng.uniform(.4, 1.5), rng.uniform(.6, 1.5), rng.uniform(0, 6)
            if v < 2:
                # Keep the tip and a staggered ladder of broad lower fronds.
                if k % 2 != 0 and k != n:
                    continue
                f = t / .92
                root = lerp(stem, f)
                w = lerp([.8 * (j / 3) ** 1.4 for j in range(4)], f)
            b.blade(root, q, size, size * (.51 if v < 2 else .36), swatch, rise=rise, droop=droop, ripple=.22 if v < 2 else .5, phase=phase,
                    rows=4, light=(.18 + .3 * t, .75 + .3 * t), wind=(w, tip_wind), shape=(.25, .9, 1, .75, .06), samples=(0, 1, 3, 4) if v < 2 else None)
            if k % 2 == 0:
                first = len(b.winds) if v < 2 else -42
                b.rock(root + V((math.cos(q) * .014, math.sin(q) * .014, .004)), (.013, .013, .016), 'kelp_bulb', rng, detail=1, sink=.5, rough=0, light=(.3, 1))
                b.winds[first:] = [w] * len(b.winds[first:])
    if v < 2:
        separate_flat_uvs(b)


def ribbon(b, rng, v):
    for at in places(rng, v, 15, .38, .125):
        flow = .5 + .5 * lumps((at.x * 2, at.y * 2, 0), 4)
        swatch = rng.choice(('ribbon_green', 'ribbon_green', 'ribbon_lime', 'ribbon_teal'))
        for k in range(rng.choice((6, 7, 8))):
            q = rng.uniform(0, TAU) if k < 3 else flow + rng.uniform(-1.0, 1.0)
            root = V((at.x + rng.uniform(-.022, .022), at.y + rng.uniform(-.022, .022), -.004))
            length, width, rise, droop = rng.uniform(.30, .56), rng.uniform(.028, .046), rng.uniform(2.6, 6), rng.uniform(.9, 1.7)
            samples = (0, 2, 4, 5, 6) if droop > 1.35 else (0, 2, 4, 6)
            b.blade(root, q, length, width, swatch, rise=rise, droop=droop, twist=rng.uniform(-.8, .8),
                    ripple=.35, phase=rng.uniform(0, 6), rows=6, shape=(.7, 1, 1, .9, .62, .05), light=(0, rng.uniform(.82, 1)),
                    samples=samples if v < 3 else None, lift=.15 if v < 3 else .35, thick=.13 if v < 3 else .10)
    if v < 3:
        separate_flat_uvs(b)


def separate_flat_uvs(b):
    """Give narrow tube caps and flat stone faces enough UV area for tangents."""
    for face in b.faces:
        p, q, r = (V(b.uvs[i]) for i in face)
        if abs((q - p).cross(r - p)) > 1e-6:
            continue
        # Nudge the opposite corner perpendicular to the longest edge, inward
        # so the paint stays in its own swatch.
        edges = [(V(b.uvs[face[k - 2]]) - V(b.uvs[face[k - 1]]), i) for k, i in enumerate(face)]
        edge, tip = max(edges, key=lambda e: e[0].length_squared)
        uv = V(b.uvs[tip])
        delta = V((-edge.y, edge.x)).normalized() * .012
        if delta.dot(uv - V((.5, .5))) > 0:
            delta.negate()
        b.uvs[tip] = tuple(clamp(x) for x in uv + delta)


def milfoil_leaf(b, root, heading, length, t, swatch, wind):
    """A folded blade with a raised midrib, two broad shoulders and a curled tip."""
    outward = V((math.cos(heading), math.sin(heading), 0))
    across = UP.cross(outward)
    slope = .24 + .65 * t
    direction = outward * math.cos(slope) + UP * math.sin(slope)
    sky = direction.cross(across)
    ps, us, vs, ws = [root], [.5], [.08 + .36 * t], [wind]
    for f, width in ((.29, .25), (.67, .33)):
        center = root + (direction * f + sky * (.24 * f * f)) * length
        for x, z, u in ((-1, 0, .05), (0, .42, .5), (1, 0, .95), (0, -.28, .5)):
            ps.append(center + (across * x + sky * z) * (width * length))
            us.append(u)
            vs.append(.12 + .30 * t + .52 * f + .23 * z)
            ws.append(wind + .12 * f)
    ps.append(root + (direction + sky * .27) * length)
    faces = []
    for k in range(4):
        a, c = k + 1, (k + 1) % 4 + 1
        faces.extend(((0, c, a), (a, c, c + 4, a + 4), (a + 4, c + 4, 9)))
    b.island(ps, faces, swatch, us + [.50], vs + [.76 + .24 * t], winds=ws + [wind + .12], lift=.36)


def milfoil(b, rng, v):
    for at in places(rng, v, 9, .35, .185):
        tall = rng.uniform(.30, .60)
        lean, ph = V((rng.uniform(-.13, .13), rng.uniform(-.13, .13))), rng.uniform(0, TAU)
        swatch = rng.choice(('feather_green', 'feather_lime'))
        bend = lambda t: V((at.x + lean.x * t * t + .02 * math.sin(t * 5 + ph), at.y + lean.y * t * t + .02 * math.cos(t * 4 + ph), tall * t))
        stem = b.tube([bend(t) for t in (0, .35, .7, 1)], [.012, .010, .008, .004], 'feather_red', sides=5, light=(.1, .8), wind=lambda f: .7 * f ** 1.5)
        n = round(tall / .058)
        # Sample the same whorls for every density so the roots, sway and
        # heights of later stems stay put when we thin the large patches.
        tiers = max(3, round(tall / .108))
        keep = {round(n * i / tiers) for i in range(1, tiers + 1)}
        for i in range(1, n + 1):
            t = i / n
            size = .135 * (.70 + .7 * t - .95 * t * t) * rng.uniform(.85, 1.15)
            angles = [ph + k * TAU / 7 + i * .37 + rng.uniform(-.12, .12) for k in range(7)]
            if v < 3:
                if i in keep:
                    w = lerp([.7 * (j / 3) ** 1.5 for j in range(4)], t)
                    for k in (0, 2, 4, 5):
                        milfoil_leaf(b, lerp(stem, t), angles[k], size * 1.12, t, swatch, w)
                continue
            w = .7 * t ** 1.5
            for angle in angles:
                b.blade(bend(t), angle, size, size * .27, swatch, rise=.12 + 1.1 * t, droop=-.75, rows=2, thick=.14,
                        shape=(.55, 1, .10), light=(.10 + .45 * t, .72 + .3 * t), wind=(w, min(w + .12, 1)))
    if v < 3:
        separate_flat_uvs(b)


# ------------------------------------------------------- wood and stone ---
def bark_bump(seed):
    return lambda f, q: 1 + .13 * lumps((math.cos(q), math.sin(q), f * 4), seed, 1.7) + .07 * math.sin(q * 7 + 3 * lumps((f * 5, 0, 0), seed))


def broken_end(b, at, out, radius, rng):
    """Pale rings on a log's end, splintered at the rim."""
    out = V(out).normalized()
    turn = out.to_track_quat('Z', 'Y').to_matrix()
    sides, ps, us, vs = 18, [], [], []
    for s, z in ((1.0, -.03), (.97, .010), (.60, .016), (.22, -.012)):
        for k in range(sides):
            q = k * TAU / sides
            r = radius * s
            ps.append(V(at) + turn @ V((math.cos(q) * r, math.sin(q) * r, z + (.018 * math.sin(k * 2.3) + .010 * math.sin(k * 5.1)) * (s > .9))))
            us.append(.5 + math.cos(q) * .5 * min(s, .98))
            vs.append(.5 + math.sin(q) * .5 * min(s, .98))
    ps.append(V(at) + turn @ V((0, 0, -.018)))
    us.append(.5)
    vs.append(.5)
    faces = [tuple(reversed(range(sides)))] + [(i * sides + k, i * sides + (k + 1) % sides, (i + 1) * sides + (k + 1) % sides, (i + 1) * sides + k)
                                               for i in range(3) for k in range(sides)]
    faces += [(3 * sides + k, 3 * sides + (k + 1) % sides, 4 * sides) for k in range(sides)]
    b.island(ps, faces, 'endgrain', us, vs)


def trunk(b, rng, points, radii, swatch='bark', *, moss=4, stubs=1):
    seed = rng.uniform(0, 90)
    path = b.tube(points, radii, swatch, sides=16, rings=15, along=3, bump=bark_bump(seed), light=(.10, .98), close=(False, False))
    broken_end(b, path[0], path[0] - path[1], radii[0] * .90, rng)
    broken_end(b, path[-1], path[-1] - path[-2], radii[-1] * .90, rng)
    for _ in range(moss):
        i = rng.randrange(2, 13)
        r = lerp(radii, i / 14)
        side = V((rng.uniform(-.5, .5), rng.uniform(-.5, .5), 1)).normalized()
        b.moss(path[i] + side * r * .97, rng.uniform(.06, .10), rng, rng.choice(('moss', 'moss_deep')), height=.032, normal=side)
    for _ in range(stubs):
        i = rng.randrange(4, 11)
        r, q = lerp(radii, i / 14), rng.uniform(-.9, .9)
        d = ((path[i + 1] - path[i]).normalized().cross(UP) * math.sin(q) + UP * math.cos(q)).normalized()
        c, along = path[i] + d * r * .7, (path[i + 1] - path[i]).normalized()
        b.tube([c, c + d * .08 + along * .02, c + d * .15 + along * .06], [r * .42, r * .30, r * .17], swatch, sides=9, rings=6, along=1, light=(.2, 1), bump=bark_bump(seed + 5))
    return path


def shelf(b, at, out, size, rng):
    """A bracket fungus standing out of bark."""
    q = math.atan2(out.y, out.x)
    place = placed(at.x, at.y, at.z, 0, q)
    ps, us, vs, n = [], [], [], 11
    for s, z, light in ((.2, -.012, .15), (1, .0, .55), (.96, .013, 1), (.35, .024, .5)):
        for k in range(n):
            a = -1.45 + 2.9 * k / (n - 1)
            r = size * s * (1 + .10 * math.sin(k * 1.9))
            ps.append(place((math.cos(a) * r - .012, math.sin(a) * r, z)))
            us.append(k / (n - 1))
            vs.append(light)
    faces = [(i * n + k, i * n + k + 1, (i + 1) * n + k + 1, (i + 1) * n + k) for i in range(3) for k in range(n - 1)]
    faces += [(3 * n + k, 3 * n + k + 1, k + 1, k) for k in range(n - 1)]
    faces += [tuple(i * n for i in range(4)), tuple(i * n + n - 1 for i in reversed(range(4)))]
    b.island(ps, faces, 'fungus', us, vs)


def scatter(b, rng, count, swatches, size=(.028, .055), *, keep=(), reach=.44, gap=.10):
    """Small stones to seat a piece on the bed, clear of what stands there."""
    put = 0
    for _ in range(300):
        if put == count:
            return
        p = V((rng.uniform(-reach, reach), rng.uniform(-reach, reach)))
        if any((p - V(q[:2])).length < q[2] + gap * .4 for q in keep):
            continue
        s = rng.uniform(*size)
        b.rock((p.x, p.y, 0), (s, s * rng.uniform(.7, 1), s * rng.uniform(.5, .75)), rng.choice(swatches), rng, detail=2, rough=.12)
        keep = (*keep, (p.x, p.y, s))
        put += 1


def log(b, rng, v):
    if v == 0:
        p = trunk(b, rng, [(-.42, -.13, .12), (-.14, -.04, .135), (.14, .02, .13), (.41, .13, .10)], [.128, .135, .125, .102], moss=5, stubs=2)
        for i, s in ((4, .075), (6, .060), (7, .045)):
            shelf(b, p[i] + V((.02, -.115, .005 + .01 * (i % 2))), V((.25, -1, 0)), s, rng)
        scatter(b, rng, 5, ('rock_pale', 'rock_warm'), keep=[(-.3, -.09, .17), (0, 0, .17), (.3, .08, .15)])
    elif v == 1:
        trunk(b, rng, [(-.40, .20, .10), (-.05, .13, .115), (.40, .19, .095)], [.110, .112, .092], 'bark_grey', moss=3, stubs=1)
        trunk(b, rng, [(-.26, -.38, .085), (-.02, -.06, .16), (.16, .36, .27)], [.092, .090, .070], moss=3, stubs=2)
        scatter(b, rng, 4, ('rock_pale', 'rock_warm'), keep=[(-.3, .17, .13), (.1, .1, .2), (-.14, -.2, .14), (.3, .17, .12)])
    elif v == 2:
        trunk(b, rng, [(-.40, -.26, .13), (-.14, -.24, .14), (.12, -.29, .125)], [.140, .138, .120], moss=4, stubs=1)
        for q in range(3):
            b.tube([(-.33 + q * .13, .02 + q * .02, .025), (-.24 + q * .13, .09, .034), (-.10 + q * .13, .13 - q * .06, .02)], [.022, .018, .009],
                   'bark_grey', sides=7, rings=6, along=2, light=(.1, 1))
        scatter(b, rng, 4, ('rock_pale', 'rock_warm'), keep=[(-.3, -.25, .17), (0, -.27, .17), (0, .1, .2)])
    else:
        trunk(b, rng, [(-.17, -.05, .075), (.02, .0, .085), (.20, .09, .07)], [.082, .084, .066], 'bark_grey', moss=2, stubs=1)
        scatter(b, rng, 3, ('rock_pale', 'rock_warm'), keep=[(-.1, -.02, .12), (.1, .04, .12)], reach=.3)


def rooted(b, rng, at, tall, reach, count, *, swatch='bark', girth=.10, away=None, stump=True):
    """The foot of a drowned tree: roots arch out of it and dive again."""
    seed = rng.uniform(0, 90)
    for k in range(count):
        q = k * TAU / count + rng.uniform(-.22, .22)
        if away is not None and math.cos(q - away) > .35:
            continue
        far = reach * rng.uniform(.78, 1.0)
        far = min(far, *((.485 - s * at[i]) / max(s * d, .001) for i, d in enumerate((math.cos(q), math.sin(q))) for s in (1, -1) if s * d > .05))
        sway, knee = rng.uniform(-.10, .10), rng.uniform(.10, .24) * tall / .5
        d, n = V((math.cos(q), math.sin(q), 0)), V((-math.sin(q), math.cos(q), 0))
        c = V((at[0], at[1], 0))
        points = [c + d * girth * .25 + UP * tall * .62, c + d * far * .32 + n * sway * .4 + UP * (knee + .10), c + d * far * .62 + n * sway + UP * knee * .55,
                  c + d * far * .85 + n * sway * .7 + UP * .035, c + d * far + n * sway * .2 - UP * .006]
        b.tube(points, [girth * .52, girth * .42, girth * .33, girth * .22, girth * .08], swatch if k % 3 else 'bark_grey', sides=9, rings=11, along=2, light=(.10, 1), bump=bark_bump(seed + k))
        if k % 2 == 0:
            i = points[1]
            b.moss(i + UP * girth * .36, rng.uniform(.045, .07), rng, 'moss', height=.028)
    if stump:
        top = tall
        b.tube([V((at[0], at[1], tall * .34)), V((at[0] + .01, at[1], tall * .7)), V((at[0] + .025, at[1] + .01, top))], [girth * 1.15, girth * 1.0, girth * .94], swatch,
               sides=16, rings=8, light=(.15, .95), top=.35, bump=bark_bump(seed + 20), close=(False, False))
        broken_end(b, V((at[0] + .025, at[1] + .01, top + .004)), V((.12, .05, 1)), girth * .86, rng)


def roots(b, rng, v):
    if v == 0:
        rooted(b, rng, (-.02, .02), .46, .47, 9)
    elif v == 1:
        rooted(b, rng, (-.14, .15), .36, .46, 8, girth=.115, swatch='bark_grey')
        b.tube([(.44, -.40, -.004), (.30, -.24, .20), (.10, -.24, .17), (-.10, -.38, -.006)], [.020, .036, .034, .012], 'bark', sides=9, rings=12, along=2, light=(.1, 1), bump=bark_bump(4))
    elif v == 2:
        rooted(b, rng, (-.20, -.24), .40, .42, 8, away=OPEN)
    else:
        for q, s in ((.4, 1), (2.3, .8), (4.2, .9)):
            d, n = V((math.cos(q), math.sin(q), 0)), V((-math.sin(q), math.cos(q), 0))
            b.tube([d * .03 * s - UP * .005, d * .09 * s + UP * .17 * s, d * .20 * s + n * .03 + UP * .12 * s, d * .27 * s + n * .05 - UP * .005], [.030, .028, .022, .008], 'bark', sides=9, rings=11, along=2, light=(.1, 1), bump=bark_bump(q))
        b.moss((.03, .02, .13), .05, rng, 'moss', height=.03)
    scatter(b, rng, (5, 5, 4, 2)[v], ('rock_grey', 'rock_pale'), (.022, .045), keep=[(-.02, .02, .14 if v != 3 else .05)], reach=.44 if v != 3 else .3)


def boulders(b, rng, v):
    b.lighter = v < 3
    sets = (((-.14, .11, .27, .22, .0), (.25, -.06, .17, .15, 1), (-.13, -.27, .15, .12, 2), (.28, .30, .13, .10, 0), (.10, -.36, .08, .06, 1), (-.39, -.17, .07, .05, 2)),
            ((.17, .13, .24, .27, 2), (-.22, .20, .18, .15, 0), (-.17, -.16, .22, .13, 1), (.17, -.26, .14, .12, 0), (.38, -.10, .07, .05, 1), (-.02, .39, .07, .05, 2)),
            ((-.24, -.17, .22, .20, 0), (.05, -.31, .15, .13, 1), (-.31, .12, .13, .10, 2), (-.03, -.06, .09, .07, 0), (.22, -.38, .06, .05, 2)),
            ((-.04, .02, .14, .12, 0), (.12, -.08, .08, .06, 1), (.08, .12, .06, .045, 2)))[v]
    kinds = ('rock_grey', 'rock_warm', 'rock_blue')
    for i, (x, y, r, h, kind) in enumerate(sets):
        detail = (3 if r > .11 else 2) if b.lighter else (4 if r > .2 else 3)
        skin = b.rock((x, y, 0), (r, r * rng.uniform(.80, .98), h * 1.12), kinds[int(kind)], rng, detail=detail, sink=.20)
        if r > .11:
            for k in range(3 if r > .2 else 2):
                q, s = rng.uniform(0, TAU), rng.uniform(.0, .45)
                n = V((math.cos(q) * s, math.sin(q) * s, 1)).normalized()
                middle = V((x, y, h * .67))
                spot = max(skin, key=lambda p: (p - middle).normalized().dot(n))
                b.moss(spot - n * .004, r * rng.uniform(.34, .52), rng, 'moss' if (i + k) % 3 else 'moss_deep', height=.036, normal=n)


# ----------------------------------------------------------- sea life ---
def branching(b, rng, at, tall, girth, swatch, *, depth=3, spread_=.75, sides=7):
    def grow(p, d, length, r, left, light):
        bend = V((rng.uniform(-.25, .25), rng.uniform(-.25, .25), .1)) * length
        q = p + d * length + bend * .4
        edge = .485
        q.x, q.y = clamp(q.x, -edge + r, edge - r), clamp(q.y, -edge + r, edge - r)
        end = light + (1 - light) * (.42 if left else 1)
        rings = (3 if left else 2) if b.lighter else (5 if left > 1 else 4)
        b.tube([p - d * r * .5, (p + q) / 2 + bend * .3, q], [r, r * .84, r * (.78 if left else .62)], swatch, sides=sides, rings=rings, light=(light, end), top=.18, lift=.1,
               bump=lambda f, a: 1 + .09 * math.sin(f * 11 + a * 2))
        if not left:
            return
        turn = rng.uniform(0, TAU)
        n = rng.choice((2, 3, 3)) if left > 1 else rng.choice((2, 2, 3))
        for k in range(n):
            a = turn + k * TAU / n + rng.uniform(-.3, .3)
            grow(q, (d + V((math.cos(a), math.sin(a), rng.uniform(.0, .35))) * spread_).normalized(), length * rng.uniform(.66, .84), r * .74, left - 1, end)
    for k in range(3):
        a = k * TAU / 3 + rng.uniform(0, 1)
        grow(V((at[0], at[1], .015)), V((math.cos(a) * .55, math.sin(a) * .55, 1)).normalized(), tall * .36, girth, depth - 1, .12)


def branch_coral(b, rng, v):
    b.lighter = v < 3
    sets = (((-.17, .13, .50, .046, 'coral_red'), (.23, .20, .38, .038, 'coral_orange'), (.10, -.22, .42, .040, 'coral_pink'), (-.30, -.29, .24, .028, 'coral_cream')),
            ((.14, .09, .52, .048, 'coral_pink'), (-.26, .24, .34, .036, 'coral_cream'), (-.20, -.17, .42, .042, 'coral_orange'), (.29, -.31, .26, .028, 'coral_red')),
            ((-.20, -.18, .46, .044, 'coral_red'), (.13, -.31, .30, .032, 'coral_cream'), (-.33, .16, .26, .030, 'coral_orange')),
            ((0, 0, .32, .036, 'coral_pink'),))[v]
    for x, y, tall, girth, swatch in sets:
        b.rock((x, y, 0), (girth * 2.6, girth * 2.3, girth * 1.3), 'rock_pale', rng, detail=2, rough=.2)
        branching(b, rng, (x, y), tall, girth, swatch, sides=6 if b.lighter else 7)
    scatter(b, rng, (4, 4, 3, 2)[v], ('rock_pale',), (.025, .045), keep=[(s[0], s[1], .12) for s in sets], reach=.44 if v != 3 else .3)


def brain_head(b, rng, at, radius, swatch):
    """A brain coral: a dome whose ridges fold back and forth over it."""
    seed, rows, sides = rng.uniform(0, 90), 20, 54
    if b.lighter:
        rows, sides = (16, 36) if radius > .18 else (12, 30)
    ps, us, vs = [], [], []
    for i in range(rows):
        a = 1.75 * (1 - i / rows)
        for k in range(sides):
            q = k * TAU / sides
            n = V((math.sin(a) * math.cos(q), math.sin(a) * math.sin(q), math.cos(a)))
            warp = V((lumps(n, seed, 1.7), lumps(n, seed + 1, 1.7), lumps(n, seed + 2, 1.7))) * .55
            fold = math.sin((lumps(n + warp, seed + 5, 2.1)) * 24)
            ridge = clamp(fold * 1.5, -1, 1)
            r = radius * (1 + .040 * ridge + .10 * lumps(n, seed + 7, 1.2))
            ps.append(V((at[0], at[1], 0)) + V((n.x * r, n.y * r, max(n.z * r * .86 + radius * .10, -.008))))
            us.append(wave(q / TAU * 3))
            vs.append(.42 + .27 * ridge + .24 * n.z)
    ps.append(V((at[0], at[1], radius * .97)))
    us.append(.5)
    vs.append(.85)
    faces = [tuple(reversed(range(sides)))] + [(i * sides + k, i * sides + (k + 1) % sides, (i + 1) * sides + (k + 1) % sides, (i + 1) * sides + k)
                                               for i in range(rows - 1) for k in range(sides)]
    faces += [((rows - 1) * sides + k, (rows - 1) * sides + (k + 1) % sides, rows * sides) for k in range(sides)]
    b.island(ps, faces, swatch, us, vs)


def tube_sponge(b, rng, at, count, tall, girth, swatch='tube_teal'):
    for k in range(count):
        q, d = k * 2.4 + rng.uniform(-.3, .3), girth * 1.15 * math.sqrt(k)
        h, r = tall * rng.uniform(.62, 1) * (1 - .07 * k), girth * rng.uniform(.85, 1.1)
        place = placed(at[0] + math.cos(q) * d, at[1] + math.sin(q) * d, -.004, .10 + d * 1.1, q)
        shape = [(r * .80, 0, .05), (r * .92, h * .3, .32), (r * 1.0, h * .62, .56), (r * 1.10, h * .88, .80), (r * 1.20, h * .97, .98), (r * 1.10, h, 1), (r * .82, h * .98, .7), (r * .66, h * .80, .1), (r * .5, h * .6, 0)]
        if b.lighter:     # preserve the flared mouth and skip two straight spans
            shape = [shape[i] for i in (0, 2, 3, 4, 5, 6, 8)]
        b.turned(shape, place, swatch, sides=10 if b.lighter else 14, wobble=.22, seed=rng.uniform(0, 90))


def brain_coral(b, rng, v):
    b.lighter = v < 3
    heads = (((-.18, .12, .24, 'brain_yellow'), (.26, .26, .14, 'brain_violet'), (-.29, -.29, .12, 'brain_violet')),
             ((.17, -.14, .23, 'brain_violet'), (-.27, -.27, .15, 'brain_yellow'), (.30, .30, .11, 'brain_yellow')),
             ((-.22, -.20, .21, 'brain_yellow'), (-.32, .14, .11, 'brain_violet')),
             ((-.03, .02, .14, 'brain_yellow'),))[v]
    for x, y, r, swatch in heads:
        brain_head(b, rng, (x, y), r, swatch)
    sponge = ((.17, -.20, 6, .44, .052), (-.17, .20, 7, .46, .052), (.12, -.30, 4, .34, .046), (.15, .08, 3, .20, .032))[v]
    tube_sponge(b, rng, sponge[:2], *sponge[2:])
    scatter(b, rng, (3, 3, 3, 1)[v], ('rock_pale',), (.025, .04), keep=[(h[0], h[1], h[2]) for h in heads] + [(sponge[0], sponge[1], .15)], reach=.44 if v != 3 else .3)


def fan(b, rng, at, turn, tall, swatch):
    """A sea fan: one flat, much divided net of limbs across the current."""
    side = V((math.cos(turn), math.sin(turn), 0))
    out = V((-side.y, side.x, 0))
    curl = rng.uniform(-.35, .35)
    b.rock((at[0], at[1], 0), (.075, .06, .045), 'rock_pale', rng, detail=2, rough=.2)

    def grow(p, a, length, r, left, light):
        bow = rng.uniform(-.10, .10)
        q = p + (side * math.sin(a) + UP * math.cos(a)) * length + out * curl * length * abs(math.sin(a)) * .8
        q.x, q.y = clamp(q.x, -.485, .485), clamp(q.y, -.485, .485)
        end = light + (1 - light) * .30
        w = lambda f, z0=p.z, z1=q.z: .45 * clamp((z0 + (z1 - z0) * f) / tall) ** 1.6
        b.tube([p, (p + q) / 2 + side * bow * length, q], [r, r * .88, r * .74], swatch, sides=4, rings=3 if left > 2 else 2, light=(light, end), top=.15, lift=.15, wind=w)
        if left:
            for k in ((-1, 1) if left % 2 else (-1, 0, 1)):
                grow(q, clamp(a * .96 + k * rng.uniform(.30, .44) + rng.uniform(-.06, .06), -1.5, 1.5), length * rng.uniform(.74, .88), max(r * .72, .0055), left - 1, end)
    for k in (-.5, .02, .52):
        grow(V((at[0], at[1], .03)), k + rng.uniform(-.08, .08), tall * .28, .024, 4, .10)


def open_fan(b, rng, at, turn, tall, swatch):
    """Five spreading ribs with forked ends and open water between them."""
    side = V((math.cos(turn), math.sin(turn), 0))
    out = UP.cross(side)
    curl = rng.uniform(-.35, .35)
    b.rock((at[0], at[1], 0), (.075, .06, .045), 'rock_pale', rng, detail=2, rough=.2)
    origin = V((at[0], at[1], .025))
    sweep = rng.uniform(-.1, .1)

    def point(a, f):
        x = math.sin(a) * .735 * f + sweep * f * f
        z = (.22 + .74 * math.cos(a)) * f + .055 * math.sin(f * math.pi)
        return origin + (side * x + UP * z + out * (curl * x * x + .08 * f * f)) * tall

    def branch(path, width, light):
        # Make all forks sway by the same amount where their joints meet.
        heights = [p.z for p in path]
        b.tube(path, [r * tall for r in width], swatch, sides=5, light=light, top=.12, lift=.13,
               wind=lambda f: .45 * clamp(lerp(heights, f) / tall) ** 1.6)

    for k in range(-2, 3):
        a = k * .53 + rng.uniform(-.075, .075)
        reach = rng.uniform(.95, 1.075) - .045 * abs(k)
        fork = point(a, reach * rng.uniform(.47, .61))
        branch([origin, point(a * .52, .18), point(a * .87 + rng.uniform(-.09, .09), .36 * reach), fork],
               [.065, .057, .048, .046], (.08, .59))
        # Stagger the short secondary tine so the crest isn't a regular comb.
        split = rng.choice((-1, 1))
        for j in (-1, 1):
            bend = a + j * rng.uniform(.11, .17)
            joint = point(bend, reach * rng.uniform(.70, .78))
            tip = point(bend - .045 * k + j * .025, reach * rng.uniform(.91, 1.05))
            branch([fork, joint, tip], [.039, .038, .028], (.50, .98))
            if j == split:
                spur = point(a - .04 * k, reach * rng.uniform(.89, 1.03))
                branch([joint, spur], [.030, .023], (.68, 1))
        if abs(k) == 2:
            branch([fork, point(a + .145 * k, reach * .73), point(a + .15 * k, reach * .94)],
                   [.035, .031, .019], (.46, .94))


def sea_fan(b, rng, v):
    sets = (((-.17, .15, .25, .58, 'fan_violet'), (.22, -.04, -.45, .46, 'fan_red'), (-.14, -.29, .35, .34, 'fan_gold')),
            ((.12, .19, -.2, .56, 'fan_red'), (-.20, -.05, .5, .46, 'fan_gold'), (.19, -.29, -.1, .36, 'fan_violet')),
            ((-.17, -.17, .2, .52, 'fan_violet'), (.12, -.35, -.1, .28, 'fan_gold')),
            ((0, 0, .3, .32, 'fan_red'),))[v]
    grow = open_fan if v < 3 else fan
    for x, y, turn, tall, swatch in sets:
        grow(b, rng, (x, y), turn, tall, swatch)
    if v == 3:
        scatter(b, rng, 2, ('rock_pale', 'rock_warm'), (.025, .05), keep=[(0, 0, .09)], reach=.3)
        return
    # Keep the original stone groupings independent of the branches' random
    # growth. The third arrangement leaves the far side of the tile open.
    pebbles = (((.05, .16, .045), (-.27, .36, .04), (-.40, .11, .043), (.41, .24, .044), (.08, -.21, .03)),
               ((.03, -.31, .036), (-.09, -.30, .027), (-.43, .36, .036), (.39, .27, .03), (.23, .43, .037)),
               ((.27, .39, .032), (-.43, -.39, .04), (-.12, .27, .043), (.22, .27, .04)))[v]
    for x, y, r in pebbles:
        b.rock((x, y, 0), (r, r * .85, r * .63), rng.choice(('rock_pale', 'rock_warm')), rng, detail=2, rough=.12)
    separate_flat_uvs(b)


def starfish(b, rng, at, radius, swatch, *, compact=False):
    turn, seed, n, rows = rng.uniform(0, TAU), rng.uniform(0, 90), 50, (.30, .55, .80, .95, 1.0)
    if compact:
        n, rows = 40, (.37, .75, .93, 1.0)
    curl = [rng.uniform(-.22, .22) for _ in range(5)]
    ps, us, vs = [], [], []
    for s in rows:
        for k in range(n):
            q = k * TAU / n
            arm = (.5 + .5 * math.cos(5 * q)) ** 1.35
            r = radius * (.30 + .70 * arm) * s
            a = q + turn + curl[round(q / TAU * 5) % 5] * (r / radius) ** 2 * arm
            z = radius * (.26 - .13 * r / radius) * math.sqrt(max(1 - s ** 4, 0)) * (.55 + .45 * arm)
            ps.append(V((at[0] + math.cos(a) * r, at[1] + math.sin(a) * r, max(z, 0) - (.006 if s == 1 else 0))))
            us.append(wave(q / TAU * 5))
            vs.append(.95 - .55 * s ** 3 + .16 * arm * (1 - s) + .12 * lumps((k * .7, s * 5, 0), seed))
    ps += [V((at[0], at[1], radius * .28)), V((at[0], at[1], -.006))]
    us += [.5, .5]
    vs += [1, 0]
    m = len(rows)
    faces = [(k, (k + 1) % n, m * n) for k in range(n)]
    faces += [((i + 1) * n + k, (i + 1) * n + (k + 1) % n, i * n + (k + 1) % n, i * n + k) for i in range(m - 1) for k in range(n)]
    faces += [((m - 1) * n + (k + 1) % n, (m - 1) * n + k, m * n + 1) for k in range(n)]
    b.island(ps, faces, swatch, us, vs, lift=.15)


def urchin(b, rng, at, radius, *, compact=False):
    dome = .61 if compact else .52
    b.rock((at[0], at[1], 0), (radius * dome, radius * dome, radius * .46), 'urchin', rng, detail=2, rough=.05, light=(.05, .5), sink=.12)
    c = V((at[0], at[1], radius * .34))
    # Sample a single golden-angle dome. Keep the same stream for later
    # stones when the large groups use fewer, thicker spines.
    variations = [(rng.uniform(-.1, .1), rng.uniform(.98, 1.22)) for _ in range(70)]
    count = 22 if compact else 70
    for k, (angle, length) in enumerate(variations[:count]):
        z = .02 + .97 * ((k + .5) / count)
        a, s = k * 2.39996 + angle, math.sqrt(1 - z * z)
        d = V((math.cos(a) * s, math.sin(a) * s, z))
        widths = [radius * .145, radius * .024] if compact else [.0085, .0016]
        b.tube([c + d * radius * .36, c + d * radius * length], widths, 'urchin', sides=4, light=(.15, 1), top=.1)


def stars(b, rng, v):
    fish = (((-.19, .17, .25, 'star_orange'), (.27, .27, .17, 'star_red'), (.18, -.28, .19, 'star_cream')),
            ((.18, -.16, .26, 'star_red'), (-.30, .29, .17, 'star_cream'), (-.24, -.29, .17, 'star_orange'), (.33, .33, .13, 'star_orange')),
            ((-.20, -.22, .23, 'star_orange'), (-.31, .14, .14, 'star_red')),
            ((-.05, .02, .17, 'star_red'),))[v]
    for x, y, r, swatch in fish:
        starfish(b, rng, (x, y), r, swatch, compact=v < 2)
    for x, y, r in (((.10, .03, .11), (-.25, -.25, .15)), ((-.09, .14, .15), (.05, .36, .09)), ((.13, -.30, .13),), ((.17, .11, .085),))[v]:
        urchin(b, rng, (x, y), r, compact=v < 2)
    scatter(b, rng, (3, 3, 3, 1)[v], ('rock_warm', 'rock_pale'), (.02, .035), keep=[f[:3] for f in fish], reach=.45 if v != 3 else .3)
    if v < 2:
        separate_flat_uvs(b)


def clam(b, rng, at, width, turn, gape, swatch, *, tilt=0.0):
    """A giant clam: two deep fluted shells, and the bright mantle between."""
    place = placed(at[0], at[1], 0, 0, turn, tilt)
    rows, cols, folds = 7, 39, 4.5
    if b.lighter:
        rows, cols = (5, 27) if width > .25 else (4, 23)
    flute = lambda u: math.cos(u * math.pi * folds)

    def rim(u, sign):
        dome = math.sqrt(max(1 - u * u, 0))
        return V((width * u * 1.02, sign * width * (.05 + (.34 * gape) * dome ** .8 + .085 * flute(u) * dome ** .6), width * (.14 + .50 * dome ** .75 + .07 * flute(u) * dome * (1 if sign > 0 else -1))))
    for sign in (-1, 1):
        ps, us, vs = [], [], []
        for skin in (0, 1):
            for i in range(rows):
                s = i / (rows - 1)
                for k in range(cols):
                    u = -1 + 2 * k / (cols - 1)
                    top = rim(u, sign)
                    foot = V((width * u * .60, sign * width * .03, -.008))
                    p = foot.lerp(top, s)
                    dome = math.sqrt(max(1 - u * u, 0))
                    p.y += sign * width * (.24 * math.sin(math.pi * s ** .75) * dome + .055 * flute(u) * s * dome)
                    if skin:
                        p.y -= sign * width * (.055 * dome + .004)
                        p.z -= width * .012
                    ps.append(place(p))
                    us.append(wave(u * 2.5))
                    vs.append((.10 + .75 * s + .16 * flute(u) * s) if not skin else .55 + .4 * s)
        m = rows * cols
        faces = []
        for i in range(rows - 1):
            for k in range(cols - 1):
                a = (i * cols + k, i * cols + k + 1, (i + 1) * cols + k + 1, (i + 1) * cols + k)
                faces += [a, tuple(m + j for j in reversed(a))]
        for k in range(cols - 1):
            j = (rows - 1) * cols
            faces += [(j + k, j + k + 1, m + j + k + 1, m + j + k), (k + 1, k, m + k, m + k + 1)]
        for i in range(rows - 1):
            for e, flip in ((0, False), (cols - 1, True)):
                q = (i * cols + e, (i + 1) * cols + e, m + (i + 1) * cols + e, m + i * cols + e)
                faces.append(tuple(reversed(q)) if flip else q)
        b.island(ps, faces, 'clam_shell', us, vs)
    ps, us, vs, across = [], [], [], 5 if b.lighter else 7
    for skin in (0, 1):
        for k in range(cols):
            u = (-1 + 2 * k / (cols - 1)) * .93
            left, right = rim(u, -1), rim(u, 1)
            for j in range(across):
                t = j / (across - 1)
                p = left.lerp(right, .06 + .88 * t)
                sag = math.sin(math.pi * t)
                p.z -= width * (.05 + .20 * sag ** .7 * math.sqrt(1 - u * u) - .05 * math.sin(u * 13 + 4 * abs(t - .5)) * sag) + skin * width * .07
                ps.append(place(p))
                us.append(wave(u * 3))
                vs.append(clamp(.98 - .75 * sag ** .8 + .14 * math.sin(u * 19) * (1 - sag)) if not skin else 0)
    m = cols * across
    faces = []
    for k in range(cols - 1):
        for j in range(across - 1):
            q = (k * across + j, (k + 1) * across + j, (k + 1) * across + j + 1, k * across + j + 1)
            faces += [q, tuple(m + i for i in reversed(q))]
        for j, flip in ((0, True), (across - 1, False)):
            q = (k * across + j, (k + 1) * across + j, m + (k + 1) * across + j, m + k * across + j)
            faces.append(tuple(reversed(q)) if flip else q)
    for j in range(across - 1):
        for k, flip in ((0, False), (cols - 1, True)):
            q = (k * across + j, k * across + j + 1, m + k * across + j + 1, m + k * across + j)
            faces.append(tuple(reversed(q)) if flip else q)
    b.island(ps, faces, swatch, us, vs, lift=.2)


def clams(b, rng, v):
    b.lighter = v < 3
    sets = (((-.08, .10, .36, .20, 1.0, 'clam_blue'), (.24, -.31, .19, -.35, .9, 'clam_violet')),
            ((.09, -.10, .35, -.55, 1.05, 'clam_violet'), (-.27, .28, .20, .6, .95, 'clam_blue'), (-.31, -.32, .13, 1.7, .8, 'clam_blue')),
            ((-.16, -.22, .29, .30, 1.0, 'clam_blue'), (-.32, .14, .14, 1.4, .9, 'clam_violet')),
            ((0, 0, .20, .5, 1.0, 'clam_violet'),))[v]
    for x, y, w, turn, gape, swatch in sets:
        clam(b, rng, (x, y), w, turn, gape, swatch, tilt=rng.uniform(-.12, .12))
    scatter(b, rng, (5, 4, 4, 2)[v], ('rock_pale', 'rock_warm'), (.025, .05), keep=[(s[0], s[1], s[2] * .8) for s in sets], reach=.44 if v != 3 else .3)


# ----------------------------------------------- frost, fire and springs ---
def ice(b, rng, v):
    sets = (((-.10, .10, .115, .62, .14, .5, 0), (.11, .15, .09, .46, .36, .2, 1), (-.25, .16, .08, .38, .42, 2.8, 1), (.0, -.09, .085, .36, .46, 4.7, 0), (.27, -.17, .065, .28, .28, 5.6, 1),
             (-.29, -.20, .07, .24, .50, 3.7, 0), (.33, .30, .055, .20, .30, .9, 1), (.15, -.03, .05, .22, .55, 5.7, 0)),
            ((.15, -.12, .12, .58, .18, 5.6, 1), (-.02, -.17, .09, .44, .42, 3.6, 0), (.26, .03, .08, .36, .40, .5, 0), (-.24, .22, .10, .44, .16, 2.2, 0), (-.12, .29, .07, .28, .44, 1.2, 1),
             (-.34, .09, .055, .22, .46, 3.4, 1), (.05, -.35, .055, .19, .45, 4.6, 1), (.34, .34, .05, .16, .30, .8, 0)),
            ((-.21, -.17, .105, .50, .20, 3.9, 0), (-.06, -.24, .08, .36, .42, 5.6, 1), (-.33, -.05, .07, .30, .40, 2.9, 1), (-.16, .02, .055, .22, .5, 1.6, 0), (.18, -.36, .05, .16, .4, 5.4, 0)),
            ((-.02, .02, .07, .32, .16, 1, 0), (.08, -.02, .05, .20, .5, 6.0, 1), (-.08, -.06, .045, .16, .5, 4.0, 1)))[v]
    for x, y, r, h, tilt, turn, kind in sets:
        b.crystal((x, y), r, h, tilt, turn, ('ice_clear', 'ice_deep')[kind], rng)
        if r > .05:
            b.rock((x, y, 0), (r * 1.45, r * 1.25, r * .34), 'ice_frost', rng, detail=2, rough=.25, light=(.35, 1))
    scatter(b, rng, (4, 4, 3, 2)[v], ('rock_blue', 'ice_frost'), (.03, .055), keep=[(s[0], s[1], .09) for s in sets], reach=.43 if v != 3 else .28)


JAR = ((.058, 0, .08), (.112, .045, .22), (.158, .130, .45), (.163, .185, .60), (.140, .250, .74), (.088, .310, .72), (.060, .345, .66), (.057, .385, .74), (.078, .420, .92),
       (.090, .436, 1), (.082, .446, .98), (.054, .438, .5), (.047, .39, .05), (.044, .34, 0))


def jar(b, rng, place, size, swatch, *, band=True, handles=2, broken=False):
    seed = rng.uniform(0, 90)
    at = lambda p: place(V(p) * size)
    if broken:       # what is left of one: a ragged bowl, open to the dark
        chip = lambda q: 1 + .40 * lumps((math.cos(q), math.sin(q), 0), seed, 1.6) + .22 * lumps((math.cos(q), math.sin(q), 5), seed, 4.5)
        ps, us, vs, sides = [], [], [], 26
        rows = ((.058, 0, .08), (.112, .045, .22), (.158, .13, .5), (.163, .185, .75), (.150, .185, .9), (.146, .13, .25), (.10, .05, .05))
        for r, z, light in rows:
            for k in range(sides):
                q = k * TAU / sides
                ps.append(at((math.cos(q) * r, math.sin(q) * r, z * (chip(q) if z > .1 else 1))))
                us.append(wave(q / TAU * 2))
                vs.append(light)
        n = len(rows)
        faces = [tuple(reversed(range(sides)))] + [(i * sides + k, i * sides + (k + 1) % sides, (i + 1) * sides + (k + 1) % sides, (i + 1) * sides + k) for i in range(n - 1) for k in range(sides)]
        faces.append(tuple((n - 1) * sides + k for k in range(sides)))
        b.island(ps, faces, swatch, us, vs)
        return
    sides = 18 if b.lighter else 24
    b.turned(JAR, at, swatch, sides=sides, wobble=.06, seed=seed)
    if band:
        for low, tall in ((.140, .040), (.232, .016)):
            r = lerp([p[0] for p in JAR[2:5]], (low - .13) / .12)
            b.turned([(r * .99, low - .002, .3), (r * 1.035, low + .004, .55), (r * 1.03, low + tall - .004, .85), (r * .97, low + tall + .002, .7)], at, 'clay_glaze', sides=sides, wobble=.06, seed=seed)
    b.turned([(.050, .405, .3), (.048, .41, .3)], at, 'clay_dark', sides=12)
    for k in range(handles):
        q = math.pi * k
        c, s = math.cos(q), math.sin(q)
        b.tube([at((c * r, s * r, z)) for r, z in ((.052, .395), (.112, .405), (.146, .350), (.134, .262))], [.015 * size] * 4, swatch, sides=6 if b.lighter else 7, rings=6 if b.lighter else 9, light=(.6, .85))


def shards(b, rng, count, swatches, *, keep=(), reach=.42):
    for _ in range(count):
        for _ in range(60):
            p = V((rng.uniform(-reach, reach), rng.uniform(-reach, reach)))
            if all((p - V(k[:2])).length > k[2] for k in keep):
                break
        s = rng.uniform(.035, .06)
        q, place = rng.uniform(0, 1), placed(p.x, p.y, .012, rng.uniform(-.4, .4), rng.uniform(0, TAU))
        n = rng.choice((4, 5, 5))
        edge = [(math.cos((k + q) * TAU / n) * s * rng.uniform(.7, 1.2), math.sin((k + q) * TAU / n) * s * rng.uniform(.6, 1)) for k in range(n)]
        bow = lambda x, y: -(x * x) / s * .35
        ps = [place((x * m, y * m, z + bow(x, y))) for m, z in ((.92, -.006), (1, .002), (.94, .009)) for x, y in edge]
        faces = [tuple(reversed(range(n))), tuple(2 * n + k for k in range(n))] + [(i * n + k, i * n + (k + 1) % n, (i + 1) * n + (k + 1) % n, (i + 1) * n + k) for i in range(2) for k in range(n)]
        b.island(ps, faces, rng.choice(swatches), [wave(k * .31) for k in range(3 * n)], [.3] * n + [.6] * n + [.85] * n)


def drift(b, rng, at, radius, swatch='sand', height=.05):
    b.rock((at[0], at[1], -.004), (radius, radius * .8, height), swatch, rng, detail=2 if b.lighter else 3, rough=.3, light=(.35, .95), sink=.42, lift=.5)


def jars(b, rng, v):
    b.lighter = v < 2
    red, orange = 'clay_red', 'clay_orange'
    if v == 0:
        jar(b, rng, placed(-.17, .17, -.01, .12, 1.2), 1.22, red)
        jar(b, rng, placed(-.03, -.20, .135, 1.42, -.35), 1.02, orange)
        jar(b, rng, placed(.30, .21, -.01, -.16, .4), .80, red, band=False)
        for at, r in (((-.24, .10), .20), ((.05, -.27), .22), ((.33, .14), .13)):
            drift(b, rng, at, r)
        shards(b, rng, 5, (red, orange), keep=[(-.17, .17, .22), (.03, -.2, .24), (.3, .21, .15)])
    elif v == 1:
        jar(b, rng, placed(.17, .14, -.09, .42, 3.9), 1.28, orange)
        jar(b, rng, placed(-.23, -.17, -.01, .10, .3), 1.25, red, broken=True)
        jar(b, rng, placed(-.17, .30, .085, 1.5, 2.3), .72, red, handles=1)
        for at, r in (((.25, .10), .22), ((-.27, -.25), .20), ((-.25, .33), .13)):
            drift(b, rng, at, r)
        shards(b, rng, 8, (red, red, orange), keep=[(.17, .14, .24), (-.23, -.17, .21)])
    elif v == 2:
        jar(b, rng, placed(-.22, -.20, -.01, -.10, .9), 1.12, red)
        jar(b, rng, placed(.08, -.33, .095, 1.45, 2.9), .78, orange)
        for at, r in (((-.28, -.26), .19), ((.05, -.38), .11)):
            drift(b, rng, at, r)
        shards(b, rng, 4, (red, orange), keep=[(-.22, -.20, .2), (.05, -.3, .2)])
    else:
        jar(b, rng, placed(-.02, .02, -.01, .22, 2.0), .80, orange)
        drift(b, rng, (.02, -.02), .15)
        shards(b, rng, 3, (red, orange), keep=[(-.02, .02, .15)], reach=.28)


def terrace(b, rng, at, radius, tall, steps):
    """Basins one above another, each with a dripping lip and a pool in it."""
    seed, sides = rng.uniform(0, 90), 40
    for j in range(steps):
        t = j / steps
        r, z, h = radius * (1 - .70 * t), tall * t, tall / steps
        c = V((at[0] + .10 * radius * math.sin(j * 1.7 + seed), at[1] + .10 * radius * math.cos(j * 1.7 + seed), 0))
        lobe = lambda i, q, j=j: 1 + .17 * lumps((math.cos(q), math.sin(q), j * 1.7), seed, 1.5) + .055 * math.sin(q * 9 + j + 2 * lumps((math.cos(q), math.sin(q), 9), seed, 1))
        rows = [(r * .90, z - .012, .08), (r * .95, z + h * .30, .30), (r * .98, z + h * .60, .50), (r * 1.05, z + h * .86, .80), (r * 1.06, z + h * 1.0, 1), (r * 1.00, z + h * 1.06, 1), (r * .93, z + h * 1.0, .9), (r * .89, z + h * .84, .5)]
        pool = [(r * .90, z + h * .85, .74), (r * .72, z + h * .87, .50), (r * .3, z + h * .87, .38)]
        if b.lighter:
            # Sample the basin and pool on the same lobes to preserve the seal.
            sides = 28 if r >= .20 else 22 if r >= .13 else 18
            rows = [rows[i] for i in (0, 2, 3, 4, 5, 7)]
            pool = [pool[0], pool[-1]]
        b.turned(rows, placed(c.x, c.y), ('mineral_rim', 'mineral_ochre')[(j + 1) % 2], sides=sides, bump=lobe, turns=4)
        b.turned(pool, placed(c.x, c.y), 'mineral_pool', sides=sides, bump=lobe, lift=.8, flat=True)


def mineral(b, rng, v):
    b.lighter = v < 3
    sets = (((-.12, .10, .30, .36, 4), (.29, -.18, .165, .22, 3), (-.25, -.33, .12, .11, 2)), ((.13, -.08, .31, .30, 3), (-.27, .24, .19, .30, 4), (-.28, -.27, .15, .13, 2)),
            ((-.22, -.18, .24, .30, 4), (.10, -.36, .11, .11, 2)), ((0, .02, .15, .17, 3),))[v]
    for x, y, r, h, n in sets:
        terrace(b, rng, (x, y), r, h, n)
    for x, y, h in (((.31, .27, .28), (.20, .36, .17), (.40, .15, .13)), ((.35, .35, .24), (.24, .40, .13), (.06, .36, .10)), ((-.35, .16, .20), (-.24, .20, .11)), ((.17, -.09, .10),))[v]:
        n = 7
        b.turned([(.058 * (1 - .75 * (i / n) ** 1.6) * (1 + .12 * math.sin(i * 2.4)), h * i / n, .15 + .8 * i / n) for i in range(n)] + [(.008, h, 1)], placed(x, y, -.004, rng.uniform(-.1, .1), 1), 'mineral_white', sides=8 if b.lighter else 12, wobble=.25, seed=h * 90)
    scatter(b, rng, (3, 3, 3, 2)[v], ('mineral_white', 'mineral_ochre'), (.025, .045), keep=[s[:3] for s in sets], reach=.44 if v != 3 else .3)


def chimney(b, rng, at, radius, tall, swatch):
    seed, n = rng.uniform(0, 90), 13
    rows = []
    for i in range(n + 1):
        f = i / n
        rows.append((radius * (1.05 - .60 * f ** .62) * (1 + .10 * lumps((f * 5, 0, 0), seed)), tall * f - (.006 if not i else 0), .16 + .74 * f))
    lip = rows[-1][0]
    rows += [(lip * 1.10, tall * 1.02, 1), (lip * .86, tall * 1.03, .9), (lip * .66, tall * .97, .3), (lip * .58, tall * .90, .1)]
    lump = lambda i, q: 1 + .30 * lumps((math.cos(q), math.sin(q), i * .34), seed, 1.9) + .12 * lumps((math.cos(q), math.sin(q), i * .5), seed + 4, 4.5)
    # Sample the original bumps at their authored heights so the molten
    # trails and sulfur still meet the sides of the chimney.
    keep = (0, 2, 4, 6, 8, 10, 12, 13, 14, 15, 16, 17) if b.lighter else range(len(rows))
    sides = (14 if radius > .15 else 12) if b.lighter else 20
    tilt, turn = rng.uniform(-.07, .07), rng.uniform(0, TAU)
    place = placed(at[0], at[1], 0, tilt, turn)
    base = len(b.points)
    b.turned([rows[i] for i in keep], place, swatch, sides=sides, bump=lambda i, q: lump(keep[i], q))
    b.turned([(lip * .80, tall * .955, .55), (lip * .35, tall * .985, 1)], place if b.lighter else placed(at[0], at[1]), 'lava_glow',
             sides=10 if b.lighter else 16, bump=lambda i, q: lump(n, q), lift=.7)

    def surface(f, angle):
        """Attach deposits to the actual tilted mesh, including the uneven lip."""
        i = next(j for j in range(1, len(keep)) if rows[keep[j]][1] >= tall * f)
        lo, hi = (rows[keep[j]][1] for j in (i - 1, i))
        u = ((angle - turn) / TAU % 1) * sides
        k = int(u)
        def rim(j):
            start = base + j * sides
            return b.points[start + k].lerp(b.points[start + (k + 1) % sides], u - k)
        return rim(i - 1).lerp(rim(i), (tall * f - lo) / (hi - lo))

    for k in range(3 if radius > .1 else 2):      # lava running down from the lip
        q = seed + k * 2.2
        points = []
        levels = (1.02, .99, .92, .80, .68, .56, .48, .24 + .08 * k) if b.lighter else (1.03, .92, .70, .46, .24 + .08 * k)
        for f in levels:
            i = f * n
            r = radius * (1.05 - .60 * min(f, 1) ** .62) * lump(min(i, n), q + .25 * math.sin(f * 6)) * 1.0
            a = q + .25 * math.sin(f * 6)
            points.append(surface(f, a) if b.lighter else V((at[0] + math.cos(a) * r, at[1] + math.sin(a) * r, tall * f)))
        b.tube(points, [lip * .20, lip * .26, lip * .24, lip * .20, lip * .12], 'lava_glow', sides=5 if b.lighter else 7, rings=len(points) if b.lighter else 12, light=(1, .45), top=.2)
    for _ in range(5 if radius > .1 else 3):
        q, f = rng.uniform(0, TAU), rng.uniform(.1, .55)
        r = radius * (1.05 - .60 * f ** .62) * lump(f * n, q)
        out = V((math.cos(q), math.sin(q), .5)).normalized()
        spot = surface(f, q) if b.lighter else (at[0] + math.cos(q) * r * .97, at[1] + math.sin(q) * r * .97, tall * f)
        b.moss(spot, rng.uniform(.022, .042), rng, 'sulfur', height=.016, normal=out, lift=.1)


def vents(b, rng, v):
    b.lighter = v < 3
    sets = (((-.14, .13, .19, .60, 0), (.20, .06, .14, .42, 1), (.02, -.24, .125, .28, 0), (.33, .32, .085, .19, 1)), ((.14, -.06, .20, .54, 1), (-.19, .16, .15, .46, 0), (-.20, -.25, .13, .30, 1), (.18, .33, .085, .20, 0)),
            ((-.21, -.17, .17, .50, 0), (.06, -.31, .115, .28, 1), (-.31, .13, .09, .20, 1)), ((-.03, .02, .10, .27, 0), (.11, -.07, .065, .15, 1)))[v]
    for x, y, r, h, kind in sets:
        chimney(b, rng, (x, y), r, h, ('lava_rock', 'lava_rust')[kind])
    for k in range((4, 4, 3, 1)[v]):      # and across the bed
        x, y, r = sets[k % len(sets)][:3]
        q, far = k * 1.9 + .6, r * 1.12 + .03
        b.moss((clamp(x + math.cos(q) * far, -.40, .40), clamp(y + math.sin(q) * far, -.40, .40), 0), rng.uniform(.055, .085), rng, 'lava_glow', height=.018, squash=.55, lift=.6)
    scatter(b, rng, (6, 6, 4, 3)[v], ('lava_rock', 'lava_rust'), (.03, .06), keep=[s[:3] for s in sets], reach=.43 if v != 3 else .28)


def worms(b, rng, v):
    # Open up the closest pairs in the two full patches. Keep drawing the
    # other tubes and stones from their original seeded positions.
    omitted = ((1, 3, 4, 15, 16), (5, 6, 9, 16), (), ())[v]
    for i, at in enumerate(places(rng, v, 17, .37, .135)):
        far = at.length
        tall = rng.uniform(.22, .52) * (1.05 - .8 * far)
        lean = at * .30 + V((rng.uniform(-.04, .04), rng.uniform(-.04, .04)))
        r, ph = rng.uniform(.023, .032), rng.uniform(0, TAU)
        path = [V((at.x + lean.x * t * t + .012 * math.sin(t * 6 + ph), at.y + lean.y * t * t + .012 * math.cos(t * 5 + ph), tall * t - .006)) for t in (0, .35, .7, 1)]
        for p in path:
            p.x, p.y = clamp(p.x, -.42, .42), clamp(p.y, -.42, .42)
        if i not in omitted:
            b.tube(path, [r * .86, r * .94, r, r * 1.16], 'worm_tube', sides=7 if v < 3 else 8, rings=5 if v < 3 else 9, light=(.05, 1), top=.2, bump=lambda f, q: 1 + .06 * math.sin(f * 25))
        c, swatch = path[-1], rng.choice(('worm_red', 'worm_red', 'worm_rose'))
        for ring, (n, rise, size) in enumerate(((6, 2.4, .115), (4, 7.0, .145))):
            for k in range(n):
                q = ph + k * TAU / n + ring * .5 + rng.uniform(-.15, .15)
                length = size * rng.uniform(.85, 1.1)
                if i in omitted or (v < 2 and k % 2):
                    continue
                b.blade(c - UP * .012, q, length, .060 if v < 2 else .042, swatch, rise=rise, droop=.75 - .4 * ring, rows=3, thick=.16, ripple=.4, phase=k,
                        shape=(.45, .95, 1, .62, .08), light=(.10, 1), wind=(0, .35), samples=(0, 2, 3) if v < 3 else None)
    scatter(b, rng, (5, 5, 4, 2)[v], ('lava_rock', 'lava_rust', 'rock_grey'), (.035, .07), reach=.42 if v != 3 else .26, gap=.0)
    if v < 3:
        separate_flat_uvs(b)


# -------------------------------------------------------------- ruins ---
def drum(b, rng, place, radius, tall, *, broken=1, swatch='marble'):
    """Part of a fluted column. A broken end is ragged, a cut one square."""
    seed, sides, flutes = rng.uniform(0, 90), 36 if b.lighter else 60, 12
    flute = lambda q: .055 * (abs(math.sin(q * flutes / 2)) ** .7 - .75)
    rows = [(.93, 0, .3), (.99, .014, .4), (1, .05, .5), (1, tall * .35, .56), (1, tall * .7, .64), (1, tall - .03, .72), (.985, tall - .008, .86), (.92, tall, .95), (.5, tall - .004, .84)]
    ps, us, vs = [], [], []
    for i, (s, z, light) in enumerate(rows):
        for k in range(sides):
            q = k * TAU / sides
            f = flute(q) if 0 < i < 7 else -.02
            r = radius * (s + f + .025 * lumps((math.cos(q), math.sin(q), z * 6), seed, 2))
            rag = broken * (.10 * lumps((math.cos(q) * s, math.sin(q) * s, 0), seed + 2, 1.4) + .055 * lumps((math.cos(q) * s, math.sin(q) * s, 3), seed + 2, 5)) * step(tall * .5, tall, z)
            ps.append(place((math.cos(q) * r, math.sin(q) * r, z + rag)))
            us.append(wave(q / TAU * 3) if i < 7 else .5 + math.cos(q) * s * .45)
            vs.append(light + (math.sin(q) * s * .14 if i > 6 else 0) + f * 5.5 * (0 < i < 7) + .12 * lumps((math.cos(q), math.sin(q), z * 5), seed + 5, 2))
    n = len(rows)
    ps += [place((0, 0, 0)), place((0, 0, tall - .006))]
    us += [.5, .5]
    vs += [.3, .8]
    faces = [(i * sides + k, i * sides + (k + 1) % sides, (i + 1) * sides + (k + 1) % sides, (i + 1) * sides + k) for i in range(n - 1) for k in range(sides)]
    faces += [((k + 1) % sides, k, n * sides) for k in range(sides)] + [((n - 1) * sides + k, (n - 1) * sides + (k + 1) % sides, n * sides + 1) for k in range(sides)]
    b.island(ps, faces, swatch, us, vs)


def capital(b, rng, place, size):
    b.slab(lambda p: place(V(p) + V((0, 0, size * .62))), (size * 2.2, size * 2.2, size * .42), 'marble', rng, bevel=.014, rough=.02)
    b.turned([(size * .78, 0, .3), (size * .80, size * .08, .5), (size * .86, size * .20, .62), (size * 1.02, size * .34, .8), (size * 1.05, size * .43, .7)], place, 'marble', sides=16 if b.lighter else 24, wobble=.05, seed=rng.uniform(0, 90))


def columns(b, rng, v):
    b.lighter = v < 3
    if v == 0:
        drum(b, rng, placed(-.22, .22, -.01, .06, .4), .155, .44)
        drum(b, rng, placed(-.20, -.12, .150, 1.5708, -.30), .150, .40, swatch='marble_worn')
        capital(b, rng, placed(.29, .23, .02, .42, 1.1), .105)
        spots = [(-.26, .25, .42, .07), (-.02, -.18, .295, .08), (.12, -.20, .29, .05)]
        clear = [(-.22, .22, .17), (0, -.17, .2), (.29, .23, .17)]
    elif v == 1:
        drum(b, rng, placed(-.38, .06, .135, 1.5708, .30), .135, .52)
        drum(b, rng, placed(.27, -.24, -.01, -.10, 1.4), .14, .26, swatch='marble_worn')
        b.slab(placed(-.22, -.28, .045, .06, .5), (.30, .24, .09), 'marble_worn', rng, rough=.03)
        b.slab(placed(-.20, -.27, .125, -.05, .9), (.21, .18, .07), 'marble', rng, rough=.03)
        spots = [(-.18, .12, .265, .08), (.0, .17, .265, .06), (.24, -.22, .235, .07), (-.24, -.26, .158, .05)]
        clear = [(-.2, .1, .18), (0, .15, .18), (.27, -.24, .16), (-.22, -.28, .19)]
    elif v == 2:
        drum(b, rng, placed(-.23, -.20, -.01, -.05, .2), .15, .34)
        drum(b, rng, placed(-.02, -.37, .11, 1.5708, .12), .11, .28, swatch='marble_worn')
        spots = [(-.26, -.17, .325, .065), (.10, -.35, .215, .05)]
        clear = [(-.23, -.20, .17), (.1, -.35, .16)]
    else:
        drum(b, rng, placed(-.06, -.05, .085, 1.40, .7), .09, .19, swatch='marble')
        spots, clear = [(.0, .0, .165, .04)], [(0, 0, .13)]
    for x, y, z, r in spots:
        b.moss((x, y, z), r, rng, 'moss', height=.028)
    for x, y, r in clear[:3]:
        drift(b, rng, (x + rng.uniform(-.04, .04), y - r * .45), r * .85, height=.035)
    scatter(b, rng, (6, 5, 5, 3)[v], ('marble', 'marble_worn'), (.022, .05), keep=clear, reach=.44 if v != 3 else .3)


def coin(b, rng, place, size=.034):
    rim = [(size * .95, 0, .3), (size, .008, .75), (size * .88, .012, 1), (size * .76, .0095, .6)]
    if b.lighter:
        rim = [rim[0], (size, .012, .94)]
    b.turned(rim, place, 'gold', sides=9 if b.lighter else 10, cap_light=.40 if b.lighter else None)


def chest(b, rng, at, turn, size, lid, *, tilt=0.0, roll=0.0, sunk=0.0, gold=34):
    """An iron-bound sea chest; lid is how far open, 0 shut and 1 thrown back."""
    base = placed(at[0], at[1], -sunk, tilt, turn, roll)
    at_ = lambda p: base(V(p) * size)
    long, deep, tall = .56, .34, .20
    seat = lambda c: (lambda p: at_(V(p) + V(c)))
    for i in range(3):        # planks, each its own board, round an open middle
        z = tall * (i + .5) / 3
        for y in (-deep / 2, deep / 2):
            b.slab(seat((rng.uniform(-.004, .004), y, z)), (long, .032, tall / 3 - .003), 'plank', rng, bevel=.006, rough=.008, light=(.2, .85))
        for x in (-long / 2 + .012, long / 2 - .012):
            b.slab(seat((x, 0, z)), (.030, deep - .02, tall / 3 - .003), 'plank', rng, grain=1, bevel=.006, rough=.008, light=(.2, .8))
    b.slab(seat((0, 0, .018)), (long - .02, deep - .02, .03), 'plank_dark', rng, bevel=.005)
    for x in (-long / 2 + .035, 0, long / 2 - .035):
        for y in (-deep / 2 - .013, deep / 2 + .013):
            b.slab(seat((x, y, tall / 2)), (.055, .016, tall + .012), 'brass', rng, grain=2, bevel=.005, light=(.3, .9))
    # The lid turns on the back edge.
    hinge = Matrix.Translation((0, deep / 2, tall)) @ Matrix.Rotation(-1.95 * lid, 4, 'X')
    boards, r = 6, deep / 2
    curve = lambda a, k=1.0: V((0, -r - math.cos(a) * r * k, math.sin(a) * r * .80 * k + .012))
    for i in range(boards):
        a0, a1 = math.pi * i / boards, math.pi * (i + 1) / boards
        mid, d = curve((a0 + a1) / 2, .97), curve(a1) - curve(a0)
        m = hinge @ Matrix.Translation(mid) @ Matrix.Rotation(math.atan2(d.z, d.y), 4, 'X')
        b.slab(lambda p, m=m: at_(m @ V(p)), (long, d.length - .002, .028), 'plank', rng, bevel=.006, rough=.008, light=(.3, .95))
    for x in (-long / 2 + .012, long / 2 - .012):
        n, ps, us, vs = 12, [], [], []
        for dx in (-.013, .013):
            for k in range(n + 1):
                p = curve(math.pi * k / n, .92)
                ps.append(at_(hinge @ V((x + dx, p.y, p.z))))
                us.append(wave(p.z * 9))
                vs.append(.3 + 2 * p.z)
        faces = [tuple(range(n + 1)), tuple(reversed(range(n + 1, 2 * n + 2)))] + [(k, n + 1 + k, n + 2 + k, k + 1) for k in range(n)] + [(n, 2 * n + 1, n + 1, 0)]
        b.island(ps, faces, 'plank_dark', us, vs)
    for x in (-long / 2 + .035, 0, long / 2 - .035):
        n, ps, us, vs = 12, [], [], []
        for k in range(n + 1):
            a = math.pi * k / n
            for dx, s in ((-.028, 1.02), (.028, 1.02), (.028, 1.12), (-.028, 1.12)):
                p = curve(a, s)
                ps.append(at_(hinge @ V((x + dx, p.y, p.z))))
                us.append(wave(k / n * 2 + dx * 6))
                vs.append(.35 + .55 * math.sin(a) + (.1 if s > 1.05 else -.1))
        faces = [(i * 4 + j, i * 4 + (j + 1) % 4, i * 4 + 4 + (j + 1) % 4, i * 4 + 4 + j) for i in range(n) for j in range(4)] + [(3, 2, 1, 0), tuple(n * 4 + j for j in range(4))]
        b.island(ps, faces, 'brass', us, vs)
    b.slab(seat((0, -deep / 2 - .024, tall - .018)), (.075, .018, .075), 'gold', rng, grain=2, bevel=.008, light=(.4, 1))
    if gold:
        top = []
        b.rock(at_((0, 0, tall * .60)), (long * .43 * size, deep * .40 * size, .075 * size), 'gold', rng, detail=2 if b.lighter else 3, rough=.25, light=(.15, .7), sink=.5)
        for k in range(gold):
            q, d = rng.uniform(0, TAU), math.sqrt(rng.random())
            top.append(at_((math.cos(q) * d * long * .40, math.sin(q) * d * deep * .36, tall * .60 + .075 * math.sqrt(1 - d * d * .9) + .004)))
        for p in top:
            coin(b, rng, placed(p.x, p.y, p.z, rng.uniform(-.55, .55), rng.uniform(0, TAU)), .036 * size)
        for k in range(3):
            p = at_((rng.uniform(-.16, .16), rng.uniform(-.07, .07), tall * .60 + .070))
            b.crystal((p.x, p.y, p.z), .024 * size, .055 * size, rng.uniform(.2, 1), rng.uniform(0, TAU), ('gem_red', 'gem_blue')[k % 2], rng)


def spilled(b, rng, count, at, reach):
    for _ in range(count):
        q, d = rng.uniform(0, TAU), reach * math.sqrt(rng.random())
        x, y = clamp(at[0] + math.cos(q) * d, -.44, .44), clamp(at[1] + math.sin(q) * d, -.44, .44)
        coin(b, rng, placed(x, y, .002, rng.uniform(-.22, .22), rng.uniform(0, TAU)), rng.uniform(.030, .037))


def chests(b, rng, v):
    b.lighter = v < 3
    if v == 0:
        chest(b, rng, (-.04, .06), .30, 1.0, .92, tilt=-.06)
        spilled(b, rng, 16, (.10, -.32), .17)
        b.crystal((.27, -.24), .026, .06, .7, 1, 'gem_red', rng)
        drift(b, rng, (-.27, -.05), .16)
    elif v == 1:
        chest(b, rng, (.03, .05), -.42, 1.02, .0, tilt=.20, roll=.10, sunk=.04, gold=0)
        drift(b, rng, (.24, .02), .23, height=.10)
        drift(b, rng, (-.21, -.10), .18, height=.05)
        spilled(b, rng, 9, (-.08, -.31), .13)
        b.rock((-.34, .31, 0), (.09, .08, .07), 'rock_warm', rng, detail=2)
    elif v == 2:
        chest(b, rng, (-.19, -.17), .80, .82, .80, tilt=.08)
        spilled(b, rng, 13, (.13, -.33), .13)
        drift(b, rng, (-.33, -.28), .14)
    else:
        spilled(b, rng, 22, (0, 0), .20)
        b.rock((0, .02, -.006), (.12, .10, .045), 'gold', rng, detail=3, rough=.25, light=(.15, .75), sink=.4)
        for k in range(12):
            q, d = k * 2.4, .09 * math.sqrt(k / 12)
            coin(b, rng, placed(math.cos(q) * d, .02 + math.sin(q) * d, .048 - d * .2, rng.uniform(-.5, .5), q), .035)
        b.crystal((.06, -.06, .02), .026, .06, .8, 1, 'gem_blue', rng)
        b.crystal((-.09, .07, .02), .024, .055, .9, 4, 'gem_red', rng)


STYLES = {
    'kelp': kelp, 'ribbon_weed': ribbon, 'pondweed': milfoil, 'sunken_log': log, 'drowned_roots': roots, 'mossy_boulders': boulders,
    'branch_coral': branch_coral, 'brain_coral': brain_coral, 'sea_fan': sea_fan, 'starfish': stars, 'giant_clam': clams, 'treasure_chest': chests,
    'ice_shards': ice, 'sunken_jars': jars, 'mineral_terrace': mineral, 'lava_vent': vents, 'tube_worms': worms, 'fallen_column': columns,
}


# ------------------------------------------------------------- output ---
def shared_material():
    mat = bpy.data.materials.new('UnderwaterDecorations')
    mat.use_nodes = True
    nodes, links = mat.node_tree.nodes, mat.node_tree.links
    shader = next(n for n in nodes if n.type == 'BSDF_PRINCIPLED')

    def image(name, color):
        node = nodes.new('ShaderNodeTexImage')
        node.image = bpy.data.images.load(str(TEXTURES / f'{name}.png'), check_existing=True)
        if not color:
            node.image.colorspace_settings.name = 'Non-Color'
        return node
    links.new(image('albedo', True).outputs['Color'], shader.inputs['Base Color'])
    split = nodes.new('ShaderNodeSeparateColor')
    links.new(image('orm', False).outputs['Color'], split.inputs[0])
    links.new(split.outputs[1], shader.inputs['Roughness'])
    links.new(split.outputs[2], shader.inputs['Metallic'])
    bump = nodes.new('ShaderNodeNormalMap')
    links.new(image('normal', False).outputs['Color'], bump.inputs['Color'])
    links.new(bump.outputs['Normal'], shader.inputs['Normal'])
    return mat


def cap_uvs(coords):
    """Separate flat samples locally on a cap, leaving the adjoining side alone."""
    a, b, c = coords
    if abs((b - a).cross(c - a)) > 1e-6:
        return coords
    tip = max(range(3), key=lambda i: (coords[i - 1] - coords[i - 2]).length_squared)
    edge = coords[tip - 1] - coords[tip - 2]
    if edge.length < .001:
        center = V(tuple(clamp(x, .015, .985) for x in a))
        return [center + V(d) for d in ((-.012, -.012), (.012, -.012), (0, .012))]
    delta = V((-edge.y, edge.x)).normalized() * .018
    if delta.dot(coords[tip] - V((.5, .5))) > 0:
        delta.negate()
    coords[tip] = V(tuple(clamp(x, .001, .999) for x in coords[tip] + delta))
    return coords


def build(b, name, material):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(b.points, [], b.faces)
    mesh.materials.append(material)
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()
    uv = mesh.uv_layers.new(name='UVMap')
    normals = [UP] * len(mesh.loops)
    for face, cell, smooth in zip(mesh.polygons, b.cells, b.smooth):
        cy, cx = divmod(cell, GRID)
        coords = [b.uvs[i] for i in face.vertices]
        if b.lighter:
            coords = cap_uvs([V(uv) for uv in coords])
        for loop, coord in zip(face.loop_indices, coords):
            i = mesh.loops[loop].vertex_index
            u, v = (INSET + (1 - 2 * INSET) * t for t in coord)
            uv.data[loop].uv = ((cx + u) / GRID, 1 - (cy + 1 - v) / GRID)
            n = V(mesh.vertices[i].normal if smooth else face.normal)
            n = n * (1 - b.lifts[i]) + UP * b.lifts[i]
            if b.lighter and n.dot(face.normal) < .01:
                n = n.lerp(face.normal, .55)
            normals[loop] = n.normalized() if n.length > 1e-6 else UP
    for face in mesh.polygons:
        face.use_smooth = True
    mesh.normals_split_custom_set(normals)
    if any(b.winds):
        attribute = mesh.attributes.new('_WIND', 'FLOAT', 'POINT')
        attribute.data.foreach_set('value', [clamp(w) for w in b.winds])
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def export(obj, path, glows=False):
    """A GLB of one piece at the tile's middle, naming the shared textures."""
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB', use_selection=True, use_active_scene=True, export_animations=False, export_normals=True,
                              export_texcoords=True, export_tangents=True, export_yup=True, export_attributes=True, export_materials='PLACEHOLDER')
    raw = path.read_bytes()
    length = struct.unpack_from('<I', raw, 12)[0]
    data, rest = json.loads(raw[20:20 + length]), raw[20 + length:]
    data['images'] = [{'uri': f'{TEXTURE_URI}{n}.png', 'mimeType': 'image/png'} for n in ('albedo', 'normal', 'orm')]
    data['samplers'] = [{'magFilter': 9729, 'minFilter': 9987, 'wrapS': 33071, 'wrapT': 33071}]
    data['textures'] = [{'source': i, 'sampler': 0} for i in range(3)]
    data['materials'] = [{'name': 'UnderwaterDecorations', 'normalTexture': {'index': 1}, 'occlusionTexture': {'index': 2, 'strength': .8},
                          'pbrMetallicRoughness': {'baseColorTexture': {'index': 0}, 'metallicRoughnessTexture': {'index': 2}}}]
    if glows:
        data['images'].append({'uri': TEXTURE_URI + 'emissive.png', 'mimeType': 'image/png'})
        data['textures'].append({'source': 3, 'sampler': 0})
        data['materials'][0].update(emissiveTexture={'index': 3}, emissiveFactor=[.8, .8, .8])
    for mesh in data['meshes']:
        assert len(mesh['primitives']) == 1 and 'TANGENT' in mesh['primitives'][0]['attributes'], obj.name
        mesh['primitives'][0]['material'] = 0
    text = json.dumps(data, separators=(',', ':')).encode()
    text += b' ' * (-len(text) % 4)
    path.write_bytes(raw[:8] + struct.pack('<I', 20 + len(text) + len(rest)) + struct.pack('<I', len(text)) + b'JSON' + text + rest)


def main():
    args = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    chosen = [s for s in STYLES if not args or s in args]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    MODELS.mkdir(parents=True, exist_ok=True)
    material = shared_material()
    for row, (style, author) in enumerate(STYLES.items()):
        if style not in chosen:
            continue
        for v in range(4):
            b = Piece()
            author(b, random.Random(sum(map(ord, style)) * 131 + v * 977), v)
            low, high = b.bounds()
            name = f'{style}_{v + 1:02d}'
            print(f'{name}: {len(b.faces)} triangles, x {low[0]:.2f}..{high[0]:.2f} y {low[1]:.2f}..{high[1]:.2f} z {low[2]:.3f}..{high[2]:.2f}', flush=True)
            assert max(map(abs, low[:2] + high[:2])) < .72 and high[2] < .8, name
            for p in b.points:
                p.x, p.y, p.z = within(p.x), within(p.y), max(p.z, -.012)
            obj = build(b, name, material)
            export(obj, MODELS / f'{name}.glb', glows=style == 'lava_vent')
            obj.location = (v * 1.3, -row * 1.3, 0)
    if len(chosen) == len(STYLES):
        bpy.context.preferences.filepaths.save_version = 0
        bpy.ops.wm.save_as_mainfile(filepath=str(BLEND), relative_remap=True, compress=True)


if __name__ == '__main__':
    main()
