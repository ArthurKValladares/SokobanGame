"""Author and export the basalt column wall modules in Blender 5.

blender -b --factory-startup -P tools/make_basalt_walls.py

Packed hexagonal basalt columns, after the Basalt columns mockup: each cell
holds four lines of whole hexagonal columns, every one a flat-shaded prism of
its own height with a bevelled top and a narrow dark joint around it.

Like the hedge wall, a basalt wall has six shapes, picked by the game from
which of its sides meet another basalt wall: island (none), end (South),
strip (East and West), corner (South and West), edge (East, South and West)
and interior (all four). Every column stands whole inside its cell, so no
column is cut at a border and the shapes share one layout; neighbouring
blocks pack against each other across a narrow joint. A model's origin is
the cell's north-west corner, North is -Y, and the cell spans 0..1 on X
and Y.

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
RADIUS = .149       # a column's radius across its points, East-West
SQUASH = .94        # North-South, so four columns fill the cell's depth
JOINT = .006        # the dark joint between two columns
BEVEL = .016        # the bevel round a column's top
MARGIN = .014       # how far the columns stop short of the cell's border
TEXTURE = 128       # pixels per unit; the atlas is sides | top


def lattice():
    """Whole hexagonal columns that fit inside the cell: four lines of them
    running North-South, the odd lines half a column lower, with a small
    column at each end of the odd lines to fill the step. Nothing crosses
    the cell's border, so no column is ever cut, whichever way the game
    turns the module or whatever stands next to it.
    """
    across = 1.5 * RADIUS
    tall = math.sqrt(3) * RADIUS * SQUASH
    left = .5 - 1.5 * across
    top = (1 - 4 * tall) / 2 + tall / 2
    columns = []
    for line in range(4):
        x = left + line * across
        if line % 2 == 0:
            columns += [(x, top + k * tall, RADIUS) for k in range(4)]
        else:
            columns += [(x, top + tall / 2 + k * tall, RADIUS) for k in range(3)]
            # The step between the line's end and the border.
            small = (top - MARGIN) / (math.sqrt(3) * SQUASH)
            reach = math.sqrt(3) / 2 * SQUASH * small
            columns += [(x, MARGIN + reach, small), (x, 1 - MARGIN - reach, small)]
    return columns


def hexagon(x, y, radius):
    """A flat-topped hexagon, anticlockwise seen from above."""
    return [(x + radius * math.cos(k * math.pi / 3),
             y + radius * math.sin(k * math.pi / 3) * SQUASH) for k in range(6)]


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


def basalt_block(name, rng, joined, material):
    """One cell of whole columns, origin at its north-west corner, base at
    Z=0. The joined sides change nothing: every column stands whole inside
    the cell, so the modules differ only in their columns' heights."""
    bm = bmesh.new()
    uv_layer = bm.loops.layers.uv.new('UVMap')
    for x, y, radius in lattice():
        small = radius < RADIUS * .9
        height = rng.uniform(.3, .55) if small else rng.uniform(.62, 1.0)
        if not small and rng.random() < .2:
            height = 1.0
        outline = hexagon(x, y, radius - JOINT)
        crown_outline = hexagon(x, y, radius - JOINT - BEVEL)
        tilt = (rng.uniform(-.03, .03), rng.uniform(-.03, .03))

        def top_z(p):
            return min(HEIGHT, height + tilt[0] * (p[0] - x) + tilt[1] * (p[1] - y))

        foot = [bm.verts.new((p[0], p[1], 0)) for p in outline]
        shoulder = [bm.verts.new((p[0], p[1], top_z(p) - BEVEL * .8)) for p in outline]
        crown = [bm.verts.new((p[0], p[1], top_z(p))) for p in crown_outline]
        u = rng.uniform(0, .6)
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
            loop[uv_layer].uv = (.5 + p[0] * .5, p[1])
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

# (name, joined sides): the shapes in the order of the game's
# tileModuleCanonicalMasks, whose bits are the open sides N=1 E=2 S=4 W=8.
SHAPES = (('', ()), ('end_', (2,)), ('strip_', (1, 3)), ('corner_', (2, 3)),
          ('edge_', (1, 2, 3)), ('interior_', (0, 1, 2, 3)))
assets_collection.name = f'Basalt wall assets | {len(SHAPES) * 4} meshes'

objects = []
for variant in range(4):
    material = atlas_material(np.random.default_rng(11 + variant), f'BasaltWall{variant + 1:02d}_basalt')
    for row, (shape, joined) in enumerate(SHAPES):
        # The same seed for every shape of a version, so its columns stand
        # in the same places and heights whichever shape the game picks.
        rng = random.Random(9091 + variant * 313)
        name = f'basalt_wall_{shape}{variant + 1:02d}'
        obj = basalt_block(name, rng, joined, material)
        obj.location = (variant * 1.6, row * 1.6, 0)
        obj['placement'] = 'Origin at the cell\'s north-west corner, base at Z=0; North is -Y.'
        obj.asset_mark()
        obj.asset_data.description = (
            f'Basalt column wall, {(shape or "island_").rstrip("_")} module, version {variant + 1}.')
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
