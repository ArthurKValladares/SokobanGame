"""Author the free-standing scenery models in Blender 5.

    blender -b --factory-startup -P tools/make_scenery_models.py -- [name ...] [--preview DIR]

Trees, huts, rocks and ruins to stand on the tiles around a level's board, for
the Maker's Mesh Decorations. `name` is a biome (meadow, autumn, ...) or a
model (meadow_oak); without one everything is made. --preview draws the models
to DIR instead of exporting them.

The shapes are in tools/scenery/, a file for each biome, built with
tools/scenery/kit.py. Most use tools/paint_scenery_atlas.py. The canyon
hoodoo and basalt steps share the corresponding wall materials on export.
A model's origin is on the ground under
its middle, its front faces the camera and a tile is one unit. None brings its
own ground. What the wind moves carries _WIND, and what gives light uses the
emissive map.

Writes assets/custom/models/scenery/*.glb, which name the textures in
assets/custom/pbr/scenery/. tools/register_scenery_models.py puts new ones in
the manifest.
"""
import importlib
import json
import math
from pathlib import Path
import struct
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from scenery.kit import COLUMNS, GLOWING, INSET, ROOT, ROWS, UP, Kit, V

MODELS = ROOT / 'assets/custom/models/scenery'
TEXTURES = ROOT / 'assets/custom/pbr/scenery'
TEXTURE_URI = '../../pbr/scenery/'
BIOMES = ('meadow', 'autumn', 'highland', 'snow', 'frozen', 'desert', 'canyon', 'volcanic', 'beach', 'bog', 'jungle', 'marble', 'anywhere')
CREASE = math.radians(38)


def catalog():
    found = {}
    for biome in BIOMES:
        if (ROOT / f'tools/scenery/{biome}.py').is_file():
            for name, author in importlib.import_module(f'scenery.{biome}').MODELS.items():
                found[f'{biome}_{name}'] = author
    return found


def material():
    mat = bpy.data.materials.new('Scenery')
    mat.use_nodes = True
    mat.use_backface_culling = True
    nodes, links = mat.node_tree.nodes, mat.node_tree.links
    shader = next(n for n in nodes if n.type == 'BSDF_PRINCIPLED')

    def image(name, color):
        node = nodes.new('ShaderNodeTexImage')
        node.image = bpy.data.images.load(str(TEXTURES / f'{name}.png'), check_existing=True)
        if not color:
            node.image.colorspace_settings.name = 'Non-Color'
        return node
    links.new(image('albedo', True).outputs['Color'], shader.inputs['Base Color'])
    links.new(image('emissive', True).outputs['Color'], shader.inputs['Emission Color'])
    shader.inputs['Emission Strength'].default_value = .8
    split = nodes.new('ShaderNodeSeparateColor')
    links.new(image('orm', False).outputs['Color'], split.inputs[0])
    links.new(split.outputs[1], shader.inputs['Roughness'])
    links.new(split.outputs[2], shader.inputs['Metallic'])
    bump = nodes.new('ShaderNodeNormalMap')
    links.new(image('normal', False).outputs['Color'], bump.inputs['Color'])
    links.new(bump.outputs['Normal'], shader.inputs['Normal'])
    return mat


def build(k, name, mat, mirror):
    # The game's rows run down the screen, so its Y is the other way about.
    side = -1 if mirror else 1
    points = [V((p.x, p.y * side, p.z)) for p in k.points]
    faces = [f[::-1] for f in k.faces] if mirror else k.faces
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(points, [], faces)
    mesh.materials.append(mat)
    mesh.polygons.foreach_set('use_smooth', [s != 'flat' for s in k.shade])
    creased = [s == 'auto' for s in k.shade]
    if any(creased):
        bm = bmesh.new()
        bm.from_mesh(mesh)
        for edge in bm.edges:
            if len(edge.link_faces) == 2 and creased[edge.link_faces[0].index] and edge.calc_face_angle(0) > CREASE:
                edge.smooth = False
        bm.to_mesh(mesh)
        bm.free()
    mesh.update()
    uv = mesh.uv_layers.new(name='UVMap')
    place = []
    for face, cell in zip(faces, k.cells):
        cy, cx = divmod(cell, COLUMNS)
        for i in face:
            u, v = (INSET + (1 - 2 * INSET) * t for t in k.uvs[i])
            place += ((cx + u) / COLUMNS, 1 - (cy + 1 - v) / ROWS)
    uv.data.foreach_set('uv', place)
    normals = []
    for loop, corner in zip(mesh.loops, mesh.corner_normals):
        hint, blend = k.hints[loop.vertex_index]
        n = V(corner.vector)
        if blend:
            n = n * (1 - blend) + V((hint.x, hint.y * side, hint.z)) * blend
        normals.append(n.normalized() if n.length > 1e-6 else UP)
    mesh.normals_split_custom_set(normals)
    if max(k.winds) > .01:
        mesh.attributes.new('_WIND', 'FLOAT', 'POINT').data.foreach_set('value', k.winds)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def export(obj, path, glows):
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB', use_selection=True, export_animations=False, export_normals=True,
                              export_texcoords=True, export_tangents=True, export_yup=True, export_attributes=True, export_materials='PLACEHOLDER')
    raw = path.read_bytes()
    length = struct.unpack_from('<I', raw, 12)[0]
    data, rest = json.loads(raw[20:20 + length]), raw[20 + length:]
    maps = ['albedo', 'normal', 'orm'] + ['emissive'] * glows
    data['images'] = [{'uri': f'{TEXTURE_URI}{n}.png', 'mimeType': 'image/png'} for n in maps]
    data['samplers'] = [{'magFilter': 9729, 'minFilter': 9987, 'wrapS': 33071, 'wrapT': 33071}]
    data['textures'] = [{'source': i, 'sampler': 0} for i in range(len(maps))]
    data['materials'] = [{'name': 'Scenery', 'normalTexture': {'index': 1}, 'occlusionTexture': {'index': 2, 'strength': .8},
                          'pbrMetallicRoughness': {'baseColorTexture': {'index': 0}, 'metallicRoughnessTexture': {'index': 2}}}]
    if glows:
        data['materials'][0].update(emissiveTexture={'index': 3}, emissiveFactor=[.8, .8, .8])
    for mesh in data['meshes']:
        assert len(mesh['primitives']) == 1 and 'TANGENT' in mesh['primitives'][0]['attributes'], obj.name
        mesh['primitives'][0]['material'] = 0
    text = json.dumps(data, separators=(',', ':')).encode()
    text += b' ' * (-len(text) % 4)
    path.write_bytes(raw[:8] + struct.pack('<I', 20 + len(text) + len(rest)) + struct.pack('<I', len(text)) + b'JSON' + text + rest)
    from biome_charts import SCENERY, finish_scenery
    if path.stem in SCENERY:
        finish_scenery(path)


def preview(folder):
    """A stage lit and seen much as the game's boards are."""
    scene = bpy.context.scene
    for engine in ('BLENDER_EEVEE_NEXT', 'BLENDER_EEVEE'):
        try:
            scene.render.engine = engine
            break
        except TypeError:
            pass
    scene.render.resolution_x = scene.render.resolution_y = 640
    scene.eevee.taa_render_samples = 16
    scene.view_settings.view_transform = 'Standard'
    world = bpy.data.worlds.new('World')
    scene.world, world.use_nodes = world, True
    sky = next(n for n in world.node_tree.nodes if n.type == 'BACKGROUND')
    sky.inputs[0].default_value, sky.inputs[1].default_value = (.55, .60, .80, 1), .55
    sun = bpy.data.objects.new('Sun', bpy.data.lights.new('Sun', 'SUN'))
    sun.data.energy, sun.data.angle, sun.data.color = 3.1, .05, (1, .92, .80)
    sun.rotation_euler = [math.radians(a) for a in (44, -16, -38)]
    camera = bpy.data.objects.new('Camera', bpy.data.cameras.new('Camera'))
    camera.data.lens = 60
    scene.collection.objects.link(sun)
    scene.collection.objects.link(camera)
    scene.camera = camera
    ground = bpy.data.materials.new('Ground')
    ground.use_nodes = True
    next(n for n in ground.node_tree.nodes if n.type == 'BSDF_PRINCIPLED').inputs['Base Color'].default_value = (.42, .38, .30, 1)

    def draw(obj, name, low, high):
        made = []
        for x in range(math.floor(low[0] - .4), math.ceil(high[0] + .4)):
            for y in range(math.floor(low[1] - .4), math.ceil(high[1] + .4)):
                bpy.ops.mesh.primitive_cube_add(size=1, location=(x + .5, y + .5, -.06), scale=(.975, .975, .12))
                made.append(bpy.context.object)
                made[-1].data.materials.append(ground)
        middle = (V(low) + V(high)) / 2
        away = V((.34, -math.cos(math.radians(46)), math.sin(math.radians(46)))).normalized()
        turn = (-away).to_track_quat('-Z', 'Y')
        reach = max(abs((turn.inverted() @ (V((x, y, z)) - middle))[i]) for x in (low[0], high[0]) for y in (low[1], high[1]) for z in (low[2], high[2]) for i in (0, 1))
        camera.rotation_euler, camera.location = turn.to_euler(), middle + away * (reach * 1.06 / .3 + reach * .5)
        scene.render.filepath = str(Path(folder) / f'{name}.png')
        bpy.ops.render.render(write_still=True)
        for o in made + [obj]:
            bpy.data.objects.remove(o)
    return draw


def main():
    args = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    folder = args[args.index('--preview') + 1] if '--preview' in args else None
    names = [a for a in args if a not in ('--preview', folder)]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    MODELS.mkdir(parents=True, exist_ok=True)
    mat, draw = material(), preview(folder) if folder else None
    failed = []
    for name, author in catalog().items():
        if names and name not in names and name.split('_')[0] not in names:
            continue
        k = Kit(name)
        try:
            author(k)
            if k.lighter:
                k.separate_flat_uvs()
        except Exception:
            import traceback
            failed.append(name)
            print('FAILED', name, traceback.format_exc()[-700:], flush=True)
            continue
        low, high = k.bounds()
        print(f'{name}: {len(k.faces)} triangles, ' + ' '.join(f'{a} {l:.2f}..{h:.2f}' for a, l, h in zip('xyz', low, high)), flush=True)
        obj = build(k, name, mat, mirror=not draw)
        if draw:
            draw(obj, name, low, high)
        else:
            export(obj, MODELS / f'{name}.glb', any(c in GLOWING for c in k.cells))
            bpy.data.objects.remove(obj)
    if failed:
        sys.exit(f'FAILED: {", ".join(failed)}')


if __name__ == '__main__':
    main()
