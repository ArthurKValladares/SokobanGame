"""Author and export the sandstone wall modules in Blender 5.

blender -b --factory-startup -P tools/make_sandstone_walls.py

Wind-carved layered sandstone, after the Layered sandstone wall mockup: one
eroded mass per cell, built from strata of uneven thickness that wave up
and down along the wall. Some strata stand proud and bulge, others are
recessed and undercut, and the top is a rounded, gently lumpy cap. The
stone's colour comes from a painted texture: pale cream, pink and salmon
bands with fine laminations, cross-bedding and grain on the sides, and
weathered, swirled layers on the top.

Like the hedge wall, a sandstone wall has six shapes, picked by the game
from which of its sides meet another sandstone wall: island (none), end
(South), strip (East and West), corner (South and West), edge (East, South
and West) and interior (all four). A joined side is left open. The strata
are a function of height and of the place along a side, repeating every
cell, and each version's own waves and erosion die away at the cell's
corners and joined sides, so the bands of any two neighbouring sandstone
walls line up whichever versions they are. A model's origin is the cell's
north-west corner, North is -Y, and the cell spans 0..1 on X and Y.

Writes assets/custom/models/sandstone_walls/ and saves the editable source
as assets/custom/source/sandstone_walls.blend.
"""
from pathlib import Path
import math
import random
import bpy
import bmesh
import numpy as np
from mathutils import Vector, noise

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'assets/custom/source'
MODELS = ROOT / 'assets/custom/models/sandstone_walls'
MODELS.mkdir(parents=True, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = 'SandstoneWalls'
assets_collection = bpy.data.collections.new('Sandstone wall assets')
scene.collection.children.link(assets_collection)

HEIGHT = 1.0
RECESS = .05        # an open side's mean face stands this far inside the cell
RELIEF = .16        # how much of each stratum's step and bulge the shape keeps
SHOULDER = .09      # radius of the rounded rim of the top
COLUMNS, LEVELS = 22, 44   # grid along a side and up the wall
TEXTURE = 256       # pixels per cell; the atlas is sides | top

# The strata, bottom to top: thickness, how far the stratum stands out from
# the mean face, how much it bulges at its middle, its colour (sRGB) and
# whether it shows cross-bedding.
STRATA = (
    (.09, .000, .020, (.84, .68, .58), False),
    (.15, .030, .040, (.91, .84, .75), True),
    (.06, -.020, .012, (.86, .71, .61), False),
    (.12, .018, .030, (.92, .86, .78), False),
    (.18, .040, .050, (.85, .69, .59), True),
    (.08, -.012, .018, (.90, .81, .72), False),
    (.13, .028, .040, (.87, .73, .63), True),
    (.11, .008, .030, (.92, .85, .77), False),
    (.08, .015, .020, (.88, .76, .66), False),
)
BOUNDARIES = np.cumsum([0.0] + [s[0] for s in STRATA])
THICKNESS = np.array([s[0] for s in STRATA])

# The sides: (axis, sign) for North, East, South, West. North is -Y.
SIDES = ((1, -1), (0, 1), (1, 1), (0, -1))


def shared_wave(h):
    """The waves every version shares, repeating every cell along a side."""
    return .011 * np.sin(2 * np.pi * h + .7) + .005 * np.sin(4 * np.pi * h + 2.1)


class Version:
    """One version's own waves, which die away at the cell's corners."""

    def __init__(self, rng):
        self.terms = [(rng.uniform(.006, .014), rng.choice((1, 2, 3)), rng.uniform(0, 2 * math.pi))
                      for _ in range(2)]
        self.seed = Vector((rng.uniform(0, 80), rng.uniform(0, 80), rng.uniform(0, 80)))
        # The top is broken into a few weathered slabs, each a little
        # raised or sunk, with cracks between them.
        self.slabs = np.array([(rng.random(), rng.random()) for _ in range(3)])
        self.lifts = np.array([rng.uniform(-.016, .016) for _ in range(3)])
        self.tints = np.array([rng.uniform(-.03, .03) for _ in range(3)])

    def slab(self, x, y):
        """For places on the top, 0..1 across the cell (arrays or numbers):
        which slab each is in, and how near a crack (1 on it, 0 away)."""
        x, y = np.asarray(x, float)[..., None], np.asarray(y, float)[..., None]
        dx = np.abs(x - self.slabs[:, 0])
        dy = np.abs(y - self.slabs[:, 1])
        distance = np.hypot(np.minimum(dx, 1 - dx), np.minimum(dy, 1 - dy))
        order = np.sort(distance, axis=-1)
        crack = np.clip(1 - (order[..., 1] - order[..., 0]) / .035, 0, 1) ** 2
        return np.argmin(distance, axis=-1), crack

    def wave(self, h):
        own = sum(a * np.sin(2 * np.pi * m * h + p) for a, m, p in self.terms)
        return shared_wave(h) + np.sin(np.pi * h) ** 2 * own


def stratum_at(z):
    """The stratum a (warped) height falls in, and how far up it."""
    z = np.clip(z, 0, HEIGHT - 1e-6)
    index = np.clip(np.searchsorted(BOUNDARIES, z, side='right') - 1, 0, len(STRATA) - 1)
    return index, (z - BOUNDARIES[index]) / THICKNESS[index]


def profile(z, h, version):
    """How far a side stands out from its mean face at this height and
    place along it."""
    index, fraction = stratum_at(z - version.wave(h))
    index, fraction = int(index), float(fraction)
    proud, bulge = STRATA[index][1], STRATA[index][2]
    # Kept slight: the layering reads mostly from colour, as in the mockup.
    out = RELIEF * (proud + bulge * math.sin(math.pi * fraction) ** .6)
    # The top stratum eases back into the rounded rim.
    return out * min(1.0, (HEIGHT - z) / .12)


# ---------------------------------------------------------------- texture
def periodic_noise(rng, shape, scale):
    """Smooth noise that wraps on both axes; scale is a feature size in
    pixels. Normalised to unit deviation."""
    white = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    field = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-(fx ** 2 + fy ** 2) * (scale * 2.2) ** 2)))
    return field / max(field.std(), 1e-9)


def border_window(*coordinates):
    """0 on a cell's border, easing to 1 a little way in. Features broader
    than a grain of sand fade out toward the border, so a face or top meets
    its neighbour's in the same plain stone whatever version or turn the
    neighbour has."""
    distance = np.minimum.reduce([np.minimum(c, 1 - c) for c in coordinates])
    w = np.clip(distance / .2, 0, 1)
    return w * w * (3 - 2 * w)


def side_texture(version, rng):
    """Rows are heights from the base up, columns the place along a side."""
    n = TEXTURE
    h = (np.arange(n) + .5) / n
    z = (np.arange(n) + .5) / n
    H, Z = np.meshgrid(h, z)
    w = border_window(H)
    warped = Z - version.wave(H) + .004 * w * periodic_noise(rng, (n, n), 10)
    index, fraction = stratum_at(warped)
    colours = np.array([s[3] for s in STRATA])
    colour = colours[index]
    # Blend toward the next stratum's colour over its last hundredth or so,
    # so the bands are not cut with a ruler.
    upper = colours[np.minimum(index + 1, len(STRATA) - 1)]
    thickness = THICKNESS[index]
    blend = np.clip((fraction * thickness - thickness + .012) / .012, 0, 1)[..., None] * .5
    colour = colour * (1 - blend) + upper * blend
    # Fine laminations, wavering, and cross-bedding in some strata.
    lamination = np.sin(2 * np.pi * (warped * 64 + .9 * w * periodic_noise(rng, (n, n), 16)))
    cross = np.array([s[4] for s in STRATA])[index]
    bedding = np.sin(2 * np.pi * (warped * 36 + .9 * np.sin(2 * np.pi * H * 2 + index * 1.7)
                                  + .6 * periodic_noise(rng, (n, n), 20))) * w
    shade = 1 + .06 * lamination + .06 * bedding * cross
    shade += .05 * w * periodic_noise(rng, (n, n), 30) + .022 * periodic_noise(rng, (n, n), 2)
    # Darker in the undercut at a stratum's base, lighter on its bulge.
    shade *= 1 - .16 * np.clip((.16 - fraction) / .16, 0, 1)
    shade *= 1 + .04 * np.sin(np.pi * fraction)
    return np.clip(colour * shade[..., None], 0, 1)


def top_texture(version, rng):
    """A weathered, gritty top: soft pink weathering in broad patches, the
    worn edges of fine layers, cracks between slabs, and sand grain and
    pitting all over."""
    n = TEXTURE
    x = (np.arange(n) + .5) / n
    X, Y = np.meshgrid(x, x)
    w = border_window(X, Y)
    field = periodic_noise(rng, (n, n), 45) + .3 * periodic_noise(rng, (n, n), 16)
    # Mostly pale cream, with soft pink weathering in broad patches.
    patches = np.clip(.5 + .45 * field, 0, 1)
    patches = patches * patches * (3 - 2 * patches)
    patches = .35 + (patches - .35) * w
    patches = patches[..., None] * .75
    cream, pink = np.array((.94, .90, .83)), np.array((.88, .76, .68))
    colour = cream * (1 - patches) + pink * patches
    # The worn edges of fine layers, as faint contour lines.
    layers = np.sin(2 * np.pi * (field * 5 + .4 * periodic_noise(rng, (n, n), 9)))
    shade = 1 + .07 * layers * w
    shade += .04 * w * periodic_noise(rng, (n, n), 26)
    # Sand grain at two sizes, and small pits.
    shade += .075 * periodic_noise(rng, (n, n), 1.2) + .05 * periodic_noise(rng, (n, n), 4)
    pits = np.clip((periodic_noise(rng, (n, n), 2.2) - 1.9) * 1.4, 0, 1)
    shade *= 1 - .3 * pits
    slab, crack = version.slab(X, Y)
    shade += version.tints[slab] * w
    shade *= 1 - .12 * crack * w
    return np.clip(colour * shade[..., None], 0, 1)


def atlas_material(version, rng, name):
    pixels = np.ones((TEXTURE, TEXTURE * 2, 4))
    pixels[:, :TEXTURE, :3] = side_texture(version, rng)
    pixels[:, TEXTURE:, :3] = top_texture(version, rng)
    image = bpy.data.images.new(name, TEXTURE * 2, TEXTURE, alpha=False)
    image.pixels.foreach_set(pixels.astype(np.float32).ravel())
    image.pack()
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    bsdf = next(n for n in tree.nodes if n.type == 'BSDF_PRINCIPLED')
    bsdf.inputs['Roughness'].default_value = .92
    texture = tree.nodes.new('ShaderNodeTexImage')
    texture.image = image
    texture.interpolation = 'Linear'
    tree.links.new(texture.outputs['Color'], bsdf.inputs['Base Color'])
    return material


INSET = 1.5 / TEXTURE


def side_uv(h, z):
    return (INSET + h * (1 - 2 * INSET)) * .5, INSET + z * (1 - 2 * INSET)


def top_uv(x, y):
    return .5 + (INSET + (x + .5) * (1 - 2 * INSET)) * .5, INSET + (y + .5) * (1 - 2 * INSET)


# --------------------------------------------------------------- geometry
def sandstone_block(name, version, joined, material):
    """One cell of sandstone, base at Z=0, origin at its north-west corner."""
    open_sides = [s for s in range(4) if s not in joined]
    lattice = {}

    def on_side(p, side):
        axis, sign = SIDES[side]
        return abs(p[axis] - .5 * sign) < 1e-6

    def along(p, side):
        """Where a point is along a side, 0..1."""
        axis, _ = SIDES[side]
        return p[1 - axis] + .5

    def fade(p):
        """1 away from joined sides, easing to 0 on them."""
        value = 1.0
        for side in joined:
            axis, sign = SIDES[side]
            value = min(value, abs(.5 * sign - p[axis]) / .22)
        return min(1.0, value) ** 2

    def place(p):
        # Pull the open sides in to their mean face; joined sides stay on
        # the cell's border.
        point = p.copy()
        for axis in (0, 1):
            low = -.5 + (RECESS if SIDES.index((axis, -1)) in open_sides else 0)
            high = .5 - (RECESS if SIDES.index((axis, 1)) in open_sides else 0)
            point[axis] = low + (p[axis] + .5) * (high - low)
        # Round the rim of the top over every open side.
        for side in open_sides:
            axis, sign = SIDES[side]
            s = sign * point[axis] - (.5 - RECESS)     # 0 on the face, negative inside
            if s > -SHOULDER and p.z > HEIGHT - SHOULDER:
                centre = Vector((-SHOULDER, HEIGHT - SHOULDER))
                offset = Vector((s, p.z)) - centre
                if offset.length > 1e-9:
                    arc = centre + offset.normalized() * SHOULDER
                    point[axis] += sign * (arc.x - s)
                    point.z = min(point.z, arc.y)
        world = p + version.seed
        weather = fade(p)
        for side in open_sides:
            if not on_side(p, side):
                continue
            axis, sign = SIDES[side]
            out = profile(p.z, along(p, side), version)
            erode = (.016 * noise.noise(world * 3.4) + .007 * noise.noise(world * 9.5)) * weather
            point[axis] += sign * (out + erode * min(1.0, (HEIGHT - p.z) / .1 + .2))
        if abs(p.z - HEIGHT) < 1e-6:
            # A lumpy, wind-rounded top of slabs with cracks between them.
            slab, crack = version.slab(p.x + .5, p.y + .5)
            lump = .026 * noise.noise(world * 2.6) + .007 * noise.noise(world * 7)
            point.z += (lump + float(version.lifts[slab]) - .022 * float(crack)) * weather
            # Rough, pitted stone, which settles only right at a joined side.
            grit = .009 * noise.noise(world * 11) + .004 * noise.noise(world * 23)
            point.z += grit * min(1.0, fade(p) ** .5 * 2.5)
        point.x = max(-.5, min(.5, point.x)) + .5
        point.y = max(-.5, min(.5, point.y)) + .5
        return point

    bm = bmesh.new()
    uv_layer = bm.loops.layers.uv.new('UVMap')

    def vertex(key):
        if key not in lattice:
            i, j, k = key
            p = Vector((i / COLUMNS - .5, j / COLUMNS - .5, k / LEVELS * HEIGHT))
            lattice[key] = (bm.verts.new(place(p)), p)
        return lattice[key]

    def quad(keys, uv):
        corners = [vertex(key) for key in keys]
        face = bm.faces.new([c[0] for c in corners])
        for loop, (_, p) in zip(face.loops, corners):
            loop[uv_layer].uv = uv(p)

    n, m = COLUMNS, LEVELS
    for side in open_sides:
        axis, sign = SIDES[side]
        fixed = n if sign > 0 else 0

        def key(a, k):
            return (fixed, a, k) if axis == 0 else (a, fixed, k)

        for a in range(n):
            for k in range(m):
                quad([key(a, k), key(a + 1, k), key(a + 1, k + 1), key(a, k + 1)],
                     lambda p, side=side: side_uv(along(p, side), p.z / HEIGHT))
    for i in range(n):
        for j in range(n):
            quad([(i, j, m), (i + 1, j, m), (i + 1, j + 1, m), (i, j + 1, m)],
                 lambda p: top_uv(p.x, p.y))
    # Every face outward: away from the cell's centre column, or up.
    bm.normal_update()
    flip = []
    for f in bm.faces:
        c = f.calc_center_median()
        outward = Vector((c.x - .5, c.y - .5, 0))
        if f.normal.z > .5 and c.z > HEIGHT - SHOULDER - .05 and outward.length < .5 - RECESS - SHOULDER + .02:
            outward = Vector((0, 0, 1))
        elif outward.length < 1e-6:
            outward = Vector((0, 0, 1))
        if f.normal.dot(outward) < 0:
            flip.append(f)
    bmesh.ops.reverse_faces(bm, faces=flip)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    mesh = bpy.data.meshes.new(name + '_mesh')
    bm.to_mesh(mesh)
    bm.free()
    mesh.shade_smooth()
    mesh.materials.append(material)
    obj = bpy.data.objects.new(name, mesh)
    assets_collection.objects.link(obj)
    return obj


# (name, joined sides): the shapes in the order of the game's
# tileModuleCanonicalMasks, whose bits are the open sides N=1 E=2 S=4 W=8.
SHAPES = (('', ()), ('end_', (2,)), ('strip_', (1, 3)), ('corner_', (2, 3)),
          ('edge_', (1, 2, 3)), ('interior_', (0, 1, 2, 3)))
assets_collection.name = f'Sandstone wall assets | {len(SHAPES) * 4} meshes'

objects = []
for variant in range(4):
    version = Version(random.Random(31337 + variant * 211))
    material = atlas_material(version, np.random.default_rng(7 + variant),
                              f'SandstoneWall{variant + 1:02d}_sandstone')
    for row, (shape, joined) in enumerate(SHAPES):
        name = f'sandstone_wall_{shape}{variant + 1:02d}'
        obj = sandstone_block(name, version, joined, material)
        obj.location = (variant * 1.6, row * 1.6, 0)
        obj['placement'] = 'Origin at the cell\'s north-west corner, base at Z=0; North is -Y.'
        obj.asset_mark()
        obj.asset_data.description = (
            f'Layered sandstone wall, {(shape or "island_").rstrip("_")} module, version {variant + 1}.')
        for tag in ('Walls', 'Sandstone', 'Desert', 'Sokoban'):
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

bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE / 'sandstone_walls.blend'))
print('SAVED')
