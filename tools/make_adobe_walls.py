"""Author and export the adobe wall modules in Blender 5.

blender -b --factory-startup -P tools/make_adobe_walls.py

Thick, hand-plastered mud walls after the Adobe wall mockup: soft, slightly
bulging faces that flare at the foot, every open edge rounded off as if
smoothed by hand, roof beams poking out under the top, and here and there a
patch where the plaster has fallen away to show the mud bricks beneath.

Like the hedge wall, an adobe wall has six shapes, picked by the game from
which of its sides meet another adobe wall: island (none), end (South),
strip (East and West), corner (South and West), edge (East, South and West)
and interior (all four). A joined side runs flat and square to the cell's
border, and every bulge fades out before it, so neighbours meet in one
unbroken body however the modules are turned. A model's origin is the
cell's north-west corner, North is -Y, and the cell spans 0..1 on X and Y.

Writes assets/custom/models/adobe_walls/ and saves the editable source as
assets/custom/source/adobe_walls.blend.
"""
from pathlib import Path
import math
import random
import sys
import bpy
import bmesh
import numpy as np
from mathutils import Vector, noise

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
from wall_sampling import panels
SOURCE = ROOT / 'assets/custom/source'
MODELS = ROOT / 'assets/custom/models/adobe_walls'
MODELS.mkdir(parents=True, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = 'AdobeWalls'
assets_collection = bpy.data.collections.new('Adobe wall assets | 24 meshes')
scene.collection.children.link(assets_collection)

HEIGHT = 1.0
MARGIN = .03        # how far an open face stands back from the cell's border
ROUND = .09         # the radius the open edges are rounded to
CUTS = 22           # subdivisions of each face of the block
SEAM = .16          # how far from a joined side every bulge has faded out
BEAM_HEIGHT = .83
TEXTURE = 512

NORTH, EAST, SOUTH, WEST = range(4)


def periodic_noise(rng, shape, scale):
    white = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    field = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-(fx ** 2 + fy ** 2) * (scale * 2.2) ** 2)))
    return field / max(field.std(), 1e-9)


def stretched_noise(rng, shape, across, along):
    white = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    field = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-((fx * across) ** 2 + (fy * along) ** 2) * 4.8)))
    return field / max(field.std(), 1e-9)


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


PLASTER = np.array((.86, .60, .39))
BRICK = np.array((.52, .31, .19))
MUD_JOINT = np.array((.40, .27, .18))
WOOD = np.array((.20, .12, .07))
END_GRAIN = np.array((.62, .45, .27))


def plaster(rng, shape, mottling=1.0):
    """Hand-smoothed earth plaster: broad trowel mottling, fine grit and
    hairline cracks."""
    mottle = periodic_noise(rng, shape, 46)
    trowel = periodic_noise(rng, shape, 12)
    grit = rng.standard_normal(shape)
    # Clean and even, like smoothed plaster: only a faint, broad unevenness.
    shade = 1 + mottling * (.018 * mottle + .008 * trowel) + .006 * grit
    # Hairline cracks along the zero lines of a mid-size noise.
    ridge = np.abs(periodic_noise(rng, shape, 22))
    cracks = smoothstep(.05, 0, ridge) * smoothstep(.6, 1.6, periodic_noise(rng, shape, 30))
    shade *= 1 - .05 * cracks
    tint = .02 * periodic_noise(rng, shape, 60)
    colour = PLASTER[None, None, :] * shade[..., None]
    colour[..., 0] += tint
    return colour


def side_texture(rng, width, height):
    """Rows are heights from the base up, columns the place along a face."""
    shape = (height, width)
    # A touch paler than the top: the faces mostly stand in shade.
    colour = plaster(rng, shape) * 1.2
    # Warmer than the top too, so the shade under the sky's blue fill keeps
    # reading as warm earth rather than grey mud.
    colour[..., 0] *= 1.05
    colour[..., 2] *= .9
    z = ((np.arange(height) + .5) / height)[:, None] * np.ones(shape)
    # Patches where the plaster has fallen away, showing coursed mud brick.
    patches = periodic_noise(rng, shape, 42) + .18 * periodic_noise(rng, shape, 5)
    patches += 1.1 * smoothstep(.12, .3, z) * smoothstep(.85, .65, z) - .55
    bare = smoothstep(1.95, 2.05, patches)
    rim = smoothstep(1.7, 1.95, patches) * (1 - bare)
    y, x = np.mgrid[0:height, 0:width]
    course = height / 18
    row = np.floor(y / course)
    brick_length = width / 1.15 * .13
    shifted = x + (row % 2) * brick_length / 2
    joint = np.minimum(np.minimum(y % course, course - y % course) / course,
                       np.minimum(shifted % brick_length, brick_length - shifted % brick_length) / brick_length * 2.2)
    mortar = smoothstep(.09, .03, joint)
    brick_tone = 1 + .12 * np.sin(row * 12.9898 + np.floor(shifted / brick_length) * 78.233) + .05 * rng.standard_normal(shape)
    bricks = BRICK[None, None, :] * brick_tone[..., None]
    bricks = bricks * (1 - mortar[..., None]) + MUD_JOINT[None, None, :] * mortar[..., None]
    # The plaster is kept whole and clean; the bricks stay unused for now.
    del bricks
    # Only a soft shading toward the foot.
    damp = .07 * smoothstep(.12, 0, z)
    return colour * (1 - damp)[..., None]


def top_texture(rng, size):
    shape = (size, size)
    # Calm on top, so the joints between cells do not show.
    colour = plaster(rng, shape, .45) * 1.02
    # Dust and grit gathered on the top, a little paler.
    dust = .06 * smoothstep(.8, 2.2, periodic_noise(rng, shape, 18))
    return colour * (1 - dust[..., None]) + np.array((.86, .70, .54))[None, None, :] * dust[..., None]


def wood_texture(rng, width, height):
    """Left half: a beam's weathered side, grain running along it; right
    half: its pale, checked end grain."""
    shape = (height, width)
    half = width // 2
    grain = stretched_noise(rng, (height, half), 2, 40)
    side = WOOD[None, None, :] * (1 + .25 * grain + .05 * rng.standard_normal((height, half)))[..., None]
    y, x = np.mgrid[0:height, 0:width - half]
    r = np.hypot((x + .5) / (width - half) - .5, (y + .5) / height - .5)
    rings = .5 + .5 * np.sin(r * 90 + 2 * periodic_noise(rng, (height, width - half), 8))
    end = END_GRAIN[None, None, :] * (.85 + .15 * rings)[..., None]
    end *= (1 - .45 * smoothstep(.38, .5, r))[..., None]
    out = np.empty((height, width, 3))
    out[:, :half] = side
    out[:, half:] = end
    return out


SIDE_REGION = (0, .4375)
WOOD_REGION = (.4375, .5)
TOP_REGION = (.5, 1)
SIDE_SPAN = 1.15
TOP_SPAN = 1.2


def atlas_material(rng, name):
    height = TEXTURE
    width = TEXTURE * 2
    pixels = np.ones((height, width, 4))
    side = int(width * SIDE_REGION[1])
    wood = int(width * WOOD_REGION[1])
    pixels[:, :side, :3] = side_texture(rng, side, height)
    pixels[:, side:wood, :3] = wood_texture(rng, wood - side, height)
    pixels[:, wood:, :3] = top_texture(rng, height)
    image = bpy.data.images.new(name, width, height, alpha=False)
    image.pixels.foreach_set(np.clip(pixels, 0, 1).astype(np.float32).ravel())
    image.pack()
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    bsdf = next(n for n in tree.nodes if n.type == 'BSDF_PRINCIPLED')
    bsdf.inputs['Roughness'].default_value = .93
    texture = tree.nodes.new('ShaderNodeTexImage')
    texture.image = image
    texture.interpolation = 'Linear'
    tree.links.new(texture.outputs['Color'], bsdf.inputs['Base Color'])
    return material


def region(span, u, v):
    low, high = span
    return (low + (high - low) * min(max(u, .002), .998), min(max(v, .002), .998))


def adobe_body(bm, joined, seed, offset):
    """The plastered block, rounded on every open edge."""
    is_open = [side not in joined for side in range(4)]
    # The block's outer bounds, and the inner box the rounding wraps.
    x0 = MARGIN if is_open[WEST] else 0
    x1 = 1 - MARGIN if is_open[EAST] else 1
    y0 = MARGIN if is_open[NORTH] else 0
    y1 = 1 - MARGIN if is_open[SOUTH] else 1
    ix0 = x0 + ROUND if is_open[WEST] else x0
    ix1 = x1 - ROUND if is_open[EAST] else x1
    iy0 = y0 + ROUND if is_open[NORTH] else y0
    iy1 = y1 - ROUND if is_open[SOUTH] else y1
    top = HEIGHT - ROUND
    n = CUTS + 1
    across = (0, 1, 2, 4, 7, 10, 13, 16, 19, 21, 22, n)
    heights = (0, 2, 5, 9, 13, 17, 20, 21, 22, n)
    lattice = {}

    def vertex(key):
        if key not in lattice:
            lattice[key] = bm.verts.new(tuple(k/n - .5 for k in key))
        return lattice[key]

    for _, keys in panels(across, heights, joined):
        bm.faces.new([vertex(k) for k in keys])
    # The underside is planar. Close each boundary edge to one centre
    # instead of projecting 529 quads through the rounded footprint.
    centre = bm.verts.new((0, 0, -.5))
    for side in range(4):
        axis = 1 - side % 2
        line = range(n + 1) if side in joined else across
        ring = []
        for t in line:
            key = [t, t, 0]
            key[axis] = n if side in (1, 2) else 0
            ring.append(vertex(tuple(key)))
        if side in (2, 3):
            ring.reverse()
        for a, b in zip(ring, ring[1:]):
            bm.faces.new((centre, b, a))
    for v in bm.verts:
        # The unit cube about the origin, mapped onto the block's bounds.
        p = Vector((x0 + (v.co.x + .5) * (x1 - x0), y0 + (v.co.y + .5) * (y1 - y0), (v.co.z + .5) * HEIGHT))
        q = Vector((min(max(p.x, ix0), ix1), min(max(p.y, iy0), iy1), min(p.z, top)))
        d = p - q
        if d.length > 1e-9:
            p = q + d.normalized() * ROUND
        v.co = p
    # The bulges, faded out toward every joined side so neighbours meet.
    for v in bm.verts:
        p = v.co.copy()
        fade = 1.0
        for side, distance in ((NORTH, p.y), (EAST, 1 - p.x), (SOUTH, 1 - p.y), (WEST, p.x)):
            if side in joined:
                fade *= float(smoothstep(0, SEAM, distance))
        world = Vector((p.x + offset[0], p.y + offset[1], p.z)) * 2.2 + seed
        swell = noise.noise(world) * .014 + noise.noise(world * 3.1) * .004
        # Out toward the nearest open face, more at the foot where it flares.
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
            flare = .022 * float(smoothstep(.28, 0, p.z)) ** 1.5
            out.normalize()
            v.co += out * (swell + flare - .006) * fade
        # A gently uneven, settled top.
        if p.z > top - 1e-6:
            v.co.z += (noise.noise(world * .8 + Vector((7, 1, 3))) * .018 - .006) * fade
    # The base sits on the ground.
    for v in bm.verts:
        if v.co.z < .001:
            v.co.z = 0
    # A joined floor has no adjacent exposed face. Rounding these
    # collinear samples would push several onto the same corner.
    for (i, j, k), v in lattice.items():
        if k == 0 and ((j == 0 and NORTH in joined) or (j == n and SOUTH in joined)
                       or (i == 0 and WEST in joined) or (i == n and EAST in joined)):
            v.co = (x0 + i/n*(x1-x0), y0 + j/n*(y1-y0), 0)
    bm.normal_update()


def beam(bm, start, direction, length, radius, rng):
    """A round roof beam from inside the wall out past its face."""
    segs = 9
    up = Vector((0, 0, 1))
    side = direction.cross(up).normalized()
    rings = []
    turn = rng.uniform(0, math.tau)
    for i, t in enumerate((0, .5, 1)):
        centre = start + direction * length * t + Vector((0, 0, -.012 * t * t))
        ring = []
        for k in range(segs):
            a = turn + k * math.tau / segs
            r = radius * (1 + .08 * math.sin(a * 3 + i))
            ring.append(bm.verts.new(centre + (side * math.cos(a) + up * math.sin(a)) * r))
        rings.append(ring)
    faces = []
    for i in range(2):
        for k in range(segs):
            faces.append(bm.faces.new((rings[i][k], rings[i][(k + 1) % segs],
                                       rings[i + 1][(k + 1) % segs], rings[i + 1][k])))
    end = bm.faces.new(list(reversed(rings[0])))
    tip = bm.faces.new(rings[-1])
    return faces, (end, tip)


def adobe_block(name, rng, joined, material, seed):
    bm = bmesh.new()
    adobe_body(bm, joined, seed, (0, 0))
    body = set(bm.faces)
    beam_faces, beam_ends = [], []
    # Beams along every open face, where the roof would rest.
    for side in range(4):
        if side in joined:
            continue
        start, direction, outward = [((0, 0), (1, 0), (0, -1)), ((1, 0), (0, 1), (1, 0)),
                                     ((1, 1), (-1, 0), (0, 1)), ((0, 1), (0, -1), (-1, 0))][side]
        count = rng.choice((2, 3, 3))
        spots = [(k + .5) / count + rng.uniform(-.06, .06) for k in range(count)]
        for t in spots:
            if rng.random() < .15:
                continue
            base = Vector((start[0] + direction[0] * t, start[1] + direction[1] * t,
                           BEAM_HEIGHT + rng.uniform(-.015, .015)))
            out = Vector((outward[0], outward[1], 0))
            # From well inside the plaster to a hand's breadth past it.
            origin = base - out * (MARGIN + .08)
            faces, ends = beam(bm, origin, out, .08 + MARGIN + rng.uniform(.06, .1),
                               rng.uniform(.034, .042), rng)
            beam_faces += faces
            beam_ends += ends
    bm.faces.index_update()
    mesh = bpy.data.meshes.new(name + '_mesh')
    bm.to_mesh(mesh)
    kinds = {}
    for f in bm.faces:
        kinds[f.index] = 'body' if f in body else ('end' if f in beam_ends else 'beam')
    bm.free()
    mesh.materials.append(material)
    uv = mesh.uv_layers.new(name='UVMap')
    along_offset = rng.uniform(0, SIDE_SPAN - 1)
    top_offset = (rng.uniform(0, TOP_SPAN - 1), rng.uniform(0, TOP_SPAN - 1))
    wood_mid = (WOOD_REGION[0] + WOOD_REGION[1]) / 2
    for polygon in mesh.polygons:
        kind = kinds[polygon.index]
        polygon.use_smooth = kind != 'end' and polygon.normal.z > -.99
        normal = polygon.normal
        centre = polygon.center
        for loop_index in polygon.loop_indices:
            x, y, z = mesh.vertices[mesh.loops[loop_index].vertex_index].co
            if kind == 'body':
                if normal.z > .55 or normal.z < -.99:
                    u, v = region(TOP_REGION, (top_offset[0] + x) / TOP_SPAN, (top_offset[1] + y) / TOP_SPAN)
                else:
                    along = y if abs(normal.x) > abs(normal.y) else x
                    u, v = region(SIDE_REGION, (along_offset + along) / SIDE_SPAN, z / HEIGHT)
            elif kind == 'beam':
                a = (x + y) * 2.5 % 1
                u = WOOD_REGION[0] + (wood_mid - WOOD_REGION[0]) * min(max(a, .02), .98)
                v = min(max((z - BEAM_HEIGHT) * 8 + .5, .02), .98)
            else:
                d = Vector((x, y, z)) - centre
                lateral = d.x + d.y if abs(normal.x) < .5 else d.y - d.x
                u = wood_mid + (WOOD_REGION[1] - wood_mid) * min(max(.5 + lateral * 14, .02), .98)
                v = min(max(.5 + d.z * 14, .02), .98)
            uv.data[loop_index].uv = (u, v)
    mesh.update()
    obj = bpy.data.objects.new(name, mesh)
    assets_collection.objects.link(obj)
    return obj


SHAPES = (('', ()), ('end_', (SOUTH,)), ('strip_', (EAST, WEST)), ('corner_', (SOUTH, WEST)),
          ('edge_', (EAST, SOUTH, WEST)), ('interior_', (NORTH, EAST, SOUTH, WEST)))

objects = []
for variant in range(4):
    material = atlas_material(np.random.default_rng(71 + variant), f'AdobeWall{variant + 1:02d}_plaster')
    seed = Vector((variant * 13.7, variant * 5.3, 2.2))
    for row, (shape, joined) in enumerate(SHAPES):
        rng = random.Random(8221 + variant * 173)
        name = f'adobe_wall_{shape}{variant + 1:02d}'
        obj = adobe_block(name, rng, joined, material, seed)
        obj.location = (variant * 1.6, row * 1.6, 0)
        obj['placement'] = 'Origin at the cell\'s north-west corner, base at Z=0; North is -Y.'
        obj.asset_mark()
        obj.asset_data.description = (
            f'Adobe wall, {(shape or "island_").rstrip("_")} module, version {variant + 1}.')
        for tag in ('Walls', 'Adobe', 'Plaster', 'Desert', 'Sokoban'):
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

bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE / 'adobe_walls.blend'))
print('SAVED')
