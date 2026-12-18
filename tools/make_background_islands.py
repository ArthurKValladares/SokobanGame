"""Author and export the background island kit in Blender 5.

Run in Blender's scripting workspace, or blender --background --python this.py.
Preserves existing scenes; creates BackgroundIslands with editable mesh islands.

The kit is the look settled in Claude outputs/background-islands/round-3,
with its columns made square since: stepped-peak islands built from square
stone columns of two sizes, with a keel of hanging columns, loose rocks off
the rim and broadleaf trees with smooth, clumped canopies. The pale roots
that hang down the islands' faces are the trees' own: each tree has them on
its +X side, and stands that side toward an edge of its column. Everything is
surfaced with vertex colours (the float colour attribute "Col"); there are no
textures.

Set BACKGROUND_ISLANDS_SKIP_PREVIEWS=1 to skip the three Cycles preview renders.
Set BACKGROUND_ISLANDS_ONLY_TREES=1 to rebuild only the trees (and the far copies,
which contain them) in an existing BackgroundIslands scene, leaving the rest alone.
Set BACKGROUND_ISLANDS_ONLY_EXPORT=1 to export the existing scene's meshes again,
hand edits included, without rebuilding anything.

Outputs, under assets/custom:
  models/background_islands/BackgroundIsland0N.glb        island body
  models/background_islands/BackgroundIsland0N_rocks.glb  its loose rocks, one mesh island each,
                                                          each with a _GROUND_DEBRIS seed
  models/background_islands/BackgroundIsland0N_far.glb    body, rocks and trees merged and reduced
  models/background_islands/BackgroundTree0N.glb          the tree kit, each with its roots
  source/background_islands/background_islands.json       each island's trees and tree anchors
  source/background_islands/previews/*.png
and src/engine/render/BackgroundIslandCatalog.hpp, the same anchors for the game.

The game's mesh loader has no vertex colours, so export() also writes the paint into
the two UV maps: TEXCOORD_0 = (red, green), TEXCOORD_1 = (blue, surface), linear, where
surface says what the face is made of, as its kind over eight (the KIND_ numbers
below). Only shaders/background_island.frag.glsl reads them that way: it lights
foliage as foliage, and it draws the grain of each material over the paint (beds
in the rock, cracks and tufts on the tops, clumps of leaves, grooves in the bark),
which is why none of that is in these models or their previews.

One unit is one tile and Z is up. An island's origin is the middle of its rim
level; a tree's origin is the foot of its trunk, and the edge its roots go over
is ROOT_REACH from there along +X.
"""
from pathlib import Path
import json
import math
import os
import random
import bpy
import bmesh
from mathutils import Matrix, Vector, noise as noise3

ROOT = Path(__file__).resolve().parent.parent
MODELS = ROOT / 'assets/custom/models/background_islands'
KIT = ROOT / 'assets/custom/source/background_islands'
PREVIEWS = KIT / 'previews'
for directory in (MODELS, KIT, PREVIEWS):
    directory.mkdir(parents=True, exist_ok=True)

SCENE_NAME = 'BackgroundIslands'
ONLY_TREES = bool(os.environ.get('BACKGROUND_ISLANDS_ONLY_TREES'))
ONLY_EXPORT = bool(os.environ.get('BACKGROUND_ISLANDS_ONLY_EXPORT'))
if ONLY_TREES or ONLY_EXPORT:
    scene = bpy.data.scenes[SCENE_NAME]
    assets_collection = bpy.data.collections['Island assets | export']
    display_collection = bpy.data.collections['Presentation | do not export']
else:
    if bpy.data.scenes.get(SCENE_NAME):
        raise RuntimeError('BackgroundIslands already exists. Rename it before regenerating the kit, '
                           'or set BACKGROUND_ISLANDS_ONLY_TREES=1 to rebuild only its trees.')
    scene = bpy.data.scenes.new(SCENE_NAME)
    if bpy.context.window:
        bpy.context.window.scene = scene
    scene.unit_settings.system = 'METRIC'
    scene.unit_settings.scale_length = 1
    assets_collection = bpy.data.collections.new('Island assets | export')
    display_collection = bpy.data.collections.new('Presentation | do not export')
    scene.collection.children.link(assets_collection)
    scene.collection.children.link(display_collection)

# Three islands. radius, cell (column width), peak (height of the terraces),
# keel (underside depth as a multiple of the radius).
ISLANDS = [
    dict(name='BackgroundIsland01', seed=18, radius=6.0, cell=1.0, peak=7.5, keel=1.9),
    dict(name='BackgroundIsland02', seed=8, radius=5.0, cell=1.0, peak=6.5, keel=2.1),
    dict(name='BackgroundIsland03', seed=4, radius=4.5, cell=0.9, peak=9.0, keel=2.4),
]
BLOCK_SHARE = 0.16      # share of the grid's cells where a column two cells wide may start
TILT = 0.10             # how far a column's top leans, as a slope
BEVEL = 0.07            # width of the worn edge round each column top, in cells
MASS_SHADING = 0.65     # how far foliage normals lean toward "out of the canopy": 0 lights each bunch as a ball
CHAMFER = 0.08          # and its depth
ROOT_REACH = 0.36       # from the foot of a trunk to where its roots turn down, at scale one

# What a face is made of. The game draws each material's grain
# (shaders/include/BackgroundIslandSurface.glsl, which has the same numbers).
KIND_ROCK, KIND_STONE_TOP, KIND_GRASS_TOP, KIND_BARK, KIND_ROOT, KIND_LEAF = 0, 1, 2, 3, 4, 8
OPEN_DROP = 0.8         # a side of a column is open to roots when the ground falls this far along it
ROCK_SHARE = 0.42
TREE_SHARE = 0.38
FAR_RATIO = 0.35        # triangles kept in the far copies
DISPLAY_SPACING = 20.0

# Linear colours, as in the mockup shader.
STONE = (0.50, 0.47, 0.38)
MOSS = (0.31, 0.40, 0.12)
GOLD = (0.68, 0.50, 0.10)
ROCK_HIGH = (0.46, 0.40, 0.34)
ROCK_LOW = (0.25, 0.23, 0.30)
UNDERSIDE = (0.20, 0.18, 0.22)
ROOT_PALE = (0.82, 0.78, 0.68)
TRUNK = (0.26, 0.19, 0.14)
LEAF_GREEN = ((0.06, 0.15, 0.08), (0.13, 0.29, 0.12), (0.30, 0.45, 0.15))
LEAF_GOLD = ((0.34, 0.21, 0.05), (0.62, 0.44, 0.09), (0.86, 0.68, 0.22))


def lerp(a, b, k):
    return a + (b - a) * k


def mix(a, b, k):
    return tuple(lerp(x, y, k) for x, y in zip(a, b))


def scaled(colour, k):
    return tuple(c * k for c in colour)


def smoothstep(a, b, x):
    t = min(max((x - a) / (b - a), 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


def hash2(i, j, salt):
    n = (i * 374761393 + j * 668265263 + salt * 1442695041) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    n ^= n >> 16
    return n / 4294967296.0


def noise(x, y, salt):
    i, j = math.floor(x), math.floor(y)
    fx, fy = x - i, y - j
    ux, uy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a, b = hash2(i, j, salt), hash2(i + 1, j, salt)
    c, d = hash2(i, j + 1, salt), hash2(i + 1, j + 1, salt)
    return lerp(lerp(a, b, ux), lerp(c, d, ux), uy)


def smooth_min(a, b, k):
    h = min(max(0.5 + 0.5 * (b - a) / k, 0.0), 1.0)
    return lerp(b, a, h) - k * h * (1.0 - h)


class Island:
    def __init__(self, spec):
        self.__dict__.update(spec)
        rng = random.Random(self.seed)
        r = self.radius
        self.lobes = []
        for _ in range(4):
            angle, reach = rng.uniform(0, math.tau), r * rng.uniform(0.30, 0.68)
            self.lobes.append((reach * math.cos(angle), reach * math.sin(angle), r * rng.uniform(0.26, 0.56)))
        turn = rng.uniform(0, math.tau)
        self.peak_at = (0.26 * r * math.cos(turn), 0.26 * r * math.sin(turn))
        self.keel_depth = self.keel * r
        self.step = max(0.75, self.cell * 1.25)
        # One entry a column, by its lowest cell; and the column on each cell.
        self.columns = {}
        self.cells = {}

    # Signed distance to the outline seen from above; negative inside.
    def footprint(self, x, y):
        r = self.radius
        d = math.hypot(x, y) - 0.56 * r
        for lx, ly, lr in self.lobes:
            d = smooth_min(d, math.hypot(x - lx, y - ly) - lr, 0.22 * r)
        d += (noise(x * 0.55, y * 0.55, self.seed) - 0.5) * 1.3
        d += (noise(x * 1.9, y * 1.9, self.seed + 7) - 0.5) * 0.45
        return d


def build_columns(island):
    """Square columns on the island's grid, some of them two cells wide.

    A column's outline runs anticlockwise from its lowest corner in steps of one
    cell, and each step is labelled with the cell across it, so a wide column
    meets each of its neighbours along an edge of its own.
    """
    s, r = island.cell, island.radius
    reach = int((1.4 * r + 2.0) / s) + 2
    land = {(i, j) for i in range(-reach, reach) for j in range(-reach, reach)
            if island.footprint((i + 0.5) * s, (j + 0.5) * s) <= 0}
    # A cell that touches the rest only at a corner would hang beside the island.
    land = {(i, j) for i, j in land if {(i + 1, j), (i - 1, j), (i, j + 1), (i, j - 1)} & land}
    blocks = {}
    for i, j in sorted(land):
        four = [(i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1)]
        if hash2(i, j, island.seed + 2) < BLOCK_SHARE and all(cell in land and cell not in blocks for cell in four):
            for cell in four:
                blocks[cell] = (i, j, 2)
    for cell in sorted(land):
        blocks.setdefault(cell, (cell[0], cell[1], 1))
    for i, j, n in sorted(set(blocks.values())):
        x0, y0, w = i * s, j * s, n * s
        x, y = x0 + w / 2, y0 + w / 2
        points, labels = [], []
        for k in range(n):
            points.append((x0 + k * s, y0))
            labels.append((i + k, j - 1))
        for k in range(n):
            points.append((x0 + w, y0 + k * s))
            labels.append((i + n, j + k))
        for k in range(n):
            points.append((x0 + w - k * s, y0 + w))
            labels.append((i + n - 1 - k, j + n))
        for k in range(n):
            points.append((x0, y0 + w - k * s))
            labels.append((i - 1, j + n - 1 - k))
        f = min(island.footprint(x, y), 0.0)
        h1, h2 = hash2(i, j, island.seed + 11), hash2(i, j, island.seed + 12)
        inside = min(max(-f / (0.55 * r), 0.0), 1.0)
        climb = 1.0 - smoothstep(0.0, 0.66 * r, math.hypot(x - island.peak_at[0], y - island.peak_at[1]))
        level = island.peak * climb * climb
        top = math.floor(level / island.step + 0.5 + (h2 - 0.5) * 0.35) * island.step
        top += (h1 - 0.5) * 0.45 * island.step
        under = 1.0 - smoothstep(0.0, 0.95 * r, math.hypot(x + 0.6 * island.peak_at[0], y + 0.6 * island.peak_at[1]))
        bottom = -(0.9 + 1.2 * h1 + island.keel_depth * (0.55 + 0.45 * under * under)
                   * (0.45 + 0.75 * h2) * (0.70 + 0.30 * inside))
        green = noise(x * 0.20, y * 0.20, island.seed + 3) * 0.75 + noise(x * 0.75, y * 0.75, island.seed + 4) * 0.25
        mossy = green > 0.38 and level < island.peak * 0.82
        gold = noise(x * 0.13, y * 0.13, island.seed + 5) > 0.70
        column = dict(
            key=(i, j), points=points, labels=labels, centre=(x, y), box=(x0, y0, w),
            top=top, bottom=bottom, level=level, inside=inside,
            slope=((hash2(i, j, island.seed + 13) - 0.5) * TILT, (hash2(i, j, island.seed + 14) - 0.5) * TILT),
            tone=0.90 + 0.20 * hash2(i, j, island.seed + 15),
            cap=mix(STONE, mix(MOSS, GOLD, 1.0 if gold else 0.0), 1.0 if mossy else 0.0),
            mossy=mossy, gold=gold)
        island.columns[(i, j)] = column
        for cell, block in blocks.items():
            if block == (i, j, n):
                island.cells[cell] = column


def top_at(column, x, y):
    return column['top'] + column['slope'][0] * (x - column['centre'][0]) + column['slope'][1] * (y - column['centre'][1])


class Painter:
    """A bmesh with the float colour layer the islands are painted in."""

    def __init__(self):
        self.bm = bmesh.new()
        self.colour = self.bm.loops.layers.float_color.new('Col')
        # What each face is made of: its kind over eight, at every corner of it.
        self.surface = self.bm.loops.layers.float.new('Surface')

    def face(self, points, colours, surface=KIND_ROCK):
        # A wall that closes to nothing at one end arrives as a quad with a doubled corner.
        kept = [(p, c) for index, (p, c) in enumerate(zip(points, colours))
                if (Vector(p) - Vector(points[index - 1])).length > 1e-5]
        if len(kept) < 3:
            return None
        points, colours = [p for p, _ in kept], [c for _, c in kept]
        face = self.bm.faces.new([self.bm.verts.new(p) for p in points])
        for loop, colour in zip(face.loops, colours):
            loop[self.colour] = (colour[0], colour[1], colour[2], 1.0)
            loop[self.surface] = surface / 8
        return face

    def to_object(self, name, collection, smooth=False):
        mesh = bpy.data.meshes.new(name)
        self.bm.normal_update()
        self.bm.to_mesh(mesh)
        self.bm.free()
        mesh.color_attributes.active_color = mesh.color_attributes['Col']
        mesh.color_attributes.render_color_index = 0
        mesh.materials.append(paint_material())
        if smooth is not None:   # None keeps the shading each face was given
            for polygon in mesh.polygons:
                polygon.use_smooth = smooth
        obj = bpy.data.objects.new(name, mesh)
        collection.objects.link(obj)
        return obj


def paint_material():
    material = bpy.data.materials.get('BackgroundIslandPaint')
    if material:
        return material
    material = bpy.data.materials.new('BackgroundIslandPaint')
    material.use_nodes = True
    nodes, links = material.node_tree.nodes, material.node_tree.links
    shader = nodes['Principled BSDF']
    attribute = nodes.new('ShaderNodeVertexColor')
    attribute.layer_name = 'Col'
    links.new(attribute.outputs['Color'], shader.inputs['Base Color'])
    shader.inputs['Roughness'].default_value = 0.9
    shader.inputs['Metallic'].default_value = 0.0
    return material


def side_colour(island, column, depth):
    k = smoothstep(0.0, 0.3 + 0.5 * island.keel_depth, depth)
    shade = lerp(1.0, 0.74, smoothstep(0.0, 0.3 + 0.8 * island.keel_depth, depth))
    return scaled(mix(ROCK_HIGH, ROCK_LOW, k), column['tone'] * shade)


def add_side(painter, island, column, a, b, top_a, top_b, low_a, low_b, band):
    """One wall of a column between two heights, split so its top band can be painted."""
    if top_a - low_a < 1e-3 and top_b - low_b < 1e-3:
        return
    crown_a, crown_b = top_at(column, *a) - CHAMFER, top_at(column, *b) - CHAMFER
    def wall(za, zb, wa, wb, upper, lower):
        painter.face([(a[0], a[1], za), (a[0], a[1], wa), (b[0], b[1], wb), (b[0], b[1], zb)],
                     [upper(crown_a - za), lower(crown_a - wa), lower(crown_b - wb), upper(crown_b - zb)])
    rock = lambda depth: side_colour(island, column, depth)
    if band > 0 and top_a - low_a > band * 1.5 and top_b - low_b > band * 1.5:
        lip = scaled(column['cap'], column['tone'] * 0.92)
        wall(top_a, top_b, top_a - band, top_b - band, lambda d: lip, lambda d: scaled(lip, 0.82))
        wall(top_a - band, top_b - band, low_a, low_b, rock, rock)
    else:
        wall(top_a, top_b, low_a, low_b, rock, rock)


def add_tube(painter, path, colours, facing, surface=KIND_ROOT):
    """A three-sided tube through `path`, a list of (point, radius), closed at its far end.

    `colours` has one colour for each point. `facing` is roughly square to the tube,
    and keeps its three sides from twisting along it.
    """
    rings = []
    for index, (point, radius) in enumerate(path):
        tangent = (path[min(index + 1, len(path) - 1)][0] - path[max(index - 1, 0)][0]).normalized()
        u = facing - tangent * facing.dot(tangent)
        u = u.normalized() if u.length > 1e-4 else tangent.orthogonal().normalized()
        v = tangent.cross(u)
        rings.append([point + (u * math.cos(t) + v * math.sin(t)) * radius for t in (0.0, math.tau / 3, 2 * math.tau / 3)])
    for index in range(len(rings) - 1):
        c0, c1 = colours[index], colours[index + 1]
        for side in range(3):
            p, q = rings[index], rings[index + 1]
            painter.face([p[side], p[(side + 1) % 3], q[(side + 1) % 3], q[side]], [c0, c0, c1, c1], surface)
    painter.face(list(reversed(rings[-1])), [colours[-1]] * 3, surface)


def add_tree_roots(painter, rng, style):
    """A tree's roots, in the tree's own space.

    The long ones leave the foot of the trunk toward +X, cross the ground to the edge
    ROOT_REACH away, turn over it and hang down the face below, swaying along it. The
    game and place_trees() stand every tree that far from an edge of its column, facing
    it, so the roots lie on the stone wherever the tree is put. The short ones spread
    the other ways and go into the ground.
    """
    out, along, up = Vector((1, 0, 0)), Vector((0, 1, 0)), Vector((0, 0, 1))
    bark = scaled(TRUNK, 0.95)
    for length, across in style['roots']:
        sway, phase = rng.uniform(0.06, 0.15), rng.uniform(0, math.tau)
        path = [(out * 0.02 + along * across * 0.25 + up * 0.11, 0.075),
                (out * 0.17 + along * across * 0.75 + up * 0.05, 0.068),
                (out * (ROOT_REACH - 0.10) + along * across + up * 0.03, 0.062),
                (out * (ROOT_REACH - 0.005) + along * across - up * 0.01, 0.060),
                (out * (ROOT_REACH + 0.055) + along * across - up * 0.13, 0.058)]
        depth = 0.42
        while depth < length:
            k = depth / length
            path.append((out * (ROOT_REACH + 0.055) + along * (across + sway * math.sin(depth * 1.5 + phase) * (0.4 + k))
                         - up * depth, lerp(0.055, 0.016, k)))
            depth += 0.45
        # Bark where it leaves the trunk, pale by the time it reaches the edge, and a
        # little darker again toward its tip.
        colours = [bark, mix(bark, ROOT_PALE, 0.6), ROOT_PALE, ROOT_PALE, ROOT_PALE]
        colours += [scaled(ROOT_PALE, lerp(1.0, 0.78, index / max(len(path) - 5, 1))) for index in range(len(path) - 5)]
        add_tube(painter, path, colours, out)
    # Away from the edge, and to either side of it.
    for turn in (rng.uniform(2.3, 3.9), rng.choice((-1, 1)) * rng.uniform(1.2, 1.9)):
        heading = out * math.cos(turn) + along * math.sin(turn)
        reach = rng.uniform(0.16, 0.22)
        path = [(heading * 0.03 + up * 0.10, 0.070), (heading * reach * 0.5 + up * 0.04, 0.052),
                (heading * reach + up * 0.0, 0.034), (heading * reach * 1.18 - up * 0.07, 0.014)]
        add_tube(painter, path, [bark, mix(bark, ROOT_PALE, 0.45), mix(bark, ROOT_PALE, 0.8), ROOT_PALE], up)


def build_body(island):
    painter = Painter()
    for column in island.columns.values():
        points, labels = column['points'], column['labels']
        cap = scaled(column['cap'], column['tone'])
        # The worn edge is as wide round a large column as round a small one.
        x0, y0, w = column['box']
        edge = BEVEL * island.cell
        inset = [(min(max(x, x0 + edge), x0 + w - edge), min(max(y, y0 + edge), y0 + w - edge)) for x, y in points]
        ground = KIND_GRASS_TOP if column['mossy'] else KIND_STONE_TOP
        painter.face([(x, y, top_at(column, x, y)) for x, y in inset], [cap] * len(inset), ground)
        painter.face([(x, y, column['bottom']) for x, y in reversed(points)], [UNDERSIDE] * len(points))
        band = (0.30 + 0.45 * hash2(column['key'][0], column['key'][1], island.seed + 21)) if column['mossy'] else 0.22
        for index, a in enumerate(points):
            b = points[(index + 1) % len(points)]
            ia, ib = inset[index], inset[(index + 1) % len(points)]
            za, zb = top_at(column, *a) - CHAMFER, top_at(column, *b) - CHAMFER
            worn = scaled(cap, 0.80)
            painter.face([(ia[0], ia[1], top_at(column, *ia)), (a[0], a[1], za), (b[0], b[1], zb),
                          (ib[0], ib[1], top_at(column, *ib))], [cap, worn, worn, cap], ground)
            neighbour = island.cells.get(labels[index])
            low = column['bottom']
            if neighbour is None:
                add_side(painter, island, column, a, b, za, zb, low, low, band)
                continue
            na, nb = top_at(neighbour, *a) - CHAMFER, top_at(neighbour, *b) - CHAMFER
            if za > na + 1e-3 or zb > nb + 1e-3:
                add_side(painter, island, column, a, b, za, zb, max(min(na, za), low), max(min(nb, zb), low), band)
            if low < neighbour['bottom'] - 1e-3:
                upper = min(neighbour['bottom'], min(za, zb))
                add_side(painter, island, column, a, b, upper, upper, low, low, 0.0)
    return painter.to_object(island.name, assets_collection)


def build_rocks(island):
    """Loose rocks just off the rim. Each is its own mesh island with a _GROUND_DEBRIS seed."""
    painter = Painter()
    bm = painter.bm
    debris = bm.verts.layers.float.new('_GROUND_DEBRIS')
    rng = random.Random(island.seed * 211)
    grid = 1.9 * max(island.cell, 0.9)
    reach = int((1.5 * island.radius + 4.0) / grid) + 1
    count = 0
    for i in range(-reach, reach):
        for j in range(-reach, reach):
            if rng.random() > ROCK_SHARE:
                continue
            x, y = (i + rng.uniform(0.35, 0.65)) * grid, (j + rng.uniform(0.35, 0.65)) * grid
            f = island.footprint(x, y)
            if f < 0.25 or f > 1.8 + 0.15 * island.radius:
                continue
            drop = rng.random()
            z = -0.2 - drop * drop * 0.75 * island.keel_depth + (0.9 if rng.random() > 0.85 else 0.0)
            size = rng.uniform(0.22, 0.58) * max(island.cell, 0.9)
            stretch = Vector((1.0, rng.uniform(0.72, 1.1), rng.uniform(0.55, 0.95)))
            spin = Matrix.Rotation(rng.uniform(0, math.tau), 3, 'Z') @ Matrix.Rotation(rng.uniform(0, math.tau), 3, 'X')
            verts = []
            for _ in range(11):
                direction = Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 1))).normalized()
                point = spin @ Vector((direction.x * stretch.x, direction.y * stretch.y, direction.z * stretch.z))
                verts.append(bm.verts.new(Vector((x, y, z)) + point * size * rng.uniform(0.8, 1.0)))
            hull = bmesh.ops.convex_hull(bm, input=verts)
            stray = list({g for g in hull['geom_interior'] + hull['geom_unused'] if isinstance(g, bmesh.types.BMVert)})
            bmesh.ops.delete(bm, geom=stray, context='VERTS')
            faces = [g for g in hull['geom'] if isinstance(g, bmesh.types.BMFace)]
            bmesh.ops.recalc_face_normals(bm, faces=faces)
            tone = rng.uniform(0.88, 1.08)
            bare = scaled(mix((0.47, 0.42, 0.36), (0.36, 0.33, 0.35), rng.random()), tone)
            mossed = rng.random() < 0.45
            seed = rng.uniform(0.05, 1.0)
            for face in faces:
                colour = mix(bare, MOSS, smoothstep(0.55, 0.85, face.normal.z)) if mossed else bare
                for loop in face.loops:
                    loop[painter.colour] = (*colour, 1.0)
                    loop.vert[debris] = seed
            count += 1
    obj = painter.to_object(island.name + '_rocks', assets_collection)
    return obj, count


def evaluated(mesh, add_modifiers):
    """The mesh a throwaway object has once its modifiers are applied."""
    obj = bpy.data.objects.new('BackgroundIslandsTemp', mesh)
    scene.collection.objects.link(obj)
    add_modifiers(obj)
    depsgraph = bpy.context.evaluated_depsgraph_get()
    depsgraph.update()
    result = bpy.data.meshes.new_from_object(obj.evaluated_get(depsgraph))
    bpy.data.objects.remove(obj)
    bpy.data.meshes.remove(mesh)
    return result


def unit_ball(subdivisions):
    """An icosphere of radius one as points and triangles."""
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=subdivisions, radius=1.0)
    bm.verts.index_update()
    points = [vert.co.copy() for vert in bm.verts]
    triangles = [tuple(vert.index for vert in face.verts) for face in bm.faces]
    bm.free()
    return points, triangles


def build_tree(name, style, leaves, seed):
    """A broadleaf tree: a leaning trunk that forks into boughs, under one lumpy canopy,
    with roots that run to the edge on its +X side and hang down it (add_tree_roots).

    The canopy starts as clumps of foliage round the end of each bough. They are fused
    into a single surface, pushed in and out by broad noise so no clump stays a ball,
    reduced and then relaxed, so that what is left is rounded. Bunches of leaves, each a
    small uneven mound, are set into that surface. The whole tree is smooth-shaded and
    painted by the vertex, never by the face, so no triangle shows as one. Foliage is
    lit as one mass: its normals lean most of the way toward the direction out of the
    middle of the canopy, so a bunch shows in the outline and in its paint, and not as
    a ball with a lit and a dark side of its own. The paint is dark underneath and at
    the foot of each bunch, light on top, in patches that lean yellow or blue.
    """
    rng = random.Random(seed)
    size = style['size']
    height = style['trunk']
    lean = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), 0.0)) * style.get('lean', 0.14)
    points, radii, edges = [], [], []

    def joint(position, radius):
        points.append(position)
        radii.append(radius)
        return len(points) - 1

    foot = joint(Vector((0, 0, -0.08)), 0.17)
    waist = joint(lean * 0.45 + Vector((0, 0, height * 0.55)), 0.12)
    fork_at = lean + Vector((0, 0, height))
    fork = joint(fork_at, 0.10)
    edges += [(foot, waist), (waist, fork)]
    clumps = []
    start = rng.uniform(0, math.tau)
    for bough in range(style['boughs']):
        if 'toward' in style:
            angle = style['toward'] + rng.uniform(-0.7, 0.7)
        else:
            angle = start + bough * math.tau / style['boughs'] + rng.uniform(-0.45, 0.45)
        heading = Vector((math.cos(angle), math.sin(angle), 0.0))
        reach = style['spread'] * rng.uniform(0.60, 1.0)
        rise = style['rise'] * rng.uniform(0.7, 1.3)
        elbow_at = fork_at + heading * reach * 0.5 + Vector((0, 0, max(rise, 0.0) * reach * 0.7 + 0.10))
        tip_at = fork_at + heading * reach + Vector((0, 0, rise * reach))
        elbow, tip = joint(elbow_at, 0.07), joint(tip_at, 0.04)
        edges += [(fork, elbow), (elbow, tip)]
        clumps.append((tip_at + Vector((0, 0, 0.12 * size)), size * rng.uniform(0.80, 1.10)))
        clumps.append((elbow_at.lerp(tip_at, 0.35) + Vector((0, 0, 0.18 * size)), size * rng.uniform(0.60, 0.85)))
    clumps.append((fork_at + Vector((0, 0, style['crown'])), size * rng.uniform(0.85, 1.05)))
    for centre, radius in list(clumps):
        for _ in range(3):   # smaller clusters break up each clump's outline
            away = Vector((rng.gauss(0, 1), rng.gauss(0, 1), abs(rng.gauss(0, 0.7)) - 0.15)).normalized()
            clumps.append((centre + away * radius * 0.78, radius * rng.uniform(0.34, 0.50)))

    limbs = bpy.data.meshes.new(name + '_limbs')
    limbs.from_pydata(points, edges, [])
    def skin(obj):
        obj.modifiers.new('Skin', 'SKIN')
        for index, vertex in enumerate(obj.data.skin_vertices[0].data):
            vertex.radius = (radii[index], radii[index])
            vertex.use_root = index == foot
    limbs = evaluated(limbs, skin)

    bm = bmesh.new()
    for centre, radius in clumps:
        bmesh.ops.create_icosphere(bm, subdivisions=2, radius=radius, matrix=Matrix.Translation(centre)
                                   @ Matrix.Diagonal((1, 1, rng.uniform(0.60, 0.82), 1)))
    canopy = bpy.data.meshes.new(name + '_canopy')
    bm.to_mesh(canopy)
    bm.free()
    def fuse(obj):
        remesh = obj.modifiers.new('Fuse', 'REMESH')
        remesh.mode = 'VOXEL'
        remesh.voxel_size = 0.085 * size / 0.5
    canopy = evaluated(canopy, fuse)
    bm = bmesh.new()
    bm.from_mesh(canopy)
    bm.normal_update()
    drift = Vector((seed * 1.7, seed * 0.9, seed * 2.3))
    scale = size / 0.5
    for vert in bm.verts:
        # Broad lumps, with a little of a finer layer so the mass is not a soft cloud.
        push = noise3.noise(vert.co * 1.5 + drift) * 0.17 + noise3.noise(vert.co * 3.2 - drift) * 0.05
        vert.co += vert.normal * push * scale
    bm.to_mesh(canopy)
    triangles = sum(len(face.verts) - 2 for face in bm.faces)
    bm.free()
    def reduce(obj):
        obj.modifiers.new('Reduce', 'DECIMATE').ratio = min(1.0, style['triangles'] / max(triangles, 1))
    canopy = evaluated(canopy, reduce)

    painter = Painter()
    bm = painter.bm
    # Made before any vertex is held: a new layer moves them all.
    mass = bm.verts.layers.float_vector.new('MassNormal')
    bm.from_mesh(limbs)
    bark = set(bm.faces)
    for face in bark:
        face.smooth = True
        for loop in face.loops:
            loop[painter.colour] = (*scaled(TRUNK, lerp(0.85, 1.15, min(max(loop.vert.co.z / (height + 0.6), 0.0), 1.0))), 1.0)
            loop[painter.surface] = KIND_BARK / 8
    # The roots are flat facets, each with corners of its own. They count as bark
    # from here on: everything that is not foliage.
    add_tree_roots(painter, random.Random(seed * 13 + 5), style)
    bark = set(bm.faces)
    bm.from_mesh(canopy)
    foliage = [vert for vert in bm.verts if not any(face in bark for face in vert.link_faces)]
    # Reducing leaves corners behind; relaxing the surface rounds them off.
    for _ in range(2):
        bmesh.ops.smooth_vert(bm, verts=foliage, factor=0.5, use_axis_x=True, use_axis_y=True, use_axis_z=True)
    bm.normal_update()
    # Bunches of leaves: low mounds half sunk into the canopy, so the outline is
    # scalloped. Each is pushed out of round by noise that is smooth across it.
    outer = [vert for vert in foliage if vert.normal.z > -0.35]
    outer.sort(key=lambda vert: tuple(vert.co))
    tones = {vert: 0.95 for vert in foliage}
    # Built by hand from a ball made elsewhere: an operator that subdivides rebuilds
    # this mesh's vertices and would leave every vertex held here dangling. The ball
    # is whole, though half of it is hidden: where the canopy curves away under a
    # bunch, an open rim would show.
    ball_points, ball_triangles = unit_ball(2)
    for vert in rng.sample(outer, min(style['bunches'], len(outer))):
        radius = rng.uniform(0.11, 0.32) * scale
        up = vert.normal.copy()
        centre = vert.co + up * radius * 0.04
        placed = (Matrix.Translation(centre) @ up.to_track_quat('Z', 'Y').to_matrix().to_4x4()
                  @ Matrix.Diagonal((1, rng.uniform(0.75, 1.0), rng.uniform(0.50, 0.72), 1))
                  @ Matrix.Rotation(rng.uniform(0, math.tau), 4, 'Z'))
        bunch = [bm.verts.new(placed @ (point * radius)) for point in ball_points]
        for a, b, c in ball_triangles:
            bm.faces.new((bunch[a], bunch[b], bunch[c]))
        # A bunch is a shade of its own, but only just: told apart by more than that,
        # the bunches read as so many balls.
        tone = rng.uniform(0.97, 1.08)
        for corner in bunch:
            away = corner.co - centre
            corner.co = centre + away * (1.0 + 0.32 * noise3.noise(corner.co * (1.5 / scale) + drift * 3.0))
            tones[corner] = tone * lerp(0.86, 1.0, smoothstep(-0.30, 0.25, away.dot(up) / radius))
    bm.normal_update()
    low = min(vert.co.z for vert in tones)
    high = max(vert.co.z for vert in tones)
    middle = sum((vert.co for vert in tones), Vector()) / len(tones)
    middle.z = lerp(low, high, 0.25)
    paints = {}
    for vert, tone in tones.items():
        normal = vert.normal.lerp((vert.co - middle).normalized(), MASS_SHADING).normalized()
        vert[mass] = normal
        light = normal.z * 0.5 + 0.5
        colour = mix(leaves[0], leaves[1], smoothstep(0.10, 0.55, light))
        colour = mix(colour, leaves[2], smoothstep(0.55, 0.95, light))
        warm = noise3.noise(vert.co * 0.9 + drift)
        # The underside of the canopy is darker, and broad patches of it vary.
        tone *= lerp(0.78, 1.0, smoothstep(0.0, 0.45, (vert.co.z - low) / max(high - low, 1e-3)))
        tone *= 1.0 + 0.14 * noise3.noise(vert.co * 1.2 - drift)
        paints[vert] = (colour[0] * tone * (1.0 + 0.22 * warm), colour[1] * tone, colour[2] * tone * (1.0 - 0.26 * warm), 1.0)
    for vert in bm.verts:
        if vert not in tones:
            vert[mass] = vert.normal
    for face in bm.faces:
        if face in bark:
            continue
        face.smooth = True
        for loop in face.loops:
            loop[painter.colour] = paints[loop.vert]
            loop[painter.surface] = KIND_LEAF / 8
    bpy.data.meshes.remove(limbs)
    bpy.data.meshes.remove(canopy)
    tree = painter.to_object(name, assets_collection, smooth=None)
    # The normals worked out above become the mesh's own, and the layer they were
    # carried in goes.
    carried = tree.data.attributes['MassNormal']
    normals = [tuple(item.vector) for item in carried.data]
    tree.data.attributes.remove(carried)
    tree.data.normals_split_custom_set_from_vertices(normals)
    return tree


# size: radius of a clump of foliage. trunk: height of the fork. spread and rise: how far
# the boughs reach and climb. crown: height of the clump over the fork. toward: all boughs
# lean that way (radians), for a tree that hangs over a rim. triangles: the canopy's
# triangles before the bunches, of which there are `bunches`, at 80 triangles each. roots:
# for each root that hangs over the edge, how far it hangs and where along the edge it
# crosses, both at scale one; a tree stands at 1.05 to 1.6 times that.
TREES = [
    ('BackgroundTree01', dict(size=0.50, trunk=0.80, boughs=3, spread=0.75, rise=0.50, crown=0.70, triangles=700, bunches=32,
                              roots=[(3.4, -0.10), (1.3, 0.13)]), LEAF_GREEN, 11),
    ('BackgroundTree02', dict(size=0.48, trunk=0.65, boughs=4, spread=1.15, rise=0.22, crown=0.45, triangles=800, bunches=38,
                              roots=[(2.2, 0.0), (4.6, -0.16), (1.1, 0.15)]), LEAF_GREEN, 23),
    ('BackgroundTree03', dict(size=0.44, trunk=1.35, boughs=3, spread=0.60, rise=0.95, crown=1.00, lean=0.22, triangles=700, bunches=30,
                              roots=[(5.4, 0.05), (2.0, -0.13)]), LEAF_GREEN, 37),
    ('BackgroundTree04', dict(size=0.46, trunk=0.55, boughs=3, spread=1.25, rise=-0.45, crown=0.45, toward=0.0, lean=0.05, triangles=750, bunches=32,
                              roots=[(4.2, -0.15), (1.4, 0.0), (2.8, 0.15)]), LEAF_GREEN, 41),
    ('BackgroundTree05', dict(size=0.50, trunk=0.80, boughs=3, spread=0.75, rise=0.50, crown=0.70, triangles=700, bunches=32,
                              roots=[(2.6, 0.08), (1.2, -0.12)]), LEAF_GOLD, 53),
    ('BackgroundTree06', dict(size=0.48, trunk=0.65, boughs=4, spread=1.15, rise=0.22, crown=0.45, triangles=800, bunches=38,
                              roots=[(3.8, -0.05), (1.6, 0.14)]), LEAF_GOLD, 67),
]


SIDES = ((1, 0), (0, 1), (-1, 0), (0, -1))


def side_drops(island, column):
    """How far the ground falls away along each side of a column: +X, +Y, -X, -Y.

    Along the rim that is the height of the column's own wall. A side with two
    neighbours falls as far as the nearer of them.
    """
    points, labels = column['points'], column['labels']
    count = len(points) // 4
    drops = []
    for side in (1, 2, 3, 0):   # the outline runs along -Y first, then +X, +Y and -X
        lowest = None
        for index in range(side * count, side * count + count):
            a, b = points[index], points[(index + 1) % len(points)]
            neighbour = island.cells.get(labels[index])
            if neighbour is None:
                drop = min(top_at(column, *a), top_at(column, *b)) - column['bottom']
            else:
                drop = min(top_at(column, *a) - top_at(neighbour, *a), top_at(column, *b) - top_at(neighbour, *b))
            lowest = drop if lowest is None else min(lowest, drop)
        drops.append(round(max(lowest, 0.0), 3))
    return drops


def tree_anchors(island):
    """Every column a tree may stand on.

    x, y and the height of the middle of its top; half its width; how its top leans,
    as the rise for one tile along X and along Y; how far the ground falls along its
    +X, +Y, -X and -Y sides; 1 on the rim; 1 where the moss is gold.
    """
    anchors = []
    for column in island.columns.values():
        if column['level'] > island.peak * 0.5:
            continue
        x, y = column['centre']
        anchors.append([round(x, 3), round(y, 3), round(column['top'], 3), round(column['box'][2] / 2, 3),
                        round(column['slope'][0], 4), round(column['slope'][1], 4), *side_drops(island, column),
                        1 if column['inside'] < 0.22 else 0, 1 if column['gold'] else 0])
    return anchors


def stand_tree(anchor, scale, cell, rng):
    """Where a tree of that scale stands on an anchor's column, and its yaw in degrees.

    Its +X side faces an edge of the column from ROOT_REACH away, so its roots cross
    the ground, turn over that edge and hang down the face under it: an edge the
    ground falls away along if the column has one, the further the fall the likelier,
    and otherwise any, where the roots go into the stone next door. The game does the
    same in addTrees() (BackgroundIslands.cpp).
    """
    x, y, z, half, lean_x, lean_y = anchor[:6]
    drops = anchor[6:10]
    weights = [drop if drop >= OPEN_DROP else 0.0 for drop in drops]
    side = rng.choices(range(4), weights)[0] if sum(weights) > 0 else rng.randrange(4)
    out = SIDES[side]
    back = half - ROOT_REACH * scale
    # Anywhere along the edge that leaves the roots on it.
    aside = rng.uniform(-1, 1) * max(half - 0.38 * cell, 0.0)
    dx, dy = out[0] * back - out[1] * aside, out[1] * back + out[0] * aside
    return [round(x + dx, 3), round(y + dy, 3), round(z + lean_x * dx + lean_y * dy, 3)], side * 90.0


def write_game_catalog(catalog):
    """The header the game places islands and their trees from."""
    lines = ['// Generated by tools/make_background_islands.py. Do not edit by hand.',
             '#pragma once', '', '#include <array>', '#include <cstdint>', '#include <string_view>', '',
             'namespace sokoban::backgroundIslandCatalog {', '',
             '// A column a tree may stand on, in the island model\'s own space (Z up, tiles).',
             'struct Anchor {', '    // The middle of the column\'s top.', '    float x;', '    float y;', '    float z;',
             '    // Half the column\'s width.', '    float half;',
             '    // How its top leans: the rise for one tile along X and along Y.', '    float leanX;', '    float leanY;',
             '    // How far the ground falls away along its +X, +Y, -X and -Y sides.', '    float drop[4];',
             '    // On the island\'s rim, where a tree may lean out over the edge.', '    bool rim;',
             '    // Where the island\'s moss has turned gold.', '    bool gold;', '};', '',
             '// A tree\'s roots leave its trunk toward its own +X, cross the ground to an edge this',
             '// far from the foot of the trunk at scale one, and hang down the face under it. A',
             '// tree stands that far from an edge of its column, facing it.',
             'inline constexpr float rootReach = %.3ff;' % ROOT_REACH,
             '// A side of a column is open to roots when the ground falls at least this far along it.',
             'inline constexpr float openDrop = %.3ff;' % OPEN_DROP, '',
             'struct Island {', '    std::string_view body;', '    std::string_view rocks;',
             '    std::string_view farCopy;', '    // Half the island\'s width, the height of its peak and the depth of its keel.',
             '    float radius;', '    float peak;', '    float keelDepth;',
             '    // Column width: a tree is this many tiles across at scale one.', '    float cell;',
             '    const Anchor* anchors;', '    uint32_t anchorCount;', '};', '']
    for island in catalog['islands']:
        lines.append('inline constexpr Anchor anchors%s[] = {' % island['model'][-2:])
        for x, y, z, half, lean_x, lean_y, east, north, west, south, rim, gold in island['anchors']:
            lines.append('    { %.3ff, %.3ff, %.3ff, %.3ff, %.4ff, %.4ff, { %.3ff, %.3ff, %.3ff, %.3ff }, %s, %s },' % (
                x, y, z, half, lean_x, lean_y, east, north, west, south,
                'true' if rim else 'false', 'true' if gold else 'false'))
        lines += ['};', '']
    lines.append('inline constexpr std::array<Island, %d> islands { {' % len(catalog['islands']))
    for island in catalog['islands']:
        lines.append('    { "%s", "%s", "%s", %.2ff, %.2ff, %.2ff, %.2ff, anchors%s, %d },' % (
            island['model'], island['rocks'], island['far'], island['radius'], island['peak'], island['keelDepth'],
            island['cell'], island['model'][-2:], len(island['anchors'])))
    lines += ['} };', '',
              '// 01 round, 02 broad, 03 tall, 04 leans out toward +X; 05 and 06 are gold. All have',
              '// their roots toward +X.',
              'inline constexpr std::array<std::string_view, %d> greenTrees { {' % 3,
              '    "BackgroundTree01", "BackgroundTree02", "BackgroundTree03",', '} };',
              'inline constexpr std::string_view rimTree = "BackgroundTree04";',
              'inline constexpr std::array<std::string_view, 2> goldTrees { {',
              '    "BackgroundTree05", "BackgroundTree06",', '} };', '',
              '} // namespace sokoban::backgroundIslandCatalog', '']
    header = ROOT / 'src/engine/render/BackgroundIslandCatalog.hpp'
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_text('\n'.join(lines), encoding='utf-8')


def place_trees(island, anchors):
    """The trees of the far copy: gathered on the lower terraces, each beside an edge."""
    rng = random.Random(island.seed * 307)
    placed = []
    for anchor in anchors:
        x, y = anchor[0], anchor[1]
        grove = noise(x * 0.3, y * 0.3, island.seed + 31)
        if rng.random() > TREE_SHARE * (0.35 + 1.3 * grove):
            continue
        rim, gold = anchor[-2], anchor[-1]
        if gold:
            model = rng.choice(['BackgroundTree05', 'BackgroundTree06'])
        elif rim and max(anchor[6:10]) >= OPEN_DROP and rng.random() < 0.6:
            model = 'BackgroundTree04'
        else:
            model = rng.choice(['BackgroundTree01', 'BackgroundTree02', 'BackgroundTree02', 'BackgroundTree03'])
        scale = round(rng.uniform(1.05, 1.60) * island.cell, 3)
        position, yaw = stand_tree(anchor, scale, island.cell, rng)
        placed.append(dict(model=model, position=position, yawDegrees=yaw, scale=scale))
    return placed


def tree_matrix(entry):
    return (Matrix.Translation(entry['position']) @ Matrix.Rotation(math.radians(entry['yawDegrees']), 4, 'Z')
            @ Matrix.Scale(entry['scale'], 4))


def build_far(island, body, rocks, placed, trees):
    """Body, rocks and trees in one mesh with most of its triangles taken out."""
    bm = bmesh.new()
    bm.from_mesh(body.data)
    bm.from_mesh(rocks.data)
    for entry in placed:
        before = len(bm.verts)
        bm.from_mesh(trees[entry['model']].data)
        bm.verts.ensure_lookup_table()
        bmesh.ops.transform(bm, matrix=tree_matrix(entry), verts=bm.verts[before:])
    # Every face has corners of its own, for its flat shading and its paint. Reduced like
    # that, each triangle shrinks by itself and the island comes apart into shards: join
    # the corners first, so that what is reduced is a set of closed shells.
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-4)
    # Stone, bark and roots are flat facets; foliage stays smooth, as on the trees.
    surface = bm.loops.layers.float.get('Surface')
    for face in bm.faces:
        face.smooth = surface is not None and all(loop[surface] > 0.9 for loop in face.loops)
    mesh = bpy.data.meshes.new(island.name + '_far_full')
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(paint_material())
    obj = bpy.data.objects.new(island.name + '_far', mesh)
    assets_collection.objects.link(obj)
    modifier = obj.modifiers.new('Reduce', 'DECIMATE')
    modifier.ratio = FAR_RATIO
    reduced = bpy.data.meshes.new_from_object(obj.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    reduced.name = island.name + '_far'
    reduced.validate()
    # Reducing blends what meets at a corner. A face is one material: each takes the
    # kind most of its corners are nearest to.
    kinds = reduced.attributes.get('Surface')
    if kinds and kinds.domain == 'CORNER':
        for polygon in reduced.polygons:
            nearest = [min((KIND_ROCK, KIND_STONE_TOP, KIND_GRASS_TOP, KIND_BARK, KIND_ROOT, KIND_LEAF),
                           key=lambda kind: abs(kind / 8 - kinds.data[index].value))
                       for index in polygon.loop_indices]
            kind = max(set(nearest), key=nearest.count)
            for index in polygon.loop_indices:
                kinds.data[index].value = kind / 8
    # The trees' leaning normals do not survive joining and reducing; a far copy is
    # shaded by its own surface.
    if 'custom_normal' in reduced.attributes:
        reduced.attributes.remove(reduced.attributes['custom_normal'])
    obj.modifiers.clear()
    obj.data = reduced
    bpy.data.meshes.remove(mesh)
    return obj


def pack_paint(mesh):
    """Copies the paint into two UV maps, the only per-vertex channels the game loads.

    PaintRG holds red and green, PaintB blue and the Surface attribute. Blender's
    exporter writes v as 1 - v, so the second component of each is stored flipped here.
    """
    colours = mesh.color_attributes['Col'].data
    surface = mesh.attributes.get('Surface')
    kinds = surface.data if surface and surface.domain == 'CORNER' and len(surface.data) == len(colours) else None
    for name in ('PaintRG', 'PaintB'):
        if name not in mesh.uv_layers:
            mesh.uv_layers.new(name=name, do_init=False)
    red_green, blue = mesh.uv_layers['PaintRG'].data, mesh.uv_layers['PaintB'].data
    for index, colour in enumerate(colours):
        r, g, b = (min(max(c, 0.0), 1.0) for c in colour.color[:3])
        red_green[index].uv = (r, 1.0 - g)
        blue[index].uv = (b, 1.0 - (min(max(kinds[index].value, 0.0), 1.0) if kinds else 0.0))
    mesh.uv_layers['PaintRG'].active_render = True
    # A far copy is a new mesh and has no active colour yet: without one the exporter
    # leaves COLOR_0 out, and the viewport shows the copy unpainted.
    mesh.color_attributes.active_color = mesh.color_attributes['Col']
    mesh.color_attributes.render_color_index = mesh.color_attributes.find('Col')


def export(obj):
    pack_paint(obj.data)
    for other in scene.objects:
        other.select_set(False)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    # Exported from the origin, whatever it stands on in the scene. What is put back is
    # what was taken away, so nothing drifts however often this runs.
    kept = obj.parent, obj.matrix_parent_inverse.copy(), obj.matrix_basis.copy()
    obj.parent = None
    obj.matrix_basis = Matrix.Identity(4)
    bpy.context.view_layer.update()
    path = MODELS / (obj.name + '.glb')
    bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB', use_selection=True, use_active_scene=True,
                              export_animations=False, export_normals=True, export_texcoords=True, export_yup=True,
                              export_attributes=True, export_materials='EXPORT', export_vertex_color='ACTIVE',
                              export_all_vertex_colors=False)
    obj.parent, obj.matrix_parent_inverse, obj.matrix_basis = kept
    return path


def render_preview(name, location, target, lens):
    camera_data = bpy.data.cameras.new(name)
    camera_data.lens = lens
    camera_data.clip_end = 500
    camera = bpy.data.objects.new(name, camera_data)
    display_collection.objects.link(camera)
    camera.location = location
    camera.rotation_euler = (Vector(target) - Vector(location)).to_track_quat('-Z', 'Y').to_euler()
    scene.camera = camera
    scene.render.filepath = str(PREVIEWS / (name + '.png'))
    bpy.ops.render.render(write_still=True, scene=scene.name)


def rebuild_trees_only():
    """Replaces the tree meshes in the open scene, and the far copies built from them.

    Everything else in the scene, hand edits included, is left as it is.
    """
    catalog_path = KIT / 'background_islands.json'
    catalog = json.loads(catalog_path.read_text(encoding='utf-8'))
    count = lambda mesh: sum(len(p.vertices) - 2 for p in mesh.polygons)
    trees = {}
    for entry, (name, style, leaves, seed) in zip(catalog['trees'], TREES):
        current = bpy.data.objects[name]
        fresh = build_tree(name + '_new', style, leaves, seed)
        old_mesh, new_mesh = current.data, fresh.data
        bpy.data.objects.remove(fresh)
        old_mesh.user_remap(new_mesh)
        bpy.data.meshes.remove(old_mesh)
        new_mesh.name = name
        trees[name] = current
        entry['triangles'] = count(new_mesh)
    exports = list(trees.values())
    for record in catalog['islands']:
        old = bpy.data.objects[record['far']]
        placement, old_mesh = old.matrix_world.copy(), old.data
        bpy.data.objects.remove(old)
        bpy.data.meshes.remove(old_mesh)
        far = build_far(type('Named', (), {'name': record['model']}), bpy.data.objects[record['model']],
                        bpy.data.objects[record['rocks']], record['trees'], trees)
        far.matrix_world = placement
        record['triangles']['far'] = count(far.data)
        exports.append(far)
    bpy.context.view_layer.update()
    for obj in exports:
        export(obj)
    catalog_path.write_text(json.dumps(catalog, indent=1) + '\n', encoding='utf-8')
    print('Background island trees rebuilt:', json.dumps({t['model']: t['triangles'] for t in catalog['trees']}))


def build_everything():
    catalog = {'unit': 'one tile', 'up': 'Z in Blender, Y in the glb files', 'islands': [], 'trees': []}
    tree_objects = {}
    for index, (name, style, leaves, seed) in enumerate(TREES):
        tree = build_tree(name, style, leaves, seed)
        tree.location = ((index - 2.5) * 4.2, 0.0, -40.0)
        tree_objects[name] = tree
        catalog['trees'].append({'model': name, 'triangles': sum(len(p.vertices) - 2 for p in tree.data.polygons)})

    exports = list(tree_objects.values())
    for index, spec in enumerate(ISLANDS):
        island = Island(spec)
        build_columns(island)
        body = build_body(island)
        rocks, rock_count = build_rocks(island)
        anchors = tree_anchors(island)
        placed = place_trees(island, anchors)
        far = build_far(island, body, rocks, placed, tree_objects)
        offset = Vector(((index - 1) * DISPLAY_SPACING, 0.0, 0.0))
        body.location = offset
        rocks.parent = body
        far.location = offset + Vector((0.0, 30.0, 0.0))
        for number, entry in enumerate(placed):
            instance = bpy.data.objects.new('%s_tree%02d' % (island.name, number), tree_objects[entry['model']].data)
            display_collection.objects.link(instance)
            instance.parent = body
            instance.matrix_local = tree_matrix(entry)
        exports += [body, rocks, far]
        triangles = lambda obj: sum(len(p.vertices) - 2 for p in obj.data.polygons)
        catalog['islands'].append({
            'model': island.name, 'rocks': island.name + '_rocks', 'far': island.name + '_far',
            'radius': island.radius, 'peak': island.peak, 'keelDepth': round(island.keel_depth, 2),
            'cell': island.cell, 'columns': len(island.columns), 'looseRocks': rock_count,
            'anchors': anchors,
            'triangles': {'body': triangles(body), 'rocks': triangles(rocks), 'far': triangles(far)},
            'trees': placed})

    bpy.context.view_layer.update()
    for obj in exports:
        export(obj)
    (KIT / 'background_islands.json').write_text(json.dumps(catalog, indent=1) + '\n', encoding='utf-8')
    write_game_catalog(catalog)

    if not os.environ.get('BACKGROUND_ISLANDS_SKIP_PREVIEWS'):
        # Presentation: the game's peach sun and periwinkle fill, for the preview renders only.
        sun_data = bpy.data.lights.new('PreviewSun', 'SUN')
        sun_data.energy = 4.0
        sun_data.color = (1.0, 0.64, 0.50)
        sun_data.angle = math.radians(2.0)
        sun = bpy.data.objects.new('PreviewSun', sun_data)
        display_collection.objects.link(sun)
        sun.rotation_euler = Vector((-0.42, -0.67, 0.62)).to_track_quat('Z', 'Y').to_euler()
        world = bpy.data.worlds.new('PreviewSky')
        world.use_nodes = True
        world.node_tree.nodes['Background'].inputs['Color'].default_value = (0.28, 0.34, 0.86, 1.0)
        world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.55
        scene.world = world
        scene.render.engine = 'CYCLES'
        scene.cycles.samples = 48
        scene.cycles.use_denoising = False
        scene.render.resolution_x, scene.render.resolution_y = 1280, 720
        scene.view_settings.view_transform = 'Standard'
        for obj in scene.objects:
            if obj.name.endswith('_far') or obj in tree_objects.values():
                obj.hide_render = True
        render_preview('islands_from_the_side', (-6.0, -66.0, 16.0), (0.0, 0.0, -4.0), 38.0)
        game = Vector((math.sin(math.radians(-32)) * math.sin(math.radians(38)),
                       math.cos(math.radians(-32)) * math.sin(math.radians(38)), math.cos(math.radians(38))))
        render_preview('islands_from_the_game_camera', tuple(game * 78.0), (0.0, 0.0, -3.0), 50.0)
        for obj in scene.objects:
            obj.hide_render = obj.type == 'MESH' and obj not in tree_objects.values()
        render_preview('trees', (0.0, -16.5, -37.9), (0.0, 0.0, -38.9), 24.0)
        for obj in scene.objects:
            obj.hide_render = False
    print('Background islands:', json.dumps({i['model']: i['triangles'] for i in catalog['islands']}))


def export_only():
    """Exports the scene's kit meshes as they stand, hand edits included."""
    catalog = json.loads((KIT / 'background_islands.json').read_text(encoding='utf-8'))
    names = [tree['model'] for tree in catalog['trees']]
    for island in catalog['islands']:
        names += [island['model'], island['rocks'], island['far']]
    bpy.context.view_layer.update()
    for name in names:
        export(bpy.data.objects[name])
    print('Background islands exported:', len(names), 'models')


if ONLY_EXPORT:
    export_only()
elif ONLY_TREES:
    rebuild_trees_only()
else:
    build_everything()
