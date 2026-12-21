"""Shared pieces for the joined wall module scripts run in Blender 5.

A joined wall family has six shapes, picked by the game from which of a
cell's sides meet another wall of the family: island (none), end (South),
strip (East and West), corner (South and West), edge (East, South and West)
and interior (all four). A model's origin is the cell's north-west corner,
North is -Y, and the cell spans 0..1 on X and Y.

Imported by make_slate_walls.py, make_ice_walls.py and make_snow_walls.py,
which put this folder on the path first.
"""
from pathlib import Path
import math
import bpy
import bmesh
import numpy as np
from mathutils import Vector, noise

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'assets/custom/source'
HEIGHT = 1.0
TEXTURE = 512       # pixels per unit of height

# Sides in the game's N/E/S/W order; North is -Y, the cell's y = 0 border.
NORTH, EAST, SOUTH, WEST = range(4)

# (name, joined sides): the shapes in the order of the game's
# tileModuleCanonicalMasks, whose bits are the open sides N=1 E=2 S=4 W=8.
SHAPES = (('', ()), ('end_', (SOUTH,)), ('strip_', (EAST, WEST)), ('corner_', (SOUTH, WEST)),
          ('edge_', (EAST, SOUTH, WEST)), ('interior_', (NORTH, EAST, SOUTH, WEST)))

# The atlas: faces | core | tops, as fractions of its width.
SIDE_REGION = (0, .4375)
CORE_REGION = (.4375, .5)
TOP_REGION = (.5, 1)
SIDE_SPAN = 1.15    # the place along a face the side region covers
TOP_SPAN = 1.2      # the stretch of top the top region covers


def periodic_noise(rng, shape, scale):
    """Smooth noise that wraps on both axes; scale is a feature size in
    pixels. Normalised to unit deviation."""
    white = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    field = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-(fx ** 2 + fy ** 2) * (scale * 2.2) ** 2)))
    return field / max(field.std(), 1e-9)


def stretched_noise(rng, shape, across, along):
    """Noise drawn out along the image's rows (across > along) or columns."""
    white = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    field = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-((fx * across) ** 2 + (fy * along) ** 2) * 4.8)))
    return field / max(field.std(), 1e-9)


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def atlas_material(name, side, core, top, roughness):
    """A material over one atlas image; side, core and top are colour
    arrays sized for their regions (see atlas_shapes)."""
    height = TEXTURE
    width = TEXTURE * 2
    pixels = np.ones((height, width, 4))
    a, b = int(width * SIDE_REGION[1]), int(width * CORE_REGION[1])
    pixels[:, :a, :3] = side
    pixels[:, a:b, :3] = core
    pixels[:, b:, :3] = top
    image = bpy.data.images.new(name, width, height, alpha=False)
    image.pixels.foreach_set(np.clip(pixels, 0, 1).astype(np.float32).ravel())
    image.pack()
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    bsdf = next(n for n in tree.nodes if n.type == 'BSDF_PRINCIPLED')
    bsdf.inputs['Roughness'].default_value = roughness
    texture = tree.nodes.new('ShaderNodeTexImage')
    texture.image = image
    texture.interpolation = 'Linear'
    tree.links.new(texture.outputs['Color'], bsdf.inputs['Base Color'])
    return material


def atlas_shapes():
    """The (rows, columns) of the side, core and top regions."""
    width = TEXTURE * 2
    a, b = int(width * SIDE_REGION[1]), int(width * CORE_REGION[1])
    return (TEXTURE, a), (TEXTURE, b - a), (TEXTURE, width - b)


def open_sides(joined):
    return [side not in joined for side in range(4)]


def footprint(joined, margin):
    """The cell's footprint, standing back by margin from each open side."""
    is_open = open_sides(joined)
    return (margin if is_open[WEST] else 0, 1 - margin if is_open[EAST] else 1,
            margin if is_open[NORTH] else 0, 1 - margin if is_open[SOUTH] else 1)


class Module:
    """Pieces gathered into one mesh. Each face takes its texture from what
    it belongs to: an upward face from the top region, a core's faces from
    the core region, every other face from the side region."""

    def __init__(self):
        self.points, self.faces, self.kinds = [], [], []

    def add_bmesh(self, bm, kind, offset, smooth=False):
        bm.verts.index_update()
        start = len(self.points)
        self.points += [tuple(v.co) for v in bm.verts]
        for face in bm.faces:
            self.faces.append(tuple(start + v.index for v in face.verts))
            self.kinds.append((kind, offset, smooth))

    def block(self, corners, kind, offset, bevel=0.0, segments=1, smooth=False):
        """A hexahedron from its eight corners, bottom four then top four,
        each counter-clockwise seen from above, its edges bevelled."""
        bm = bmesh.new()
        verts = [bm.verts.new(corner) for corner in corners]
        for face in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6),
                     (3, 0, 4, 7)):
            bm.faces.new([verts[i] for i in face])
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        if bevel:
            bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=segments,
                            affect='EDGES', profile=.5)
        self.add_bmesh(bm, kind, offset, smooth)
        bm.free()

    def box(self, x0, x1, y0, y1, z0, z1, kind, offset, *, bevel=0.0, segments=1, smooth=False,
            tilt=(0, 0)):
        cx, cy = (x0 + x1) / 2, (y0 + y1) / 2

        def top(x, y):
            return z1 + tilt[0] * (x - cx) + tilt[1] * (y - cy)

        corners = [(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                   (x0, y0, top(x0, y0)), (x1, y0, top(x1, y0)), (x1, y1, top(x1, y1)),
                   (x0, y1, top(x0, y1))]
        self.block(corners, kind, offset, bevel, segments, smooth)

    def object(self, name, material, collection):
        mesh = bpy.data.meshes.new(name + '_mesh')
        mesh.from_pydata(self.points, [], self.faces)
        mesh.materials.append(material)
        mesh.update()
        uv = mesh.uv_layers.new(name='UVMap')

        def region(span, a, b):
            low, high = span
            return low + (high - low) * min(max(a, .002), .998), min(max(b, .002), .998)

        for polygon, (kind, offset, smooth) in zip(mesh.polygons, self.kinds):
            polygon.use_smooth = smooth
            normal = polygon.normal
            for loop_index in polygon.loop_indices:
                x, y, z = mesh.vertices[mesh.loops[loop_index].vertex_index].co
                if kind == 'core':
                    u, v = region(CORE_REGION, (x + y) % 1, z / HEIGHT)
                elif normal.z > .6:
                    u, v = region(TOP_REGION, (offset[0] + x) / TOP_SPAN, (offset[1] + y) / TOP_SPAN)
                else:
                    along = y if abs(normal.x) > abs(normal.y) else x
                    u, v = region(SIDE_REGION, (offset[0] + along) / SIDE_SPAN, z / HEIGHT)
                uv.data[loop_index].uv = (u, v)
        obj = bpy.data.objects.new(name, mesh)
        collection.objects.link(obj)
        return obj


def cut_positions(rng, count, low=.22, high=.78, spacing=.2):
    """count cut positions across the cell, at least spacing apart."""
    for _ in range(100):
        cuts = sorted(rng.uniform(low, high) for _ in range(count))
        if all(b - a >= spacing for a, b in zip(cuts, cuts[1:])):
            return cuts
    return [low + (high - low) * (k + 1) / (count + 1) for k in range(count)]


def grid_blocks(rng, joined, xcuts, ycuts, margin, jitter, gap):
    """The footprint split into blocks at the cuts. A block's edge on an
    open side stands back by margin plus a jitter drawn from jitter (a
    range); on a joined side it stops half a joint short of the border, so
    the seam reads as one more joint. The same number of draws is made
    whatever the shape, so a version's blocks fall alike in every shape."""
    is_open = open_sides(joined)
    xs = [0] + list(xcuts) + [1]
    ys = [0] + list(ycuts) + [1]

    def low(position, side, draw):
        if position == 0:
            return margin + draw if is_open[side] else gap / 2
        return position + gap / 2

    def high(position, side, draw):
        if position == 1:
            return 1 - margin - draw if is_open[side] else 1 - gap / 2
        return position - gap / 2

    blocks = []
    for i in range(len(xs) - 1):
        for j in range(len(ys) - 1):
            draws = [rng.uniform(*jitter) for _ in range(4)]
            blocks.append((low(xs[i], WEST, draws[0]), high(xs[i + 1], EAST, draws[1]),
                           low(ys[j], NORTH, draws[2]), high(ys[j + 1], SOUTH, draws[3])))
    return blocks


def pillow(joined, z0, z1, margin, radius, cuts, seed, swell, lift):
    """A rounded slab from z0 to z1 over the footprint, as a new bmesh, its
    open edges rounded to radius; its bulges fade out toward the joined
    sides, which it meets flat and square, so neighbours run on into one
    body. swell pushes the open faces in and out; lift raises the top."""
    is_open = open_sides(joined)
    x0, x1, y0, y1 = footprint(joined, margin)
    ix0 = x0 + radius if is_open[WEST] else x0
    ix1 = x1 - radius if is_open[EAST] else x1
    iy0 = y0 + radius if is_open[NORTH] else y0
    iy1 = y1 - radius if is_open[SOUTH] else y1
    top = z1 - radius
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1)
    bmesh.ops.subdivide_edges(bm, edges=list(bm.edges), cuts=cuts, use_grid_fill=True)
    for v in bm.verts:
        p = Vector((x0 + (v.co.x + .5) * (x1 - x0), y0 + (v.co.y + .5) * (y1 - y0),
                    z0 + (v.co.z + .5) * (z1 - z0)))
        q = Vector((min(max(p.x, ix0), ix1), min(max(p.y, iy0), iy1), min(p.z, top)))
        d = p - q
        if d.length > 1e-9:
            p = q + d.normalized() * radius
        v.co = p
    for v in bm.verts:
        p = v.co.copy()
        fade = 1.0
        for side, distance in ((NORTH, p.y), (EAST, 1 - p.x), (SOUTH, 1 - p.y), (WEST, p.x)):
            if side in joined:
                fade *= float(smoothstep(0, .16, distance))
        world = p * 2.4 + seed
        out = Vector((0, 0, 0))
        if is_open[WEST] and p.x < ix0:
            out.x -= 1
        if is_open[EAST] and p.x > ix1:
            out.x += 1
        if is_open[NORTH] and p.y < iy0:
            out.y -= 1
        if is_open[SOUTH] and p.y > iy1:
            out.y += 1
        if out.length > 0:
            v.co += out.normalized() * noise.noise(world) * swell * fade
        if p.z > top - 1e-6:
            v.co.z += (noise.noise(world * .7 + Vector((5, 2, 9))) + .3) * lift * fade
    # A joined side, and the underside, are never seen: drop them, so a
    # joined edge does not shade the top where the wall runs on.
    hidden = []
    for f in bm.faces:
        c = f.calc_center_median()
        n = f.normal
        if ((NORTH in joined and c.y < 1e-4 and n.y < -.9) or (SOUTH in joined and c.y > 1 - 1e-4 and n.y > .9)
                or (WEST in joined and c.x < 1e-4 and n.x < -.9) or (EAST in joined and c.x > 1 - 1e-4 and n.x > .9)
                or n.z < -.99):
            hidden.append(f)
    bmesh.ops.delete(bm, geom=hidden, context='FACES')
    return bm


def export(objects, models, blend_name):
    models.mkdir(parents=True, exist_ok=True)
    for obj in objects:
        bpy.ops.object.select_all(action='DESELECT')
        obj.select_set(True)
        bpy.context.view_layer.objects.active = obj
        offset = obj.location.copy()
        obj.location = (0, 0, 0)
        bpy.ops.export_scene.gltf(filepath=str(models / (obj.name + '.glb')),
                                  export_format='GLB', use_selection=True, use_active_scene=True,
                                  export_animations=False, export_normals=True,
                                  export_texcoords=True, export_yup=True,
                                  export_materials='EXPORT')
        obj.location = offset
        obj.data.calc_loop_triangles()
        print('EXPORTED', obj.name, len(obj.data.loop_triangles), 'triangles')
    bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE / blend_name))
    print('SAVED')


def build_family(title, prefix, models, blend_name, tags, make_material, make_module):
    """Every shape of four versions: make_material(variant) gives a version's
    material, make_module(rng_seed, joined, variant) its Module for a shape."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    collection = bpy.data.collections.new(f'{title} assets | 24 meshes')
    bpy.context.scene.collection.children.link(collection)
    objects = []
    for variant in range(4):
        material = make_material(variant)
        for row, (shape, joined) in enumerate(SHAPES):
            name = f'{prefix}{shape}{variant + 1:02d}'
            module = make_module(variant, joined)
            obj = module.object(name, material, collection)
            obj.location = (variant * 1.6, row * 1.6, 0)
            obj['placement'] = 'Origin at the cell\'s north-west corner, base at Z=0; North is -Y.'
            obj.asset_mark()
            obj.asset_data.description = (
                f'{title}, {(shape or "island_").rstrip("_")} module, version {variant + 1}.')
            for tag in tags + ('Walls', 'Sokoban'):
                obj.asset_data.tags.new(tag)
            objects.append(obj)
    export(objects, models, blend_name)
