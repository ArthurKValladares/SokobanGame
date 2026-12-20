"""Author and export the basalt column wall modules in Blender 5.

blender -b --factory-startup -P tools/make_basalt_walls.py

Packed hexagonal basalt columns, after the Basalt columns mockup: every one
a whole, flat-shaded hexagonal prism of its own height with a bevelled top
and a narrow dark joint around it.

The columns stand on one hexagonal lattice that repeats every cell across
the whole board, so walls side by side read as one unbroken field of
columns. Each cell owns the columns whose centres fall inside it and always
draws them whole; a column near a joined side reaches over into the
neighbour, which leaves that spot empty for it. Along an open side the
cell drops the columns that would hang out over the floor, which leaves the
stepped, faceted face of the mockup rather than a cut one.

A lattice turned a quarter turn is no longer the same lattice, so unlike
the hedge wall the game never turns these modules: there is one per set of
open sides, sixteen in all, named by that set's mask (N=1 E=2 S=4 W=8);
basalt_wall_15_0V is the free-standing block. A model's origin is the
cell's north-west corner, North is -Y, and the cell spans 0..1 on X and Y.

Writes assets/custom/models/basalt_walls/ and saves the editable source as
assets/custom/source/basalt_walls.blend.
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
MODELS = ROOT / 'assets/custom/models/basalt_walls'
MODELS.mkdir(parents=True, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = 'BasaltWalls'
assets_collection = bpy.data.collections.new('Basalt wall assets')
scene.collection.children.link(assets_collection)

HEIGHT = 1.0
LINES = 6           # lines of columns across a cell, running North-South
ROWS = 5            # columns down each line
RADIUS = 1 / (1.5 * LINES)          # centre to point, East-West
STRETCH = (1 / ROWS) / (math.sqrt(3) * RADIUS)  # North-South, about 4%
JOINT = .006        # the dark joint between two columns
BEVEL = .014        # the bevel round a column's top
TIP = .03           # how far a column's point may reach over an open side
TEXTURE = 128       # pixels per unit; the atlas is sides | top

# Open-side bits of a module's mask.
NORTH, EAST, SOUTH, WEST = 1, 2, 4, 8


def lattice():
    """The columns a cell owns: their centres lie in [0, 1) on both axes.
    The odd lines sit half a column further North, so the one at the top
    of each odd line straddles the cell's North border."""
    columns = []
    for line in range(LINES):
        x = RADIUS * .75 + line * 1.5 * RADIUS
        offset = .5 if line % 2 == 0 else 0
        columns += [(line, row, x, (row + offset) / ROWS) for row in range(ROWS)]
    return columns


def hexagon(x, y, radius):
    """A flat-topped hexagon, anticlockwise seen from above."""
    return [(x + radius * math.cos(k * math.pi / 3),
             y + radius * math.sin(k * math.pi / 3) * STRETCH) for k in range(6)]


def keeps(outline, open_sides):
    """Whether a column stays whole without hanging out over an open side:
    it may cross a joined side, and its point may just reach over an open
    East or West side."""
    xs, ys = [p[0] for p in outline], [p[1] for p in outline]
    if open_sides & NORTH and min(ys) < 0:
        return False
    if open_sides & SOUTH and max(ys) > 1:
        return False
    if open_sides & WEST and min(xs) < -TIP:
        return False
    if open_sides & EAST and max(xs) > 1 + TIP:
        return False
    return True


def side_texture(rng):
    """Dark basalt faces: fine vertical streaks, the odd pale horizontal
    joint, and broad tone changes across the atlas so each column, taking
    its own slice, gets its own tone."""
    n = TEXTURE
    u = np.linspace(0, 1, n, endpoint=False)
    tone = .9 + .2 * np.sin(u * math.tau * 3 + rng.uniform(0, 6)) * np.sin(u * math.tau * 1.3)
    streaks = rng.standard_normal(n)
    streaks = np.convolve(np.concatenate([streaks, streaks[:4]]), np.ones(4) / 4, 'valid')[:n]
    grain = rng.standard_normal((n, n))
    shade = tone[None, :] * (1 + .05 * streaks[None, :] + .035 * grain)
    for _ in range(3):
        row = rng.integers(10, n - 10)
        shade[row:row + 1, :] *= 1.12
    base = np.array((.25, .26, .28))
    return np.clip(base * shade[..., None], 0, 1)


def top_texture(rng):
    n = TEXTURE
    grain = rng.standard_normal((n, n))
    blur = (grain + np.roll(grain, 1, 0) + np.roll(grain, 1, 1) + np.roll(grain, -1, 0)
            + np.roll(grain, -1, 1)) / 5
    shade = 1.05 + .05 * blur + .03 * grain
    base = np.array((.30, .31, .33))
    return np.clip(base * shade[..., None], 0, 1)


def atlas_material(rng, name):
    pixels = np.ones((TEXTURE, TEXTURE * 2, 4))
    pixels[:, :TEXTURE, :3] = side_texture(rng)
    pixels[:, TEXTURE:, :3] = top_texture(rng)
    image = bpy.data.images.new(name, TEXTURE * 2, TEXTURE, alpha=False)
    image.pixels.foreach_set(pixels.astype(np.float32).ravel())
    image.pack()
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    bsdf = next(n for n in tree.nodes if n.type == 'BSDF_PRINCIPLED')
    bsdf.inputs['Roughness'].default_value = .8
    texture = tree.nodes.new('ShaderNodeTexImage')
    texture.image = image
    texture.interpolation = 'Linear'
    tree.links.new(texture.outputs['Color'], bsdf.inputs['Base Color'])
    return material


def basalt_block(name, heights, open_sides, material):
    """One cell's columns, origin at its north-west corner, base at Z=0."""
    bm = bmesh.new()
    uv_layer = bm.loops.layers.uv.new('UVMap')
    for line, row, x, y in lattice():
        outline = hexagon(x, y, RADIUS - JOINT)
        if not keeps(outline, open_sides):
            continue
        height, tilt, u = heights[line, row]
        crown_outline = hexagon(x, y, RADIUS - JOINT - BEVEL)

        def top_z(p):
            return min(HEIGHT, height + tilt[0] * (p[0] - x) + tilt[1] * (p[1] - y))

        foot = [bm.verts.new((p[0], p[1], 0)) for p in outline]
        shoulder = [bm.verts.new((p[0], p[1], top_z(p) - BEVEL * .8)) for p in outline]
        crown = [bm.verts.new((p[0], p[1], top_z(p))) for p in crown_outline]
        for i in range(6):
            j = (i + 1) % 6
            u0, u1 = u + i * .065, u + (i + 1) * .065
            for lower, upper, v0, v1 in ((foot, shoulder, 0, top_z(outline[i]) - BEVEL),
                                         (shoulder, crown, top_z(outline[i]) - BEVEL,
                                          top_z(outline[i]))):
                face = bm.faces.new((lower[i], lower[j], upper[j], upper[i]))
                for loop, (s, t) in zip(face.loops, ((u0, v0), (u1, v0), (u1, v1), (u0, v1))):
                    loop[uv_layer].uv = (s * .5, t)
        face = bm.faces.new(crown)
        for loop, p in zip(face.loops, crown_outline):
            loop[uv_layer].uv = (.75 + (p[0] - x) * 1.5, .5 + (p[1] - y) * 3)
    # The outlines wind anticlockwise, so every face already faces out;
    # Blender's +Y is the game's South, which keeps that winding outward.
    bm.normal_update()
    mesh = bpy.data.meshes.new(name + '_mesh')
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(material)
    obj = bpy.data.objects.new(name, mesh)
    assets_collection.objects.link(obj)
    return obj

assets_collection.name = 'Basalt wall assets | 64 meshes'

objects = []
for variant in range(4):
    material = atlas_material(np.random.default_rng(11 + variant), f'BasaltWall{variant + 1:02d}_basalt')
    # One height for each column of a version, whichever module draws it.
    rng = random.Random(9091 + variant * 313)
    heights = {}
    for line, row, _, _ in lattice():
        height = 1.0 if rng.random() < .2 else rng.uniform(.62, 1.0)
        heights[line, row] = (height, (rng.uniform(-.03, .03), rng.uniform(-.03, .03)),
                              rng.uniform(0, .6))
    for mask in range(16):
        name = f'basalt_wall_{mask:02d}_{variant + 1:02d}'
        obj = basalt_block(name, heights, mask, material)
        obj.location = (variant * 1.6, mask * 1.6, 0)
        obj['placement'] = 'Origin at the cell\'s north-west corner, base at Z=0; North is -Y.'
        obj['open_sides'] = mask
        obj.asset_mark()
        obj.asset_data.description = (
            f'Basalt column wall with open sides mask {mask}, version {variant + 1}.')
        for tag in ('Walls', 'Basalt', 'Volcanic', 'Sokoban'):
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

bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE / 'basalt_walls.blend'))
print('SAVED')
