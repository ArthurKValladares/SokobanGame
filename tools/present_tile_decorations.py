"""Rebuild the native tile-decoration presentation scenes without exporting assets.

Run after make_tile_decorations.py or update_tile_decorations.py in Blender.
The 64 native asset objects and their meshes are retained. Preview objects share
those meshes. Rendering and saving are deliberately left to the caller; each
scene has its output path configured under the source kit's previews directory.
"""
from pathlib import Path
import json

import bpy
from mathutils import Vector


ROOT = Path(__file__).resolve().parents[1]
PREVIEWS = ROOT / 'assets/custom/source/tile_decorations/previews'
STYLES = ('pebbles', 'grass', 'moss', 'leaves')
TITLES = {'pebbles': 'PEBBLES', 'grass': 'GRASS', 'moss': 'MOSS',
          'leaves': 'FALLEN LEAVES'}
LAYOUTS = (('edge', '1 EDGE'), ('corner', '2 ADJACENT'),
           ('strip', '2 OPPOSITE'), ('end', '3 EDGES'))
NATIVE = {f'tile_{style}_{layout}_{variant:02d}':
          bpy.data.objects.get(f'tile_{style}_{layout}_{variant:02d}')
          for style in STYLES for layout, _ in LAYOUTS for variant in range(1, 5)}
missing = [name for name, obj in NATIVE.items() if obj is None]
if missing:
    raise RuntimeError('Create the native decoration assets first: ' + ', '.join(missing))


def enum_setting(owner, name, desired):
    """Validate enum identifiers against this Blender version before assigning."""
    if getattr(owner, name) == desired:
        return
    choices = {item.identifier for item in owner.bl_rna.properties[name].enum_items}
    # Color-management enum choices depend on the active OCIO configuration;
    # RNA's static list may expose only its placeholder. Let Blender validate.
    if choices == {'NONE'}:
        setattr(owner, name, desired)
        return
    if desired not in choices:
        raise RuntimeError(f'{name}: {desired} unavailable; choices are {sorted(choices)}')
    setattr(owner, name, desired)


def material(name, color, roughness=.88):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    node = next(n for n in mat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
    node.inputs['Base Color'].default_value = (*color, 1)
    node.inputs['Roughness'].default_value = roughness
    mat.diffuse_color = (*color, 1)
    return mat


INK = material('Presentation | forest ink', (.055, .095, .065))
SECONDARY = material('Presentation | muted ink', (.23, .29, .22))
PAPER = material('Presentation | warm paper', (.80, .79, .70))
TILES = {style: material('Presentation | ' + style + ' tile', color)
         for style, color in {'pebbles': (.57, .44, .26),
                              'grass': (.39, .46, .18),
                              'moss': (.50, .49, .32),
                              'leaves': (.55, .49, .36)}.items()}


def font(path):
    if not path.exists():
        return None
    return next((f for f in bpy.data.fonts if bpy.path.abspath(f.filepath) == str(path)),
                None) or bpy.data.fonts.load(str(path))


FONT = font(Path('C:/Windows/Fonts/segoeui.ttf'))
BOLD_FONT = font(Path('C:/Windows/Fonts/segoeuib.ttf')) or FONT


def clean_scene(name):
    scene = bpy.data.scenes.get(name) or bpy.data.scenes.new(name)
    # These scenes contain only the editable kit and its presentation. The
    # original default scene and every actual decoration object are preserved.
    protected = set(NATIVE.values())
    for obj in list(scene.objects):
        if obj not in protected:
            bpy.data.objects.remove(obj, do_unlink=True)
    for collection in list(scene.collection.children):
        if not collection.name.startswith('Decoration assets |'):
            scene.collection.children.unlink(collection)
            if collection.users == 0:
                bpy.data.collections.remove(collection)
    collection = bpy.data.collections.new('Presentation | ' + name + ' | do not export')
    scene.collection.children.link(collection)
    scene['Description'] = 'Editable tile-decoration presentation; export only native assets.'
    return scene, collection


def box(collection, name, center, size, mat, bevel=.035):
    # A local unit cube avoids selection/context changes in the user's window.
    mesh = bpy.data.meshes.new(name + ' mesh')
    verts = [(x * size[0] / 2, y * size[1] / 2, z * size[2] / 2)
             for x, y, z in ((-1, -1, -1), (1, -1, -1), (1, 1, -1), (-1, 1, -1),
                             (-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1))]
    mesh.from_pydata(verts, [], [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4),
                               (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)])
    mesh.materials.append(mat)
    obj = bpy.data.objects.new(name, mesh)
    collection.objects.link(obj)
    obj.location = center
    if bevel:
        modifier = obj.modifiers.new('Soft display corners', 'BEVEL')
        modifier.width, modifier.segments = bevel, 2
    return obj


def label(collection, text, position, size, *, bold=False, secondary=False):
    data = bpy.data.curves.new('Label | ' + text, 'FONT')
    data.body, data.size = text, size
    enum_setting(data, 'align_x', 'CENTER')
    chosen = BOLD_FONT if bold else FONT
    if chosen:
        data.font = chosen
    data.materials.append(SECONDARY if secondary else INK)
    obj = bpy.data.objects.new('Label | ' + text, data)
    collection.objects.link(obj)
    obj.location = position
    return obj


def tile(collection, style, center, name):
    return box(collection, 'Display tile | ' + name,
               (center[0], center[1], -.065), (1.05, 1.05, .13), TILES[style], .035)


def instance(collection, source, center):
    obj = bpy.data.objects.new('Preview | ' + collection.name + ' | ' + source.name, source.data)
    collection.objects.link(obj)
    obj.location = (*center, 0)
    obj['source_asset'] = source.name
    return obj


def studio(scene, collection, target, width, resolution, filename):
    world = bpy.data.worlds.get('TileDetails | studio') or bpy.data.worlds.new('TileDetails | studio')
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == 'BACKGROUND')
    background.inputs['Color'].default_value = (.76, .82, .88, 1)
    background.inputs['Strength'].default_value = .5
    scene.world = world
    target = Vector(target)
    for suffix, offset, power, size in (('broad key', (-6, -4, 10), 1600, 8),
                                       ('sky fill', (5, 3, 8), 950, 7)):
        data = bpy.data.lights.new(scene.name + ' | ' + suffix, 'AREA')
        data.energy, data.size = power, size
        enum_setting(data, 'shape', 'DISK')
        light = bpy.data.objects.new(data.name, data)
        collection.objects.link(light)
        light.location = target + Vector(offset)
        light.rotation_euler = (target - light.location).to_track_quat('-Z', 'Y').to_euler()
    data = bpy.data.cameras.new(scene.name + ' camera')
    camera = bpy.data.objects.new(data.name, data)
    collection.objects.link(camera)
    camera.location = target + Vector((0, -9.4, 25))
    camera.rotation_euler = (target - camera.location).to_track_quat('-Z', 'Y').to_euler()
    enum_setting(data, 'type', 'ORTHO')
    data.ortho_scale = width
    scene.camera = camera
    # Render-engine RNA can under-report registered engines, so assignment is
    # tested rather than trusting that enum list on every Blender release.
    try:
        scene.render.engine = 'BLENDER_EEVEE'
    except TypeError:
        scene.render.engine = 'BLENDER_EEVEE_NEXT'
    scene.render.resolution_x, scene.render.resolution_y = resolution
    scene.render.resolution_percentage = 100
    enum_setting(scene.render.image_settings, 'file_format', 'PNG')
    scene.render.film_transparent = False
    scene.render.filepath = str(PREVIEWS / filename)
    enum_setting(scene.view_settings, 'view_transform', 'AgX')


def catalog_scene():
    scene, collection = clean_scene('TileDecorations')
    assets = next(c for c in scene.collection.children if c.name.startswith('Decoration assets |'))
    assets.name = 'Decoration assets | 64 meshes'
    box(collection, 'Catalog backdrop', (10.95, 3.55, -.19), (25.1, 9.15, .10), PAPER, .08)
    label(collection, 'T I L E   D E T A I L S', (10.95, 7.45, -.129), .34, bold=True)
    label(collection, 'Pebbles, grass, moss & fallen leaves  /  modular edge dressing',
          (10.95, 7.03, -.129), .16, secondary=True)
    for si, style in enumerate(STYLES):
        x = si * 6 + 1.95
        label(collection, TITLES[style], (x, 6.48, -.129), .24, bold=True)
        label(collection, 'four variations per layout', (x, 6.17, -.129), .115, secondary=True)
        for row, (layout, title) in enumerate(LAYOUTS):
            for variant in range(1, 5):
                source = NATIVE[f'tile_{style}_{layout}_{variant:02d}']
                center = (si * 6 + (variant - 1) * 1.30, (3 - row) * 1.57 + .55)
                source.location = (*center, 0)
                tile(collection, style, center, source.name)
                label(collection, f'{title}  /  {variant:02d}',
                      (center[0], center[1] - .75, -.129), .105, secondary=True)
    label(collection, '64 MESHES     /     1 x 1 TILE     /     ROTATE IN QUARTER TURNS',
          (10.95, -.86, -.129), .14, bold=True, secondary=True)
    studio(scene, collection, (10.95, 3.3, 0), 26.1, (3200, 1320), 'tile_decorations_catalog.png')
    return scene


def closeup_scene():
    scene, collection = clean_scene('TileDecorations_Closeup')
    box(collection, 'Closeup backdrop', (2.475, .15, -.19), (7.5, 3.25, .10), PAPER, .08)
    for index, style in enumerate(STYLES):
        center = (index * 1.65, 0)
        instance(collection, NATIVE[f'tile_{style}_corner_01'], center)
        tile(collection, style, center, style)
        label(collection, TITLES[style], (center[0], .91, -.129), .155, bold=True)
    studio(scene, collection, (2.475, .10, 0), 7.6, (2800, 1080), 'tile_decorations_closeup.png')
    return scene


def layout_scene():
    scene, collection = clean_scene('TileDecorations_LayoutPreview')
    box(collection, 'Layout backdrop', (3, 2.8, -.19), (9.2, 8.9, .10), PAPER, .08)
    label(collection, 'MODULAR EDGE LAYOUTS', (3, 6.65, -.129), .25, bold=True)
    for si, style in enumerate(STYLES):
        x = si * 2
        label(collection, TITLES[style], (x, 6.15, -.129), .17, bold=True)
        for row, (layout, title) in enumerate(LAYOUTS):
            center = (x, (3 - row) * 1.75 + .3)
            instance(collection, NATIVE[f'tile_{style}_{layout}_01'], center)
            tile(collection, style, center, style + ' ' + layout)
            label(collection, title, (x, center[1] - .74, -.129), .135, secondary=True)
    studio(scene, collection, (3, 2.75, 0), 9.5, (2200, 2200), 'tile_decorations_layouts.png')
    return scene


def leaves_scene():
    scene, collection = clean_scene('TileDecorations_FallenLeaves')
    box(collection, 'Fallen leaves backdrop', (2.325, 2.85, -.19), (8.0, 8.3, .10), PAPER, .08)
    label(collection, 'FALLEN LEAVES', (2.325, 6.50, -.129), .30, bold=True)
    label(collection, 'Four layouts  /  four variations  /  rotate in quarter turns',
          (2.325, 6.12, -.129), .14, secondary=True)
    for row, (layout, title) in enumerate(LAYOUTS):
        for variant in range(1, 5):
            center = ((variant - 1) * 1.55, (3 - row) * 1.65 + .4)
            source = NATIVE[f'tile_leaves_{layout}_{variant:02d}']
            instance(collection, source, center)
            tile(collection, 'leaves', center, source.name)
            label(collection, f'{title}  /  {variant:02d}',
                  (center[0], center[1] - .72, -.129), .115, secondary=True)
    studio(scene, collection, (2.325, 2.80, 0), 8.9, (2200, 2050), 'fallen_leaves.png')
    return scene


PREVIEWS.mkdir(parents=True, exist_ok=True)
scenes = [catalog_scene(), closeup_scene(), layout_scene(), leaves_scene()]
bpy.context.window.scene = scenes[-1]
for screen in bpy.data.screens:
    for area in screen.areas:
        if area.type == 'VIEW_3D':
            enum_setting(area.spaces.active.region_3d, 'view_perspective', 'CAMERA')
            enum_setting(area.spaces.active.shading, 'type', 'MATERIAL')
print(json.dumps({'presentation_scenes': [scene.name for scene in scenes],
                  'native_assets': len(NATIVE), 'rendered': False, 'saved': False}))
