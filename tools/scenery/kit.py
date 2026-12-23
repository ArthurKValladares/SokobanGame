"""The shapes that every free-standing scenery model is built from.

Runs inside Blender for tools/make_scenery_models.py. A Kit collects islands
of triangles that wear the swatches of tools/paint_scenery_atlas.py: v is how
much light a point should hold, from 0 in a crevice to 1 on a crown, and u
runs across the swatch's brushwork. One cell of paint covers about a tile and
is folded back and forth over anything longer.

Z is up, the front of a model faces -Y and the ground is Z = 0. Lengths are in
tiles.
"""
import ast
from contextlib import contextmanager
import math
from pathlib import Path
import random

import bmesh
import bpy
from mathutils import Euler, Matrix, Vector, noise
from mathutils.bvhtree import BVHTree

ROOT = Path(__file__).resolve().parents[2]
TAU, V, UP = math.tau, Vector, Vector((0, 0, 1))
COLUMNS, ROWS, INSET = 8, 16, .035


def swatch_names():
    tree = ast.parse((ROOT / 'tools/paint_scenery_atlas.py').read_text(encoding='utf-8'))
    for node in tree.body:
        if isinstance(node, ast.Assign) and getattr(node.targets[0], 'id', '') == 'SWATCHES':
            return [key.value for key in node.value.keys]
    raise RuntimeError('SWATCHES not found')


SWATCH = {name: index for index, name in enumerate(swatch_names())}
GLOWING = {index for name, index in SWATCH.items() if name.startswith('glow_')}


def clamp(x, low=0.0, high=1.0):
    return max(low, min(high, x))


def step(low, high, x):
    t = clamp((x - low) / (high - low))
    return t * t * (3 - 2 * t)


def fold(x):
    """0 to 1 over the first cell of paint, back to 0 over the second."""
    return 1 - abs(x % 2 - 1)


def lerp(values, t):
    f = clamp(t) * (len(values) - 1)
    i = min(int(f), len(values) - 2)
    return values[i] + (values[i + 1] - values[i]) * (f - i)


def lumps(p, seed, scale=1.0):
    return noise.noise(V(p) * scale + V((seed * 7.31, seed * 3.17, seed * 5.71)))


def spline(points, count):
    p = [V(q) for q in points]
    p = [p[0] * 2 - p[1]] + p + [p[-1] * 2 - p[-2]]
    out = []
    for k in range(count):
        f = k / (count - 1) * (len(p) - 3)
        i = min(int(f), len(p) - 4)
        t, (a, b, c, d) = f - i, p[i:i + 4]
        out.append(.5 * (b * 2 + (c - a) * t + (a * 2 - b * 5 + c * 4 - d) * t * t + (b * 3 - a - c * 3 + d) * t ** 3))
    return out


def polar(r, degrees, z=0.0):
    a = math.radians(degrees)
    return V((r * math.cos(a), r * math.sin(a), z))


def rings(count, sides, close=False):
    return [(i * sides + k, i * sides + (k + 1) % sides, (i + 1) * sides + (k + 1) % sides, (i + 1) * sides + k)
            for i in range(count - (0 if close else 1)) for k in range(sides)]


_spheres = {}

# These models use the lighter construction below. Keep the original recipes
# for small props and models whose ornaments depend on a particular ring.
LIGHTER_MODELS = {
    'anywhere_hot_air_balloon', 'anywhere_hot_air_balloon_blue', 'anywhere_rock_spire',
    'autumn_barn', 'autumn_pumpkin_patch', 'beach_hut', 'beach_lighthouse',
    'bog_glowing_mushrooms', 'canyon_broken_wagon', 'canyon_mine_entrance',
    'desert_adobe_house', 'desert_stone_face', 'highland_ruined_watchtower',
    'jungle_step_pyramid', 'jungle_stone_head', 'marble_round_temple',
    'marble_triumphal_arch', 'meadow_well', 'meadow_windmill', 'snow_log_cabin',
    'volcanic_stone_forge',
}


def sphere(detail):
    if detail not in _spheres:
        bm = bmesh.new()
        if detail == 'masonry':
            # Three eight-sided courses give small stones broad flat faces.
            bmesh.ops.create_uvsphere(bm, u_segments=8, v_segments=4, radius=1)
            bm.verts.index_update()
        else:
            bmesh.ops.create_icosphere(bm, subdivisions=detail, radius=1)
        _spheres[detail] = [v.co.normalized() for v in bm.verts], [tuple(v.index for v in f.verts) for f in bm.faces]
        bm.free()
    return _spheres[detail]


class Kit:
    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.lighter = seed in LIGHTER_MODELS
        self.T = Matrix()
        self.sway = None    # a function of a point's place: how far the wind moves it
        self.points, self.uvs, self.winds, self.hints = [], [], [], []
        self.faces, self.cells, self.shade = [], [], []

    @contextmanager
    def at(self, at=(0, 0, 0), rot=(0, 0, 0), size=1):
        old = self.T
        size = (size,) * 3 if isinstance(size, (int, float)) else size
        self.T = old @ Matrix.LocRotScale(V(at), Euler([math.radians(a) for a in rot]), V(size))
        yield self
        self.T = old

    def mesh(self, points, faces, swatch, us, vs, *, shade='smooth', closed=True, hints=None, blend=0.0, extra=0.0):
        """Add one island. shade: smooth, auto (creases stay sharp) or flat.
        Closed islands are turned to face outward; open ones must already."""
        base, place = len(self.points), [self.T @ V(p) for p in points]
        turn = self.T.to_3x3()
        cells = [SWATCH[c] for c in swatch] if isinstance(swatch, list) else [SWATCH[swatch]] * len(faces)
        tris = [(face[0], face[k], face[k + 1], c) for face, c in zip(faces, cells) for k in range(1, len(face) - 1)]
        if closed:
            middle = sum(place, V((0, 0, 0))) / len(place)
            flip = sum((place[a] - middle).dot((place[b] - middle).cross(place[c] - middle)) for a, b, c, _ in tris) < 0
        else:
            flip = turn.determinant() < 0
        for a, b, c, cell in tris:
            if (place[b] - place[a]).cross(place[c] - place[a]).length < 1e-8:
                continue
            self.faces.append((base + a, base + c, base + b) if flip else (base + a, base + b, base + c))
            self.cells.append(cell)
            self.shade.append(shade)
        self.points += place
        self.uvs += [(fold(u), clamp(v)) for u, v in zip(us, vs)]
        for i, p in enumerate(place):
            w = self.sway(p) if self.sway else 0.0
            self.winds.append(clamp(w + (extra[i] if isinstance(extra, list) else extra) * (w > 0)))
            h = hints[i] if isinstance(hints, list) else hints
            self.hints.append(((turn @ V(h)).normalized() if h else UP, blend if h else 0.0))

    # ------------------------------------------------------- round things ---
    def limb(self, points, radii, swatch, *, sides=8, steps=None, light=(.15, .9), grain='along', bark=0.0, bump=None,
             caps=(True, True), cut=None, scale=.9, turns=2, shade='smooth', smooth=True):
        """A round stem along a curve. grain 'along' lays the paint's strokes
        down its length as bark is, 'up' runs from dark to light along it."""
        radii = radii if isinstance(radii, (list, tuple)) else [radii, radii]
        points = [V(p) for p in points]
        steps = steps or (2 if len(points) == 2 and not bark else max(len(points) * 3 - 2, 5))
        if self.lighter:
            # Leave the ends of poles, join points and cut faces in place.
            steps = min(steps, max(len(points), round(steps * .60)))
            diameter = max(radii) * 2
            sides = min(sides, 5 if diameter < .07 else 8 if diameter < .25 else 12)
        path = spline(points, steps) if smooth else points
        steps = len(path)
        seed, shift = self.rng.uniform(0, 90), self.rng.uniform(0, 2)
        ps, us, vs, side, far = [], [], [], None, 0.0
        for i, c in enumerate(path):
            f = i / (steps - 1)
            t = (path[min(i + 1, steps - 1)] - path[max(i - 1, 0)]).normalized()
            side = (t.orthogonal() if side is None else side - t * side.dot(t)).normalized()
            up = t.cross(side)
            far += (c - path[i - 1]).length if i else 0
            for k in range(sides):
                q = k * TAU / sides
                n = side * math.cos(q) + up * math.sin(q)
                r = lerp(radii, f)
                if bark:
                    r *= 1 + bark * (1.5 * lumps(n + V((0, 0, f * 3)), seed, 1.3) + .5 * math.sin(q * 5 + 3 * lumps((f * 4, 0, 0), seed)))
                if bump:
                    r *= bump(f, q)
                ps.append(c + n * r)
                sky = .5 + .5 * n.z
                if grain == 'along':
                    us.append(far / scale + shift + .1 * math.sin(q))
                    tone = .45 * sky + .30 * fold(q / TAU * 4 + shift) + .25 * f + .25 * lumps(n * .8 + V((0, 0, far * 2)), seed + 4)
                else:
                    us.append(q / TAU * turns * 2 + shift)
                    tone = .72 * f + .28 * sky
                vs.append(light[0] + (light[1] - light[0]) * tone)
        faces, cells = rings(steps, sides), [swatch] * ((steps - 1) * sides)
        for end in (0, 1):
            if not caps[end]:
                continue
            ring = (steps - 1) * sides * end
            t = (path[-1] - path[-2] if end else path[0] - path[1]).normalized()
            r = radii[-1 if end else 0]
            if cut:     # sawn flat: its own ring of points keeps the edge crisp
                self.disc(path[-1 if end else 0], t, [ps[ring + k] for k in range(sides)], cut)
                continue
            ps.append(path[-1 if end else 0] + t * r * .45)
            us.append(us[ring])
            vs.append(max(vs[ring:ring + sides]) if end else vs[ring])
            faces += [(ring + k, ring + (k + 1) % sides, len(ps) - 1)[::1 if end else -1] for k in range(sides)]
            cells += [swatch] * sides
        if cut or not all(caps):
            # The tube alone is open; its winding is right already, or all wrong.
            a, b, c = (ps[j] for j in faces[0][:3])
            if (b - a).cross(c - a).dot(a - path[0]) < 0:
                faces = [f[::-1] for f in faces]
            self.mesh(ps, faces, cells, us, vs, shade=shade, closed=False)
        else:
            self.mesh(ps, faces, cells, us, vs, shade=shade)
        return path

    def on(self, ps, faces):
        """Find places on a shape just made: call with a point and a direction."""
        tree = BVHTree.FromPolygons(ps, faces)

        def hit(at, way, lift=0.0):
            p, n, _, _ = tree.ray_cast(V(at), V(way).normalized())
            if p is None:
                return None, None
            n = -n if n.dot(V(way)) > 0 else n
            return p + n * lift, n
        return hit

    def disc(self, at, out, rim, swatch, *, light=(0, 1), lift=.0):
        """A flat face inside `rim`, painted straight across: sawn wood, water."""
        at, out = V(at), V(out).normalized()
        x = out.orthogonal().normalized()
        y = out.cross(x)
        far = max((V(p) - at).length for p in rim) * 1.02
        ps = [V(p) + out * lift for p in rim] + [at + out * lift]
        us = [.5 + .5 * (p - at).dot(x) / far for p in ps]
        vs = [light[0] + (light[1] - light[0]) * (.5 + .5 * (p - at).dot(y) / far) for p in ps]
        n = len(rim)
        faces = [(k, (k + 1) % n, n) for k in range(n)]
        if (ps[1] - ps[0]).cross(ps[n] - ps[0]).dot(out) < 0:
            faces = [f[::-1] for f in faces]
        self.mesh(ps, faces, swatch, us, vs, closed=False, shade='flat')

    def pool(self, at, radius, swatch, *, sides=22, light=(.3, .8), wobble=.0):
        seed = self.rng.uniform(0, 90)
        rim = [V(at) + polar(radius * (1 + wobble * lumps(polar(1, k * 360 / sides), seed, 1.6)), k * 360 / sides) for k in range(sides)]
        self.disc(at, UP, rim, swatch, light=light)

    def turned(self, profile, swatch, *, sides=18, light=(.15, .95), turns=2, climb=.45, wobble=0.0, crisp=38, bump=None, caps=True, grain='round'):
        """A form turned round Z from (radius, height) rings, bottom to top.
        Corners sharper than `crisp` degrees stay sharp. grain 'up' lays the
        strokes up it, as bark on a stump."""
        if self.lighter and (caps or swatch != 'iron'):
            radius = max(p[0] for p in profile)
            sides = min(sides, 10 if radius < .15 else 16 if radius < .5 else 28)
        prof = [V((r, z)) for r, z in profile]
        low, high = min(p.y for p in prof), max(p.y for p in prof)
        runs, run = [], [0]
        for i in range(1, len(prof)):
            run.append(i)
            if i < len(prof) - 1:
                a, b = prof[i] - prof[i - 1], prof[i + 1] - prof[i]
                if a.length > 1e-6 and b.length > 1e-6 and math.degrees(a.angle(b)) > crisp:
                    runs.append(run)
                    run = [i]
        runs.append(run)
        seed, shift = self.rng.uniform(0, 90), self.rng.uniform(0, 2)
        for run in runs:
            ps, us, vs = [], [], []
            for i in run:
                a, b = prof[max(i - 1, run[0])], prof[min(i + 1, run[-1])]
                slope = clamp((a.x - b.x) / max((b - a).length, 1e-6), -1, 1)     # 1 faces the sky
                for k in range(sides):
                    q = k * TAU / sides
                    n = V((math.cos(q), math.sin(q), prof[i].y * 2))
                    r = prof[i].x * (1 + wobble * lumps(n, seed, 1.5)) * (bump(i, q) if bump else 1)
                    ps.append(V((n.x * r, n.y * r, prof[i].y)))
                    us.append(prof[i].y / .9 + prof[i].x * .5 + shift if grain == 'up' else q / TAU * turns * 2 + shift)
                    tone = climb * (prof[i].y - low) / max(high - low, 1e-6) + (1 - climb) * (.5 + .5 * slope) + .22 * lumps(n, seed + 3, 1.7)
                    if grain == 'up':
                        tone = .55 * tone + .30 * fold(q / TAU * 6) + .3 * lumps(n, seed + 6, 2.4)
                    vs.append(light[0] + (light[1] - light[0]) * tone)
            faces = rings(len(run), sides)
            self.mesh(ps, faces, swatch, us, vs, closed=False)
        for i, out in ((0, -UP), (-1, UP)):
            if caps and prof[i].x > .004:
                rim = [V((math.cos(k * TAU / sides), math.sin(k * TAU / sides), 0)) * prof[i].x + UP * prof[i].y for k in range(sides)]
                self.disc(UP * prof[i].y, out, rim, swatch, light=(light[0] * .5 + light[1] * .35, light[1]) if i else (light[0], light[0] + .15))

    def ring(self, at, radius, thick, swatch, *, rot=(0, 0, 0), arc=(0, 360), count=20, sides=7, light=(.2, .9), grain='along', bump=None):
        if self.lighter:
            count = min(count, 12 if radius < .18 else 18 if radius < .55 else 24)
            sides = min(sides, 5 if thick < .05 else 6)
        with self.at(at, rot):
            a, b = arc
            if b - a >= 360:
                seed, ps, us, vs = self.rng.uniform(0, 2), [], [], []
                turn = self.T.to_3x3()
                for i in range(count):
                    out = polar(1, i * 360 / count)
                    for k in range(sides):
                        q = k * TAU / sides
                        n = out * math.cos(q) + UP * math.sin(q)
                        ps.append(out * radius + n * thick * (bump(i / count, q) if bump else 1))
                        sky = .5 + .5 * (turn @ n).normalized().z
                        us.append(i * radius * TAU / count / .9 + seed)
                        vs.append(light[0] + (light[1] - light[0]) * (.7 * sky + .3 * fold(q / TAU * 4)))
                faces = [tuple(j % (count * sides) for j in f) for f in rings(count, sides, True)]
                self.mesh(ps, faces, swatch, us, vs)
            else:
                self.limb([polar(radius, a + (b - a) * i / count) for i in range(count + 1)], thick, swatch, sides=sides, steps=count + 1, light=light, grain=grain, bump=bump)

    def ball(self, at, size, swatch, *, detail=2, rough=0.0, light=(.15, .95), turns=2, hint=None, scale=1.6, shade='smooth'):
        """A soft lump. size is one radius or three."""
        size = V((size,) * 3) if isinstance(size, (int, float)) else V(size)
        dirs, faces = sphere(detail)
        seed = self.rng.uniform(0, 90)
        ps, us, vs = [], [], []
        for n in dirs:
            r = 1 + rough * (1.4 * lumps(n, seed, scale) + .5 * lumps(n, seed + 3, scale * 2.4))
            ps.append(V(at) + V((n.x * size.x, n.y * size.y, n.z * size.z)) * r)
            us.append(math.atan2(n.y, n.x) / TAU * turns * 2 + seed)
            vs.append(light[0] + (light[1] - light[0]) * clamp(.5 + .5 * n.z + .22 * lumps(n, seed + 9, 2.2)))
        # Longitude jumps where it wraps; folding hides that only at whole turns.
        self.mesh(ps, faces, swatch, us, vs, shade=shade, hints=hint, blend=.5 if hint else 0)
        return ps, faces

    # ------------------------------------------------------------- stone ---
    def rock(self, at, size, swatch, *, detail=3, rough=.16, planes=9, chunky=.72, light=(.12, .95), rot=0, top=None, thick=.05, start=.45, bands=0.0):
        """A worn stone: size is its full (x, y, z). Broad planes are cut from
        it as a mason would. `top` drapes moss or snow over what faces up.
        `bands` lays a layered swatch level through it, that many to a tile."""
        rng, seed = self.rng, self.rng.uniform(0, 90)
        cuts = [(V((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(.15, .7))).normalized(), rng.uniform(.70, .92)) for _ in range(planes)]
        turn = Matrix.Rotation(math.radians(rot) + rng.uniform(-.2, .2), 3, 'Z')
        if self.lighter:
            if detail == 2 and max(size) < .72:
                detail = 'masonry'
            elif detail > 3 or (detail == 3 and max(size) < .6):
                detail -= 1
        dirs, faces = sphere(detail)
        ps, us, vs = [], [], []
        for n in dirs:
            # Somewhere between a ball and a box, so stones stack.
            p = V([math.copysign(abs(x) ** chunky, x) for x in n])
            p *= 1 + rough * (1.3 * lumps(n, seed, 1.3) + .5 * lumps(n, seed + 3, 3.1))
            for plane, cut in cuts:
                over = p.dot(plane) - cut
                if over > 0:
                    p -= plane * over * .85
            q = V((p.x * size[0], p.y * size[1], p.z * size[2])) * .5
            ps.append(V(at) + turn @ q)
            if bands:
                us.append(math.atan2(n.y, n.x) / TAU * 4 * max(1, round(max(size[:2]))))
                vs.append(light[0] + (light[1] - light[0]) * clamp(.10 + .8 * fold(ps[-1].z * bands + .25 * lumps(n, seed, 1.2)) + .16 * n.z))
            else:
                us.append(math.atan2(n.y, n.x) / TAU * 4 + .3 * n.z)
                vs.append(light[0] + (light[1] - light[0]) * clamp(.46 + .42 * n.z + .42 * lumps(n, seed + 9, 2.0)))
        self.mesh(ps, faces, swatch, us, vs, shade='auto')
        if top:
            self.drape(ps, faces, top, thick, start, **({'light': (.12, .72)} if top == 'moss' else {}))
        return ps, faces

    def drape(self, ps, faces, swatch, thick=.05, start=.45, *, ragged=.5, light=(.25, .95), lift=.35):
        """Moss, turf or snow lying on the upward faces of what was just made."""
        seed = self.rng.uniform(0, 90)
        turn = self.T.to_3x3()
        ns = [V((0, 0, 0)) for _ in ps]
        middle = sum(ps, V((0, 0, 0))) / len(ps)
        for f in faces:
            n = (ps[f[1]] - ps[f[0]]).cross(ps[f[2]] - ps[f[0]])
            if n.dot(sum((ps[i] for i in f), V((0, 0, 0))) / len(f) - middle) < 0:
                n = -n
            for i in f:
                ns[i] += n
        ns = [n.normalized() if n.length else UP.copy() for n in ns]
        world = [(turn @ n).normalized() for n in ns]
        held = [step(start - .16, start + .22, n.z + ragged * .5 * lumps(p, seed, 3.2) + ragged * .25 * lumps(p, seed + 2, 8)) for p, n in zip(ps, world)]
        out = [p + n * (thick * w * (.8 + .5 * lumps(p, seed + 5, 5)) - .012 * (w <= 0)) for p, n, w in zip(ps, ns, held)]
        keep = [f for f in faces if max(held[i] for i in f) > .02]
        if not keep:
            return
        index = {i: k for k, i in enumerate(sorted({i for f in keep for i in f}))}
        a, b, c = keep[0][:3]
        if (ps[b] - ps[a]).cross(ps[c] - ps[a]).dot(ns[a]) < 0:
            keep = [f[::-1] for f in keep]
        used = list(index)
        self.mesh([out[i] for i in used], [tuple(index[i] for i in f) for f in keep], swatch, [ps[i].x * 1.1 + ps[i].y * .6 + seed for i in used],
                  [light[0] + (light[1] - light[0]) * clamp(.15 + .55 * held[i] + .5 * lumps(ps[i], seed + 7, 3) + .2 * (world[i].z - .5)) for i in used],
                  closed=False, hints=UP, blend=lift)

    def block(self, at, size, swatch, *, rot=(0, 0, 0), bevel=.03, wear=.0, light=(.2, .9), grain=0, cuts=None, tone=None, scale=.9, shade='auto', top=None, thick=.04):
        """A hewn block, beam or plank. The strokes run down axis `grain`."""
        rng = self.rng
        with self.at(at, rot):
            bm = bmesh.new()
            bmesh.ops.create_cube(bm, size=1)
            for v in bm.verts:
                v.co = V((v.co.x * size[0], v.co.y * size[1], v.co.z * size[2]))
            bevel = min(bevel, min(size) * .32)
            bevel_axis = None
            if self.lighter:
                # Retain the bevel on structural pieces. Sub-pixel trim and
                # narrow straps read as straight planks at board scale.
                if min(size) < .038 or bevel < .0075 or max(size) < .16:
                    bevel = 0
                elif max(size) > 2 * min(size) or (cuts == 2 and swatch.startswith('stone_ruin')):
                    # On planks and courses the two ends sit against other
                    # pieces. Keep the long bevels and omit the end chamfers.
                    bevel_axis = max(range(3), key=lambda i: size[i])
                # Bisect only the long spans. This keeps grain changes along
                # boards without cutting every bevel on all three axes.
                limits = cuts if isinstance(cuts, (tuple, list)) else (3 if cuts is None else cuts,) * 3
                cuts = tuple(min(int(s / .72), 3, n) for s, n in zip(size, limits))
            if bevel > 0:
                edges = [e for e in bm.edges if bevel_axis is None or e.verts[0].co[bevel_axis] != e.verts[1].co[bevel_axis]]
                bmesh.ops.bevel(bm, geom=edges, offset=bevel, segments=1, affect='EDGES')
            for axis in range(3):
                n = cuts if cuts is not None else min(int(size[axis] / .38), 6)
                n = n[axis] if isinstance(n, (tuple, list)) else n
                for j in range(n):
                    co = V((0, 0, 0))
                    co[axis] = size[axis] * ((j + 1) / (n + 1) - .5) * (1 - 2 * bevel / size[axis])
                    no = V((0, 0, 0))
                    no[axis] = 1
                    bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], plane_co=co, plane_no=no)
            bm.verts.index_update()
            seed, shift, up = rng.uniform(0, 90), rng.uniform(0, 2), self.T.to_3x3().inverted() @ UP
            tone = rng.uniform(-.08, .08) if tone is None else tone
            other = max((a for a in range(3) if a != grain), key=lambda a: size[a])
            way = rng.choice((-1, 1)) if abs(up[other]) < .5 else math.copysign(1, up[other])
            ps, us, vs = [], [], []
            for v in bm.verts:
                c = v.co.copy()
                if wear:
                    c += V((lumps(c, seed, 4), lumps(c, seed + 1, 4), lumps(c, seed + 2, 4))) * wear
                ps.append(c)
                us.append(v.co[grain] / scale + .25 * v.co[3 - grain - other] + shift)
                rise = v.co.dot(up) / max(sum(abs(up[a]) * size[a] for a in range(3)), 1e-6)
                vs.append(clamp(light[0] + (light[1] - light[0]) * (.5 + tone + .42 * way * v.co[other] / size[other] + .40 * rise + .30 * lumps(v.co, seed + 5, 2.2)), light[0] * .6, 1))
            faces = [tuple(v.index for v in f.verts) for f in bm.faces]
            bm.free()
            self.mesh(ps, faces, swatch, us, vs, shade=shade)
            if top:
                self.pillow((0, 0, size[2] / 2), (size[0], size[1]), thick, top)
            return ps, faces

    def pillow(self, at, size, high, swatch, *, sides=None, light=(.3, .95), ragged=.10, square=.45, lift=.3):
        """A cushion of snow or moss on a flat top, hanging a little over its rim."""
        sides = sides or max(14, int((size[0] + size[1]) * 9))
        seed = self.rng.uniform(0, 90)
        rows = ((1.0, -.35), (1.04, .10), (.97, .55), (.80, .88), (.45, 1.0))
        ps, us, vs = [], [], []
        for s, z in rows:
            for k in range(sides):
                q = k * TAU / sides
                c, n = math.cos(q), math.sin(q)
                x, y = (math.copysign(abs(w) ** square, w) for w in (c, n))
                m = s * (1 + ragged * lumps((c * 2, n * 2, 0), seed, 1.4) * 2)
                p = V((x * size[0] * .5 * m, y * size[1] * .5 * m, 0))
                p.z = high * (z + (.35 * lumps(p, seed + 1, 2.5) if z > 0 else .5 * min(0, lumps(p, seed + 2, 4))))
                ps.append(V(at) + p)
                us.append(p.x * 1.1 + p.y * .7 + seed)
                vs.append(light[0] + (light[1] - light[0]) * clamp(.25 + .6 * max(z, 0) + .5 * lumps(p, seed + 3, 3)))
        ps.append(V(at) + UP * high)
        us.append(seed)
        vs.append(light[1] * .85)
        n = len(rows)
        faces = rings(n, sides) + [((n - 1) * sides + k, (n - 1) * sides + (k + 1) % sides, n * sides) for k in range(sides)]
        self.mesh(ps, faces, swatch, us, vs, closed=False, hints=UP, blend=lift)

    def crystal(self, at, high, radius, swatch, *, tilt=0, yaw=0, sides=None, light=(.1, 1), tip=.34, foot=.7, sink=.12):
        """A shard with uneven sides and a slanted point; its edges stay crisp."""
        rng = self.rng
        with self.at(at, (0, 0, yaw)), self.at(rot=(0, tilt, 0)):
            n = sides or rng.choice((5, 6, 6))
            qs = [(k + rng.uniform(-.2, .2)) * TAU / n for k in range(n)]
            wide = [rng.uniform(.82, 1.12) for _ in range(n)]
            lean = V((rng.uniform(-.35, .35), rng.uniform(-.35, .35), 0)) * radius
            rows = ((foot, -sink / high, .0), (1.0, .30, .34), (.94, 1 - tip, .62))
            ring = [[(V((math.cos(q) * radius * w * s, math.sin(q) * radius * w * s, high * (z + (rng.uniform(-.06, .06) if z > 0 else 0)))) + lean * max(z, 0), v)
                     for q, w in zip(qs, wide)] for s, z, v in rows]
            point = (lean * 1.6 + UP * high, 1.0)
            flat = [[ring[i][k], ring[i][(k + 1) % n], ring[i + 1][(k + 1) % n], ring[i + 1][k]] for i in range(2) for k in range(n)]
            flat += [[ring[2][k], ring[2][(k + 1) % n], point] for k in range(n)]
            ps, us, vs, faces = [], [], [], []
            for j, face in enumerate(flat):
                faces.append(tuple(range(len(ps), len(ps) + len(face))))
                facet = rng.uniform(-.13, .13)
                for i, (p, v) in enumerate(face):
                    ps.append(p)
                    us.append(j * .37 + (i in (1, 2)) * min(.8, radius * 2.2))
                    vs.append(light[0] + (light[1] - light[0]) * clamp(v + facet))
            self.mesh(ps, faces, swatch, us, vs, shade='flat')

    # ------------------------------------------------------------ foliage ---
    def leaves(self, items, *, blend=.75, flutter=.12):
        """Many leaves at once: (root, direction, normal, length, width, swatch,
        light, hint). Four triangles each, folded along the rib."""
        ps, us, vs, hints, extra, faces, cells = [], [], [], [], [], [], []
        for root, d, n, length, width, swatch, tone, hint in items:
            d = d.normalized()
            side = d.cross(n)
            side = side.normalized() if side.length > 1e-5 else d.orthogonal().normalized()
            n = side.cross(d)
            i = len(ps)
            ps += [root, root + d * length * .45 + side * width * .5 - n * width * .10, root + d * length - n * length * .14,
                   root + d * length * .45 - side * width * .5 - n * width * .10, root + d * length * .5 + n * width * .16]
            us += [.5, .97, .5, .03, .5]
            vs += [tone - .14, tone, tone + .14, tone - .03, tone + .05]
            hints += [hint] * 5
            extra += [0, flutter * .5, flutter, flutter * .5, flutter * .5]
            faces += [(i, i + 1, i + 4), (i + 1, i + 2, i + 4), (i + 2, i + 3, i + 4), (i + 3, i, i + 4)]
            cells += [swatch] * 4
        if ps:
            self.mesh(ps, faces, cells, us, vs, closed=False, hints=hints, blend=blend, extra=extra)

    def crown(self, at, size, swatches, *, bunches=13, leaves=1200, leaf=.2, slim=.62, bunch=.52, low=-.3, core='leaf_green', hang=.6, light=(.12, .90), detail=2, squash=.84, reach=.78, shade=(.08, .50)):
        """A billowing mass of leaves: round bunches, dark inside, each covered
        with leaves that lie like feathers. Swatches run from bottom to top."""
        rng, c, d = self.rng, V(at), V(size)
        balls = [(c, V((d.x * .34, d.y * .34, d.z * .36)))]
        for i in range(bunches):
            z = 1 - (1 - low) * (i + .5) / bunches
            a, q, f = i * 2.4 + rng.random() * .5, math.sqrt(max(0, 1 - z * z)), reach + .14 * rng.random()
            r = bunch * (d.x * d.y * d.z) ** (1 / 3) * .5 * (.80 + .50 * rng.random())
            balls.append((c + V((q * math.cos(a) * d.x * f / 2 * 1.1, q * math.sin(a) * d.y * f / 2 * 1.1, z * d.z * f / 2)), V((r, r, r * squash))))
        bottom, top = min(o.z - r.z for o, r in balls), max(o.z + r.z for o, r in balls)
        for o, r in balls:
            t = (o.z - bottom) / (top - bottom)
            self.ball(o, r * .93, core, detail=detail, rough=.10, light=(shade[0], shade[0] + (shade[1] - shade[0]) * (.6 + .4 * t)))
        share = [r.x * r.y for o, r in balls[1:]] or [1]
        items = []
        for _ in range(leaves * 6):
            if len(items) >= leaves:
                break
            o, r = rng.choices(balls[1:] or balls, share if len(balls) > 1 else None)[0]
            n = V((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(.12, 1))).normalized()
            p = o + V((n.x * r.x, n.y * r.y, n.z * r.z))
            if any(sum(((p[a] - o2[a]) / r2[a]) ** 2 for a in range(3)) < .86 for o2, r2 in balls if o2 is not o):
                continue
            t = (p.z - bottom) / (top - bottom)
            if n.z < -.45 and rng.random() < .6:
                continue
            g = V(((p.x - c.x) / d.x, (p.y - c.y) / d.y, (p.z - c.z) / d.z)).normalized()
            along = V((rng.gauss(0, .7), rng.gauss(0, .7), -hang))
            along = (along - n * along.dot(n)).normalized()
            lifted = rng.uniform(.15, .65)
            tone = light[0] + (light[1] - light[0]) * clamp(.02 + .24 * t + .66 * (.5 + .5 * n.z) ** 1.3 + rng.gauss(0, .07))
            length = leaf * rng.uniform(.75, 1.25)
            cs = swatches[int(clamp(t * len(swatches) + rng.uniform(-.55, .55), 0, len(swatches) - .01))]
            items.append((p - n * leaf * .12 - along * length * .4, along * math.cos(lifted) + n * math.sin(lifted), n, length, length * slim, cs, tone, (n * .65 + g * .35 + UP * .15)))
        self.leaves(items)
        return balls

    def blade(self, root, yaw, length, width, swatch, *, up=.6, droop=1.0, rows=5, thick=.08, shape=(.45, .95, 1, .72, .06), light=(.1, .95), jag=0.0, cup=.18, twist=0.0, both=True, extra=.15):
        """One broad leaf that rises at slope `up` and droops. `jag` tears its edge."""
        d, side = polar(1, yaw), polar(1, yaw + 90)
        ps, us, vs, ex = [], [], [], []
        n = 4 if both else 3
        for i in range(rows + 1):
            t = i / rows
            c = V(root) + d * (length * t * (1 - .12 * droop * t)) + UP * (length * (up * t - droop * t * t))
            w = width * lerp(shape, t) * (1 - jag * (i % 2) * (0 < i < rows))
            roll = twist * t
            across = side * math.cos(roll) + UP * math.sin(roll)
            for a, z, u in ((-1, cup * w, .03), (0, 0, .5), (1, cup * w, .97), (0, -thick * width - .02 * w, .5))[:n]:
                ps.append(c + across * a * w * .5 + UP * (z if a else z))
                us.append(u)
                vs.append(light[0] + (light[1] - light[0]) * t - (.16 if len(ps) % n == 0 and both else 0))
                ex.append(extra * t)
        if both:
            faces = rings(rows + 1, 4) + [(3, 2, 1, 0), tuple(rows * 4 + j for j in range(4))]
            self.mesh(ps, faces, swatch, us, vs, extra=ex, hints=UP, blend=.25)
        else:
            faces = [(i * 3 + j, i * 3 + 3 + j, i * 3 + 4 + j, i * 3 + 1 + j) for i in range(rows) for j in range(2)]
            self.mesh(ps, faces, swatch, us, vs, closed=False, extra=ex, hints=UP, blend=.3)
        return ps[-2]

    def frond(self, root, yaw, length, width, swatch, *, up=.6, droop=1.0, pairs=12, slim=.16, sweep=.55, sag=.35, rib='vine', light=(.15, .95), taper=(.5, 1, .95, .7, .25), thick=.012, side=0.0):
        """A rib with leaflets down both sides: palm, fern, fir. Seen from above."""
        d, across = polar(1, yaw), polar(1, yaw + 90)
        way = lambda t: V(root) + d * (length * t * (1 - .15 * droop * t)) + across * side * length * t * t + UP * (length * (up * t - droop * t * t))
        self.limb([way(i / 4) for i in range(5)], [thick * 1.6, thick * .5], rib, sides=4, steps=5, light=(.2, .75), caps=(False, False))
        items = []
        for i in range(pairs + 1):
            t = .10 + .88 * i / pairs
            p, ahead = way(t), (way(min(t + .05, 1.05)) - way(t)).normalized()
            w = width * .5 * lerp(taper, t)
            n = ahead.cross(across).normalized()
            n = -n if n.z < 0 else n
            tone = light[0] + (light[1] - light[0]) * (.25 + .55 * t) + self.rng.uniform(-.08, .08)
            if i == pairs:
                items.append((p, ahead, n, w * 1.6 + .02, length * slim * .7, swatch, tone, n))
                break
            for s in (-1, 1):
                out = across * s + ahead * sweep - n * sag
                items.append((p + n * .004, out, (n + across * s * .35).normalized(), w * self.rng.uniform(.9, 1.1) * math.sqrt(1 + sweep ** 2), length * slim, swatch, tone + .06 * s, (n + across * s * .3).normalized()))
        self.leaves(items, blend=.6)
        return way(1)

    def tree(self, height, reach=.9, start=.1):
        """The wind a tree of this height answers to, for `sway`."""
        return lambda p: reach * step(start * height, height, p.z)

    # --------------------------------------------------------- small parts ---
    def beam(self, a, b, wide, swatch, *, deep=None, bevel=.02, light=(.2, .9), wear=.006, roll=0, top=None, thick=.04):
        """A squared timber from a to b."""
        a, b = V(a), V(b)
        d = b - a
        turn = d.to_track_quat('X', 'Z').to_matrix() @ Matrix.Rotation(math.radians(roll), 3, 'X')
        e = [math.degrees(x) for x in turn.to_euler()]
        return self.block((a + b) / 2, (d.length, wide, deep or wide), swatch, rot=e, bevel=bevel, light=light, wear=wear, top=top, thick=thick)

    def rope(self, points, thick, swatch='rope', *, sides=6, per=9, light=(.25, .9)):
        total = sum((V(b) - V(a)).length for a, b in zip(points, points[1:]))
        steps = max(6, int(total * 14))
        return self.limb(points, thick, swatch, sides=sides, steps=steps, light=light, grain='along', scale=.35, bump=lambda f, q: 1 + .16 * math.sin(2 * q + f * total * per * 6))

    def flower(self, at, size, swatch, *, face=UP, petals=5, eye='petal_yellow', cup=.35, tone=.62):
        """A small open flower, facing `face`."""
        face = V(face).normalized()
        x = face.orthogonal().normalized()
        x = Matrix.Rotation(self.rng.uniform(0, TAU), 3, face) @ x
        y = face.cross(x)
        items = []
        for k in range(petals):
            q = k * TAU / petals
            d = x * math.cos(q) + y * math.sin(q) + face * cup
            items.append((V(at), d, face, size, size * 2.6 / petals ** .75, swatch, tone + self.rng.uniform(-.1, .15), (face + d * .3).normalized()))
        self.leaves(items, blend=.6)
        if eye:
            self.ball(V(at) + face * size * .12, size * .26, eye, detail=1, light=(.45, .95))

    def bounds(self):
        return [min(p[i] for p in self.points) for i in range(3)], [max(p[i] for p in self.points) for i in range(3)]

    def separate_flat_uvs(self):
        """Keep a tangent basis when cap or shaded corners sample a line of paint."""
        for face in self.faces:
            # Lift the opposite UV off the longest edge, without leaving its
            # swatch or splitting the normal and wind data shared by neighbours.
            a, b, c = (V(self.uvs[i]) for i in face)
            if abs((b - a).cross(c - a)) > 1e-7:
                continue
            i, j, tip = max(((face[t - 2], face[t - 1], face[t]) for t in range(3)),
                            key=lambda e: ((V(self.uvs[e[0]]) - V(self.uvs[e[1]])).length_squared, e[2]))
            edge = V(self.uvs[j]) - V(self.uvs[i])
            delta = V((-edge.y, edge.x)).normalized() * .012
            uv = V(self.uvs[tip])
            if delta.dot(uv - V((.5, .5))) > 0:
                delta.negate()
            self.uvs[tip] = tuple(clamp(x) for x in uv + delta)
