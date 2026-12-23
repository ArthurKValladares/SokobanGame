"""Author and export the mossy ruin wall modules in Blender 5.

blender -b --factory-startup -P tools/make_ruin_walls.py

Crumbling limestone masonry after the Mossy ruins mockup: courses of pale,
worn blocks round a rubble core, under heavy top slabs, with moss thick on
every top and creeping down the faces. The wall has broken down unevenly:
each quarter of a cell stands to its own height, the full wall or a course
or two lower, so the top steps like a ruin's.

Like the hedge wall, a ruin wall has six shapes, picked by the game from
which of its sides meet another ruin wall: island (none), end (South), strip
(East and West), corner (South and West), edge (East, South and West) and
interior (all four). Every block ends at the cell's border, so a module can
be turned any way and still meet its neighbour course for course; the
courses are the same in every module and version. Each version keeps its
quarters' heights in every shape, so a wall keeps its silhouette as its
neighbours change. A model's origin is the cell's north-west corner, North
is -Y, and the cell spans 0..1 on X and Y.

Writes assets/custom/models/ruin_walls/ and saves the editable source as
assets/custom/source/ruin_walls.blend.
"""
from pathlib import Path
import math
import random
import bpy
import bmesh
import numpy as np
from mathutils import Vector

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'assets/custom/source'
MODELS = ROOT / 'assets/custom/models/ruin_walls'
MODELS.mkdir(parents=True, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = 'RuinWalls'
assets_collection = bpy.data.collections.new('Ruin wall assets | 24 meshes')
scene.collection.children.link(assets_collection)

HEIGHT = 1.0
# The tops of the courses, from the ground up; a cap slab tops the last one.
COURSES = (0, .13, .25, .375, .49, .61, .72, .85)
CAP = HEIGHT - COURSES[-1]
# A quarter stands to the top of one of these courses, with its cap above.
STANDS = (7, 6, 5)
MARGIN = .025       # how far an open face stands back from the cell's border
CORE = .085         # how far the rubble core stands back behind the blocks
GAP = .011          # the open joint between two blocks
BEVEL = .012        # the worn edges of a block
BOND = .1           # how far a corner block runs past the face it crosses:
                    # a little less than the shallowest block, so they overlap
TEXTURE = 512       # pixels per unit of height

# Sides in the game's N/E/S/W order; North is -Y, the cell's y = 0 border.
NORTH, EAST, SOUTH, WEST = range(4)


def periodic_noise(rng, shape, scale):
    """Smooth noise that wraps on both axes; scale is a feature size in
    pixels. Normalised to unit deviation."""
    white = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    field = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-(fx ** 2 + fy ** 2) * (scale * 2.2) ** 2)))
    return field / max(field.std(), 1e-9)


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


LIMESTONE = np.array((.80, .78, .70))
# Muted, olive moss close to the stone's own value, so it reads as growth
# on the stone rather than paint over it.
MOSS_DARK = np.array((.50, .57, .35))
MOSS_LIGHT = np.array((.61, .67, .43))
SOIL = np.array((.36, .28, .19))
MORTAR = np.array((.38, .36, .31))


def limestone(rng, shape):
    """Pale, worn limestone: broad mottling, fine grain and dark pits."""
    mottle = periodic_noise(rng, shape, 40)
    blotch = periodic_noise(rng, shape, 14)
    grain = rng.standard_normal(shape)
    pits = periodic_noise(rng, shape, 1.2)
    shade = 1 + .05 * mottle + .03 * blotch + .035 * grain - .18 * (pits > 2.4)
    tint = .015 * periodic_noise(rng, shape, 60)
    colour = LIMESTONE[None, None, :] * shade[..., None]
    colour[..., 2] -= tint
    return colour


def moss(rng, shape, coverage):
    """Moss over the stone where a patchy mask passes its coverage, which
    may vary over the image; returns the moss colour and its soft mask."""
    # Broad, soft-edged patches: little fine detail, so the moss reads as
    # calm cushions rather than speckle.
    patches = .78 * periodic_noise(rng, shape, 34) + .22 * periodic_noise(rng, shape, 13)
    patches /= max(patches.std(), 1e-9)
    # The threshold that leaves `coverage` of a unit normal field above it.
    threshold = np.sqrt(2) * erfinv(1 - 2 * np.clip(coverage, .001, .999))
    mask = .88 * smoothstep(threshold - .3, threshold + .3, patches)
    tone = smoothstep(-1.8, 1.8, periodic_noise(rng, shape, 16))
    colour = MOSS_DARK[None, None, :] + (MOSS_LIGHT - MOSS_DARK)[None, None, :] * tone[..., None]
    # A faint grain, so a cushion is not a flat colour.
    colour *= (1 + .025 * periodic_noise(rng, shape, 1.5))[..., None]
    return colour, mask


def erfinv(y):
    """An approximate inverse error function, good to a few thousandths."""
    a = .147
    ln = np.log(1 - y * y)
    first = 2 / (math.pi * a) + ln / 2
    return np.sign(y) * np.sqrt(np.sqrt(first * first - ln / a) - first)


def side_texture(rng, width, height):
    """Rows are heights from the base up, columns the place along a face.
    Moss gathers toward the top and drips down here and there."""
    shape = (height, width)
    stone = limestone(rng, shape)
    z = ((np.arange(height) + .5) / height)[:, None] * np.ones(shape)
    # Rain stains: faint darker streaks running down from the top.
    streaks = periodic_noise(rng, (1, width), 3)[0]
    stain = smoothstep(.8, 2.2, streaks)[None, :] * smoothstep(.2, 1, z) * .12
    stone *= (1 - stain)[..., None]
    drips = smoothstep(1.1, 2.0, periodic_noise(rng, (1, width), 5)[0])[None, :]
    coverage = .07 + .55 * smoothstep(.4, 1.0, z) + .4 * drips * smoothstep(.15, .9, z)
    colour, mask = moss(rng, shape, coverage)
    return stone * (1 - mask[..., None]) + colour * mask[..., None]


def top_texture(rng, size):
    shape = (size, size)
    stone = limestone(rng, shape)
    # A few soft smudges of soil, faint enough not to read as spots.
    soil = .45 * smoothstep(1.7, 2.6, periodic_noise(rng, shape, 30))
    stone = stone * (1 - soil[..., None]) + SOIL[None, None, :] * soil[..., None]
    colour, mask = moss(rng, shape, np.full(shape, .62))
    return stone * (1 - mask[..., None]) + colour * mask[..., None]


def mortar_texture(rng, width, height):
    shape = (height, width)
    grain = rng.standard_normal(shape)
    shade = 1 + .12 * periodic_noise(rng, shape, 4) + .08 * grain
    colour = MORTAR[None, None, :] * shade[..., None]
    specks = smoothstep(1.4, 2.0, periodic_noise(rng, shape, 3))
    return colour * (1 - specks[..., None]) + (MOSS_DARK * .8)[None, None, :] * specks[..., None]


# The atlas: faces | mortar | tops, as fractions of its width.
SIDE_REGION = (0, .4375)
MORTAR_REGION = (.4375, .5)
TOP_REGION = (.5, 1)
SIDE_SPAN = 1.15    # the place along a face the side region covers
TOP_SPAN = 1.2      # the stretch of top the top region covers


def atlas_material(rng, name):
    height = TEXTURE
    width = TEXTURE * 2
    pixels = np.ones((height, width, 4))
    side = int(width * SIDE_REGION[1])
    mortar = int(width * MORTAR_REGION[1])
    pixels[:, :side, :3] = side_texture(rng, side, height)
    pixels[:, side:mortar, :3] = mortar_texture(rng, mortar - side, height)
    pixels[:, mortar:, :3] = top_texture(rng, height)
    image = bpy.data.images.new(name, width, height, alpha=False)
    image.pixels.foreach_set(np.clip(pixels, 0, 1).astype(np.float32).ravel())
    image.pack()
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    bsdf = next(n for n in tree.nodes if n.type == 'BSDF_PRINCIPLED')
    bsdf.inputs['Roughness'].default_value = .9
    texture = tree.nodes.new('ShaderNodeTexImage')
    texture.image = image
    texture.interpolation = 'Linear'
    tree.links.new(texture.outputs['Color'], bsdf.inputs['Base Color'])
    return material


class Module:
    """Blocks gathered into one mesh. Each block is a chamfered hexahedron;
    its faces take their texture from what it is: a cap's top from the top
    region, every other face of a block from the side region, the core from
    the mortar."""

    def __init__(self):
        self.points, self.faces, self.kinds = [], [], []

    def block(self, corners, kind, offset, bevel=BEVEL):
        bm = bmesh.new()
        verts = [bm.verts.new(corner) for corner in corners]
        for face in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6),
                     (3, 0, 4, 7)):
            bm.faces.new([verts[i] for i in face])
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        if bevel:
            edges = list(bm.edges)
            if kind == 'stone' and self.trim_backs:
                # The rear rectangle faces the rubble. Retain the entire
                # front chamfer and the two upper returns along the depth.
                back = {verts[i] for i in (2, 3, 6, 7)}
                front = {verts[i] for i in (0, 1, 4, 5)}
                edges = [e for e in edges if front.issuperset(e.verts) or
                         (not back.issuperset(e.verts) and all(v in verts[4:] for v in e.verts))]
            bmesh.ops.bevel(bm, geom=edges, offset=bevel, segments=1,
                            affect='EDGES', profile=.5)
        bm.verts.index_update()
        start = len(self.points)
        self.points += [tuple(v.co) for v in bm.verts]
        for face in bm.faces:
            self.faces.append(tuple(start + v.index for v in face.verts))
            self.kinds.append((kind, offset))
        bm.free()

    def box(self, x0, x1, y0, y1, z0, z1, kind, offset, *, bevel=BEVEL, tilt=(0, 0), lift=0):
        """An axis-aligned block, its top tilted by tilt (rise over x and y)
        and raised by lift."""
        cx, cy = (x0 + x1) / 2, (y0 + y1) / 2

        def top(x, y):
            return z1 + lift + tilt[0] * (x - cx) + tilt[1] * (y - cy)

        corners = [(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                   (x0, y0, top(x0, y0)), (x1, y0, top(x1, y0)), (x1, y1, top(x1, y1)),
                   (x0, y1, top(x0, y1))]
        self.block(corners, kind, offset, bevel)

    def object(self, name, material):
        mesh = bpy.data.meshes.new(name + '_mesh')
        mesh.from_pydata(self.points, [], self.faces)
        mesh.materials.append(material)
        mesh.update()
        uv = mesh.uv_layers.new(name='UVMap')

        def region(span, a, b):
            low, high = span
            return low + (high - low) * min(max(a, .002), .998), min(max(b, .002), .998)

        for polygon, (kind, offset) in zip(mesh.polygons, self.kinds):
            normal = polygon.normal
            for loop_index in polygon.loop_indices:
                x, y, z = mesh.vertices[mesh.loops[loop_index].vertex_index].co
                if kind == 'core':
                    u, v = region(MORTAR_REGION, (x + y) % 1, z)
                elif kind == 'cap' and normal.z > .6:
                    u, v = region(TOP_REGION, (offset[0] + x) / TOP_SPAN, (offset[1] + y) / TOP_SPAN)
                else:
                    along = y if abs(normal.x) > abs(normal.y) else x
                    u, v = region(SIDE_REGION, (offset[0] + along) / SIDE_SPAN, z / HEIGHT)
                uv.data[loop_index].uv = (u, v)
        obj = bpy.data.objects.new(name, mesh)
        assets_collection.objects.link(obj)
        return obj


def quarters(heights):
    """The four quarters of a cell, NW, NE, SE, SW, each (x0, x1, y0, y1,
    course it stands to)."""
    return [(0, .5, 0, .5, heights[0]), (.5, 1, 0, .5, heights[1]),
            (.5, 1, .5, 1, heights[2]), (0, .5, .5, 1, heights[3])]


def side_line(box, side):
    """A box side as (start, end, inward) in the plane, clockwise round the
    box seen from above with North at the top."""
    x0, x1, y0, y1 = box
    return [((x0, y0), (x1, y0), (0, 1)), ((x1, y0), (x1, y1), (-1, 0)),
            ((x1, y1), (x0, y1), (0, -1)), ((x0, y1), (x0, y0), (1, 0))][side]


def ruin_block(name, rng, heights, joined, material):
    """One cell of ruin, origin at its north-west corner, base at Z=0."""
    module = Module()
    module.trim_backs = not joined or (joined == (SOUTH,) and name[-2:] != '04')
    cells = quarters(heights)
    # Which quarter neighbours which across each of its sides, inside the cell.
    inner = {0: {EAST: 1, SOUTH: 3}, 1: {WEST: 0, SOUTH: 2}, 2: {NORTH: 1, WEST: 3},
             3: {NORTH: 0, EAST: 2}}
    for index, (qx0, qx1, qy0, qy1, stand) in enumerate(cells):
        # An open face stands back from the border; a joined side or the
        # middle of the cell runs right to it.
        border = {NORTH: qy0 == 0, EAST: qx1 == 1, SOUTH: qy1 == 1, WEST: qx0 == 0}
        is_open = {side: border[side] and side not in joined for side in range(4)}
        x0 = qx0 + (MARGIN if is_open[WEST] else 0)
        x1 = qx1 - (MARGIN if is_open[EAST] else 0)
        y0 = qy0 + (MARGIN if is_open[NORTH] else 0)
        y1 = qy1 - (MARGIN if is_open[SOUTH] else 0)
        top = COURSES[stand]
        # The courses each side shows: all of them on an open face; on a
        # joined side or toward the next quarter, only those that may stand
        # above the wall beyond it.
        shows = {}
        for side in range(4):
            if is_open[side]:
                low = 0
            elif side in inner[index]:
                low = cells[inner[index][side]][4]
            else:
                low = min(STANDS)
            shows[side] = range(low, stand)
        # The rubble core, behind the blocks of every face that has them.
        core_inset = {side: (CORE if len(shows[side]) else 0) for side in range(4)}
        module.box(x0 + core_inset[WEST], x1 - core_inset[EAST], y0 + core_inset[NORTH],
                   y1 - core_inset[SOUTH], 0, top, 'core', (0, 0), bevel=0)
        box = (x0, x1, y0, y1)
        for side in range(4):
            start, end, inward = side_line(box, side)
            length = math.dist(start, end)
            direction = ((end[0] - start[0]) / length, (end[1] - start[1]) / length)
            for course in shows[side]:
                z0, z1 = COURSES[course], COURSES[course + 1]
                # Bonded corners: where the next face also shows this
                # course, the two take turns to run through the corner.
                before, after = (side - 1) % 4, (side + 1) % 4
                lead = 0.0
                trail = 0.0
                depth = rng.uniform(.11, .14)
                if course in shows[before] and (course + side) % 2 == 1:
                    lead = BOND
                if course in shows[after] and (course + side) % 2 == 0:
                    trail = BOND
                t = lead
                while length - trail - t > 1e-6:
                    size = rng.uniform(.17, .32)
                    if length - trail - (t + size) < .1:
                        size = length - trail - t
                    t0, t1 = t + GAP / 2, t + size - GAP / 2
                    t += size
                    # A block now and then has fallen out of an open face.
                    if is_open[side] and course > 0 and rng.random() < .05:
                        continue
                    recess = rng.uniform(-.008, .012) if is_open[side] else rng.uniform(0, .006)
                    back = recess + depth

                    def point(along, into, z):
                        return (start[0] + direction[0] * along + inward[0] * into,
                                start[1] + direction[1] * along + inward[1] * into, z)

                    sag = rng.uniform(-.008, 0)
                    tip = rng.uniform(-.006, .006)
                    zb, zt = z0 + GAP / 2, z1 - GAP / 2
                    corners = [point(t0, recess, zb), point(t1, recess, zb), point(t1, back, zb),
                               point(t0, back, zb), point(t0, recess, zt + sag + tip),
                               point(t1, recess, zt + sag - tip), point(t1, back, zt + sag - tip),
                               point(t0, back, zt + sag + tip)]
                    module.block(corners, 'stone', (rng.uniform(0, SIDE_SPAN - 1), 0))
        # The cap: one to three slabs over the top, each worn and settled.
        over = {side: (.012 if is_open[side] else 0) for side in range(4)}
        cx0, cx1 = x0 - over[WEST], x1 + over[EAST]
        cy0, cy1 = y0 - over[NORTH], y1 + over[SOUTH]
        slabs = [(cx0, cx1, cy0, cy1)]
        for _ in range(rng.choice((0, 0, 1))):
            slab = max(slabs, key=lambda s: max(s[1] - s[0], s[3] - s[2]))
            slabs.remove(slab)
            sx0, sx1, sy0, sy1 = slab
            cut = rng.uniform(.38, .62)
            if sx1 - sx0 >= sy1 - sy0:
                mid = sx0 + (sx1 - sx0) * cut
                slabs += [(sx0, mid, sy0, sy1), (mid, sx1, sy0, sy1)]
            else:
                mid = sy0 + (sy1 - sy0) * cut
                slabs += [(sx0, sx1, sy0, mid), (sx0, sx1, mid, sy1)]
        for sx0, sx1, sy0, sy1 in slabs:
            # Keep the joint between slabs, but not at the cell's border.
            gx0 = GAP / 2 if sx0 > cx0 + 1e-6 or (0 < sx0 < 1) else 0
            gx1 = GAP / 2 if sx1 < cx1 - 1e-6 or (0 < sx1 < 1) else 0
            gy0 = GAP / 2 if sy0 > cy0 + 1e-6 or (0 < sy0 < 1) else 0
            gy1 = GAP / 2 if sy1 < cy1 - 1e-6 or (0 < sy1 < 1) else 0
            tilt = (rng.uniform(-.03, .03), rng.uniform(-.03, .03))
            lift = -rng.uniform(.004, .02)
            module.box(sx0 + gx0, sx1 - gx1, sy0 + gy0, sy1 - gy1, top + GAP / 2, top + CAP,
                       'cap', (rng.uniform(0, TOP_SPAN - 1), rng.uniform(0, TOP_SPAN - 1)),
                       bevel=BEVEL * 1.3, tilt=tilt, lift=lift)
    return module.object(name, material)


# (name, joined sides): the shapes in the order of the game's
# tileModuleCanonicalMasks, whose bits are the open sides N=1 E=2 S=4 W=8.
SHAPES = (('', ()), ('end_', (SOUTH,)), ('strip_', (EAST, WEST)), ('corner_', (SOUTH, WEST)),
          ('edge_', (EAST, SOUTH, WEST)), ('interior_', (NORTH, EAST, SOUTH, WEST)))

# Each version's quarters, NW, NE, SE, SW: the course each stands to.
VERSION_STANDS = ((7, 7, 6, 7), (7, 6, 7, 5), (6, 7, 7, 7), (7, 5, 6, 7))

objects = []
for variant in range(4):
    material = atlas_material(np.random.default_rng(23 + variant), f'MossyRuinWall{variant + 1:02d}_limestone')
    for row, (shape, joined) in enumerate(SHAPES):
        # The same seed for every shape of a version, so its blocks fall the
        # same way whichever shape the game picks.
        rng = random.Random(5077 + variant * 211)
        name = f'ruin_wall_{shape}{variant + 1:02d}'
        obj = ruin_block(name, rng, VERSION_STANDS[variant], joined, material)
        obj.location = (variant * 1.6, row * 1.6, 0)
        obj['placement'] = 'Origin at the cell\'s north-west corner, base at Z=0; North is -Y.'
        obj.asset_mark()
        obj.asset_data.description = (
            f'Mossy ruin wall, {(shape or "island_").rstrip("_")} module, version {variant + 1}.')
        for tag in ('Walls', 'Ruins', 'Moss', 'Limestone', 'Sokoban'):
            obj.asset_data.tags.new(tag)
        objects.append(obj)

for obj in objects:
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    offset = obj.location.copy()
    obj.location = (0, 0, 0)
    bpy.ops.export_scene.gltf(filepath=str(MODELS / (obj.name + '.glb')),
                              export_format='GLB', use_selection=True, use_active_scene=True,
                              export_animations=False, export_normals=True,
                              export_texcoords=True, export_yup=True,
                              export_materials='EXPORT')
    obj.location = offset
    obj.data.calc_loop_triangles()
    print('EXPORTED', obj.name, len(obj.data.loop_triangles), 'triangles')

bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE / 'ruin_walls.blend'))
print('SAVED')
