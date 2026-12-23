"""Author the ground fence kit in Blender 5: log rail, rope and post,
wattle, iron railing and snow fences.

blender -b --factory-startup -P tools/make_ground_fences.py

Every fence is two kinds of piece, as the wooden wall fence is. A section
runs along X from one post's centre (X = -.5) to the next (X = .5); the
Maker stretches it along X to the distance between its two posts, which is
close to one tile. A post stands on its own, its origin at the centre of its
foot. Sections and posts are placed apart so that runs on neighbouring tiles
share the post where they meet: no run ever ends in a gap or a double post.
Y is the fence's depth and Z is up; the ground is Z = 0. Like the wooden
wall fence, every fence stands about a tile high: posts top out near .95
and the highest rail, rope or weave sits near .8.

Each fence has four versions of each piece, painted from one atlas (bark,
end grain, rope, withies, iron, paint or snow) embedded in every GLB. The
snow fence's snow is a material of its own over the same atlas, so the art
pass can give it a smooth surface.

Writes assets/custom/models/ground_fences/ and saves the editable source as
assets/custom/source/ground_fences.blend.
"""
from pathlib import Path
import math
import random
import bpy
import numpy as np
from mathutils import Vector

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'assets/custom/source'
MODELS = ROOT / 'assets/custom/models/ground_fences'
ATLAS = 1024
SPAN = 1.3          # the length along a piece that one atlas row of bark covers


# --- painting ---------------------------------------------------------------

def smooth_noise(rng, shape, sx, sy):
    """Noise with features about sx pixels long across columns and sy down
    rows, wrapping on both axes, normalised to unit deviation."""
    white = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    field = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-2 * math.pi ** 2 * ((fx * sx) ** 2 + (fy * sy) ** 2))))
    return field / max(field.std(), 1e-9)


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def tone(colour, amount):
    return np.asarray(colour)[None, None, :] * amount[..., None]


def bark(rng, shape, base, dark, light):
    """Bark with its grain along the rows: long fissures, ridges catching
    the light, and broad patches of a lighter weathered grey."""
    h, w = shape
    fissures = np.exp(-(smooth_noise(rng, shape, 90, 3) / .32) ** 2)
    ridges = smoothstep(.4, 1.6, smooth_noise(rng, shape, 60, 4))
    patches = smoothstep(-.2, 1.4, smooth_noise(rng, shape, 120, 40))
    grain = 1 + .06 * smooth_noise(rng, shape, 18, 1.5) + .05 * rng.standard_normal(shape)
    colour = tone(base, grain)
    colour = colour * (1 - patches[..., None] * .5) + tone(light, grain) * patches[..., None] * .5
    colour = colour * (1 - ridges[..., None] * .35) + tone(light, grain) * ridges[..., None] * .35
    return colour * (1 - fissures[..., None] * .6) + np.asarray(dark)[None, None, :] * fissures[..., None] * .6


def end_grain(rng, shape, pale, ring, rind):
    """A sawn end: growth rings round the middle and a rim of bark."""
    h, w = shape
    y, x = np.mgrid[0:h, 0:w]
    dx, dy = (x + .5) / w - .5, (y + .5) / h - .5
    radius = np.sqrt(dx ** 2 + dy ** 2) / .5
    wobble = .03 * smooth_noise(rng, shape, 30, 30)
    rings = .5 + .5 * np.cos((radius + wobble) * math.tau * 7.5)
    colour = tone(pale, 1 + .05 * rng.standard_normal(shape))
    colour = colour * (1 - rings[..., None] * .22) + np.asarray(ring)[None, None, :] * rings[..., None] * .22
    checks = np.exp(-(smooth_noise(rng, shape, 2, 40) / .12) ** 2) * smoothstep(.25, .8, radius) * .5
    colour = colour * (1 - checks[..., None]) + np.asarray(ring)[None, None, :] * checks[..., None]
    rim = smoothstep(.84, .9, radius)
    return colour * (1 - rim[..., None]) + np.asarray(rind)[None, None, :] * rim[..., None]


def rope(rng, shape, light, dark, strands=3, pitch=.05):
    """Laid rope: strands twisting round it, each a little furry. Columns
    run along the rope (SPAN units), rows once round it."""
    h, w = shape
    y, x = np.mgrid[0:h, 0:w]
    around = (y + .5) / h
    along = (x + .5) / w * SPAN
    phase = (around * strands + along / pitch) % 1
    strand = np.sin(phase * math.pi) ** .6
    fuzz = 1 + .1 * rng.standard_normal(shape) + .06 * smooth_noise(rng, shape, 6, 3)
    fibres = .5 + .5 * np.sin((around * strands * 9 + along / pitch * 9) * math.tau)
    shade = strand * (.85 + .15 * fibres)
    dirt = smoothstep(.3, 1.8, smooth_noise(rng, shape, 140, 30)) * .25
    colour = tone(dark, fuzz) * (1 - shade[..., None]) + tone(light, fuzz) * shade[..., None]
    return colour * (1 - dirt[..., None]) + tone(dark, fuzz) * .8 * dirt[..., None]


def withies(rng, shape, tones, rods=8):
    """A bundle of woven willow rods, seen round its flattened section: rods
    lying side by side, each its own tone, with buds and dark nodes."""
    h, w = shape
    y, x = np.mgrid[0:h, 0:w]
    around = (y + .5) / h
    rod = np.floor(around * rods).astype(int)
    across = (around * rods) % 1
    profile = np.sin(across * math.pi) ** .5
    picks = rng.integers(0, len(tones), size=(rods, 8))
    stretch = (x / w * 8).astype(int).clip(0, 7)
    base = np.asarray(tones)[picks[rod, stretch]]
    drift = 1 + .08 * smooth_noise(rng, shape, 160, 6)
    grain = 1 + .05 * smooth_noise(rng, shape, 30, 1.2) + .04 * rng.standard_normal(shape)
    colour = base * (drift * grain * (.72 + .28 * profile))[..., None]
    nodes = smoothstep(2.4, 2.9, smooth_noise(rng, shape, 5, 3)) * .5
    return colour * (1 - nodes[..., None])


# Colours are as painted, in sRGB: the game's blue-violet shade darkens
# them a long way, so the woods sit well above their real-world values.


def atlas_image(name, regions):
    """One image from (rect, colour array) pairs; a rect is (u0, u1, v0, v1)
    in UV space, row 0 of a colour array being its bottom."""
    pixels = np.ones((ATLAS, ATLAS, 4))
    for (u0, u1, v0, v1), colour in regions:
        pixels[int(v0 * ATLAS):int(v1 * ATLAS), int(u0 * ATLAS):int(u1 * ATLAS), :3] = colour
    image = bpy.data.images.new(name, ATLAS, ATLAS, alpha=False)
    image.pixels.foreach_set(np.clip(pixels, 0, 1).astype(np.float32).ravel())
    image.pack()
    return image


def region_shape(rect):
    u0, u1, v0, v1 = rect
    return int(v1 * ATLAS) - int(v0 * ATLAS), int(u1 * ATLAS) - int(u0 * ATLAS)


def material(name, image, roughness, metallic=0.0):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    bsdf = next(n for n in tree.nodes if n.type == 'BSDF_PRINCIPLED')
    bsdf.inputs['Roughness'].default_value = roughness
    bsdf.inputs['Metallic'].default_value = metallic
    texture = tree.nodes.new('ShaderNodeTexImage')
    texture.image = image
    texture.interpolation = 'Linear'
    tree.links.new(texture.outputs['Color'], bsdf.inputs['Base Color'])
    return material


# --- geometry ---------------------------------------------------------------

class Piece:
    """Faces gathered into one mesh, each corner with its own UV."""

    def __init__(self):
        self.points, self.faces, self.uvs, self.smooth, self.slots = [], [], [], [], []
        self.slot = 0       # the material the next faces take

    def face(self, indices, uvs, smooth=True):
        self.faces.append(tuple(indices))
        self.uvs.append(list(uvs))
        self.smooth.append(smooth)
        self.slots.append(self.slot)

    def tube(self, points, radii, sides, rect, offset=0.0, *, caps=(True, True), cap=None,
             flatten=1.0, roll=0.0, square=1.0, keep=None):
        """A rod through points, radius radii[i] at each, its faces mapped
        along the rect's columns and once round its rows. flatten squashes
        it across the vertical (1 keeps it round) and square below 1 boxes
        its section in; caps close its ends, mapped into the cap rect when
        given."""
        points = [Vector(p) for p in points]
        count = len(points)
        tangents = []
        for i in range(count):
            a, b = points[max(i - 1, 0)], points[min(i + 1, count - 1)]
            tangents.append((b - a).normalized())
        up = Vector((0, 0, 1))
        normal = up - up.dot(tangents[0]) * tangents[0]
        if normal.length < 1e-4:
            normal = Vector((1, 0, 0)) - tangents[0].x * tangents[0]
        normal.normalize()
        rings, lengths, travelled = [], [], 0.0
        for i, (p, t) in enumerate(zip(points, tangents)):
            if i:
                travelled += (p - points[i - 1]).length
                normal = (normal - normal.dot(t) * t).normalized()
            # Transport the frame and UV distance over the full path, even
            # where the intervening rings can be skipped. Endpoints stay put.
            if keep and 0 < i < count - 1 and not keep(i):
                continue
            binormal = t.cross(normal)
            radius = radii[i]
            ring = []
            for k in range(sides):
                a = k * math.tau / sides + roll
                c, s = math.cos(a), math.sin(a)
                c, s = math.copysign(abs(c) ** square, c), math.copysign(abs(s) ** square, s)
                ring.append(len(self.points))
                self.points.append(tuple(p + normal * (c * radius * flatten) + binormal * (s * radius)))
            rings.append(ring)
            lengths.append(travelled)
        u0, u1, v0, v1 = rect

        def uv(along, k):
            u = min(max((offset + along) / SPAN, .002), .998)
            return (u0 + (u1 - u0) * u, v0 + (v1 - v0) * (.002 + .996 * k / sides))

        for i in range(len(rings) - 1):
            for k in range(sides):
                n = k + 1
                self.face((rings[i][k], rings[i][n % sides], rings[i + 1][n % sides], rings[i + 1][k]),
                          (uv(lengths[i], k), uv(lengths[i], n), uv(lengths[i + 1], n), uv(lengths[i + 1], k)))
        cap = cap or rect
        cu0, cu1, cv0, cv1 = cap
        cx, cy, rx, ry = (cu0 + cu1) / 2, (cv0 + cv1) / 2, (cu1 - cu0) * .44, (cv1 - cv0) * .44

        def disc(k):
            a = k * math.tau / sides + roll
            return cx + rx * math.cos(a), cy + ry * math.sin(a)

        if caps[0]:
            ks = list(reversed(range(sides)))
            self.face([rings[0][k] for k in ks], [disc(k) for k in ks], smooth=False)
        if caps[-1]:
            ks = list(range(sides))
            self.face([rings[-1][k] for k in ks], [disc(k) for k in ks], smooth=False)

    def object(self, name, materials, collection):
        mesh = bpy.data.meshes.new(name + '_mesh')
        mesh.from_pydata(self.points, [], self.faces)
        # Only the materials a piece uses, so no GLB carries an empty slot.
        used = sorted(set(self.slots))
        for slot in used:
            mesh.materials.append(materials[slot])
        mesh.update()
        layer = mesh.uv_layers.new(name='UVMap')
        for polygon, uvs, smooth, slot in zip(mesh.polygons, self.uvs, self.smooth, self.slots):
            polygon.use_smooth = smooth
            polygon.material_index = used.index(slot)
            for loop_index, uv in zip(polygon.loop_indices, uvs):
                layer.data[loop_index].uv = uv
        obj = bpy.data.objects.new(name, mesh)
        collection.objects.link(obj)
        return obj


def stations(start, end, count, lift=lambda t: 0.0, sway=lambda t: 0.0):
    """count + 1 points from start to end, raised by lift(t) and pushed
    across the fence by sway(t)."""
    start, end = Vector(start), Vector(end)
    return [start.lerp(end, i / count) + Vector((0, sway(i / count), lift(i / count)))
            for i in range(count + 1)]


def post(piece, rng, height, radius, sides, rect, cap, *, top_slope=0.0, top_heading=0.0,
         dome=False, chamfer=.82, wobble=.004, offset=None):
    """A round upright from just under the ground to height, slightly
    crooked and tapering, its top sawn flat, aslant or rounded."""
    count = 8
    shift = [Vector((rng.uniform(-wobble, wobble), rng.uniform(-wobble, wobble), 0)) for _ in range(3)]

    def lean(t):
        a = (1 - t) * (1 - t) * shift[0] + 2 * t * (1 - t) * shift[1] + t * t * shift[2]
        return a

    points, radii = [], []
    for i in range(count + 1):
        t = i / count
        z = -.03 + (height - .03) * t
        points.append(Vector((0, 0, z)) + lean(t))
        radii.append(radius * (1.04 - .1 * t) * (1 + rng.uniform(-.03, .03)))
    top = points[-1]
    if dome:
        for step, (rise, shrink) in enumerate(((.35, .93), (.7, .74), (.9, .45))):
            points.append(top + Vector((0, 0, radius * rise * .8)))
            radii.append(radii[-1] * 0 + radius * shrink * .9)
    else:
        points.append(top + Vector((0, 0, .012)))
        radii.append(radii[-1] * chamfer)
    first = len(piece.points)
    piece.tube(points, radii, sides, rect, rng.uniform(0, SPAN - height - .2) if offset is None else offset,
               caps=(False, True), cap=cap)
    if top_slope:
        # Tilt the top rings into a slanting cut, highest at top_heading.
        direction = Vector((math.cos(top_heading), math.sin(top_heading), 0))
        rings = len(points)
        for index in range(first + (rings - 2) * sides, first + rings * sides):
            p = Vector(piece.points[index])
            centre = points[(index - first) // sides]
            p.z += math.tan(top_slope) * (p - centre).dot(direction)
            piece.points[index] = tuple(p)


# --- log rail -----------------------------------------------------------------

LOG = {'post_bark': (0, 1, 0, .38), 'rail_bark': (0, 1, .38, .76), 'end': (0, .24, .76, 1),
       'end_rail': (.24, .48, .76, 1)}


def log_rail_material():
    rng = np.random.default_rng(812)
    regions = [
        (LOG['post_bark'], bark(rng, region_shape(LOG['post_bark']), (.53, .40, .28), (.27, .19, .13), (.70, .62, .51))),
        (LOG['rail_bark'], bark(rng, region_shape(LOG['rail_bark']), (.60, .46, .31), (.31, .22, .15), (.76, .67, .54))),
        (LOG['end'], end_grain(rng, region_shape(LOG['end']), (.88, .75, .56), (.66, .51, .34), (.40, .29, .19))),
        (LOG['end_rail'], end_grain(rng, region_shape(LOG['end_rail']), (.90, .78, .59), (.68, .53, .36), (.44, .32, .21))),
        ((.48, 1, .76, 1), np.full(region_shape((.48, 1, .76, 1)) + (3,), (.53, .40, .28))),
    ]
    return [material('Ground fence log rail | bark and end grain', atlas_image('log_rail_atlas', regions), .82)]


LOG_POST_HEIGHT = (.95, .92, .97, .94)


def log_rail_post(variant):
    rng = random.Random(3307 + variant * 61)
    piece = Piece()
    post(piece, rng, LOG_POST_HEIGHT[variant], .088, 12, LOG['post_bark'], LOG['end'],
         top_slope=(0, .2, .12, -.16)[variant], top_heading=rng.uniform(0, math.tau), wobble=.005)
    return piece


def log(piece, rng, start, end, radius, *, bow=0.0, sway=0.0, sides=9, caps=(False, False)):
    """A rough rail log: tapering one way or the other, bowed a little."""
    taper = rng.choice((-1, 1)) * rng.uniform(.06, .14)
    bumps = [rng.uniform(-.06, .06) for _ in range(5)]
    count = 14
    points = stations(start, end, count, lambda t: bow * 4 * t * (1 - t),
                      lambda t: sway * math.sin(math.pi * t))
    radii = [radius * (1 + taper * (t - .5) + bumps[int(t * 4.999)]) for t in (i / count for i in range(count + 1))]
    piece.tube(points, radii, sides, LOG['rail_bark'], rng.uniform(0, SPAN - (Vector(end) - Vector(start)).length - .02),
               caps=caps, cap=LOG['end_rail'], roll=rng.uniform(0, math.tau))


def log_rail_section(variant):
    rng = random.Random(5521 + variant * 89)
    piece = Piece()
    if variant == 0:
        log(piece, rng, (-.5, 0, .38), (.5, 0, .38), .062, bow=-.006)
        log(piece, rng, (-.5, 0, .76), (.5, 0, .76), .06, bow=-.008)
    elif variant == 1:
        # Crooked: the rails bow and dip, one end a little higher.
        log(piece, rng, (-.5, 0, .36), (.5, 0, .41), .063, bow=.02, sway=.012)
        log(piece, rng, (-.5, 0, .78), (.5, 0, .72), .061, bow=-.024, sway=-.01)
    elif variant == 2:
        # Three thinner poles.
        for z, r in ((.26, .05), (.52, .049), (.78, .048)):
            log(piece, rng, (-.5, 0, z), (.5, 0, z + rng.uniform(-.012, .012)), r, bow=rng.uniform(-.012, .004))
    else:
        # The top rail has slipped out of one post and rests on the ground.
        log(piece, rng, (-.5, 0, .38), (.5, 0, .38), .062, bow=-.006)
        log(piece, rng, (-.5, 0, .76), (.36, .08, .06), .06, bow=.04, caps=(False, True))
    return piece


# --- rope and post ------------------------------------------------------------

ROPE = {'post_wood': (0, 1, 0, .4), 'rope': (0, 1, .4, .7), 'end': (0, .24, .7, 1)}
ROPE_HEIGHT = .8
ROPE_RADIUS = .028


def rope_material():
    rng = np.random.default_rng(1729)
    regions = [
        (ROPE['post_wood'], bark(rng, region_shape(ROPE['post_wood']), (.66, .60, .51), (.38, .33, .27), (.82, .79, .73))),
        (ROPE['rope'], rope(rng, region_shape(ROPE['rope']), (.94, .82, .60), (.62, .49, .31))),
        (ROPE['end'], end_grain(rng, region_shape(ROPE['end']), (.84, .79, .70), (.64, .58, .49), (.48, .43, .36))),
        ((.24, 1, .7, 1), np.full(region_shape((.24, 1, .7, 1)) + (3,), (.66, .60, .51))),
    ]
    return [material('Ground fence rope and post | timber and hemp', atlas_image('rope_atlas', regions), .86)]


ROPE_POST_HEIGHT = (.95, .92, .97, .94)


def lashing(piece, rng, height, radius, turns=2):
    """Turns of rope wrapped round a post just above where the rope runs."""
    for turn in range(turns):
        z = height + .012 + turn * .046
        tilt = rng.uniform(-.012, .012)
        count = 14
        points = []
        for i in range(count):
            a = i * math.tau / count
            points.append((math.cos(a) * radius, math.sin(a) * radius, z + tilt * math.cos(a)))
        points.append(points[0])
        points.append(points[1])
        piece.tube(points, [.024] * len(points), 7, ROPE['rope'], rng.uniform(0, .6), caps=(False, False))


def rope_post(variant):
    rng = random.Random(7013 + variant * 37)
    piece = Piece()
    radius = .072
    post(piece, rng, ROPE_POST_HEIGHT[variant], radius, 12, ROPE['post_wood'], ROPE['end'],
         dome=variant in (0, 2), top_slope=(0, .14, 0, 0)[variant], top_heading=rng.uniform(0, math.tau))
    lashing(piece, rng, ROPE_HEIGHT, radius * .99 + .021)
    return piece


def hanging_rope(piece, rng, height, sag, *, knot=False):
    count = 26
    points = stations((-.5, 0, height), (.5, 0, height), count, lambda t: -sag * 4 * t * (1 - t))
    radii = [ROPE_RADIUS] * (count + 1)
    if knot:
        middle = count // 2
        for offset, grow in ((-1, 1.45), (0, 1.9), (1, 1.45)):
            radii[middle + offset] = ROPE_RADIUS * grow
    piece.tube(points, radii, 8, ROPE['rope'], rng.uniform(0, .2), caps=(False, False),
               roll=rng.uniform(0, math.tau))


def rope_section(variant):
    rng = random.Random(9091 + variant * 53)
    piece = Piece()
    if variant == 0:
        hanging_rope(piece, rng, ROPE_HEIGHT, .1)
    elif variant == 1:
        hanging_rope(piece, rng, ROPE_HEIGHT, .16)
    elif variant == 2:
        hanging_rope(piece, rng, ROPE_HEIGHT, .08)
        hanging_rope(piece, rng, .42, .07)
    else:
        hanging_rope(piece, rng, ROPE_HEIGHT, .12, knot=True)
    return piece


# --- wattle -------------------------------------------------------------------

WATTLE = {'stake': (0, 1, 0, .3), 'withy_a': (0, 1, .3, .55), 'withy_b': (0, 1, .55, .8),
          'end': (0, .24, .8, 1)}
WATTLE_STAKES = 5           # gaps between upright stakes in one section
WATTLE_ROWS = (.06, .78)    # the weave's lowest and highest bundle
WATTLE_PITCH = .072         # bundle to bundle
STAKE_RADIUS = .026
BUNDLE = (.041, .014)       # a bundle's half height and half depth: rows pack tight


def wattle_material():
    rng = np.random.default_rng(2711)
    willow = [(.80, .66, .45), (.72, .58, .38), (.86, .73, .52), (.68, .59, .42), (.77, .63, .45)]
    grey = [(.74, .69, .58), (.66, .60, .49), (.80, .74, .62), (.70, .62, .48), (.77, .64, .45)]
    regions = [
        (WATTLE['stake'], bark(rng, region_shape(WATTLE['stake']), (.54, .42, .29), (.29, .21, .14), (.70, .62, .51))),
        (WATTLE['withy_a'], withies(rng, region_shape(WATTLE['withy_a']), willow)),
        (WATTLE['withy_b'], withies(rng, region_shape(WATTLE['withy_b']), grey)),
        (WATTLE['end'], end_grain(rng, region_shape(WATTLE['end']), (.90, .79, .60), (.68, .55, .38), (.42, .31, .21))),
        ((.24, 1, .8, 1), np.full(region_shape((.24, 1, .8, 1)) + (3,), (.54, .42, .29))),
    ]
    return [material('Ground fence wattle | willow weave and stakes', atlas_image('wattle_atlas', regions), .88)]


WATTLE_POST_HEIGHT = (.95, .93, .97, .94)


def wattle_post(variant):
    rng = random.Random(4441 + variant * 71)
    piece = Piece()
    post(piece, rng, WATTLE_POST_HEIGHT[variant], .052, 10, WATTLE['stake'], WATTLE['end'],
         top_slope=(.55, .4, .6, .5)[variant], top_heading=rng.uniform(0, math.tau), wobble=.004)
    return piece


def weave(piece, rng, row, z, start=-.5, end=.5, *, bulge=0.0, wander=.0, rect=None):
    """One bundle of withies along the section, passing in front of and
    behind the stakes in turn, the next row the other way round."""
    gap = 1 / WATTLE_STAKES
    reach = STAKE_RADIUS + BUNDLE[1] + .002
    per_gap = 7
    count = max(2, int(round((end - start) / gap * per_gap)))
    wiggle = [rng.uniform(-1, 1) for _ in range(4)]

    def lift(t):
        x = start + (end - start) * t
        return wander * (wiggle[0] * math.sin(x * 3.1 + wiggle[1] * 3) + wiggle[2] * math.sin(x * 7.3))

    def sway(t):
        x = start + (end - start) * t
        return (reach * math.cos(math.pi * ((x + .5) / gap + row))
                + bulge * math.cos(math.pi * x))

    points = stations((start, 0, z), (end, 0, z), count, lift, sway)
    rect = rect or (WATTLE['withy_a'] if rng.random() < .62 else WATTLE['withy_b'])
    caps = (start > -.5 + 1e-6, end < .5 - 1e-6)
    # Preserve the eight-sided profile at every stake, at the broken
    # tips and at the post joins. Alternate two and three spans per bend.
    def retain(i):
        span, step = divmod(i, per_gap)
        return step in ((0, 3) if span % 2 else (0, 2, 5))

    piece.tube(points, [BUNDLE[1]] * len(points), 8, rect, rng.uniform(0, SPAN - (end - start) - .02),
               caps=caps, cap=WATTLE['end'], flatten=BUNDLE[0] / BUNDLE[1], square=.45, keep=retain)


def stake(piece, rng, x, height):
    points = [(x + rng.uniform(-.002, .002), rng.uniform(-.002, .002), z) for z in (-.03, height * .5, height)]
    points.append((points[-1][0], points[-1][1], height + .006))
    radii = [STAKE_RADIUS * 1.05, STAKE_RADIUS, STAKE_RADIUS * .95, STAKE_RADIUS * .8]
    first = len(piece.points)
    piece.tube(points, radii, 7, WATTLE['stake'], rng.uniform(0, .6), caps=(False, True), cap=WATTLE['end'])
    heading = rng.uniform(0, math.tau)
    for index in range(first + 2 * 7, first + 4 * 7):
        p = Vector(piece.points[index])
        p.z += math.tan(.5) * ((p.x - x) * math.cos(heading) + p.y * math.sin(heading))
        piece.points[index] = tuple(p)


def wattle_section(variant):
    rng = random.Random(6007 + variant * 43)
    piece = Piece()
    rows = int(round((WATTLE_ROWS[1] - WATTLE_ROWS[0]) / WATTLE_PITCH)) + 1
    for k in range(1, WATTLE_STAKES):
        stake(piece, rng, -.5 + k / WATTLE_STAKES, rng.uniform(.85, .9))
    for row in range(rows):
        z = WATTLE_ROWS[0] + row * WATTLE_PITCH
        if variant == 0:
            weave(piece, rng, row, z + rng.uniform(-.002, .002), wander=.002)
        elif variant == 1:
            # Pushed out of true: the weave bellies out and wanders.
            weave(piece, rng, row, z + rng.uniform(-.006, .006), bulge=.022, wander=.007)
        elif variant == 2:
            # Mixed willow, every third bundle the grey one.
            weave(piece, rng, row, z + rng.uniform(-.003, .003), wander=.004,
                  rect=WATTLE['withy_b'] if row % 3 == 1 else WATTLE['withy_a'])
        else:
            # The top of the weave has broken away along part of its length.
            if row >= rows - 3:
                broken = rng.uniform(-.15, .05) - (row - rows + 3) * .14
                weave(piece, rng, row, z, start=-.5, end=broken, wander=.004)
            else:
                weave(piece, rng, row, z + rng.uniform(-.003, .003), wander=.004)
    return piece


# --- iron railing -------------------------------------------------------------

IRON = {'iron': (0, 1, 0, .4), 'rusty': (0, 1, .4, .8), 'end': (0, .24, .8, 1)}
SQUARE = math.pi / 4        # the roll that turns a four-sided rod's flats square


def iron(rng, shape, base, edge, rust, amount):
    """Painted wrought iron round a square bar: the paint worn pale along
    its four arrises, rust blooming through in spots and running down."""
    h, w = shape
    y = (np.arange(h)[:, None] + .5) / h
    arris = np.exp(-(((y * 4) - np.round(y * 4)) / .09) ** 2) * np.ones((1, w))
    colour = tone(base, 1 + .07 * smooth_noise(rng, shape, 50, 12) + .03 * rng.standard_normal(shape))
    colour = colour * (1 - arris[..., None] * .45) + np.asarray(edge)[None, None, :] * arris[..., None] * .45
    spots = smoothstep(1.3 - amount, 2.3 - amount, smooth_noise(rng, shape, 14, 8))
    runs = smoothstep(1.4 - amount, 2.4 - amount, smooth_noise(rng, shape, 40, 3)) * .7
    rusted = np.clip(spots + runs, 0, 1) * min(1, .35 + amount)
    rust_tone = tone(rust, 1 + .15 * rng.standard_normal(shape))
    return colour * (1 - rusted[..., None]) + rust_tone * rusted[..., None]


def iron_material():
    rng = np.random.default_rng(4096)
    regions = [
        (IRON['iron'], iron(rng, region_shape(IRON['iron']), (.30, .31, .35), (.54, .55, .59), (.56, .33, .17), 0)),
        (IRON['rusty'], iron(rng, region_shape(IRON['rusty']), (.32, .31, .32), (.55, .52, .49), (.60, .35, .18), .8)),
        (IRON['end'], np.full(region_shape(IRON['end']) + (3,), (.42, .43, .46))),
        ((.24, 1, .8, 1), np.full(region_shape((.24, 1, .8, 1)) + (3,), (.30, .31, .35))),
    ]
    # Painted iron: a paint surface, not bare metal.
    return [material('Ground fence iron railing | painted wrought iron', atlas_image('iron_atlas', regions), .45)]


IRON_RAILS = (.14, .72)
IRON_BAR = .012             # half the side of a square bar
IRON_BARS = 6               # bars in one section


def square_rod(piece, points, half, rect, *, offset=0.0, caps=(False, False), flatten=1.0):
    """A rod of square section, half its side across."""
    piece.tube(points, [half / math.cos(SQUARE)] * len(points), 4, rect, offset, caps=caps,
               cap=IRON['end'], roll=SQUARE, flatten=flatten)


def spear(piece, x, z, rect, scale=1.0):
    """A spearhead on top of a bar ending at height z."""
    heights = (0, .02, .048, .088)
    radii = (IRON_BAR, .027, .019, .001)
    piece.tube([(x, 0, z + h * scale) for h in heights], [r / math.cos(SQUARE) * scale ** .5 for r in radii],
               4, rect, .5, caps=(False, False), roll=SQUARE)


def iron_section(variant):
    rng = random.Random(8123 + variant * 29)
    piece = Piece()
    rect = IRON['rusty'] if variant == 3 else IRON['iron']
    for z in IRON_RAILS:
        square_rod(piece, [(-.5, 0, z), (.5, 0, z)], .013, rect, offset=rng.uniform(0, .2), flatten=1.5)
    count = 9 if variant == 2 else IRON_BARS
    missing = 4 if variant == 3 else None
    for k in range(1, count + 1):
        x = -.5 + k / (count + 1)
        if k == missing:
            continue
        top = .82 if variant != 2 or k % 2 else .74
        if variant == 3 and k == 2:
            # Knocked out of true: bowed out between the rails.
            points = stations((x, 0, -.02), (x, 0, top), 8, sway=lambda t: .055 * math.sin(math.pi * min(1, max(0, (t - .15) / .7))))
        else:
            points = [(x, 0, -.02), (x, 0, top)]
        square_rod(piece, points, IRON_BAR, rect, offset=rng.uniform(0, .3))
        spear(piece, points[-1][0], top, rect, .8 if variant == 2 and k % 2 == 0 else 1.0)
    if variant == 1:
        # A band of rings between a second rail and the top rail.
        square_rod(piece, [(-.5, 0, .58), (.5, 0, .58)], .011, rect, offset=.3, flatten=1.4)
        for k in range(count + 1):
            cx = -.5 + (k + .5) / (count + 1)
            ring = [(cx + .046 * math.cos(a), 0, .65 + .046 * math.sin(a))
                    for a in (i * math.tau / 16 for i in range(18))]
            piece.tube(ring, [.0075] * len(ring), 6, rect, rng.uniform(0, .6), caps=(False, False))
    return piece


IRON_POST_HALF = .038


def iron_post(variant):
    rng = random.Random(2203 + variant * 13)
    piece = Piece()
    rect = IRON['rusty'] if variant == 3 else IRON['iron']
    # A square column on a broader foot, a collar and a cap under its finial.
    square_rod(piece, [(0, 0, -.03), (0, 0, .07)], IRON_POST_HALF * 1.4, rect, caps=(False, True))
    square_rod(piece, [(0, 0, .07), (0, 0, .85)], IRON_POST_HALF, rect, offset=.2)
    square_rod(piece, [(0, 0, .85), (0, 0, .875)], IRON_POST_HALF * 1.3, rect, caps=(True, True))
    piece.tube([(0, 0, .875), (0, 0, .89)], [IRON_POST_HALF * 1.3 / math.cos(SQUARE), .016], 4, rect,
               caps=(False, True), cap=IRON['end'], roll=SQUARE)
    if variant == 1:
        spear(piece, 0, .89, rect, 1.1)
    else:
        # A ball finial on a short neck.
        radius = .034 if variant != 2 else .038
        centre = .89 + .014 + radius
        points, radii = [(0, 0, .89)], [.01]
        for i in range(1, 10):
            a = math.pi * i / 10
            points.append((0, 0, centre - radius * math.cos(a)))
            radii.append(max(.002, radius * math.sin(a)))
        points.append((0, 0, centre + radius))
        radii.append(.0008)
        piece.tube(points, radii, 10, rect, .4, caps=(False, False))
    return piece


# --- snow fence ---------------------------------------------------------------

SNOWF = {'paint': (0, 1, 0, .3), 'post': (0, 1, .3, .5), 'wire': (0, 1, .5, .6), 'snow': (0, 1, .6, .85),
         'end': (0, .24, .85, 1), 'paint_end': (.24, .48, .85, 1)}
WOOD, SNOW = 0, 1           # the snow fence's two material slots


def paint(rng, shape, colour, wood):
    """Weathered red paint on a lath, worn through to grey wood in streaks
    along its length and at its edges."""
    h, w = shape
    y = (np.arange(h)[:, None] + .5) / h
    arris = np.exp(-(((y * 4) - np.round(y * 4)) / .1) ** 2) * np.ones((1, w))
    grain = 1 + .05 * smooth_noise(rng, shape, 50, 2) + .04 * rng.standard_normal(shape)
    worn = np.clip(smoothstep(.7, 1.9, smooth_noise(rng, shape, 70, 5)) + arris * .5, 0, 1)
    return tone(colour, grain) * (1 - worn[..., None]) + tone(wood, grain) * worn[..., None]


def snow(rng, shape, white, shade):
    soft = smooth_noise(rng, shape, 50, 30)
    sparkle = smoothstep(2.6, 3.1, rng.standard_normal(shape)) * .3
    colour = tone(white, 1 + .015 * rng.standard_normal(shape))
    hollow = smoothstep(.2, 1.6, -soft)[..., None] * .5
    colour = colour * (1 - hollow) + np.asarray(shade)[None, None, :] * hollow
    return colour * (1 - sparkle[..., None]) + sparkle[..., None]


def snow_fence_material():
    rng = np.random.default_rng(5150)
    regions = [
        (SNOWF["paint"], paint(rng, region_shape(SNOWF["paint"]), (.84, .38, .24), (.72, .64, .55))),
        (SNOWF['post'], bark(rng, region_shape(SNOWF['post']), (.60, .51, .41), (.33, .27, .21), (.76, .71, .64))),
        (SNOWF['wire'], iron(rng, region_shape(SNOWF['wire']), (.46, .47, .49), (.62, .63, .65), (.52, .32, .18), .3)),
        (SNOWF['snow'], snow(rng, region_shape(SNOWF['snow']), (.96, .97, 1.0), (.84, .88, .95))),
        (SNOWF['end'], end_grain(rng, region_shape(SNOWF['end']), (.84, .76, .62), (.64, .55, .42), (.42, .35, .27))),
        (SNOWF['paint_end'], np.full(region_shape(SNOWF['paint_end']) + (3,), (.74, .64, .52))),
        ((.48, 1, .85, 1), np.full(region_shape((.48, 1, .85, 1)) + (3,), (.60, .51, .41))),
    ]
    image = atlas_image('snow_fence_atlas', regions)
    return [material('Ground fence snow fence | painted laths, posts and wire', image, .8),
            material('Ground fence snow fence | snow', image, .7)]


SLATS = 8
SLAT_HALF = (.034, .009)    # a lath's half width and half thickness
SNOW_WIRES = (.13, .49, .83)


def lath(piece, rng, x, top, lean):
    radius = SLAT_HALF[1] / math.cos(SQUARE)
    piece.tube([(x, 0, .03), (x + lean[0], lean[1], top)], [radius, radius], 4, SNOWF['paint'],
               rng.uniform(0, .3), caps=(False, True), cap=SNOWF['paint_end'], roll=SQUARE,
               flatten=SLAT_HALF[0] / SLAT_HALF[1])


def twisted_wire(piece, rng, z, xs, *, compact=False):
    """Two wires twisted round each other between the laths, one in front of
    and one behind each lath, gripping it."""
    pitch = xs[1] - xs[0]
    reach = SLAT_HALF[1] + .006
    count = 4 * int(round(1 / pitch))
    for phase in (0, math.pi):
        def at(t):
            x = -.5 + t
            angle = math.pi * (x - xs[0]) / pitch + phase
            return (x, reach * math.cos(angle), z + reach * math.sin(angle))
        points = [at(i / count) for i in range(count + 1)]
        # Thin just the spans between laths. Keep the grip and the wire's
        # five-sided profile at every crossing with a board.
        def retain(i):
            slot = (-.5 + i / count - xs[0]) / pitch
            return abs(slot - round(slot)) < .37

        piece.tube(points, [.005] * len(points), 5, SNOWF['wire'], rng.uniform(0, .2),
                   caps=(False, False), keep=retain if compact else None)


def snow_ridge(piece, rng, z, radius, depth_flatten, *, sway=0.0, sides=10, compact=False):
    """A lumpy roll of snow along the section, the same size at both ends
    so it runs on into the next section's."""
    count = 30
    bumps = [rng.uniform(-1, 1) for _ in range(6)]

    def size(t):
        return radius * (1 + .3 * math.sin(math.pi * t) * (bumps[0] * math.sin(t * 9 + bumps[1] * 3)
                                                            + .6 * bumps[2] * math.sin(t * 17 + bumps[3] * 3)))

    points = stations((-.5, sway, z), (.5, sway, z), count)
    radii = [size(i / count) for i in range(count + 1)]

    def retain(i):
        # The broad profile needs every other ring, plus the original
        # crests and troughs to keep the silhouette at full size.
        return i % 2 == 0 or (radii[i] - radii[i-1]) * (radii[i+1] - radii[i]) <= 0

    piece.slot = SNOW
    piece.tube(points, radii, sides, SNOWF['snow'], rng.uniform(0, .2),
               caps=(False, False), flatten=depth_flatten, square=.8,
               keep=retain if compact else None)
    piece.slot = WOOD


def snow_fence_section(variant):
    rng = random.Random(3391 + variant * 47)
    piece = Piece()
    xs = [-.42 + k * .84 / (SLATS - 1) for k in range(SLATS)]
    missing = {3} if variant == 3 else set()
    tops = []
    for k, x in enumerate(xs):
        top = .88 + rng.uniform(-.015, .015)
        tops.append(top)
        if k in missing:
            continue
        lath(piece, rng, x, top, (rng.uniform(-.006, .006), rng.uniform(-.005, .005)))
    if variant == 3:
        # A broken lath hangs from the bottom wire.
        lath(piece, rng, xs[3] + .025, .5, (.08, .02))
    compact = variant in (2, 3)
    for z in SNOW_WIRES:
        twisted_wire(piece, rng, z, xs, compact=compact)
    if variant in (1, 3):
        snow_ridge(piece, rng, max(tops) + .006, .03, .75, compact=compact)
    if variant in (2, 3):
        snow_ridge(piece, rng, .015, .13, .45, sway=.03, sides=12, compact=compact)
    return piece


def snow_fence_post(variant):
    rng = random.Random(6619 + variant * 19)
    piece = Piece()
    height = (.95, .93, .97, .94)[variant]
    post(piece, rng, height, .062, 12, SNOWF['post'], SNOWF['end'], wobble=.004)
    if variant in (1, 3):
        # A cap of snow on the post's top.
        top = height + .012
        piece.slot = SNOW
        piece.tube([(0, 0, top - .006), (0, 0, top + .014), (0, 0, top + .03), (0, 0, top + .04)],
                   [.062, .062, .048, .016], 12, SNOWF['snow'], .3, caps=(False, True), cap=SNOWF['snow'])
        piece.slot = WOOD
    return piece


# --- build --------------------------------------------------------------------

FENCES = (
    ('log_rail', 'Log rail fence', log_rail_material, log_rail_section, log_rail_post),
    ('rope', 'Rope and post fence', rope_material, rope_section, rope_post),
    ('wattle', 'Wattle fence', wattle_material, wattle_section, wattle_post),
    ('iron_railing', 'Iron railing', iron_material, iron_section, iron_post),
    ('snow_fence', 'Snow fence', snow_fence_material, snow_fence_section, snow_fence_post),
)


def export(obj):
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    offset = obj.location.copy()
    obj.location = (0, 0, 0)
    bpy.ops.export_scene.gltf(filepath=str(MODELS / (obj.name + '.glb')), export_format='GLB',
                              use_selection=True, use_active_scene=True, export_animations=False,
                              export_normals=True, export_texcoords=True, export_yup=True,
                              export_materials='EXPORT')
    obj.location = offset
    obj.data.calc_loop_triangles()
    print('EXPORTED', obj.name, len(obj.data.loop_triangles), 'triangles')


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    MODELS.mkdir(parents=True, exist_ok=True)
    collection = bpy.data.collections.new('Ground fence assets | 40 meshes')
    bpy.context.scene.collection.children.link(collection)
    for row, (stem, title, make_material, make_section, make_post) in enumerate(FENCES):
        fence_material = make_material()
        for variant in range(4):
            for column, (part, make) in enumerate((('section', make_section), ('post', make_post))):
                obj = make(variant).object(f'{stem}_{part}_{variant + 1:02d}', fence_material, collection)
                obj.location = (variant * 1.4 + column * .8, row * 1.5, 0)
                obj['placement'] = ('Section: X spans post centre to post centre, -.5..5, stretched by '
                                    'placement. Post: origin at the centre of its foot. Z = 0 is the ground.')
                obj.asset_mark()
                obj.asset_data.description = f'{title}, {part}, version {variant + 1}.'
                for tag in ('Fences', 'Tile decorations', 'Sokoban'):
                    obj.asset_data.tags.new(tag)
                export(obj)
    bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE / 'ground_fences.blend'))
    print('SAVED')


if __name__ == '__main__':
    main()
