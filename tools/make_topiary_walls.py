"""Author and export the topiary hedge wall modules in Blender 5.

blender -b --factory-startup -P tools/make_topiary_walls.py

Reuses the tile-decoration kit's mesh builder, hedge palette and
topiary_block() from tools/make_tile_decorations.py, so the wall blocks and
the hedge edge decoration share one leaf colour and one skin of clipped
leaves. Writes
assets/custom/models/hedge_walls/ and saves the editable source as
assets/custom/source/hedge_walls.blend.

Like the cliff wall, a hedge wall has six shapes, picked by the game from
which of its sides meet another hedge wall: island (none), end (South),
strip (East and West), corner (South and West), edge (East, South and
West) and interior (all four). The game turns them for the other cases.
Each shape comes in the four versions of the Hedge Wall brush. A model's
origin is the cell's north-west corner, North is -Y, and the cell spans
0..1 on X and Y, as for the cliff modules.
"""
import ast
from pathlib import Path
import math
import random
import bpy
import bmesh
from mathutils import Vector

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'assets/custom/source'
KIT = SOURCE / 'tile_decorations'
MODELS = ROOT / 'assets/custom/models/hedge_walls'
MODELS.mkdir(parents=True, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = 'HedgeWalls'
assets_collection = bpy.data.collections.new('Hedge wall assets | 4 meshes')
scene.collection.children.link(assets_collection)

# Pull in the kit's authoring definitions without its scene setup.
source_path = ROOT / 'tools/make_tile_decorations.py'
tree = ast.parse(source_path.read_text(encoding='utf-8'))
keep_functions = {'solid_material', 'palette_image', 'palette_material', 'MeshBuilder',
                  'topiary_block', 'leaf_skin', 'keep_leaves'}
keep_constants = ('PALETTES', 'HEDGE_LEAF_SIZE', 'HEDGE_LEAF_DENSITY', 'TOPIARY_SIDES')
module = ast.Module(body=[node for node in tree.body
                          if (isinstance(node, (ast.ClassDef, ast.FunctionDef))
                              and node.name in keep_functions)
                          or (isinstance(node, ast.Assign)
                              and any(isinstance(t, ast.Name)
                                      and t.id in keep_constants
                                      for t in node.targets))],
                    type_ignores=[])
exec(compile(module, str(source_path), 'exec'), globals())

material = palette_material('hedge')
material.name = 'HedgeWall_hedge'

# (name, joined sides): the shapes in the order of the game's
# tileModuleCanonicalMasks, whose bits are the open sides N=1 E=2 S=4 W=8.
SHAPES = (('', ()), ('end_', (2,)), ('strip_', (1, 3)), ('corner_', (2, 3)),
          ('edge_', (1, 2, 3)), ('interior_', (0, 1, 2, 3)))
assets_collection.name = f'Hedge wall assets | {len(SHAPES) * 4} meshes'

objects = []
for row, (shape, joined) in enumerate(SHAPES):
    for variant in range(4):
        rng = random.Random(90210 + variant * 131 + row * 17)
        seed = Vector((rng.uniform(0, 80), rng.uniform(0, 80), rng.uniform(0, 80)))
        builder = MeshBuilder()
        # One rounding for every version, so any two join without a step.
        topiary_block(builder, rng, seed, height=1.0, radius=.12, cuts=8, joined=joined)
        if len(joined) < 2:
            # The dense modules have a double-sided PBR material. Keep
            # both halves of each blade, with all four original corners,
            # and omit the second diagonal closing its thin underside.
            first_leaf = next(i for i, face in enumerate(builder.faces) if len(face) == 3)
            keep = [i for i in range(len(builder.faces))
                    if i < first_leaf or (i - first_leaf) % 4 in (0, 1)]
            for field in ('faces', 'swatches', 'smooth'):
                items = getattr(builder, field)
                setattr(builder, field, [items[i] for i in keep])
        builder.vertices = [(x + .5, y + .5, z) for x, y, z in builder.vertices]
        name = f'hedge_wall_{shape}{variant + 1:02d}'
        obj = builder.object(name, material)
        obj.location = (variant * 1.6, row * 1.6, 0)
        obj['placement'] = 'Origin at the cell\'s north-west corner, base at Z=0; North is -Y.'
        obj.asset_mark()
        obj.asset_data.description = (
            f'Topiary hedge wall, {(shape or "island_").rstrip("_")} module, version {variant + 1}.')
        for tag in ('Walls', 'Hedge', 'Topiary', 'Sokoban'):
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
                              export_attributes=True, export_materials='EXPORT')
    obj.location = offset
    obj.data.calc_loop_triangles()
    print('EXPORTED', obj.name, len(obj.data.loop_triangles), 'triangles')

bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE / 'hedge_walls.blend'))
print('SAVED')
