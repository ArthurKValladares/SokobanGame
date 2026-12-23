"""Author and export the background island kit in Blender 5.

Run in Blender's scripting workspace, or blender --background --python this.py.
Preserves existing scenes; creates BackgroundIslands with editable mesh islands.

The kit is the look settled in Claude outputs/background-islands/round-3,
with its columns made square since: stepped-peak islands built from square
stone columns of two sizes, with a keel of hanging columns, loose rocks off
the rim and broadleaf trees with smooth, clumped canopies. The roots that
hang down the islands' faces are the trees' own, in the colour of their
trunks: each tree has them on its +X side, and stands that side toward an
edge of its column. An island has a few places on its rim where a pond may
lie, each a column two cells wide, and there is one pond model for all of
them; the game lays it on the island that has a waterfall, which pours from
it. Edit the float corner colours in "Col". Each export rebuilds "BiomePaint"
from those colours and broad patches of the board's ground layers. The game
uses just the packed paint, with no texture bindings.

The other biomes' islands are this kit dressed as other places:
tools/make_background_island_biomes.py imports this script, changes its palette and
its plants and builds it again. It relies on the names of the functions and
constants below.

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
  models/background_islands/BackgroundPond.glb            the pond a waterfall pours from
  source/background_islands/background_islands.json       each island's trees, tree anchors and
                                                          pond places
  source/background_islands/previews/*.png
and src/engine/render/BackgroundIslandCatalog.hpp, the same anchors for the game.

The game's mesh loader has no vertex colours, so export() also writes the paint into
the two UV maps: TEXCOORD_0 = (red, green), TEXCOORD_1 = (blue, surface), linear, where
surface says what the face is made of, as its kind over eight (the KIND_ numbers
below). Only shaders/background_island.frag.glsl reads them that way: it lights
foliage as foliage, and it draws the grain of each material over the paint (beds
in the rock, cracks and tufts on the tops, clumps of leaves, grooves in the bark,
ripples on the water), which is why none of that is in these models or their previews.

One unit is one tile and Z is up. An island's origin is the middle of its rim
level; a tree's origin is the foot of its trunk, and the edge its roots go over
is ROOT_REACH from there along +X. The pond's origin is the middle of the top it
lies on, at that top's height, and its water leaves toward +X.
"""
from functools import lru_cache
from pathlib import Path
import json
import math
import os
import random
import sys
import bpy
import bmesh
import numpy as np
from mathutils import Matrix, Vector, noise as noise3

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
from optimize_background_islands import optimize_export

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
KIND_ROCK, KIND_STONE_TOP, KIND_GRASS_TOP, KIND_BARK, KIND_ROOT, KIND_WATER, KIND_LEAF = 0, 1, 2, 3, 4, 5, 8
# Only the other biomes' kits have these: snow, sand and ice, and molten rock.
KIND_POWDER, KIND_GLOW = 6, 7
OPEN_DROP = 0.8         # a side of a column is open to roots when the ground falls this far along it
ROCK_SHARE = 0.42
TREE_SHARE = 0.38
FAR_RATIO = 0.35        # triangles kept in the far copies
FAR_MOST = None         # and at most this many, if it says so
FAR_SMOOTH = (KIND_LEAF,)   # what is smooth on a far copy; everything else is flat facets
EXPORT_COLOURS = 'ACTIVE'   # whether the glb files also carry the paint as COLOR_0, for other programs
BIOME = 'woodland'
# The pond a waterfall pours from lies on a column two cells wide on the rim. The pond
# model is made for a top two tiles wide, the square from -1 to 1, and the game scales
# it by half the width of the column it puts it on; these are in that model's tiles.
POND = 'BackgroundPond'
# The pond is built of squares, like the islands: its water and the stones of its kerb
# are laid out on a grid of tiles this wide. POND_PLAN is the water, '#', seen from
# above with +Y at the top and +X, the side the water leaves by, on the right; 'o' is a
# stone that stands in it. The plan is as wide as it is tall and lies in the middle of
# the top, and one more ring of tiles round it has room for the kerb. The outline is a
# few rectangles pushed together, not one square, and they are offset by two tiles or
# more: a jog of a single tile is lost from as far as the islands are seen, and many of
# them make the outline look like a round one drawn in squares.
POND_TILE = 1.0 / 6.0
POND_PLAN = (
    '####.....',
    '####.....',
    '########.',
    '#########',
    '#o#######',
    '#########',
    '...#####.',
    '...#####.',
    '.........',
)
POND_WATER = 0.09       # how far its water stands above the middle of the top
POND_SPILL = 0.25       # half the width of the gap in its kerb the water leaves by: the plan's middle rows
POND_LIP = 0.07         # how far past the edge of the top its water reaches before it falls
POND_LIP_DROP = 0.13    # and how far below the water's level it has turned down by there
POND_WALL = 3.3         # a pond's column has at least this much wall under the side its water leaves by
# No tree stands nearer a pond's column than this, in tiles, to hang over its water. The
# game clears that much round the one pond an island has. A far copy's trees are part of
# its mesh and have to keep clear of every place a pond may lie, so they keep less far:
# further, and the smallest island would have hardly a tree left.
POND_CLEAR = 0.9
POND_CLEAR_FAR = 0.45
DISPLAY_SPACING = 20.0
# The way out of a column across each of its sides, in the order the game counts them.
SIDES = ((1, 0), (0, 1), (-1, 0), (0, -1))

# Linear colours, as in the mockup shader.
STONE = (0.50, 0.47, 0.38)
MOSS = (0.31, 0.40, 0.12)
GOLD = (0.68, 0.50, 0.10)
ROCK_HIGH = (0.46, 0.40, 0.34)
ROCK_LOW = (0.25, 0.23, 0.30)
UNDERSIDE = (0.20, 0.18, 0.22)
LOOSE_ROCK = ((0.47, 0.42, 0.36), (0.36, 0.33, 0.35))
TRUNK = (0.26, 0.19, 0.14)
WATER_DEEP = (0.06, 0.20, 0.36)
WATER_SHALLOW = (0.20, 0.47, 0.60)
WATER_FOAM = (0.72, 0.86, 0.92)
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


def build_columns(island, ponds=True):
    """Square columns on the island's grid, some of them two cells wide.

    A column's outline runs anticlockwise from its lowest corner in steps of one
    cell, and each step is labelled with the cell across it, so a wide column
    meets each of its neighbours along an edge of its own. Without `ponds` the island
    is laid out as it was before it had places for a pond, which is how its columns
    and trees keep the numbers they had (column_numbers()).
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

    def describe(i, j, n):
        """The column `n` cells wide whose lowest cell is (i, j): all of it follows from those."""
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
        return dict(
            key=(i, j), points=points, labels=labels, centre=(x, y), box=(x0, y0, w),
            top=top, bottom=bottom, level=level, inside=inside,
            slope=((hash2(i, j, island.seed + 13) - 0.5) * TILT, (hash2(i, j, island.seed + 14) - 0.5) * TILT),
            tone=0.90 + 0.20 * hash2(i, j, island.seed + 15),
            cap=mix(STONE, mix(MOSS, GOLD, 1.0 if gold else 0.0), 1.0 if mossy else 0.0),
            mossy=mossy, gold=gold)

    # Where a pond may lie, and a waterfall pour from it: one place looking each way,
    # where the rim allows one. Each is a column two cells wide, low enough to carry
    # trees, with open air and a high wall along the whole of one side. A wide column
    # that is there already is taken as it is; otherwise four single cells are joined
    # into one, which changes those four and nothing else. Of the places that would do
    # for a side, the one furthest out that way is taken. A place on a corner of the
    # island is open on two sides, and its pond may empty over either.
    def open_side(i, j, side):
        beyond = ([(i + 2, j), (i + 2, j + 1)], [(i, j + 2), (i + 1, j + 2)],
                  [(i - 1, j), (i - 1, j + 1)], [(i, j - 1), (i + 1, j - 1)])[side]
        return not any(cell in land for cell in beyond)

    places = []
    taken = set()
    for side, (dx, dy) in enumerate(SIDES if ponds else ()):
        best = None
        for i, j in sorted(land):
            four = [(i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1)]
            if not all(cell in land and cell not in taken for cell in four) or not open_side(i, j, side):
                continue
            owners = {blocks[cell] for cell in four}
            if owners != {(i, j, 2)} and any(n != 1 for _, _, n in owners):
                continue
            column = describe(i, j, 2)
            if column['level'] > island.peak * 0.5 or column['top'] - column['bottom'] < POND_WALL:
                continue
            outward = column['centre'][0] * dx + column['centre'][1] * dy
            if best is None or outward > best[0] + 1e-6:
                best = (outward, i, j)
        if best is not None:
            _, i, j = best
            for cell in [(i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1)]:
                blocks[cell] = (i, j, 2)
                taken.add(cell)
            places.append((i, j))
    island.ponds = [((i, j), side) for i, j in places for side in range(len(SIDES)) if open_side(i, j, side)]

    for i, j, n in sorted(set(blocks.values())):
        column = describe(i, j, n)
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
    # The trunk's own colour as it is at its foot, the whole way: a root is the tree's
    # wood, and reads as part of the tree it hangs from.
    bark = scaled(TRUNK, 0.88)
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
        # A little darker toward its tip, as the trunk is toward its foot.
        colours = [bark] * 5
        colours += [scaled(bark, lerp(1.0, 0.85, index / max(len(path) - 5, 1))) for index in range(len(path) - 5)]
        add_tube(painter, path, colours, out)
    # Away from the edge, and to either side of it.
    for turn in (rng.uniform(2.3, 3.9), rng.choice((-1, 1)) * rng.uniform(1.2, 1.9)):
        heading = out * math.cos(turn) + along * math.sin(turn)
        reach = rng.uniform(0.16, 0.22)
        path = [(heading * 0.03 + up * 0.10, 0.070), (heading * reach * 0.5 + up * 0.04, 0.052),
                (heading * reach + up * 0.0, 0.034), (heading * reach * 1.18 - up * 0.07, 0.014)]
        add_tube(painter, path, [bark, bark, scaled(bark, 0.93), scaled(bark, 0.85)], up)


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
            bare = scaled(mix(*LOOSE_ROCK, rng.random()), tone)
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


def build_pond():
    """The pond a waterfall pours from, for the top of a column two tiles wide.

    The top is the square from -1 to 1 and the origin the middle of it, at its height.
    The pond is built of squares on the grid of POND_PLAN: level water in the plan's
    shape, darker a tile in from its edge, and round it a kerb one tile wide of square
    stone blocks, each of its own length, height and shade, a little taller where the
    kerb turns a corner. The water stands POND_WATER above the origin so that it is level however the
    top under it leans, and the blocks are sunk below the origin for the same reason. On
    the +X side the middle rows of the plan run on through the kerb, between two posts,
    to the edge of the top at x = 1 and a little way over it, where the waterfall's
    particles begin. The game scales the model by half the width of the column it lies
    on and turns its +X to the side the water falls from.
    """
    rng = random.Random(977)
    painter = Painter()
    level, tile = POND_WATER, POND_TILE
    rows, columns = len(POND_PLAN), len(POND_PLAN[0])
    assert all(len(row) == columns for row in POND_PLAN) and rows == columns
    left = lambda column: (column - columns / 2) * tile
    upper = lambda row: (rows / 2 - row) * tile
    spill = [row for row in range(rows) if abs(upper(row) - tile / 2) < POND_SPILL]
    assert abs(upper(spill[0]) - POND_SPILL) < 1e-6 and abs(upper(spill[-1] + 1) + POND_SPILL) < 1e-6
    assert all(POND_PLAN[row][columns - 1] == '#' for row in spill)

    def what(row, column):
        if 0 <= row < rows and 0 <= column < columns:
            return POND_PLAN[row][column]
        # The channel the water leaves by carries the middle rows on through the kerb.
        return '#' if column == columns and row in spill else '.'

    def wet(row, column):
        return what(row, column) == '#'

    def around(row, column, reach=1):
        return [(row + dr, column + dc) for dr in range(-reach, reach + 1) for dc in range(-reach, reach + 1)
                if (dr, dc) != (0, 0)]

    # The water, a tile at a time: pale against the kerb and darker a tile in.
    edge_water = mix(WATER_DEEP, WATER_SHALLOW, 0.9)
    deep_water = mix(WATER_DEEP, WATER_SHALLOW, 0.28)
    for row in range(rows):
        for column in range(columns):
            if what(row, column) == '.':
                continue   # there is water under a stone that stands in it, too
            inner = all(what(*cell) != '.' for cell in around(row, column))
            tone = scaled(deep_water if inner else edge_water, 1.0 + 0.05 * (hash2(row, column, 977) - 0.5))
            x0, x1, y0, y1 = left(column), left(column + 1), upper(row + 1), upper(row)
            painter.face([(x0, y0, level), (x1, y0, level), (x1, y1, level), (x0, y1, level)], [tone] * 4, KIND_WATER)
    # The channel: quicker and whiter toward the edge, and turned down over it.
    quickening = mix(WATER_SHALLOW, WATER_FOAM, 0.55)
    mouth = left(columns)
    painter.face([(mouth, -POND_SPILL, level), (1.0, -POND_SPILL, level), (1.0, POND_SPILL, level),
                  (mouth, POND_SPILL, level)], [edge_water, quickening, quickening, edge_water], KIND_WATER)
    painter.face([(1.0, -POND_SPILL, level), (1.0 + POND_LIP, -POND_SPILL, level - POND_LIP_DROP),
                  (1.0 + POND_LIP, POND_SPILL, level - POND_LIP_DROP), (1.0, POND_SPILL, level)],
                 [quickening, WATER_FOAM, WATER_FOAM, quickening], KIND_WATER)

    def block(x0, x1, y0, y1, height, stone):
        """A square-cut stone: a flat top and four walls down into the ground."""
        top = scaled(stone, 1.08)
        painter.face([(x0, y0, height), (x1, y0, height), (x1, y1, height), (x0, y1, height)], [top] * 4,
                     KIND_STONE_TOP)
        corners = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
        for index, a in enumerate(corners):
            b = corners[(index + 1) % 4]
            shade = scaled(stone, 0.80 if index in (0, 1) else 0.70)
            painter.face([(a[0], a[1], -0.10), (b[0], b[1], -0.10), (b[0], b[1], height), (a[0], a[1], height)],
                         [scaled(shade, 0.9), scaled(shade, 0.9), shade, shade])

    # The kerb: every dry tile that touches the water, corner to corner as well. A
    # straight run of them is cut into blocks one to three tiles long; a tile where the
    # kerb turns is a block of its own, and so are the two posts the channel runs between.
    kerb = {cell for row in range(-1, rows + 1) for column in range(-1, columns + 1)
            if what(row, column) == '.' and any(wet(*cell) for cell in around(row, column))
            for cell in [(row, column)]}
    gate = {cell for cell in kerb if cell[1] == columns}

    def run_of(cell):
        row, column = cell
        along = (row, column - 1) in kerb or (row, column + 1) in kerb
        across = (row - 1, column) in kerb or (row + 1, column) in kerb
        if cell in gate or along == across:
            return None
        return (0, 1) if along else (1, 0)

    used = set()
    for cell in sorted(kerb):
        if cell in used:
            continue
        cells, step = [cell], run_of(cell)
        used.add(cell)
        if step:
            length = rng.choice((1, 2, 2, 3))
            following = (cell[0] + step[0], cell[1] + step[1])
            while len(cells) < length and following in kerb and following not in used and run_of(following) == step:
                cells.append(following)
                used.add(following)
                following = (following[0] + step[0], following[1] + step[1])
        x0, x1 = left(min(c for _, c in cells)), left(max(c for _, c in cells) + 1)
        y0, y1 = upper(max(r for r, _ in cells) + 1), upper(min(r for r, _ in cells))
        stone = scaled(mix(ROCK_HIGH, STONE, rng.uniform(0.1, 0.9)), rng.uniform(0.84, 1.12))
        if cell in gate:
            block(x0, 0.985, y0, y1, 0.24, stone)
        elif step is None:
            block(x0, x1, y0, y1, rng.uniform(0.16, 0.21), stone)
        else:
            block(x0, x1, y0, y1, rng.uniform(0.12, 0.17), stone)

    # Stones that stand in the water: low, flat, and a little smaller than their tile.
    for row in range(rows):
        for column in range(columns):
            if what(row, column) == 'o':
                inset = 0.02
                block(left(column) + inset, left(column + 1) - inset, upper(row + 1) + inset, upper(row) - inset,
                      level + 0.045, scaled(mix(ROCK_HIGH, STONE, 0.6), 0.95))
    return painter.to_object(POND, assets_collection)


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


def tree_anchors(island, numbers=None):
    """Every column a tree may stand on.

    x, y and the height of the middle of its top; half its width; how its top leans,
    as the rise for one tile along X and along Y; how far the ground falls along its
    +X, +Y, -X and -Y sides; 1 on the rim; 1 where the moss is gold; and the column's
    number (column_numbers()), which without `numbers` is its place in this list.
    """
    anchors = []
    for column in island.columns.values():
        if column['level'] > island.peak * 0.5:
            continue
        x, y = column['centre']
        anchors.append([round(x, 3), round(y, 3), round(column['top'], 3), round(column['box'][2] / 2, 3),
                        round(column['slope'][0], 4), round(column['slope'][1], 4), *side_drops(island, column),
                        1 if column['inside'] < 0.22 else 0, 1 if column['gold'] else 0,
                        numbers[column['key']] if numbers else len(anchors)])
    return anchors


def pond_anchors(island):
    """Each place a pond may lie, as the place of its column among the anchors and its side."""
    places = {}
    for column in island.columns.values():
        if column['level'] <= island.peak * 0.5:
            places[column['key']] = len(places)
    return [(places[key], side) for key, side in island.ponds]


def column_numbers(island, before):
    """A number for each column a tree may stand on, that outlasts changes to the island.

    `before` is the same island laid out without its pond places. A column that is in
    both has the place it had among that island's anchors; a column that is new, where
    cells were joined for a pond, has a number past all of those. The game draws each
    column's tree by this number and the far copies keep the trees of the columns that
    are still there, so making room for ponds moved no tree anywhere else.
    """
    same = lambda column: (column['key'], column['box'][2])
    was = {}
    for column in before.columns.values():
        if column['level'] <= before.peak * 0.5:
            was[same(column)] = len(was)
    numbers, fresh = {}, len(was)
    for column in island.columns.values():
        if column['level'] <= island.peak * 0.5:
            if same(column) in was:
                numbers[column['key']] = was[same(column)]
            else:
                numbers[column['key']] = fresh
                fresh += 1
    return numbers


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
             '    // Where the island\'s moss has turned gold.', '    bool gold;',
             '    // The number its tree is drawn by. It is the column\'s own and outlasts changes to',
             '    // the kit round it, so that an island keeps its trees: not its place in this list.',
             '    uint32_t tree;', '};', '',
             '// Where a pond may lie: an anchor whose column is two cells wide and on the rim, and the',
             '// side of it the pond\'s water leaves by and falls from: 0 to 3 for +X, +Y, -X and -Y.',
             '// The far copy has no tree on such a column.',
             'struct Pond {', '    uint32_t anchor;', '    uint32_t side;', '};', '',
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
             '    const Anchor* anchors;', '    uint32_t anchorCount;',
             '    const Pond* ponds;', '    uint32_t pondCount;', '};', '']
    for island in catalog['islands']:
        lines.append('inline constexpr Anchor anchors%s[] = {' % island['model'][-2:])
        for x, y, z, half, lean_x, lean_y, east, north, west, south, rim, gold, number in island['anchors']:
            lines.append('    { %.3ff, %.3ff, %.3ff, %.3ff, %.4ff, %.4ff, { %.3ff, %.3ff, %.3ff, %.3ff }, %s, %s, %d },' % (
                x, y, z, half, lean_x, lean_y, east, north, west, south,
                'true' if rim else 'false', 'true' if gold else 'false', number))
        lines += ['};', '']
        lines.append('inline constexpr Pond ponds%s[] = {' % island['model'][-2:])
        lines += ['    { %d, %d },' % (anchor, side) for anchor, side in island['ponds']]
        lines += ['};', '']
    lines.append('inline constexpr std::array<Island, %d> islands { {' % len(catalog['islands']))
    for island in catalog['islands']:
        lines.append('    { "%s", "%s", "%s", %.2ff, %.2ff, %.2ff, %.2ff, anchors%s, %d, ponds%s, %d },' % (
            island['model'], island['rocks'], island['far'], island['radius'], island['peak'], island['keelDepth'],
            island['cell'], island['model'][-2:], len(island['anchors']), island['model'][-2:], len(island['ponds'])))
    lines += ['} };', '',
              '// 01 round, 02 broad, 03 tall, 04 leans out toward +X; 05 and 06 are gold. All have',
              '// their roots toward +X.',
              'inline constexpr std::array<std::string_view, %d> greenTrees { {' % 3,
              '    "BackgroundTree01", "BackgroundTree02", "BackgroundTree03",', '} };',
              'inline constexpr std::string_view rimTree = "BackgroundTree04";',
              'inline constexpr std::array<std::string_view, 2> goldTrees { {',
              '    "BackgroundTree05", "BackgroundTree06",', '} };', '',
              '// The pond a waterfall pours from. The model is made for a top two tiles wide and is',
              '// scaled by half the width of the column it lies on, its +X toward the side its water',
              '// leaves by. In its own tiles, its water stands this far above the middle of the top,',
              '// and leaves through a gap this wide to either side of the middle of the edge.',
              'inline constexpr std::string_view pond = "%s";' % POND,
              'inline constexpr float pondWater = %.3ff;' % POND_WATER,
              'inline constexpr float pondSpill = %.3ff;' % POND_SPILL,
              '// Its water reaches this far past the edge, and has turned down this far below its',
              '// level by there: where the waterfall begins.',
              'inline constexpr float pondLip = %.3ff;' % POND_LIP,
              'inline constexpr float pondLipDrop = %.3ff;' % POND_LIP_DROP,
              '// No tree of a nearer island stands nearer the column its pond lies on than this, in the',
              '// island\'s tiles: it would hang over the water. The far copies\' trees keep less far.',
              'inline constexpr float pondClear = %.3ff;' % POND_CLEAR, '',
              '} // namespace sokoban::backgroundIslandCatalog', '']
    header = ROOT / 'src/engine/render/BackgroundIslandCatalog.hpp'
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_text('\n'.join(lines), encoding='utf-8')


def plant(island, anchor, rng):
    """A tree for a far copy on an anchor's column: its kind, its size and where it stands."""
    rim, gold = anchor[10], anchor[11]
    if gold:
        model = rng.choice(['BackgroundTree05', 'BackgroundTree06'])
    elif rim and max(anchor[6:10]) >= OPEN_DROP and rng.random() < 0.6:
        model = 'BackgroundTree04'
    else:
        model = rng.choice(['BackgroundTree01', 'BackgroundTree02', 'BackgroundTree02', 'BackgroundTree03'])
    scale = round(rng.uniform(1.05, 1.60) * island.cell, 3)
    position, yaw = stand_tree(anchor, scale, island.cell, rng)
    return dict(model=model, position=position, yawDegrees=yaw, scale=scale, column=anchor[12])


def place_trees(island, anchors):
    """The trees of a far copy: gathered on the lower terraces, each beside an edge.

    Each says the number of the column it stands on, for far_trees().
    """
    rng = random.Random(island.seed * 307)
    placed = []
    for anchor in anchors:
        grove = noise(anchor[0] * 0.3, anchor[1] * 0.3, island.seed + 31)
        if rng.random() > TREE_SHARE * (0.35 + 1.3 * grove):
            continue
        placed.append(plant(island, anchor, rng))
    return placed


def far_trees(island, before, anchors):
    """The trees of the island's far copy.

    They are placed on the island as it was laid out before it had places for a pond,
    so that each stands where it always stood, and then the ones whose column was
    joined into a pond's, or is a pond's place, or lies within POND_CLEAR_FAR of one, are
    left out: a far copy's trees are part of its one mesh, and the game could not take
    one away to make room for a pond or to let it be seen. Others are planted for them
    on columns that were bare.
    """
    places = [anchors[place] for place, _ in pond_anchors(island)]
    ponds = {anchor[12] for anchor in places}
    still = {anchor[12] for anchor in anchors} - ponds

    def clear(entry):
        """Whether a tree stands far enough from every pond's column not to hang over it."""
        x, y = entry['position'][:2]
        return all(max(abs(x - place[0]), abs(y - place[1])) - place[3] >= POND_CLEAR_FAR for place in places)

    placed = place_trees(before, tree_anchors(before))
    kept = [entry for entry in placed if entry['column'] in still and clear(entry)]
    # As many again as were left out, on the columns that had none: the likeliest
    # for a tree first, by the same lie of the groves. The island stays as wooded,
    # if it has the room.
    wooded = {entry['column'] for entry in kept}
    bare = [anchor for anchor in anchors if anchor[12] in still and anchor[12] not in wooded]
    bare.sort(key=lambda anchor: -noise(anchor[0] * 0.3, anchor[1] * 0.3, island.seed + 31))
    rng = random.Random(island.seed * 311)
    for anchor in bare:
        if len(kept) >= len(placed):
            break
        entry = plant(island, anchor, rng)
        if clear(entry):
            kept.append(entry)
    return [{name: value for name, value in entry.items() if name != 'column'} for entry in kept]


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
        face.smooth = surface is not None and all(round(loop[surface] * 8) in FAR_SMOOTH for loop in face.loops)
    triangles = sum(len(face.verts) - 2 for face in bm.faces)
    mesh = bpy.data.meshes.new(island.name + '_far_full')
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(paint_material())
    obj = bpy.data.objects.new(island.name + '_far', mesh)
    assets_collection.objects.link(obj)
    modifier = obj.modifiers.new('Reduce', 'DECIMATE')
    modifier.ratio = min(FAR_RATIO, FAR_MOST / triangles) if FAR_MOST else FAR_RATIO
    reduced = bpy.data.meshes.new_from_object(obj.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    reduced.name = island.name + '_far'
    reduced.validate()
    # Reducing blends what meets at a corner. A face is one material: each takes the
    # kind most of its corners are nearest to.
    kinds = reduced.attributes.get('Surface')
    if kinds and kinds.domain == 'CORNER':
        for polygon in reduced.polygons:
            nearest = [min((KIND_ROCK, KIND_STONE_TOP, KIND_GRASS_TOP, KIND_BARK, KIND_ROOT, KIND_WATER, KIND_LEAF),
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


# Each kit borrows its cliff, bare top and ground cover from the corresponding
# board layers. The powder material (dunes, snow and ice) uses the bare top.
GROUND_LAYERS = {
    'woodland': ('rock_side', 'rock', 'grass'),
    'meadow': ('rock_rounded_cobbles', 'rock', 'grass_flower_meadow'),
    'autumn': ('autumn_rock', 'autumn_rock', 'autumn_grass'),
    'highland': ('rock_blue_slate', 'rock_blue_slate', 'grass_alpine'),
    'snow': ('rock_blue_slate', 'snow_soft', 'snow_soft'),
    'frozen': ('ice_frozen_pond', 'ice_frozen_pond', 'snow_soft'),
    'desert': ('rock_red_sandstone', 'sand_desert_dunes', 'grass_dry_steppe'),
    'canyon': ('rock_red_sandstone', 'soil_cracked_clay', 'grass_dry_steppe'),
    'volcanic': ('rock_dark_basalt', 'rock_dark_basalt', 'rock_dark_basalt'),
    'beach': ('rock_mossy_limestone', 'sand_pale_beach', 'grass_spring_meadow'),
    'jungle': ('rock_mossy_limestone', 'rock_mossy_limestone', 'grass_forest_moss'),
    'bog': ('soil_wet_mud', 'soil_wet_mud', 'grass_forest_moss'),
    'marble': ('rock_white_marble', 'rock_white_marble', 'grass_spring_meadow'),
}


@lru_cache(None)
def ground_washes(layer):
    """Keep broad patches of the ground paint. Fine marks alias on the distant meshes."""
    path = ROOT / 'assets/custom/textures' / ('ground_' + layer + '.png')
    image = bpy.data.images.load(str(path), check_existing=False)
    try:
        image.scale(12, 12)
        srgb = np.array(image.pixels).reshape(12, 12, 4)[:, :, :3]
        return np.where(srgb <= 0.04045, srgb / 12.92, ((srgb + 0.055) / 1.055) ** 2.4)
    finally:
        bpy.data.images.remove(image)


def ground_paint(mesh, kinds):
    """Match the board's pigments at export. Col stays editable across repeated exports."""
    points = np.empty((len(mesh.vertices), 3), np.float32)
    corners = np.empty(len(mesh.loops), np.int32)
    source = np.empty((len(corners), 4), np.float32)
    mesh.vertices.foreach_get('co', points.ravel())
    mesh.loops.foreach_get('vertex_index', corners)
    mesh.color_attributes['Col'].data.foreach_get('color', source.ravel())
    surface = np.rint(kinds * 8).astype(int)
    rock, top, grass = GROUND_LAYERS[BIOME]
    # Immutable shader IDs. Some kits remap the builder's material constants
    # (a volcanic pond emits light). Keep the water and lava paint intact.
    wood = 'rock_dark_basalt' if BIOME == 'volcanic' else 'soil_packed_dirt'
    leaf = 'autumn_grass' if BIOME == 'autumn' else 'grass_spring_meadow'
    layers = (rock, top, grass, wood, wood, None, top, None, leaf)
    strength = (0.48, 0.62, 0.60, 0.34, 0.34, 0, 0.66, 0, 0.32)
    for kind, layer in enumerate(layers):
        mask = surface == kind
        if not layer or not mask.any():
            continue
        x, y, z = points[corners[mask]].T
        # Project continuously round the corners of each column. Four tiles
        # span the paint, matching a board repeat, with taller strokes on bark.
        if kind == KIND_ROCK:
            u, v = x + y, z
        elif kind in (KIND_BARK, KIND_ROOT):
            u, v = 2 * x + y, 0.6 * z
        elif kind == KIND_LEAF:
            u, v = 1.5 * x - y, 0.6 * y + z
        else:
            u, v = x, y
        field = ground_washes(layer)
        uv = np.column_stack((u, v)) * (len(field) / 4) - 0.5
        cell = np.floor(uv)
        i, j = cell.astype(int).T % len(field)
        a, b = (uv - cell).T[:, :, None]
        k, l = (i + 1) % len(field), (j + 1) % len(field)
        pigment = lerp(lerp(field[j, i], field[j, k], a), lerp(field[l, i], field[l, k], a), b)

        # Preserve the colour of blossoms, cactus ribs and frost on branches.
        # The paint still groups them in warm lights and cooler shadows.
        old = source[mask, :3].clip(0, 1)
        luma = np.array([0.2126, 0.7152, 0.0722])
        value = old @ luma
        ref = field.mean((0, 1)) @ luma
        weight = strength[kind]
        if kind in (KIND_BARK, KIND_ROOT, KIND_LEAF):
            chroma = old / np.maximum(value[:, None], 0.01)
            affinity = np.clip(1 - np.abs(chroma - pigment / ref).max(1), 0, 1)
            weight *= affinity[:, None]
        # Retain the dark keel and each bed's authored depth. A little more
        # contrast on foliage keeps groups of leaves legible through the mist.
        ground = pigment * (value[:, None] / ref) ** 0.68
        base = lerp(old, ground, weight)
        pivot = 0.20 if kind == KIND_LEAF else ref
        light = np.clip(value / pivot - 1, -1, 1)[:, None]
        source[mask, :3] = (base * (1 + light * [0.14, 0.05, -0.055])).clip(0, 1)
    paint = mesh.color_attributes.get('BiomePaint') or mesh.color_attributes.new(
        name='BiomePaint', type='FLOAT_COLOR', domain='CORNER')
    paint.data.foreach_set('color', source.ravel())
    return paint


def pack_paint(mesh):
    """Copies the paint into two UV maps, the only per-vertex channels the game loads.

    PaintRG holds red and green, PaintB blue and the Surface attribute. Blender's
    exporter writes v as 1 - v, so the second component of each is stored flipped here.
    """
    surface = mesh.attributes.get('Surface')
    # Adding a colour or UV layer may invalidate a reference to the previous layer.
    kinds = np.zeros(len(mesh.loops), np.float32)
    if surface and surface.domain == 'CORNER' and len(surface.data) == len(kinds):
        surface.data.foreach_get('value', kinds)
        paint_name = ground_paint(mesh, kinds).name
    else:
        paint_name = 'Col'
    for name in ('PaintRG', 'PaintB'):
        if name not in mesh.uv_layers:
            mesh.uv_layers.new(name=name, do_init=False)
    red_green, blue = mesh.uv_layers['PaintRG'].data, mesh.uv_layers['PaintB'].data
    paint = mesh.color_attributes[paint_name]
    for index, colour in enumerate(paint.data):
        r, g, b = (min(max(c, 0.0), 1.0) for c in colour.color[:3])
        red_green[index].uv = (r, 1.0 - g)
        blue[index].uv = (b, 1.0 - min(max(float(kinds[index]), 0.0), 1.0))
    mesh.uv_layers['PaintRG'].active_render = True
    # A far copy is a new mesh and has no active colour yet: without one the exporter
    # leaves COLOR_0 out, and the viewport shows the copy unpainted.
    mesh.color_attributes.active_color = paint
    mesh.color_attributes.render_color_index = mesh.color_attributes.find(paint.name)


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
                              export_attributes=True, export_materials='EXPORT', export_vertex_color=EXPORT_COLOURS,
                              export_all_vertex_colors=False)
    obj.parent, obj.matrix_parent_inverse, obj.matrix_basis = kept
    # Leave the editable source layer selected for the artist.
    obj.data.color_attributes.active_color = obj.data.color_attributes['Col']
    return optimize_export(path)


def export_kit(objects, catalog):
    """Record exported costs, leaving the editable meshes and tree placements alone."""
    counts = {obj.name: export(obj) for obj in objects}
    for entry in catalog['trees'] + [catalog['pond']]:
        if entry['model'] in counts:
            entry['triangles'] = counts[entry['model']]
    for island in catalog['islands']:
        for part, key in (('body', 'model'), ('far', 'far'), ('rocks', 'rocks')):
            if island[key] in counts:
                island['triangles'][part] = counts[island[key]]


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
    export_kit(exports, catalog)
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

    pond = build_pond()
    pond.location = (0.0, 6.0, -40.0)
    catalog['pond'] = {'model': POND, 'triangles': sum(len(p.vertices) - 2 for p in pond.data.polygons)}

    exports = list(tree_objects.values()) + [pond]
    for index, spec in enumerate(ISLANDS):
        island = Island(spec)
        build_columns(island)
        before = Island(spec)
        build_columns(before, ponds=False)
        body = build_body(island)
        rocks, rock_count = build_rocks(island)
        anchors = tree_anchors(island, column_numbers(island, before))
        placed = far_trees(island, before, anchors)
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
        # For the previews, a pond on the first of the island's places, as the game
        # lays one on an island that has a waterfall.
        ponds = pond_anchors(island)
        if ponds:
            number, side = ponds[0]
            x, y, top, half = anchors[number][:4]
            instance = bpy.data.objects.new(island.name + '_pond', pond.data)
            display_collection.objects.link(instance)
            instance.parent = body
            instance.matrix_local = (Matrix.Translation((x, y, top)) @ Matrix.Rotation(side * math.tau / 4, 4, 'Z')
                                     @ Matrix.Scale(half, 4))
        exports += [body, rocks, far]
        triangles = lambda obj: sum(len(p.vertices) - 2 for p in obj.data.polygons)
        catalog['islands'].append({
            'model': island.name, 'rocks': island.name + '_rocks', 'far': island.name + '_far',
            'radius': island.radius, 'peak': island.peak, 'keelDepth': round(island.keel_depth, 2),
            'cell': island.cell, 'columns': len(island.columns), 'looseRocks': rock_count,
            'anchors': anchors,
            'ponds': [list(place) for place in ponds],
            'triangles': {'body': triangles(body), 'rocks': triangles(rocks), 'far': triangles(far)},
            'trees': placed})

    bpy.context.view_layer.update()
    export_kit(exports, catalog)
    (KIT / 'background_islands.json').write_text(json.dumps(catalog, indent=1) + '\n', encoding='utf-8')
    write_game_catalog(catalog)
    next(n for n in paint_material().node_tree.nodes if n.type == 'VERTEX_COLOR').layer_name = 'BiomePaint'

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
            if obj.name.endswith('_far') or obj in tree_objects.values() or obj is pond:
                obj.hide_render = True
        render_preview('islands_from_the_side', (-6.0, -66.0, 16.0), (0.0, 0.0, -4.0), 38.0)
        game = Vector((math.sin(math.radians(-32)) * math.sin(math.radians(38)),
                       math.cos(math.radians(-32)) * math.sin(math.radians(38)), math.cos(math.radians(38))))
        render_preview('islands_from_the_game_camera', tuple(game * 78.0), (0.0, 0.0, -3.0), 50.0)
        for obj in scene.objects:
            obj.hide_render = obj.type == 'MESH' and obj not in tree_objects.values() and obj is not pond
        render_preview('trees', (0.0, -16.5, -37.9), (0.0, 0.0, -38.9), 24.0)
        for obj in scene.objects:
            obj.hide_render = False
    print('Background islands:', json.dumps({i['model']: i['triangles'] for i in catalog['islands']}))


def export_only():
    """Exports the scene's kit meshes as they stand, hand edits included."""
    catalog = json.loads((KIT / 'background_islands.json').read_text(encoding='utf-8'))
    names = [tree['model'] for tree in catalog['trees']] + [catalog['pond']['model']]
    for island in catalog['islands']:
        names += [island['model'], island['rocks'], island['far']]
    bpy.context.view_layer.update()
    export_kit([bpy.data.objects[name] for name in names], catalog)
    (KIT / 'background_islands.json').write_text(json.dumps(catalog, indent=1) + '\n', encoding='utf-8')
    print('Background islands exported:', len(names), 'models')


if __name__ == '__main__':
    if ONLY_EXPORT:
        export_only()
    elif ONLY_TREES:
        rebuild_trees_only()
    else:
        build_everything()
