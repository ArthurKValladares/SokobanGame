"""Author and export the log palisade wall modules in Blender 5.

blender -b --factory-startup -P tools/make_palisade_walls.py

A stockade after the Log palisade mockup: a cell is filled with a five by
five block of upright, barked logs, each sharpened to a pale cut point,
their heights and leans a little uneven. Two lashings of rope run along
every open face.

Like the hedge wall, a palisade wall has six shapes, picked by the game from
which of its sides meet another palisade wall: island (none), end (South),
strip (East and West), corner (South and West), edge (East, South and West)
and interior (all four). The logs stand on the same grid in every module, so
neighbours meet log for log whichever way a module is turned, and a rope
that reaches a joined side runs on into the next cell's at the same height.
Each version keeps its logs in every shape. A model's origin is the cell's
north-west corner, North is -Y, and the cell spans 0..1 on X and Y.

Writes assets/custom/models/palisade_walls/ and saves the editable source as
assets/custom/source/palisade_walls.blend.
"""
from pathlib import Path
import math
import random
import bpy
import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'assets/custom/source'
MODELS = ROOT / 'assets/custom/models/palisade_walls'
MODELS.mkdir(parents=True, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = 'PalisadeWalls'
assets_collection = bpy.data.collections.new('Palisade wall assets | 24 meshes')
scene.collection.children.link(assets_collection)

HEIGHT = 1.0
LOGS = 5                # logs along each side of a cell
PITCH = 1 / LOGS
RADIUS = .084           # a log's radius; the outer ones stand just inside the cell
SIDES = 11              # facets round a log
STATIONS = 2            # base, gentle mid-shaft swell, and the full tip ring
ROPE_HEIGHTS = (.3, .76)
ROPE_RADIUS = .012
TEXTURE = 512

NORTH, EAST, SOUTH, WEST = range(4)


def periodic_noise(rng, shape, scale):
    white = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    field = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-(fx ** 2 + fy ** 2) * (scale * 2.2) ** 2)))
    return field / max(field.std(), 1e-9)


def stretched_noise(rng, shape, across, along):
    """Noise drawn out up the image, for bark furrows and wood grain."""
    white = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    field = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-((fx * across) ** 2 + (fy * along) ** 2) * 4.8)))
    return field / max(field.std(), 1e-9)


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


BARK_DARK = np.array((.16, .10, .06))
BARK_LIGHT = np.array((.44, .31, .19))
WOOD = np.array((.84, .68, .45))
ROPE = np.array((.58, .47, .29))


def bark_texture(rng, width, height):
    shape = (height, width)
    furrows = stretched_noise(rng, shape, 6, 60)
    ridges = smoothstep(-.4, 1.2, furrows)
    tone = smoothstep(-2, 2, periodic_noise(rng, shape, 50))
    colour = BARK_DARK + (BARK_LIGHT - BARK_DARK) * (.25 + .55 * ridges + .2 * tone)[..., None]
    # Weathered grey toward the top, damp and dark at the foot.
    z = ((np.arange(height) + .5) / height)[:, None] * np.ones(shape)
    grey = .25 * smoothstep(.55, 1, z) * smoothstep(-.5, 1.5, periodic_noise(rng, shape, 20))
    colour = colour * (1 - grey[..., None]) + np.array((.42, .38, .33)) * grey[..., None]
    colour *= (1 - .3 * smoothstep(.12, 0, z))[..., None]
    return colour * (1 + .04 * rng.standard_normal(shape))[..., None]


def cut_texture(rng, width, height):
    """Axe-cut wood: pale, with long grain and the odd darker check."""
    shape = (height, width)
    grain = stretched_noise(rng, shape, 30, 3)
    colour = WOOD * (1 + .08 * grain + .05 * periodic_noise(rng, shape, 12))[..., None]
    checks = smoothstep(2.1, 2.6, stretched_noise(rng, shape, 40, 2))
    return colour * (1 - .3 * checks)[..., None]


def rope_texture(rng, width, height):
    """Twisted rope: diagonal strands."""
    y, x = np.mgrid[0:height, 0:width]
    strands = .5 + .5 * np.sin((x + y * .9) / width * math.tau * 9)
    colour = ROPE * (.7 + .3 * strands + .05 * rng.standard_normal((height, width)))[..., None]
    return colour


BARK_REGION = (0, .5)
CUT_REGION = (.5, .75)
ROPE_REGION = (.75, 1)


def atlas_material(rng, name):
    height = TEXTURE
    width = TEXTURE * 2
    pixels = np.ones((height, width, 4))
    a, b = int(width * BARK_REGION[1]), int(width * CUT_REGION[1])
    pixels[:, :a, :3] = bark_texture(rng, a, height)
    pixels[:, a:b, :3] = cut_texture(rng, b - a, height)
    pixels[:, b:, :3] = rope_texture(rng, width - b, height)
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


def region(span, u, v):
    low, high = span
    return (low + (high - low) * min(max(u, .002), .998), min(max(v, .002), .998))


class Module:
    def __init__(self):
        self.points, self.faces, self.uvs, self.smooth = [], [], [], []

    def add(self, points, faces, uvs, smooth):
        """faces index points; uvs holds one (u, v) per corner of each face."""
        start = len(self.points)
        self.points += points
        for face, corners in zip(faces, uvs):
            self.faces.append(tuple(start + i for i in face))
            self.uvs.append(corners)
            self.smooth.append(smooth)

    def object(self, name, material):
        mesh = bpy.data.meshes.new(name + '_mesh')
        mesh.from_pydata(self.points, [], self.faces)
        mesh.materials.append(material)
        mesh.update()
        uv = mesh.uv_layers.new(name='UVMap')
        for polygon, corners, smooth in zip(mesh.polygons, self.uvs, self.smooth):
            polygon.use_smooth = smooth
            for loop_index, corner in zip(polygon.loop_indices, corners):
                uv.data[loop_index].uv = corner
        obj = bpy.data.objects.new(name, mesh)
        assets_collection.objects.link(obj)
        return obj


def log(module, rng, cx, cy):
    """One sharpened log standing at (cx, cy)."""
    radius = RADIUS * rng.uniform(.9, 1.0)
    height = HEIGHT * rng.uniform(.86, 1.0)
    tip = rng.uniform(.11, .17)
    shaft = height - tip
    lean = (rng.uniform(-.008, .008), rng.uniform(-.008, .008))
    bumps = [rng.uniform(.95, 1.05) for _ in range(SIDES)]
    turn = rng.uniform(0, math.tau)
    offset = rng.uniform(0, .5)
    points, faces, uvs = [], [], []
    for i in range(STATIONS + 1):
        t = i / STATIONS
        z = shaft * t
        swell = 1 + .03 * math.sin(t * 5 + turn)
        for k in range(SIDES + 1):
            a = turn + k * math.tau / SIDES
            r = radius * bumps[k % SIDES] * swell
            points.append((cx + lean[0] * t + math.cos(a) * r, cy + lean[1] * t + math.sin(a) * r, z))
    for i in range(STATIONS):
        for k in range(SIDES):
            p = i * (SIDES + 1) + k
            faces.append((p, p + 1, p + SIDES + 2, p + SIDES + 1))
            u0, u1 = offset + k / SIDES * .5, offset + (k + 1) / SIDES * .5
            v0, v1 = shaft * i / STATIONS / HEIGHT, shaft * (i + 1) / STATIONS / HEIGHT
            uvs.append([region(BARK_REGION, u0, v0), region(BARK_REGION, u1, v0),
                        region(BARK_REGION, u1, v1), region(BARK_REGION, u0, v1)])
    module.add(points, faces, uvs, True)
    # The point: a few flat axe cuts meeting off-centre.
    top = STATIONS * (SIDES + 1)
    apex = (cx + lean[0] + rng.uniform(-.012, .012), cy + lean[1] + rng.uniform(-.012, .012), height)
    ring = [points[top + k] for k in range(SIDES)]
    tip_points = ring + [apex]
    faces, uvs = [], []
    for k in range(SIDES):
        faces.append((k, (k + 1) % SIDES, SIDES))
        a, b = k / SIDES, (k + 1) / SIDES
        uvs.append([region(CUT_REGION, a, .05), region(CUT_REGION, b, .05), region(CUT_REGION, (a + b) / 2, .6)])
    module.add(tip_points, faces, uvs, False)


def rope(module, rng, side, joined, z):
    """A rope lashed along an open side, just outside the logs' fronts."""
    # Clockwise along the side, as in the game's N/E/S/W order.
    start, direction, outward = [((0, 0), (1, 0), (0, -1)), ((1, 0), (0, 1), (1, 0)),
                                 ((1, 1), (-1, 0), (0, 1)), ((0, 1), (0, -1), (-1, 0))][side]
    front = PITCH / 2 - RADIUS        # how far a log's front stands inside the border
    # Where the next side is open too, the rope ends tied round the corner
    # log rather than running out past it.
    t0 = PITCH * .45 if (side - 1) % 4 not in joined else 0
    t1 = 1 - PITCH * .45 if (side + 1) % 4 not in joined else 1
    # Keep the original end rings, supports and sag extrema. On short
    # runs sample the old path, so the rope still sits against each log.
    samples = (0, 1, 3, 5, 8, 11, 13, 16, 20, 24, 27, 29, 32, 35, 37, 39, 40)
    if t0 == 0 or t1 == 1:
        samples = tuple(range(0, 41, 2))
    steps = len(samples) - 1
    path = []
    for i in samples:
        t = t0 + (t1 - t0) * i / 40
        # Drawn taut against each log, sagging a little between them.
        between = abs(math.sin(t * LOGS * math.pi))
        depth = front - ROPE_RADIUS * .4 + .01 * between
        zz = z - .006 * between + .004 * math.sin(t * 7 + z * 13)
        path.append((start[0] + direction[0] * t - outward[0] * depth,
                     start[1] + direction[1] * t - outward[1] * depth, zz))
    segments = 6
    points, faces, uvs = [], [], []
    for i, p in enumerate(path):
        for k in range(segments + 1):
            a = k * math.tau / segments
            n = (outward[0] * math.cos(a), outward[1] * math.cos(a), math.sin(a))
            points.append((p[0] + n[0] * ROPE_RADIUS, p[1] + n[1] * ROPE_RADIUS, p[2] + n[2] * ROPE_RADIUS))
    for i in range(steps):
        for k in range(segments):
            q = i * (segments + 1) + k
            faces.append((q, q + segments + 1, q + segments + 2, q + 1))
            u0, u1 = samples[i] / 40, samples[i + 1] / 40
            v0, v1 = k / segments, (k + 1) / segments
            uvs.append([region(ROPE_REGION, v0, u0), region(ROPE_REGION, v0, u1),
                        region(ROPE_REGION, v1, u1), region(ROPE_REGION, v1, u0)])
    module.add(points, faces, uvs, True)


def palisade_block(name, rng, joined, material):
    module = Module()
    for i in range(LOGS):
        for j in range(LOGS):
            log(module, rng, PITCH * (i + .5), PITCH * (j + .5))
    for side in range(4):
        if side in joined:
            continue
        for z in ROPE_HEIGHTS:
            rope(module, rng, side, joined, z)
    return module.object(name, material)


SHAPES = (('', ()), ('end_', (SOUTH,)), ('strip_', (EAST, WEST)), ('corner_', (SOUTH, WEST)),
          ('edge_', (EAST, SOUTH, WEST)), ('interior_', (NORTH, EAST, SOUTH, WEST)))

objects = []
for variant in range(4):
    material = atlas_material(np.random.default_rng(41 + variant), f'LogPalisadeWall{variant + 1:02d}_wood')
    for row, (shape, joined) in enumerate(SHAPES):
        rng = random.Random(6131 + variant * 197)
        name = f'palisade_wall_{shape}{variant + 1:02d}'
        obj = palisade_block(name, rng, joined, material)
        obj.location = (variant * 1.6, row * 1.6, 0)
        obj['placement'] = 'Origin at the cell\'s north-west corner, base at Z=0; North is -Y.'
        obj.asset_mark()
        obj.asset_data.description = (
            f'Log palisade wall, {(shape or "island_").rstrip("_")} module, version {variant + 1}.')
        for tag in ('Walls', 'Palisade', 'Logs', 'Wood', 'Sokoban'):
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

bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE / 'palisade_walls.blend'))
print('SAVED')
