"""Re-render the paired stills locally with Blender 5.3 in background mode."""
from pathlib import Path
import json
import math
import sys

import bpy
from mathutils import Vector

HERE = Path(__file__).resolve().parent
ASSETS = HERE.parents[2] / "assets"
MODELS = {m["name"]: ASSETS / m["path"] for m in json.loads((ASSETS / "manifest.json").read_text())["models"]}
ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
DRAFT = "draft" in ARGS
DEST = HERE.parents[2] / "build/biome-trials" if DRAFT else HERE.parent / "renders"
FAMILIES = {
    "sandstone": ("SandstoneWall01", "SceneryCanyonHoodoo", "sand_desert_dunes"),
    "snow": ("PackedSnowWall01", "TileDecorationSnowDriftEdge01", "snow_soft"),
    "basalt": ("BasaltWall15_01", "SceneryVolcanicBasaltSteps", "rock_dark_basalt"),
}


def material(name, rgb=None):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    tree = m.node_tree
    bsdf = next(n for n in tree.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Roughness"].default_value = .91
    if rgb:
        bsdf.inputs["Base Color"].default_value = (*rgb, 1)
    return m, tree, bsdf


def ground(stem):
    m, tree, shader = material(stem)
    connect = tree.links.new

    def texture(path, linear):
        n = tree.nodes.new("ShaderNodeTexImage")
        n.image = bpy.data.images.load(str(ASSETS / "custom" / path))
        if linear:
            n.image.colorspace_settings.name = "Non-Color"
        return n.outputs[0]

    albedo = texture(f"textures/ground_{stem}.png", False)
    normal = texture(f"pbr/ground_{stem}_normal.png", True)
    orm = texture(f"pbr/ground_{stem}_orm.png", True)
    split = tree.nodes.new("ShaderNodeSeparateColor")
    connect(orm, split.inputs[0])
    ao = tree.nodes.new("ShaderNodeMixRGB")
    ao.blend_type = "MULTIPLY"
    ao.inputs[0].default_value = .5
    connect(albedo, ao.inputs[1])
    connect(split.outputs[0], ao.inputs[2])
    connect(ao.outputs[0], shader.inputs["Base Color"])
    connect(split.outputs[1], shader.inputs["Roughness"])
    connect(split.outputs[2], shader.inputs["Metallic"])
    # The terrain encoder's +V is downward in the PNG.
    flip = tree.nodes.new("ShaderNodeVectorMath")
    flip.operation = "MULTIPLY_ADD"
    flip.inputs[1].default_value = (1, -1, 1)
    flip.inputs[2].default_value = (0, 1, 0)
    connect(normal, flip.inputs[0])
    bump = tree.nodes.new("ShaderNodeNormalMap")
    bump.inputs["Strength"].default_value = .55
    connect(flip.outputs[0], bump.inputs["Color"])
    connect(bump.outputs[0], shader.inputs["Normal"])
    bpy.ops.mesh.primitive_cube_add(size=2, location=(0, 0, -.11))
    obj = bpy.context.object
    obj.scale = (1.16, .84, .11)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    # Four board cells per repeat. Keep the same crop for both shots.
    mesh = obj.data
    for poly in mesh.polygons:
        for li in poly.loop_indices:
            x, y, z = mesh.vertices[mesh.loops[li].vertex_index].co
            if abs(poly.normal.z) < .5:
                if abs(poly.normal.x) > .5:
                    x += poly.normal.x * (.11 - z)
                else:
                    y += poly.normal.y * (.11 - z)
            mesh.uv_layers.active.data[li].uv = (.49 + x / 4, .44 + y / 4)
    obj.data.materials.append(m)
    bevel = obj.modifiers.new("Soft perimeter", "BEVEL")
    bevel.width = .065
    bevel.segments = 4
    bevel.harden_normals = True


def piece(name, x, y, scale=1., angle=0, trial=False, z=0):
    path = HERE / f"{name}.glb" if trial else MODELS[name]
    bpy.ops.object.select_all(action="DESELECT")
    bpy.ops.import_scene.gltf(filepath=str(path), import_shading="NORMALS")
    obj, = [o for o in bpy.context.selected_objects if o.type == "MESH"]
    obj.scale = (scale,) * 3
    obj.location = (x, y, z)
    obj.rotation_mode = "XYZ"
    obj.rotation_euler.z = math.radians(angle)
    return obj


def studio(scene, family):
    scene.world = bpy.data.worlds.new("Cool sky")
    scene.world.use_nodes = True
    sky = next(n for n in scene.world.node_tree.nodes if n.type == "BACKGROUND")
    sky.inputs[0].default_value = (.64, .77, 1, 1)
    sky.inputs[1].default_value = .55

    def light(name, pos, power, width, color):
        data = bpy.data.lights.new(name, "AREA")
        data.energy, data.size, data.color = power, width, color
        o = bpy.data.objects.new(name, data)
        scene.collection.objects.link(o)
        o.location = pos
        o.rotation_euler = (Vector((0, 0, .25)) - o.location).to_track_quat("-Z", "Y").to_euler()

    light("Key", (-3, -4, 5), 345, 2.1, (1, .87, .72))
    light("Fill", (3, -1, 2.7), 85, 3, (.64, .78, 1))
    light("Rim", (1, 3, 4), 220, 2, (1, .91, .75))
    bpy.ops.mesh.primitive_plane_add(size=100, location=(0, 0, -.224))
    color = {"sandstone": (.48, .424, .36), "snow": (.25, .335, .435),
             "basalt": (.235, .23, .265)}[family]
    bpy.context.object.data.materials.append(material("Backdrop", color)[0])
    bpy.ops.object.camera_add(location=(3.8, -7.4, 5.75))
    camera = scene.camera = bpy.context.object
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = 3.24
    camera.rotation_euler = (Vector((0, 0, .38)) - camera.location).to_track_quat("-Z", "Y").to_euler()


def render(family, trial):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    pref = bpy.context.preferences.addons["cycles"].preferences
    try:
        pref.compute_device_type = "OPTIX"
        pref.refresh_devices()
        for dev in pref.devices:
            dev.use = dev.type == "OPTIX"
        if any(d.use for d in pref.devices):
            scene.cycles.device = "GPU"
    except TypeError:
        pass
    scene.cycles.samples = 6 if DRAFT else 64
    scene.cycles.max_bounces = 4
    scene.cycles.use_denoising = True
    scene.cycles.seed = 17
    scene.render.resolution_x, scene.render.resolution_y = 1440, 1152
    scene.render.resolution_percentage = 45 if DRAFT else 100
    scene.view_settings.view_transform = "Khronos PBR Neutral"
    scene.view_settings.exposure = -.20 if family == "basalt" else -.75
    studio(scene, family)
    wall, companion, layer = FAMILIES[family]
    ground(layer)
    piece(wall, -.946, -.37, trial=trial)
    if family == "sandstone":
        piece(companion, .65, .20, .46, 0, trial)
        piece("SceneryDesertBarrelCacti", .38, -.45, .4)
    elif family == "snow":
        piece(companion, -.435, -.885, 1, 180, trial)
        piece("ScenerySnowYoungFirs", .64, .15, .48)
    else:
        piece(companion, .52, -.235, .8, 0, trial)
        piece("SceneryVolcanicCharredTree", .665, .415, .48)
    scene.render.image_settings.file_format = "PNG"
    scene.render.filepath = str(DEST / f"{family}_{'after' if trial else 'before'}.png")
    bpy.ops.render.render(write_still=True)


for family in FAMILIES:
    if set(ARGS) & set(FAMILIES) and family not in ARGS:
        continue
    for trial in (False, True):
        render(family, trial)
