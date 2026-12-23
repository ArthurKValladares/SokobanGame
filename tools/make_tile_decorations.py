"""Author and export the tile decoration kit in Blender 5.

Run in Blender's scripting workspace, or blender --background --python this.py.
Preserves existing scenes; creates TileDecorations with editable mesh islands.
Only the selected asset mesh is exported, with catalog spacing removed.
"""
from pathlib import Path
import json
import math
import random
import struct
import bpy
import bmesh
from mathutils import Matrix, Vector, Quaternion

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'assets/custom/source'
KIT = SOURCE / 'tile_decorations'
MODELS = ROOT / 'assets/custom/models/tile_decorations'
PREVIEWS = KIT / 'previews'
for directory in (KIT, MODELS, PREVIEWS):
    directory.mkdir(parents=True, exist_ok=True)

CONFIGS = [('edge', 1, (0,), '1 EDGE'),
           ('corner', 3, (0, 1), '2 ADJACENT'),
           ('strip', 5, (0, 2), '2 OPPOSITE'),
           ('end', 11, (0, 1, 3), '3 EDGES')]
SCENE_NAME = 'TileDecorations'
if bpy.data.scenes.get(SCENE_NAME):
    raise RuntimeError('TileDecorations already exists. Rename it before regenerating the kit.')
scene = bpy.data.scenes.new(SCENE_NAME)
bpy.context.window.scene = scene
scene.unit_settings.system = 'METRIC'
scene.unit_settings.scale_length = 1
assets_collection = bpy.data.collections.new('Decoration assets | 64 meshes')
display_collection = bpy.data.collections.new('Presentation | do not export')
scene.collection.children.link(assets_collection)
scene.collection.children.link(display_collection)


def solid_material(name, color, roughness=.88):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    node = next(n for n in mat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
    node.inputs['Base Color'].default_value = (*color, 1)
    node.inputs['Roughness'].default_value = roughness
    mat.diffuse_color = (*color, 1)
    return mat


PALETTES = {
    # Eight ramps a style. A ramp runs from the colour at a root, a skirt or
    # an underside to the colour at a tip or a crown: a face picks its ramp,
    # and each of its corners picks how far along the ramp it sits. A style
    # keeps to a few close ramps, so that it reads as one colour: grey
    # stones, light green grass, bright green moss with paler flecks.
    'pebbles': [((.34,.33,.30), (.60,.59,.54)), ((.40,.39,.36), (.68,.67,.62)),
                ((.29,.29,.27), (.52,.52,.48)), ((.37,.35,.31), (.64,.62,.55)),
                ((.34,.33,.30), (.60,.59,.54)), ((.40,.39,.36), (.68,.67,.62)),
                ((.29,.29,.27), (.52,.52,.48)), ((.37,.35,.31), (.64,.62,.55))],
    'grass': [((.36,.58,.12), (.66,.86,.26)), ((.41,.62,.12), (.73,.90,.30)),
              ((.31,.53,.12), (.58,.81,.22)), ((.36,.58,.12), (.66,.86,.26)),
              ((.41,.62,.12), (.73,.90,.30)), ((.31,.53,.12), (.58,.81,.22)),
              ((.36,.58,.12), (.66,.86,.26)), ((.41,.62,.12), (.73,.90,.30))],
    'moss': [((.22,.44,.08), (.40,.65,.13)), ((.25,.47,.08), (.45,.69,.14)),
             ((.19,.40,.08), (.36,.60,.12)), ((.48,.66,.19), (.70,.81,.35)),
             ((.22,.44,.08), (.40,.65,.13)), ((.25,.47,.08), (.45,.69,.14)),
             ((.19,.40,.08), (.36,.60,.12)), ((.48,.66,.19), (.70,.81,.35))],
    # Fresh broad leaves, close to the meadow palette with a soft lime ridge.
    'leaves': [((.30,.51,.085), (.59,.78,.18)), ((.34,.55,.09), (.65,.82,.21)),
               ((.27,.47,.07), (.53,.73,.15)), ((.30,.51,.085), (.59,.78,.18)),
               ((.34,.55,.09), (.65,.82,.21)), ((.27,.47,.07), (.53,.73,.15)),
               ((.30,.51,.085), (.59,.78,.18)), ((.34,.55,.09), (.65,.82,.21))],
    # Wildflowers: three stem and leaf greens, then white, yellow, violet and
    # pink petals and a golden centre. A flower's head keeps to one column.
    'flowers': [((.20,.38,.08), (.40,.62,.16)), ((.24,.42,.09), (.46,.68,.18)),
                ((.18,.34,.07), (.36,.56,.14)), ((.74,.74,.68), (.98,.97,.92)),
                ((.86,.58,.04), (1.0,.84,.20)), ((.36,.20,.62), (.64,.46,.88)),
                ((.74,.28,.44), (.98,.60,.74)), ((.78,.46,.04), (.98,.72,.12))],
    # Reeds and cattails: three reed greens, cattail brown, a dry straw
    # blade, and the cattail's paler spike.
    'reeds': [((.28,.42,.14), (.60,.76,.38)), ((.32,.46,.15), (.66,.80,.42)),
              ((.25,.38,.12), (.54,.70,.32)), ((.34,.18,.07), (.66,.40,.18)),
              ((.52,.48,.28), (.80,.74,.48)), ((.46,.40,.26), (.66,.60,.40)),
              ((.28,.42,.14), (.60,.76,.38)), ((.32,.46,.15), (.66,.80,.42))],
    # Trimmed box hedge: three deep greens and a sunlit fleck.
    'hedge': [((.05,.15,.035), (.14,.30,.07)), ((.06,.17,.04), (.16,.33,.08)),
              ((.04,.13,.03), (.12,.27,.06)), ((.10,.24,.05), (.24,.42,.11)),
              ((.05,.15,.035), (.14,.30,.07)), ((.06,.17,.04), (.16,.33,.08)),
              ((.04,.13,.03), (.12,.27,.06)), ((.10,.24,.05), (.24,.42,.11))],
    # Dry-stone wall: warm greys and beiges of field stone, a lichened stone
    # and a dark one, each from its shadowed underside to its sunlit top.
    'drystone': [((.42,.40,.35), (.86,.82,.73)), ((.46,.42,.35), (.90,.85,.74)),
                 ((.38,.37,.34), (.78,.76,.71)), ((.48,.43,.34), (.93,.86,.71)),
                 ((.41,.40,.36), (.83,.81,.74)), ((.44,.42,.38), (.88,.85,.79)),
                 ((.42,.44,.31), (.80,.82,.58)), ((.30,.29,.26), (.62,.60,.55))],
    # Snow: cool blue in the hollows to bright white on the crests.
    'snowdrift': [((.62,.70,.86), (1.0,1.0,1.0)), ((.60,.68,.85), (.98,.99,1.0)),
                  ((.64,.71,.86), (1.0,1.0,.99))] + [((.62,.70,.86), (1.0,1.0,1.0))] * 5,
    'snowcap': [((.80,.85,.93), (1.0,1.0,1.0)), ((.78,.83,.92), (.98,.99,1.0)),
                ((.82,.86,.93), (1.0,1.0,.99))] + [((.80,.85,.93), (1.0,1.0,1.0))] * 5,
    # Sand banked against a wall: the desert ground's warm tan in the
    # hollows to sunlit pale sand on the crests and ripple tops.
    'sanddrift': [((.70,.55,.34), (.98,.88,.66)), ((.68,.53,.33), (.96,.86,.63)),
                  ((.72,.58,.37), (.99,.90,.70))] + [((.70,.55,.34), (.98,.88,.66))] * 5,
    # A beach strand: bleached grey and warm driftwood, then coral, cream,
    # orange, lilac and white shells.
    'shore': [((.40,.38,.34), (.86,.84,.78)), ((.38,.32,.25), (.80,.73,.62)),
              ((.60,.28,.20), (.97,.68,.56)), ((.64,.54,.38), (.98,.92,.80)),
              ((.58,.27,.10), (.96,.60,.30)), ((.40,.30,.48), (.82,.70,.88)),
              ((.68,.66,.60), (.99,.98,.94)), ((.64,.54,.38), (.98,.92,.80))],
    # Slate scree: blue-grey slates, one near black, one rusty.
    'scree': [((.18,.21,.26), (.54,.60,.68)), ((.23,.25,.30), (.62,.66,.72)),
              ((.14,.15,.18), (.42,.45,.50)), ((.27,.23,.20), (.64,.56,.49)),
              ((.18,.21,.26), (.54,.60,.68)), ((.23,.25,.30), (.62,.66,.72)),
              ((.14,.15,.18), (.42,.45,.50)), ((.18,.21,.26), (.54,.60,.68))],
    # Dry steppe: three straw ramps and a dry olive, then dark and grey
    # twig bark.
    'tufts': [((.40,.28,.10), (.86,.72,.42)), ((.34,.22,.08), (.76,.58,.30)),
              ((.46,.36,.16), (.92,.82,.54)), ((.30,.28,.12), (.66,.62,.34)),
              ((.10,.07,.04), (.40,.28,.17)), ((.17,.15,.12), (.52,.47,.40)),
              ((.40,.28,.10), (.86,.72,.42)), ((.34,.22,.08), (.76,.58,.30))],
    # Pine litter: rusty needles of four tones and the cones' browns.
    'pine': [((.30,.17,.08), (.70,.46,.24)), ((.24,.13,.06), (.60,.38,.19)),
             ((.36,.22,.10), (.78,.56,.30)), ((.20,.13,.07), (.50,.36,.22)),
             ((.20,.12,.06), (.56,.38,.22)), ((.26,.17,.09), (.66,.48,.30)),
             ((.30,.17,.08), (.70,.46,.24)), ((.24,.13,.06), (.60,.38,.19))],
    # Woodland floor: three fern greens, a mushroom stem cream, brown, red
    # and tan caps, and the pale gills and spots.
    'ferns': [((.16,.36,.07), (.52,.78,.22)), ((.18,.40,.08), (.58,.84,.25)),
              ((.14,.32,.06), (.46,.72,.19)), ((.62,.56,.44), (.93,.89,.80)),
              ((.26,.14,.06), (.62,.40,.20)), ((.42,.05,.03), (.86,.18,.09)),
              ((.70,.66,.58), (.98,.96,.90)), ((.46,.32,.17), (.84,.66,.42))],
    # Wind-carved sandstone: five strata, a weathered cap and an undercut.
    'sandstone': [((.55,.35,.18), (.86,.58,.32)), ((.46,.25,.14), (.74,.42,.24)),
                  ((.59,.42,.24), (.93,.68,.40)), ((.50,.31,.17), (.80,.51,.29)),
                  ((.42,.22,.12), (.68,.37,.21)), ((.62,.46,.28), (.95,.74,.47)),
                  ((.30,.17,.09), (.50,.30,.17)), ((.55,.35,.18), (.86,.58,.32))]}
BANDS = {'pebbles': .16, 'grass': .21, 'moss': .26, 'leaves': .21, 'flowers': .27, 'hedge': .24,
         'reeds': .29, 'drystone': .2, 'ferns': .35, 'shore': .3, 'scree': .3, 'tufts': .3, 'pine': .3,
         'snowdrift': .29, 'sanddrift': .29, 'snowcap': .5}
# How close two pieces may come, as a share of their sizes: stones and leaves
# keep clear ground between them, and clumps of moss nearly touch.
CROWDING = {'pebbles': 1.15, 'grass': .9, 'moss': .9, 'leaves': .88, 'flowers': .78, 'hedge': 1,
            'reeds': .55, 'drystone': 1, 'ferns': .38, 'shore': .5, 'scree': 1, 'tufts': .5, 'pine': .45,
            'snowdrift': 1, 'sanddrift': 1, 'snowcap': 1}
# Apply after placement so changing leaf size never reruns the scatter.
FALLEN_LEAF_SCALE = 1.5625


def palette_image(style):
    """Paint, save and embed a style's palette as a new image.

    Always a new one: repainting an image that is already packed leaves the
    packed copy, which is the one the exporter writes, as it was.
    """
    name = 'TileDetails_' + style + '_palette'
    stale = bpy.data.images.get(name)
    if stale:
        stale.name = name + '_stale'
    image = bpy.data.images.new(name, width=128, height=16, alpha=False)
    ramps = PALETTES[style]
    pixels = []
    for y in range(16):
        # Row 0 is the bottom of the image and of UV0: the foot of a ramp.
        t = y / 15
        for x in range(128):
            low, high = ramps[x // 16]
            pixels.extend([a + (b - a) * t for a, b in zip(low, high)] + [1])
    image.pixels.foreach_set(pixels)
    image.update()
    image.filepath_raw = str(KIT / (style + '_palette.png'))
    image.file_format = 'PNG'
    image.save()
    image.pack()
    if stale:
        stale.user_remap(image)
        bpy.data.images.remove(stale)
    return image


def palette_material(style):
    image = palette_image(style)
    mat = solid_material('TileDetails_' + style, (.6,.6,.6),
                         {'pebbles':.91,'grass':.85,'moss':.94,'leaves':.88,'flowers':.8,'hedge':.9,'reeds':.82,'drystone':.92,
                          'snowdrift':.6,'snowcap':.6,'sandstone':.92,'sanddrift':.95,
                          'ferns':.8,'shore':.7,'scree':.62,'tufts':.9,'pine':.85}[style])
    tex = mat.node_tree.nodes.new('ShaderNodeTexImage')
    tex.image = image
    tex.interpolation = 'Linear'
    bsdf = next(n for n in mat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
    mat.node_tree.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
    return mat


materials = {style: palette_material(style) for style in PALETTES}


class MeshBuilder:
    def __init__(self, *, compact=False):
        self.compact = compact
        self.vertices, self.faces, self.swatches = [], [], []
        # Per vertex: how far along its ramp, how far the wind moves it, and
        # how far its normal leans toward straight up. Per face: whether it
        # shades as part of a rounded surface or as a facet.
        self.shades, self.winds, self.lifts, self.smooth = [], [], [], []
        # Authored normals for some vertices of rounded faces, by vertex index.
        self.normal_overrides = {}
        self.focal_points = []
        self.fern_leaflets = []

    def island(self, verts, faces, swatches, shades=None, winds=None, *, smooth=False, lift=0,
               normals=None):
        """smooth is one flag for every face or a flag per face; normals, if
        given, holds a normal or None for each vertex of a rounded face."""
        offset = len(self.vertices)
        for index, normal in enumerate(normals or ()):
            if normal is not None:
                self.normal_overrides[offset + index] = tuple(normal)
        self.vertices.extend(verts)
        self.faces.extend(tuple(i + offset for i in face) for face in faces)
        self.swatches.extend(swatches)
        self.shades.extend(shades if shades is not None else [.5] * len(verts))
        self.winds.extend(winds if winds is not None else [0] * len(verts))
        self.lifts.extend([lift] * len(verts))
        self.smooth.extend(smooth if isinstance(smooth, list) else [smooth] * len(faces))

    def add(self, patch, place, *, scale=1):
        """Append another builder's islands, each vertex moved by place(x, y, z)."""
        offset = len(self.vertices)
        vertices = [place(*vertex) for vertex in patch.vertices]
        if scale != 1:
            # Enlarge an accepted piece without changing placement decisions,
            # RNG consumption, headings or counts. Border pieces grow inward
            # from their contacted edge; other pieces grow about their center.
            pivot = []
            for axis in (0, 1):
                low = min(v[axis] for v in vertices)
                high = max(v[axis] for v in vertices)
                center = (low + high) / 2
                minimum = (scale * high - .5) / (scale - 1)
                maximum = (scale * low + .5) / (scale - 1)
                pivot.append(max(minimum, min(maximum, center)))
            vertices = [(min(.5, max(-.5, pivot[0] + (x-pivot[0])*scale)),
                         min(.5, max(-.5, pivot[1] + (y-pivot[1])*scale)),
                         z * scale) for x, y, z in vertices]
        self.vertices.extend(vertices)
        self.faces.extend(tuple(i + offset for i in face) for face in patch.faces)
        for name in ('swatches', 'shades', 'winds', 'lifts', 'smooth'):
            getattr(self, name).extend(getattr(patch, name))
        for index, normal in patch.normal_overrides.items():
            self.normal_overrides[offset + index] = normal

    def bounds(self):
        return ([min(v[i] for v in self.vertices) for i in range(3)],
                [max(v[i] for v in self.vertices) for i in range(3)])

    def object(self, name, material):
        mesh = bpy.data.meshes.new(name + '_mesh')
        mesh.from_pydata(self.vertices, [], self.faces)
        mesh.materials.append(material)
        mesh.update()
        # Recalculate outward normals on every disconnected closed island.
        bm = bmesh.new()
        bm.from_mesh(mesh)
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        bm.to_mesh(mesh)
        bm.free()
        mesh.update()
        uv = mesh.uv_layers.new(name='PaletteUV')
        up = Vector((0, 0, 1))
        normals = [up] * len(mesh.loops)
        for face, swatch, smooth in zip(mesh.polygons, self.swatches, self.smooth):
            for loop_index in face.loop_indices:
                vertex = mesh.loops[loop_index].vertex_index
                # The column picks the ramp and the row the place along it.
                # Staying on the column's centre keeps a face off its
                # neighbours' colours however the texture is filtered.
                uv.data[loop_index].uv = ((swatch + .5) / 8, .08 + .84 * self.shades[vertex])
                if smooth and vertex in self.normal_overrides:
                    normal = Vector(self.normal_overrides[vertex])
                else:
                    normal = Vector(mesh.vertices[vertex].normal if smooth else face.normal)
                lift = self.lifts[vertex]
                normal = normal * (1 - lift) + up * lift
                if self.compact:
                    # Folded leaves can turn sharply enough for smooth sky
                    # normals to cross the surface on their undersides.
                    normal += face.normal * max(0, .25 - normal.dot(face.normal))
                normals[loop_index] = normal.normalized() if normal.length > 1e-6 else up
        # Every normal is authored: a facet repeats its face normal, a rounded
        # surface its vertex normal, and foliage leans both toward the sky so
        # a tuft takes the light of the ground it stands on.
        for polygon in mesh.polygons:
            polygon.use_smooth = True
        mesh.normals_split_custom_set(normals)
        if any(self.winds):
            # _WIND: 0 at a root that stays put, 1 at a tip that sways most.
            wind = mesh.attributes.new('_WIND', 'FLOAT', 'POINT')
            wind.data.foreach_set('value', self.winds)
        obj = bpy.data.objects.new(name, mesh)
        assets_collection.objects.link(obj)
        return obj


def edge_point(edge, t, inset):
    """Clockwise edge parameter; north is -Y. All geometry stays in the cell."""
    return [(t, -.5 + inset), (.5 - inset, t),
            (-t, .5 - inset), (-.5 + inset, -t)][edge]


def edge_placement(edge, t, inset):
    """Move a patch authored with X along a border and Y pointing into the tile."""
    def place(x, y, z):
        px, py = edge_point(edge, t + x, inset + y)
        return (px, py, z)
    return place


def mound(builder, x, y, radius, depth, height, rng, swatch, *, sides=8, uneven=.08,
          rotation=None, base=0, lift=.4, wind=0, button=False):
    """One smooth rounded lump with an uneven outline: a pebble, or a lump of moss.

    A skirt, a shoulder, a brow and a crown, from `base` up. `wind` is the
    weight its crown sways by; its skirt holds still.
    """
    if rotation is None:
        rotation = rng.uniform(0, math.tau)
    phase = rng.uniform(0, math.tau)
    lobes = rng.choice((2, 3))
    radial = [1 + uneven * (math.cos(lobes * j * math.tau / sides + phase) + rng.uniform(-.5, .5))
              for j in range(sides)]
    crown = (rng.uniform(-.15, .15) * radius, rng.uniform(-.15, .15) * depth)
    cos_r, sin_r = math.cos(rotation), math.sin(rotation)
    if button:
        # The tiny speckles on a mushroom need just a rim and a crown.
        rim = [(x + radius * math.cos(rotation + j * math.tau / sides),
                y + depth * math.sin(rotation + j * math.tau / sides), base) for j in range(sides)]
        verts = rim + [(x, y, base + height)]
        faces = [tuple(reversed(range(sides)))] + [(j, (j + 1) % sides, sides) for j in range(sides)]
        builder.island(verts, faces, [swatch] * len(faces), [.65] * sides + [1], lift=.4)
        return
    verts, shades, winds = [], [], []
    for scale, rise, drift in ((.86, 0, 0), (1, .36, .15), (.68, .84, .6)):
        for j in range(sides):
            # Half a step round, so the long axis ends in an edge, not a point.
            angle = (j + .5) * math.tau / sides
            px = math.cos(angle) * radius * radial[j] * scale + crown[0] * drift
            py = math.sin(angle) * depth * radial[j] * scale + crown[1] * drift
            verts.append((x + px * cos_r - py * sin_r, y + px * sin_r + py * cos_r,
                          base + (rise * height if rise else -.008)))
            shades.append(rise)
            winds.append(wind * rise)
    verts.append((x + crown[0] * cos_r - crown[1] * sin_r,
                  y + crown[0] * sin_r + crown[1] * cos_r, base + height))
    shades.append(1)
    winds.append(wind)
    faces = [tuple(reversed(range(sides)))]
    for ring in range(2):
        for j in range(sides):
            faces.append((ring*sides+j, ring*sides+(j+1)%sides,
                          (ring+1)*sides+(j+1)%sides, (ring+1)*sides+j))
    for j in range(sides):
        faces.append((2*sides+j, 2*sides+(j+1)%sides, 3*sides))
    builder.island(verts, faces, [swatch] * len(faces), shades, winds, smooth=True, lift=lift)


def mound_height(height, share):
    """How high a mound's surface is, `share` of the way from its crown to its rim."""
    if share <= .68:
        return height * (1 - .16 * share / .68)
    return height * (.84 - .48 * (min(share, 1) - .68) / .32)


def pebble(builder, rng, size=None):
    """One small smooth stone."""
    radius = size or rng.uniform(.03, .05)
    # Normals well toward the sky: a stone this small reads as one grey shape,
    # not as a lit half and a shaded half.
    mound(builder, 0, 0, radius, radius * rng.uniform(.7, .95), radius * rng.uniform(.5, .68),
          rng, rng.choice((0, 0, 1, 2, 3)), sides=9 if radius > .03 else 7, uneven=.1, lift=.55)


def small_pebble(builder, rng):
    """A stray stone, half the size of the ones in the line."""
    pebble(builder, rng, rng.uniform(.014, .024))


def leaf(builder, x, y, heading, height, width, lean, swatch, *, rings=(0, .34, .7),
         profile=(.7, 1, .62), thickness=.26, arch=.55, wind=1, lift=.62, shade=(0, 1)):
    """One closed blade: a diamond section that arches away from its root.

    `heading` is the way it leans, `lean` how far its tip ends up from its
    root. The section is thick for its width so a blade still reads when the
    camera looks down its length.
    """
    forward = Vector((math.cos(heading), math.sin(heading), 0))
    side = Vector((-forward.y, forward.x, 0))
    foot = -.006

    def spine(t):
        out = lean * t ** 1.8
        rise = foot + (height - foot) * (t * (1 - arch) + (1 - (1 - t) ** 2) * arch)
        return out, rise

    verts, shades, winds = [], [], []
    for t, scale in zip(rings, profile):
        out, rise = spine(t)
        ahead = spine(t + .02)
        tangent = Vector((ahead[0] - out, ahead[1] - rise)).normalized()
        # The face that ends up on top once the blade has bent over.
        upper = forward * -tangent.y + Vector((0, 0, tangent.x))
        center = Vector((x, y, 0)) + forward * out + Vector((0, 0, rise))
        half = width * scale * .5
        ridge = half * thickness
        verts.extend(tuple(p) for p in (center - side * half, center + upper * ridge,
                                         center + side * half, center - upper * ridge))
        along = shade[0] + (shade[1] - shade[0]) * t
        shades.extend((along, min(1, along + .1), along, max(0, along - .06)))
        winds.extend([wind * t] * 4)
    out, rise = spine(1)
    verts.append((x + forward.x * out, y + forward.y * out, rise))
    shades.append(shade[1])
    winds.append(wind)
    count = len(rings)
    faces = [(3, 2, 1, 0)]
    for ring in range(count - 1):
        for j in range(4):
            faces.append((ring*4+j, ring*4+(j+1)%4, (ring+1)*4+(j+1)%4, (ring+1)*4+j))
    for j in range(4):
        faces.append(((count-1)*4+j, (count-1)*4+(j+1)%4, count*4))
    builder.island(verts, faces, [swatch] * len(faces), shades, winds, smooth=True, lift=lift)


def grass_leaf(builder, rng):
    """One short, slim leaf lying well over, so that it shows its face to the camera."""
    heading = rng.uniform(0, math.tau)
    leaf(builder, 0, 0, heading, rng.uniform(.022, .036), rng.uniform(.021, .028),
         rng.uniform(.046, .07), rng.choice((0, 0, 1, 2)), rings=(0, .35, .7),
         profile=(.5, 1, .82), thickness=.3, arch=.6, wind=.9)


def grass_sprig(builder, rng):
    """Three or four upright blades from one root: the tall accent of a border."""
    turn = rng.uniform(0, math.tau)
    count = rng.choice((3, 3, 4))
    swatch = rng.choice((0, 1, 2))
    for i in range(count):
        heading = turn + (i + rng.uniform(-.25, .25)) * math.tau / count
        height = rng.uniform(.075, .13)
        leaf(builder, .005 * math.cos(heading), .005 * math.sin(heading), heading, height,
             rng.uniform(.016, .021), rng.uniform(.02, .045), swatch, rings=(0, .45),
             profile=(.7, 1), thickness=.3, arch=.5, wind=1)


def fallen_leaf(builder, rng, size=1):
    """A broad resting leaf: rounded shoulders, pointed tip and a shallow fold.

    Diamond sections close the underside as well as the top. The small curl
    and asymmetric outline keep the leaves organic without upright blades,
    transparent cards, vein textures or wind weights.
    """
    length = rng.uniform(.072, .104) * size
    width = length * rng.uniform(.47, .62)
    heading = rng.uniform(0, math.tau)
    cos_r, sin_r = math.cos(heading), math.sin(heading)
    curl = rng.uniform(.003, .008) * size
    twist = rng.uniform(-.002, .002) * size
    bend = rng.uniform(-.07, .07) * length
    swatch = rng.choice((0, 0, 1, 2))
    verts, shades = [], []

    def point(u, across, z):
        x = (u - .5) * length
        y = across + bend * math.sin(math.pi * u)
        return (x * cos_r - y * sin_r, x * sin_r + y * cos_r, z)

    # The foot touches the supporting surface. Both ends curl very slightly;
    # the broad middle rests flat instead of growing up out of the tile.
    verts.append(point(0, 0, .0005 * size))
    shades.append(.34)
    for u, profile in ((.15,.57), (.37,1), (.63,.96), (.84,.58)):
        half = width * .5 * profile
        rise = .001 * size + curl * u ** 3
        ridge = .0055 * size * math.sin(math.pi * u)
        skew = rng.uniform(.92, 1.08)
        verts.extend((point(u, -half * skew, rise - twist),
                      point(u, 0, rise + ridge),
                      point(u, half / skew, rise + twist),
                      point(u, 0, rise - .004 * size)))
        # A quiet lighter midrib uses the same palette ramp as the leaf.
        shades.extend((.48 + .12*u, .78 + .12*u, .52 + .12*u, .16))
    tip = len(verts)
    verts.append(point(1, 0, .001 * size + curl))
    shades.append(.74)
    faces = []
    for j in range(4):
        faces.append((0, 1 + (j+1)%4, 1 + j))
    for ring in range(3):
        a, b = 1 + ring*4, 1 + (ring+1)*4
        for j in range(4):
            faces.append((a+j, a+(j+1)%4, b+(j+1)%4, b+j))
    for j in range(4):
        faces.append((13+j, 13+(j+1)%4, tip))
    builder.island(verts, faces, [swatch] * len(faces), shades,
                   smooth=True, lift=.68)


def small_fallen_leaf(builder, rng):
    fallen_leaf(builder, rng, rng.uniform(.5, .7))


def moss_clump(builder, rng):
    """A few lumps of moss grown into one another, running along the border."""
    lumps = []
    for index in range(rng.choice((3, 3, 4, 5, 6, 7))):
        radius = rng.uniform(.034, .054) if index else rng.uniform(.044, .06)
        if lumps:
            # Each new lump leans on one already there, more often to its
            # side than in front of it or behind.
            ox, oy, other = rng.choice(lumps)
            angle = rng.choice((0, math.pi)) + rng.uniform(-1.25, 1.25)
            reach = (other + radius) * rng.uniform(.58, .76)
            x, y = ox + math.cos(angle) * reach, oy + math.sin(angle) * reach * .8
        else:
            x = y = 0
        lumps.append((x, y, radius))
    swatch = rng.choice((0, 0, 1, 2))
    flecks = rng.choice((1, 2, 2, 3))
    for x, y, radius in lumps:
        depth = radius * rng.uniform(.8, 1)
        height = radius * rng.uniform(.55, .72)
        rotation = rng.uniform(0, math.tau)
        # Moss does not blow about, but its crowns give a little in a gust.
        wind = .5 * min(1, radius / .04)
        mound(builder, x, y, radius, depth, height, rng, swatch, sides=10, uneven=.07,
              rotation=rotation, lift=.5, wind=wind)
        if flecks and rng.random() < .6:
            # A paler fleck on the lump, riding wherever its surface goes.
            flecks -= 1
            share = rng.uniform(.1, .55)
            angle = rng.uniform(0, math.tau)
            px, py = math.cos(angle) * radius * share, math.sin(angle) * depth * share
            surface = mound_height(height, share)
            fleck = rng.uniform(.007, .011)
            mound(builder, x + px * math.cos(rotation) - py * math.sin(rotation),
                  y + px * math.sin(rotation) + py * math.cos(rotation), fleck, fleck,
                  fleck * .5, rng, 3, sides=5, uneven=0, base=surface - .002, lift=.6,
                  wind=wind * surface / height)


def moss_dot(builder, rng):
    """A lone small lump, the start of a clump."""
    radius = rng.uniform(.016, .028)
    mound(builder, 0, 0, radius, radius * rng.uniform(.8, 1), radius * rng.uniform(.55, .7),
          rng, rng.choice((0, 1, 2)), sides=7, uneven=.07, lift=.5, wind=.5 * radius / .04)


def hold_wind(builder, start, wind):
    """Give every vertex appended since `start` the same wind weight, so a
    flower head rides its stem's tip instead of shearing off it."""
    for index in range(start, len(builder.winds)):
        builder.winds[index] = wind


def flower_head(builder, rng, x, y, z, swatch, size=1.0):
    """A flat five-petalled star with a golden centre, swaying with the stem
    tip. The star is one closed island of twenty triangles."""
    start = len(builder.winds)
    turn = rng.uniform(0, math.tau)
    tip = .05 * size
    notch = tip * (.56 if builder.compact else .42)
    verts = [(x, y, z + .0045), (x, y, z - .004)]
    shades = [1, .3]
    for k in range(10):
        angle = turn + k * math.tau / 10
        radius = tip * rng.uniform(.9, 1.08) if k % 2 == 0 else notch
        verts.append((x + math.cos(angle) * radius, y + math.sin(angle) * radius,
                      z - (.0015 if k % 2 == 0 else 0)))
        shades.append(.62 if k % 2 == 0 else .82)
    faces = []
    for k in range(10):
        a, b = 2 + k, 2 + (k + 1) % 10
        faces.append((0, a, b))
        faces.append((1, b, a))
    builder.island(verts, faces, [swatch] * len(faces), shades, smooth=True, lift=.75)
    button = (.018 if builder.compact else .013) * size
    mound(builder, x, y, button, button, .009 * size, rng, 7, sides=5,
          uneven=0, base=z + .002, lift=.7, button=builder.compact)
    hold_wind(builder, start, 1)


def flower_stem(builder, rng, x, y, swatch, height, size=1.0):
    """A thin upright stem, slightly bent, with a head at its tip."""
    heading = rng.uniform(0, math.tau)
    lean = rng.uniform(.008, .028)
    width = rng.uniform(.012, .015) if builder.compact else rng.uniform(.0085, .011)
    leaf(builder, x, y, heading, height, width, lean,
         rng.choice((0, 1, 2)), rings=(0, .5), profile=(1, .8), thickness=.9,
         arch=.15, wind=1, lift=.4)
    flower_head(builder, rng, x + math.cos(heading) * lean, y + math.sin(heading) * lean,
                height, swatch, size)


def flower_clump(builder, rng):
    """Three to six flowers of one colour rising from a tuft of leaves."""
    swatch = rng.choice((3, 4, 5, 6))
    if builder.compact:
        # A high bloom and a low companion share a pair of folded leaves.
        # Offset their roots in opposite directions to separate the centres.
        turn = rng.uniform(0, math.tau)
        dx, dy = math.cos(turn), math.sin(turn)
        for hand, height, size in ((-1, .21, 1.35), (1, .15, 1.16)):
            flower_stem(builder, rng, hand * .038 * dx, hand * .038 * dy, swatch,
                        height * rng.uniform(.92, 1.08), size)
            leaf(builder, hand * .013 * dx, hand * .013 * dy, turn + hand * 1.47,
                 rng.uniform(.062, .084), .056, .067, rng.choice((0, 0, 1, 2)),
                 rings=(0, .52), profile=(.38, 1), thickness=.29, arch=.68, wind=.9)
        return
    for _ in range(rng.choice((3, 4, 4, 5))):
        flower_stem(builder, rng, rng.uniform(-.035, .035), rng.uniform(-.028, .028),
                    swatch, rng.uniform(.13, .23), rng.uniform(.95, 1.2))
    for _ in range(rng.choice((2, 3, 3))):
        heading = rng.uniform(0, math.tau)
        leaf(builder, rng.uniform(-.03, .03), rng.uniform(-.025, .025), heading,
             rng.uniform(.03, .055), rng.uniform(.022, .03), rng.uniform(.04, .07),
             rng.choice((0, 0, 1, 2)), rings=(0, .35, .7), profile=(.5, 1, .82),
             thickness=.3, arch=.6, wind=.9)


def single_flower(builder, rng):
    """A lone flower among the strays."""
    flower_stem(builder, rng, 0, 0, rng.choice((3, 4, 5, 6)), rng.uniform(.1, .17), .9)


def reed_blade(builder, rng, x, y, height, swatch):
    """One tall, slim, nearly upright reed blade that bows at its tip."""
    if builder.compact:
        leaf(builder, x, y, math.atan2(y, x) + rng.uniform(-.32, .32), height,
             rng.uniform(.049, .065), rng.uniform(.064, .132), swatch,
             rings=(0, .57), profile=(.75, 1), thickness=.32, arch=.41, wind=1,
             lift=.43, shade=(.1, 1))
        return
    leaf(builder, x, y, rng.uniform(0, math.tau), height, rng.uniform(.028, .04),
         rng.uniform(.04, .13), swatch, rings=(0, .45, .8), profile=(.8, 1, .6),
         thickness=.4, arch=.25, wind=1, lift=.5, shade=(.1, 1))


def cattail(builder, rng, x, y, height):
    """A stiff stem carrying a brown velvet head and a thin pale spike."""
    heading = rng.uniform(0, math.tau)
    lean = rng.uniform(.02, .06)
    leaf(builder, x, y, heading, height, .011 if builder.compact else .0075, lean, rng.choice((0, 1, 2)),
         rings=(0, .5), profile=(1, .8), thickness=.9, arch=.1, wind=1, lift=.4)
    start = len(builder.winds)
    tip = Vector((x + math.cos(heading) * lean, y + math.sin(heading) * lean, height))
    radius, length = rng.uniform(.02, .025), rng.uniform(.085, .11)
    sides = 6
    verts, shades, faces = [], [], []
    rings = ((-.06, .6), (0, .92), (.12, 1), (.88, 1), (1, .78), (1.05, .4))
    if builder.compact:
        radius *= 1.16
        sides = 5
        rings = ((-.05, .69), (.12, 1), (.84, 1), (1.02, .69))
    for t, scale in rings:
        z = height - .016 - length * (1 - t)
        for k in range(sides):
            angle = k * math.tau / sides
            verts.append((tip.x + math.cos(angle) * radius * scale,
                          tip.y + math.sin(angle) * radius * scale, z))
            shades.append(.55 + .45 * max(0, min(1, t)) * (.8 + .2 * math.cos(angle - 1)))
    top = len(verts)
    verts.append((tip.x, tip.y, height - .016 + .006))
    shades.append(.9)
    bottom = len(verts)
    verts.append((tip.x, tip.y, height - .016 - length * 1.1))
    shades.append(.3)
    for r in range(len(rings) - 1):
        for k in range(sides):
            a, b = r * sides + k, r * sides + (k + 1) % sides
            faces.append((a, b, b + sides, a + sides))
    last = (len(rings) - 1) * sides
    for k in range(sides):
        faces.append((last + k, last + (k + 1) % sides, top))
        faces.append(((k + 1) % sides, k, bottom))
    builder.island(verts, faces, [3] * len(faces), shades, smooth=True, lift=.3)
    # The pale spike above the head.
    base, spike = height - .012, rng.uniform(.03, .045)
    verts = [(tip.x + math.cos(k * math.tau / 3) * .0035, tip.y + math.sin(k * math.tau / 3) * .0035,
              base) for k in range(3)] + [(tip.x, tip.y, base + spike)]
    builder.island(verts, [(0, 2, 1), (0, 1, 3), (1, 2, 3), (2, 0, 3)], [5] * 4,
                   [.5, .5, .5, 1], smooth=False, lift=.3)
    hold_wind(builder, start, 1)


def reed_clump(builder, rng):
    """A dense stand of tall reeds, often with a cattail or two among them."""
    if builder.compact:
        # Stagger the outer blades around a taller centre and leave windows
        # between stands. Paired cattails sit at different heights.
        turn = rng.uniform(0, math.tau)
        count = rng.choice((5, 5, 6))
        for i in range(count):
            angle = turn + i * math.tau / count
            height = rng.uniform(.19, .28) if i % 2 else rng.uniform(.27, .35)
            reed_blade(builder, rng, .031 * math.cos(angle), .024 * math.sin(angle),
                       height, rng.choice((0, 0, 1, 1, 2, 2, 4)))
        cattail(builder, rng, -.022, 0, rng.uniform(.39, .45))
        if rng.random() < .29:
            cattail(builder, rng, .036, .018, rng.uniform(.32, .37))
        return
    for _ in range(rng.choice((10, 11, 12, 13))):
        swatch = 4 if rng.random() < .1 else rng.choice((0, 0, 1, 2))
        reed_blade(builder, rng, rng.uniform(-.045, .045), rng.uniform(-.035, .035),
                   rng.uniform(.2, .36), swatch)
    for _ in range(rng.choice((1, 2, 2, 3))):
        cattail(builder, rng, rng.uniform(-.035, .035), rng.uniform(-.03, .03),
                rng.uniform(.38, .45))


def reed_sprig(builder, rng):
    """A few short young reeds among the strays."""
    for _ in range(2 if builder.compact else rng.choice((2, 3, 4))):
        reed_blade(builder, rng, rng.uniform(-.015, .015), rng.uniform(-.012, .012),
                   rng.uniform(.1, .2), rng.choice((0, 1, 2)))


def ground_still(builder, start):
    """Whatever has ended up in the ground holds still in the wind."""
    for index in range(start, len(builder.vertices)):
        if builder.vertices[index][2] <= .001:
            builder.winds[index] = 0


def folded_fern(builder, spine, side, length, swatch):
    """Four pairs of broad swept leaflets on a single arched midrib."""
    start = len(builder.vertices)
    verts, shades, winds, faces = [], [], [], [(2, 1, 0)]
    # Use the leaflet roots as stations on the triangular stalk.
    for i, breadth in enumerate((0, .177, .227, .193, .117)):
        station = i * 2
        t = station / (len(spine) - 1)
        centre = spine[station]
        along = (spine[station + 1] - spine[max(0, station - 1)]).normalized()
        normal = along.cross(side)
        radius = length * (.023 - .014 * t)
        for turn in range(3):
            a = math.tau * turn / 3
            verts.append(tuple(centre + (side * math.cos(a) + normal * math.sin(a)) * radius))
            shades.append(.31 + .56 * t)
            winds.append(.85 * t)
        if not i:
            continue
        for j in range(3):
            a, b = 3 * (i - 1) + j, 3 * (i - 1) + (j + 1) % 3
            faces.append((a, b, b + 3, a + 3))
        for hand in (-1, 1):
            # A raised fold defines two facets. Keep a slight gap between
            # the tips of neighbouring pairs so the arch reads at game zoom.
            reach = breadth * length
            out = (side * hand + along * .56 - normal * .16) * reach
            crown = centre + out * .42
            half = (along - side * (.18 * hand)) * (length * (.029 + .20 * breadth))
            leaf_verts = [tuple(centre), tuple(crown - half), tuple(crown + normal * reach * .145),
                          tuple(crown + half), tuple(centre + out)]
            shade = .29 + .46 * t
            leaf_shades = [shade - .1, shade, shade + .21, shade + .04, shade + .16]
            sway = .85 * t
            builder.fern_leaflets.append(slice(len(builder.vertices), len(builder.vertices) + len(leaf_verts)))
            builder.island(leaf_verts, [(0, 1, 2), (0, 2, 3), (0, 3, 1),
                                       (4, 2, 1), (4, 3, 2), (4, 1, 3)],
                           [swatch] * 6, leaf_shades, [sway] * 4 + [sway + .09], lift=.4)
    tip = len(verts)
    verts.append(tuple(spine[-1]))
    shades.append(.98)
    winds.append(.9)
    for j in range(3):
        faces.append((tip - 3 + j, tip - 3 + (j + 1) % 3, tip))
    builder.island(verts, faces, [swatch] * len(faces), shades, winds, smooth=True, lift=.4)
    ground_still(builder, start)


def fern_frond(builder, rng, x, y, heading, length, swatch, elevation):
    """One arching frond: a slim stalk that rises and bows over, carrying
    pairs of closed leaflets that are longest a third of the way along and
    shorten to its tip."""
    start = len(builder.vertices)
    forward = Vector((math.cos(heading), math.sin(heading), 0))
    side = Vector((-forward.y, forward.x, 0))
    up = Vector((0, 0, 1))
    stations = 9
    droop = rng.uniform(1.45, 1.75)
    step = length / stations
    spine = []
    point = Vector((x, y, -.006))
    for i in range(stations + 1):
        spine.append(point.copy())
        angle = elevation * (1 - droop * i / stations)
        point = point + (forward * math.cos(angle) + up * math.sin(angle)) * step
    if builder.compact:
        return folded_fern(builder, spine, side, length, swatch)
    sway = .85
    # The stalk: a three-sided tube that tapers to a point.
    verts, shades, winds, faces = [], [], [], []
    for i, centre in enumerate(spine[:-1]):
        t = i / stations
        ahead = (spine[i + 1] - centre).normalized()
        across = ahead.cross(up).normalized()
        lift = ahead.cross(across).normalized()
        radius = .0045 * (1 - .55 * t)
        for k in range(3):
            angle = k * math.tau / 3
            verts.append(tuple(centre + (across * math.cos(angle) + lift * math.sin(angle)) * radius))
            shades.append(.25 + .5 * t)
            winds.append(sway * t)
    tip = len(verts)
    verts.append(tuple(spine[-1]))
    shades.append(.8)
    winds.append(sway)
    faces.append((2, 1, 0))
    for i in range(stations - 1):
        for k in range(3):
            a, b = i * 3 + k, i * 3 + (k + 1) % 3
            faces.append((a, b, b + 3, a + 3))
    last = (stations - 1) * 3
    for k in range(3):
        faces.append((last + k, last + (k + 1) % 3, tip))
    builder.island(verts, faces, [swatch] * len(faces), shades, winds, smooth=True, lift=.5)
    # The leaflets, a closed diamond each, in pairs along the stalk.
    for i in range(1, stations):
        t = i / stations
        at = spine[i]
        along = (spine[i + 1] - spine[i - 1]).normalized()
        reach = length * .4 * math.sin(math.pi * (.12 + .88 * t)) * (1 - .4 * t)
        width = step * rng.uniform(.62, .74)
        for hand in (1, -1):
            direction = (side * hand * .85 + along * .42 + Vector((0, 0, -.14))).normalized()
            flat = (along - direction * along.dot(direction)).normalized()
            normal = direction.cross(flat).normalized()
            if normal.z < 0:
                normal = -normal
            middle = at + direction * reach * .42
            verts = [tuple(at), tuple(middle + flat * width * .5), tuple(middle + normal * width * .14),
                     tuple(middle - flat * width * .5), tuple(middle - normal * width * .14),
                     tuple(at + direction * reach)]
            shades = [.3 + .4 * t, .55 + .35 * t, .75 + .25 * t, .5 + .35 * t, .25, .9]
            winds = [sway * t] * 5 + [min(1, sway * t + .1)]
            faces = [(0, 1, 2), (0, 2, 3), (0, 3, 4), (0, 4, 1),
                     (5, 2, 1), (5, 3, 2), (5, 4, 3), (5, 1, 4)]
            builder.island(verts, faces, [swatch] * len(faces), shades, winds, smooth=True, lift=.55)
    ground_still(builder, start)


def fit_band(builder, start, depth, root=(0, 0), spread=.3):
    """Shrink the pieces appended since start about their root, if need be,
    so that they reach no further into the tile than depth and no further
    along the border than spread either way."""
    new = range(start, len(builder.vertices))
    high = max(builder.vertices[i][1] for i in new)
    wide = max(abs(builder.vertices[i][0] - root[0]) for i in new)
    scale = min(1, (depth - root[1]) / max(1e-6, high - root[1]), spread / max(1e-6, wide))
    if scale >= 1:
        return
    for i in range(start, len(builder.vertices)):
        x, y, z = builder.vertices[i]
        builder.vertices[i] = (root[0] + (x - root[0]) * scale, root[1] + (y - root[1]) * scale,
                               z * scale)


def fit_depth(builder, start, depth):
    """Shrink the pieces appended since start about the origin, if need be,
    so that from back to front they are no deeper than depth: leaflets of
    the fronds that run along the border reach a little behind the crown."""
    new = range(start, len(builder.vertices))
    low = min(builder.vertices[i][1] for i in new)
    high = max(builder.vertices[i][1] for i in new)
    if high - low <= depth:
        return
    scale = depth / (high - low)
    for i in new:
        x, y, z = builder.vertices[i]
        builder.vertices[i] = (x * scale, y * scale, z * scale)


def fern_clump(builder, rng):
    """Five to seven fronds fanning out of one crown at the border, into the
    tile and along it, the middle ones longest."""
    first = len(builder.vertices)
    count = rng.choice((3, 4, 5, 6, 6, 7, 8))
    if builder.compact:
        count = min(5, max(3, round(count * .62)))
    swatch = rng.choice((0, 0, 1, 2))
    size = rng.uniform(.7, 1.05)
    # The clump may fan evenly or lean to one side.
    start_angle = rng.uniform(.05, .3)
    end_angle = rng.uniform(.7, .95)
    for k in range(count):
        heading = math.pi * (start_angle + (end_angle - start_angle) * (k + rng.uniform(.1, .9)) / count)
        root = (rng.uniform(-.012, .012), rng.uniform(0, .01))
        start = len(builder.vertices)
        # Long fronds: the ones that run into the tile are shortened to the
        # border band, the ones that sweep along the border keep their length.
        fern_frond(builder, rng, *root, heading, size * rng.uniform(.36, .5),
                   swatch if rng.random() < .75 else rng.choice((0, 1, 2)), rng.uniform(1.3, 1.55))
        fit_band(builder, start, .33, root, .3)
    fit_depth(builder, first, .34)


def fern_sprig(builder, rng):
    """Two or three young fronds among the strays."""
    start = len(builder.vertices)
    swatch = rng.choice((0, 1, 2))
    for k in range(rng.choice((2, 3))):
        heading = math.pi * rng.uniform(.25, .75)
        fern_frond(builder, rng, 0, 0, heading, rng.uniform(.2, .27), swatch, rng.uniform(1.3, 1.55))
    fit_band(builder, start, .24)
    fit_depth(builder, start, .26)


def mushroom(builder, rng, x, y, height, radius, cap, spots=0):
    """A mushroom: a pale stem, leaning a little, under a domed cap with
    pale gills beneath. Mushrooms stand still in the wind."""
    heading = rng.uniform(0, math.tau)
    lean = rng.uniform(0, .25) * height
    top = Vector((x + math.cos(heading) * lean, y + math.sin(heading) * lean, height))
    sides = 5 if builder.compact else 7
    verts, shades, faces = [], [], []
    rings = ((0, .26, -.006), (.5, .22, None), (1, .19, None))
    if builder.compact:
        rings = (rings[0], rings[-1])
    for t, scale, fixed in rings:
        z = fixed if fixed is not None else height * t
        centre = Vector((x, y, 0)) + (top - Vector((x, y, 0))) * t
        for k in range(sides):
            angle = k * math.tau / sides
            verts.append((centre.x + math.cos(angle) * radius * scale,
                          centre.y + math.sin(angle) * radius * scale, z))
            shades.append(.35 + .5 * t)
    faces.append(tuple(reversed(range(sides))))
    for ring in range(len(rings) - 1):
        for k in range(sides):
            a, b = ring * sides + k, ring * sides + (k + 1) % sides
            faces.append((a, b, b + sides, a + sides))
    faces.append(tuple(range(len(verts) - sides, len(verts))))
    builder.island(verts, faces, [3] * len(faces), shades, smooth=True, lift=.4)
    # The cap, from the middle of its gills out to the rim and over the dome.
    thickness = radius * rng.uniform(.5, .68)
    tilt = Vector((rng.uniform(-.12, .12), rng.uniform(-.12, .12), 0))
    profile = ((.24, -.17, 6, .3), (.97, -.05, 6, .45), (1, .07, cap, .45), (.86, .46, cap, .7),
               (.55, .82, cap, .9))
    sides = 12
    if builder.compact:
        profile = ((.97, -.05, 6, .45), (1, .12, cap, .5), (.71, .62, cap, .83))
        sides = 8
    turn = rng.uniform(0, math.tau)
    verts, shades, swatches, faces = [], [], [], []
    for scale, rise, _, shade in profile:
        for k in range(sides):
            angle = turn + k * math.tau / sides
            dx, dy = math.cos(angle) * radius * scale, math.sin(angle) * radius * scale
            verts.append((top.x + dx, top.y + dy, top.z + rise * thickness + tilt.x * dx + tilt.y * dy))
            shades.append(shade)
    under = len(verts)
    verts.append((top.x, top.y, top.z - .2 * thickness))
    shades.append(.25)
    apex = len(verts)
    verts.append((top.x, top.y, top.z + thickness))
    shades.append(1)
    for k in range(sides):
        faces.append((under, (k + 1) % sides, k))
        swatches.append(6)
    for ring in range(len(profile) - 1):
        for k in range(sides):
            a, b = ring * sides + k, ring * sides + (k + 1) % sides
            faces.append((a, b, b + sides, a + sides))
            swatches.append(profile[ring + 1][2])
    last = (len(profile) - 1) * sides
    for k in range(sides):
        faces.append((last + k, last + (k + 1) % sides, apex))
        swatches.append(cap)
    builder.island(verts, faces, swatches, shades, smooth=True, lift=.35)
    for _ in range(spots):
        share = rng.uniform(.15, .7)
        angle = rng.uniform(0, math.tau)
        dx, dy = math.cos(angle) * radius * share, math.sin(angle) * radius * share
        surface = top.z + thickness * (1 - .93 * share ** 2) + tilt.x * dx + tilt.y * dy
        size = radius * rng.uniform(.09, .14)
        mound(builder, top.x + dx, top.y + dy, size, size, size * .45, rng, 6, sides=5,
              uneven=0, base=surface - (.002 if builder.compact else .004), lift=.6,
              button=builder.compact)


def driftwood(builder, rng):
    """A bleached branch washed up along the border: a gently bent log
    tapering to one end, its grain pale on top, with a broken-off stub."""
    length = rng.uniform(.38, .5)
    radius = rng.uniform(.045, .064)
    heading = rng.uniform(-.3, .3)
    swatch = rng.choice((0, 0, 1))
    stations, sides = 9, 8
    points = []
    p = Vector((-length / 2 * math.cos(heading), -length / 2 * math.sin(heading), 0))
    angle = heading
    for i in range(stations):
        points.append(p.copy())
        angle += rng.uniform(-.14, .14)
        p = p + Vector((math.cos(angle), math.sin(angle), 0)) * length / (stations - 1)
    radii = [radius * (1 - .45 * i / (stations - 1)) * rng.uniform(.82, 1.12) for i in range(stations)]
    step = 2 if builder.compact else 1
    log_tube(builder, points[::step], radii[::step], sides, swatch, rng, lie=True)
    stub = points[rng.choice((3, 4, 5))]
    turn = angle + rng.choice((-1, 1)) * rng.uniform(.6, 1.0)
    reach = rng.uniform(.06, .11)
    tip = stub + Vector((math.cos(turn) * reach, math.sin(turn) * reach, 0))
    stub_radius = radius * .4
    log_tube(builder, [Vector((stub.x, stub.y, 0)), tip], [stub_radius, stub_radius * .6], 6, swatch, rng,
             lie=True)


def log_tube(builder, points, radii, sides, swatch, rng, lie=False):
    """A closed tube through points. Lying, each ring rests on the ground."""
    verts, shades, faces = [], [], []
    for i, centre in enumerate(points):
        ahead = (points[min(i + 1, len(points) - 1)] - points[max(i - 1, 0)])
        ahead.z = 0
        ahead.normalize()
        across = Vector((-ahead.y, ahead.x, 0))
        lift = radii[i] * .82 if lie else centre.z
        for k in range(sides):
            a = k * math.tau / sides
            offset = across * math.cos(a) * radii[i] + Vector((0, 0, math.sin(a) * radii[i]))
            verts.append((centre.x + offset.x, centre.y + offset.y, max(-.004, lift + offset.z)))
            grain = .16 * math.sin(k * 2.1 + i * .4) * math.sin(i * 1.7 + k)
            shades.append(min(1, max(0, .45 + .45 * math.sin(a) + grain)))
    count = len(points)
    for i in range(count - 1):
        for k in range(sides):
            a, b = i * sides + k, i * sides + (k + 1) % sides
            faces.append((a, b, b + sides, a + sides))
    faces.append(tuple(reversed(range(sides))))
    faces.append(tuple(range((count - 1) * sides, count * sides)))
    builder.island(verts, faces, [swatch] * len(faces), shades, [0] * len(verts), smooth=True,
                   lift=.35)


def scallop(builder, rng, x, y, radius, heading, swatch):
    """A ribbed fan shell lying open side down, hinge to one side."""
    ribs = rng.choice((7, 8, 9))
    # Each ridge and trough still gets a sample on the curved rim.
    rings, steps = (2, ribs * 2) if builder.compact else (3, ribs * 3)
    spread = rng.uniform(1.05, 1.3)
    cos_h, sin_h = math.cos(heading), math.sin(heading)
    verts, shades, faces = [], [], []
    for i in range(rings + 1):
        share = .08 + .92 * i / rings
        for j in range(steps + 1):
            a = -spread + 2 * spread * j / steps
            crest = .5 + .5 * math.cos((a + spread) / (2 * spread) * ribs * math.tau)
            rib = .1 * radius * crest * share
            # The rim scalloped by the ribs.
            reach = share * radius * (1 + .05 * crest * share)
            px, py = reach * math.cos(a), reach * math.sin(a)
            z = radius * .32 * (1 - share * share) + rib + .006
            verts.append((x + px * cos_h - py * sin_h, y + px * sin_h + py * cos_h, z))
            shades.append(.5 + .3 * share + .25 * crest)
    for i in range(rings):
        for j in range(steps):
            a = i * (steps + 1) + j
            faces.append((a, a + steps + 1, a + steps + 2, a + 1))
    # A skirt down to the ground all round the rim.
    rim = ([rings * (steps + 1) + j for j in range(steps + 1)]
           + [i * (steps + 1) + steps for i in reversed(range(rings))]
           + [j for j in reversed(range(steps))]
           + [i * (steps + 1) for i in range(1, rings)])
    if builder.compact:
        # A closed, flat underside needs only the rim and a central fan.
        centre = len(verts)
        verts.append((x + .42 * radius * cos_h, y + .42 * radius * sin_h, -.004))
        shades.append(.3)
        for index in rim:
            vx, vy, _ = verts[index]
            verts.append((vx, vy, -.004))
            shades.append(.3)
        for k, index in enumerate(rim):
            n = (k + 1) % len(rim)
            a, b = centre + 1 + k, centre + 1 + n
            faces.extend(((a, b, rim[n], index), (centre, b, a)))
    else:
        first = len(verts)
        for vx, vy, _ in verts[:first]:
            verts.append((vx, vy, -.004))
            shades.append(.3)
        for face in faces[:]:
            faces.append(tuple(first + index for index in reversed(face)))
        for k, index in enumerate(rim):
            following = rim[(k + 1) % len(rim)]
            faces.append((first + index, first + following, following, index))
    builder.island(verts, faces, [swatch] * len(faces), [min(1, max(0, v)) for v in shades],
                   [0] * len(verts), smooth=True, lift=.4)


def spiral_shell(builder, rng, x, y, radius, heading, swatch):
    """A small cone shell lying on its side, banded along its spiral."""
    length = radius * rng.uniform(1.9, 2.4)
    sides, stations = (7, 5) if builder.compact else (9, 7)
    cos_h, sin_h = math.cos(heading), math.sin(heading)
    verts, shades, faces = [], [], []
    for i in range(stations):
        t = i / (stations - 1)
        ring = radius * max(.14, (1 - t) ** .8) * (1 + .12 * math.sin(t * 14))
        for k in range(sides):
            a = k * math.tau / sides
            px = -length / 2 + t * length
            py = math.cos(a) * ring
            z = radius * .9 + math.sin(a) * ring - t * radius * .5
            verts.append((x + px * cos_h - py * sin_h, y + px * sin_h + py * cos_h, max(-.004, z)))
            band = (t * 4.5 + a / math.tau) % 1
            shades.append(.35 + .55 * (band > .45) + .1 * math.sin(a))
    for i in range(stations - 1):
        for k in range(sides):
            a, b = i * sides + k, i * sides + (k + 1) % sides
            faces.append((a, b, b + sides, a + sides))
    faces.append(tuple(reversed(range(sides))))
    faces.append(tuple(range((stations - 1) * sides, stations * sides)))
    builder.island(verts, faces, [swatch] * len(faces), [min(1, max(0, v)) for v in shades],
                   [0] * len(verts), smooth=True, lift=.4)


def shell_cluster(builder, rng):
    """Two to five shells washed up together, mostly fans, a cone or two."""
    placed = []
    for k in range(rng.choice((2, 3, 3, 4))):
        for _ in range(40):
            cx, cy = (0, 0) if not placed else (rng.uniform(-.2, .2), rng.uniform(-.03, .05))
            radius = rng.uniform(.085, .12) * (1 - .07 * k)
            fan = rng.random() < .75
            size = radius * (.55 if fan else .7)
            if all(math.dist((cx, cy), (ox, oy)) > size + other for ox, oy, other in placed):
                break
        else:
            continue
        placed.append((cx, cy, size))
        heading = rng.uniform(0, math.tau)
        if fan:
            # The fan's middle at the spot; its hinge half a radius back.
            x, y = cx - math.cos(heading) * radius * .5, cy - math.sin(heading) * radius * .5
            scallop(builder, rng, x, y, radius, heading, rng.choice((2, 3, 3, 6, 6, 4, 5)))
        else:
            spiral_shell(builder, rng, cx, cy, radius * .5, heading, rng.choice((3, 6, 6, 2)))


def stray_shell(builder, rng):
    if rng.random() < .7:
        scallop(builder, rng, 0, 0, rng.uniform(.07, .1), rng.uniform(0, math.tau),
                rng.choice((2, 3, 3, 6, 6, 4, 5)))
    else:
        spiral_shell(builder, rng, 0, 0, rng.uniform(.045, .062), rng.uniform(0, math.tau),
                     rng.choice((3, 6, 6, 2)))


def dry_tuft(builder, rng, size=1):
    """A bunch of dry grass: twenty-odd straw blades fanning out of one
    root, the outer ones flopping over, the middle ones taller."""
    swatch = rng.choice((0, 0, 1, 2, 3))
    if builder.compact:
        # Three fans share one root. Taller, brighter blades define the
        # centre, with a shorter bent pair framing each side.
        turn = rng.uniform(-.17, .17)
        for fan, direction in enumerate((.08, .51, .94)):
            for k in range(-1, 3 if size > .7 else 2):
                heading = math.pi * direction + turn + .32 * k + rng.uniform(-.08, .08)
                out = min(1, (.28 if fan == 1 else .58) + .2 * k + rng.uniform(-.1, .1))
                height = size * rng.uniform(.25, .32) * (1 - .31 * out)
                root = size * (.025 + .013 * k)
                leaf(builder, root * math.cos(heading), abs(root * math.sin(heading)),
                     heading, height, rng.uniform(.044, .065) * size ** .55,
                     height * (.32 + .72 * out), swatch if k != 2 else rng.choice((0, 1, 2)),
                     rings=(0, .52, .82), profile=(.7, 1, .52), thickness=.31,
                     arch=.4 + .45 * out, wind=1, lift=.42, shade=(.14, .98))
        return
    for _ in range(int(rng.uniform(32, 46) * size ** .5)):
        out = rng.random() ** .6
        # Splayed into the tile and along the border; the wall stops the rest.
        heading = rng.uniform(-.15 * math.pi, 1.15 * math.pi)
        height = rng.uniform(.22, .32) * size * (1 - .3 * out)
        root = rng.gauss(0, .028 * size)
        leaf(builder, root * math.cos(heading), abs(root * math.sin(heading)), heading, height,
             rng.uniform(.018, .025), height * (.3 + .75 * out), swatch if rng.random() < .8 else rng.choice((0, 1, 2, 3)),
             rings=(0, .45, .8), profile=(.9, .8, .45), thickness=.45, arch=.4 + .4 * out, wind=1, lift=.5,
             shade=(.15, 1))


def small_tuft(builder, rng):
    dry_tuft(builder, rng, rng.uniform(.45, .65))


def fallen_twig(builder, rng, size=1):
    """A thin dead twig lying on the ground, with a side shoot or two."""
    length = rng.uniform(.22, .36) * size
    radius = rng.uniform(.013, .019) * size
    swatch = rng.choice((4, 4, 5))
    heading = rng.uniform(-.6, .6) if size >= 1 else rng.uniform(0, math.tau)
    stations = 7
    points, angle = [], heading
    p = Vector((-length / 2 * math.cos(heading), -length / 2 * math.sin(heading), 0))
    for i in range(stations):
        points.append(p.copy())
        angle += rng.uniform(-.25, .25)
        p = p + Vector((math.cos(angle), math.sin(angle), 0)) * length / (stations - 1)
    log_tube(builder, points, [radius * (1 - .55 * i / (stations - 1)) for i in range(stations)], 5,
             swatch, rng, lie=True)
    for k in (2, 4):
        if rng.random() < .75:
            turn = heading + rng.choice((-1, 1)) * rng.uniform(.5, .9)
            q = points[k]
            reach = length * rng.uniform(.25, .4)
            tip = q + Vector((math.cos(turn), math.sin(turn), 0)) * reach
            log_tube(builder, [q, tip], [radius * .6, radius * .35], 4, swatch, rng, lie=True)


def small_twig(builder, rng):
    fallen_twig(builder, rng, rng.uniform(.45, .6))


def pine_needle(builder, rng, x, y, z, swatch):
    """One needle: a slim three-sided splinter lying nearly flat."""
    heading = rng.uniform(0, math.tau)
    length = rng.uniform(.07, .1)
    dx, dy = math.cos(heading) * length / 2, math.sin(heading) * length / 2
    rise = rng.uniform(-.006, .006)
    if builder.compact:
        # Group fallen needles in two strokes. Sweep the shorter one
        # across its partner and leave a few longer needles on their own.
        strokes = ((0, 1.39), (.52 + 61 * rise, 1.01)) if swatch != 1 else ((0, 1.46),)
        for turn, scale in strokes:
            angle = heading + turn
            fx, fy = math.cos(angle) * length * scale, math.sin(angle) * length * scale
            nx, ny = -math.sin(angle) * .011, math.cos(angle) * .011
            bx, by = x - .52 * fx + turn * dy, y - .52 * fy - turn * dx
            cx, cy = bx + fx * .44, by + fy * .44
            verts = [(bx, by, z), (cx - nx, cy - ny, z), (cx, cy, z + .009),
                     (cx + nx, cy + ny, z), (bx + fx, by + fy, max(0, z + rise))]
            faces = [(0, 1, 2), (0, 2, 3), (0, 3, 1), (4, 2, 1), (4, 3, 2), (4, 1, 3)]
            builder.island(verts, faces, [swatch] * len(faces), [.38, .4, .9, .55, .78], lift=.4)
        return
    nx, ny = -math.sin(heading) * .0055, math.cos(heading) * .0055
    verts = []
    for sign in (-1, 1):
        cx, cy, cz = x + sign * dx, y + sign * dy, z + sign * rise
        verts += [(cx - nx, cy - ny, cz), (cx + nx, cy + ny, cz), (cx, cy, cz + .006)]
    verts = [(vx, vy, max(-.003, vz)) for vx, vy, vz in verts]
    faces = [(2, 1, 0), (3, 4, 5), (0, 1, 4, 3), (1, 2, 5, 4), (2, 0, 3, 5)]
    builder.island(verts, faces, [swatch] * 5, [.35, .35, .9, .35, .35, .9], [0] * 6, smooth=False,
                   lift=.6)


def needle_patch(builder, rng, size=1):
    """A drift of fallen needles: a low rusty mat thick with needles,
    thinning at its edges."""
    across = min(.36, rng.uniform(.15, .2) * size)
    deep = rng.uniform(.065, .085) * min(size, 1.05)
    height = rng.uniform(.004, .007)
    mound(builder, 0, deep * .45, across, deep, height, rng, rng.choice((0, 1)), sides=12, uneven=.15,
          rotation=0, lift=.5)
    for _ in range(int(80 * size)):
        u, v = max(-1.15, min(1.15, rng.gauss(0, .5))), max(-.9, min(.9, rng.gauss(0, .45)))
        x, y = u * across, deep * .45 + v * deep
        inside = (u * u + v * v) < .7
        lift = height * (1 - .5 * (u * u + v * v)) if inside else 0
        pine_needle(builder, rng, x, max(-.02, y), lift + .002, rng.choice((0, 0, 1, 2, 2)))


def pine_cone(builder, rng, size=1):
    """A pine cone lying on its side: a dark core wrapped in a spiral of
    woody scales whose tips flare back toward the stem."""
    length = rng.uniform(.18, .23) * size
    radius = rng.uniform(.055, .07) * size
    heading = rng.uniform(0, math.tau)
    swatch = rng.choice((4, 4, 5))
    cos_h, sin_h = math.cos(heading), math.sin(heading)

    def profile(t):
        return radius * max(.12, math.sin(math.pi * (.08 + .92 * t)) ** .7 * (1 - .4 * t))

    def world(p):
        x, y, z = p[0] - length / 2, p[1], p[2]
        return Vector((x * cos_h - y * sin_h, x * sin_h + y * cos_h, z + radius * .95))

    parts = []
    # The core.
    sides, stations = (6, 5) if builder.compact else (8, 7)
    verts, faces = [], []
    for i in range(stations):
        t = i / (stations - 1)
        ring = profile(t) * (.82 if builder.compact else .62)
        for k in range(sides):
            a = k * math.tau / sides
            verts.append(world((t * length, math.cos(a) * ring, math.sin(a) * ring)))
    for i in range(stations - 1):
        for k in range(sides):
            p0, p1 = i * sides + k, i * sides + (k + 1) % sides
            faces.append((p0, p1, p1 + sides, p0 + sides))
    faces.append(tuple(reversed(range(sides))))
    faces.append(tuple(range((stations - 1) * sides, stations * sides)))
    parts.append((verts, faces, [.15] * len(verts)))
    # The scales, on a golden-angle spiral from stem to tip.
    count = int(46 * size ** .5) + 8
    if builder.compact:
        count = int(19 * size ** .5) + 5
    for n in range(count):
        t = .06 + .9 * n / count
        theta = n * 2.39996
        core = profile(t) * (.61 if builder.compact else .55)
        outward = Vector((0, math.cos(theta), math.sin(theta)))
        axis = Vector((1, 0, 0))
        tangent = axis.cross(outward)
        centre = Vector((t * length, 0, 0)) + outward * core
        reach = profile(t) * .42 + radius * .08
        width = profile(t) * (1.1 if builder.compact else .85)
        tip = centre + outward * reach - axis * length * (.077 if builder.compact else .05)
        apex = centre + outward * reach * .55 + axis * length * (.065 if builder.compact else .02)
        apex = apex + outward * radius * .08
        base_l, base_r = centre - tangent * width / 2, centre + tangent * width / 2
        points = [base_l, base_r, tip, apex]
        tetra = [(0, 1, 3), (1, 2, 3), (2, 0, 3), (0, 2, 1)]
        middle = sum(points, Vector()) / 4
        oriented = []
        for f in tetra:
            p0, p1, p2 = (points[i] for i in f)
            if (p1 - p0).cross(p2 - p0).dot((p0 + p1 + p2) / 3 - middle) < 0:
                f = (f[0], f[2], f[1])
            oriented.append(f)
        parts.append(([world(p) for p in points], oriented, [.3, .3, 1, .8]))
    lowest = min(v.z for verts, _, _ in parts for v in verts)
    for verts, faces, shades in parts:
        builder.island([(v.x, v.y, v.z - lowest - .004) for v in verts], faces, [swatch] * len(faces),
                       shades, [0] * len(verts), smooth=False, lift=.3)


def small_cone(builder, rng):
    pine_cone(builder, rng, rng.uniform(.55, .7))


def stray_needles(builder, rng):
    for _ in range(rng.choice((4, 6, 8))):
        pine_needle(builder, rng, rng.gauss(0, .03), abs(rng.gauss(0, .02)), .002,
                    rng.choice((0, 1, 2)))


def mushroom_cluster(builder, rng):
    """Two to four mushrooms of one kind, the biggest first."""
    cap = rng.choice((4, 4, 7, 5))
    spots = cap == 5
    placed = []
    for k in range(rng.choice((1, 2, 3, 3, 4, 5))):
        size = 1 - .2 * k
        radius = rng.uniform(.065, .09) * size
        height = rng.uniform(.11, .17) * size
        if placed:
            for _ in range(20):
                angle = rng.uniform(0, math.tau)
                distance = rng.uniform(.075, .11)
                x, y = math.cos(angle) * distance, abs(math.sin(angle)) * distance * .8
                if all(math.dist((x, y), other) > .07 for other in placed):
                    break
        else:
            x, y = 0, 0
        placed.append((x, y))
        mushroom(builder, rng, x, y, height, radius, cap, rng.choice((4, 5, 6)) if spots else 0)


def small_mushroom(builder, rng):
    """A lone small mushroom among the strays."""
    cap = rng.choice((4, 7, 7, 5))
    mushroom(builder, rng, 0, 0, rng.uniform(.05, .08), rng.uniform(.032, .045), cap,
             3 if cap == 5 else 0)


HEDGE_HEIGHT = .96
HEDGE_ROUND = .07


def hedge_profile(depth, height, radius, steps=4):
    """The hedge's cross-section, (inset from the border, height), round from
    the outer foot over the rounded top to the inner foot. The section is
    closed along its base."""
    points = [(0, -.012), (0, height * .5)]
    for k in range(steps + 1):
        a = math.pi - k * (math.pi / 2) / steps
        points.append((radius + math.cos(a) * radius, height - radius + math.sin(a) * radius))
    for k in range(steps + 1):
        a = math.pi / 2 - k * (math.pi / 2) / steps
        points.append((depth - radius + math.cos(a) * radius, height - radius + math.sin(a) * radius))
    points += [(depth, height * .5), (depth, -.012)]
    return points


HEDGE_LEAF_SIZE = .065
# Leaves for each unit of hedge surface. Dense enough that the dark body
# only shows as shadow between them.
HEDGE_LEAF_DENSITY = 230


def leaf_skin(points, faces, rng, outward, *, density=HEDGE_LEAF_DENSITY,
              size=HEDGE_LEAF_SIZE, height=1.0, floor=.015):
    """Small clipped leaves scattered over a closed body, each tilted out of
    the surface so the body reads as foliage rather than as a smooth shell.

    points and faces describe the body; outward(point) gives a rough outward
    direction that only settles which side of a face is outside. Returns the
    leaves as (verts, faces, swatches, shades) in the body's own frame.
    """
    triangles = []
    for face in faces:
        for k in range(1, len(face) - 1):
            a, b, c = (Vector(points[i]) for i in (face[0], face[k], face[k + 1]))
            normal = (b - a).cross(c - a)
            area = normal.length / 2
            if area < 1e-9:
                continue
            normal.normalize()
            centre = (a + b + c) / 3
            if normal.dot(outward(centre)) < 0:
                normal = -normal
            # Nothing grows on the underside or in the soil.
            if normal.z < -.55 or centre.z < floor:
                continue
            triangles.append((a, b, c, normal, area))
    if not triangles:
        return [], [], [], []
    total = sum(t[4] for t in triangles)
    picks = rng.choices(triangles, weights=[t[4] for t in triangles],
                        k=int(round(total * density)))
    verts, leaf_faces, swatches, shades = [], [], [], []
    for a, b, c, normal, _ in picks:
        r1, r2 = rng.random(), rng.random()
        if r1 + r2 > 1:
            r1, r2 = 1 - r1, 1 - r2
        point = a + (b - a) * r1 + (c - a) * r2
        # Clipped leaves point mostly up and out, never straight down.
        guess = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), rng.uniform(-.2, 1)))
        tangent = guess - normal * guess.dot(normal)
        if tangent.length < 1e-4:
            tangent = normal.orthogonal()
        tangent.normalize()
        side = normal.cross(tangent)
        length = size * rng.uniform(.7, 1.3)
        width = length * rng.uniform(.42, .58)
        rise = length * rng.uniform(.15, .55)
        base = point - tangent * length * .35 + normal * .003
        tip = point + tangent * length * .65 + normal * rise
        middle = point + tangent * length * .12 + normal * rise * .55
        # A closed sliver of four triangles: one side edge sits a little
        # above the midrib and the other a little below, so the leaf has
        # volume enough to stay manifold and still reads as a flat blade.
        thick = width * .14
        left = middle + side * width * .5 + normal * thick
        right = middle - side * width * .5 - normal * thick
        offset = len(verts)
        verts.extend([tuple(base), tuple(left), tuple(tip), tuple(right)])
        leaf_faces.extend([(offset, offset + 2, offset + 1), (offset, offset + 3, offset + 2),
                           (offset, offset + 1, offset + 3), (offset + 2, offset + 3, offset + 1)])
        roll = rng.random()
        swatches.extend([3 if roll < .07 else 0 if roll < .45 else 1 if roll < .78 else 2] * 4)
        tone = .3 + .5 * min(1.0, max(0.0, point.z / height)) + rng.uniform(-.12, .2)
        shades.extend(min(1, max(0, tone + d)) for d in (-.12, 0, .1, 0))
    return verts, leaf_faces, swatches, shades


def keep_leaves(verts, faces, swatches, shades, inside):
    """Only the leaves from leaf_skin whose four corners all pass inside()."""
    kept = ([], [], [], [])
    for leaf in range(len(verts) // 4):
        corners = verts[leaf * 4:leaf * 4 + 4]
        if not all(inside(*corner) for corner in corners):
            continue
        shift = len(kept[0]) - leaf * 4
        kept[0].extend(corners)
        kept[1].extend(tuple(i + shift for i in face) for face in faces[leaf * 4:leaf * 4 + 4])
        kept[2].extend(swatches[leaf * 4:leaf * 4 + 4])
        kept[3].extend(shades[leaf * 4:leaf * 4 + 4])
    return kept


def hedge_run(builder, edge, rng, seed, depth, height, edges):
    """One trimmed hedge along a border, the full width of the tile.

    A dark body with the shared profile carries a skin of small leaves. The
    body's ends are cut flat at the tile seam and its unevenness fades out
    toward them, so a run continues into a neighbouring tile's hedge without
    a step, and the leaves, all one set of colours, hide the join.
    """
    from mathutils import noise
    # The body stands back from the border so the leaves on its outer face
    # can tilt out without crossing it; its foot still reaches the border.
    lean = .022
    profile = [(lean + inset * (depth - lean) / depth if j else inset, z)
               for j, (inset, z) in enumerate(hedge_profile(depth, height, HEDGE_ROUND))]
    columns = 16
    count = len(profile)
    local, shades = [], []
    for i in range(columns + 1):
        u = i / columns
        x = u - .5
        fade = min(1.0, min(u, 1 - u) / .08)
        for j, (inset, z) in enumerate(profile):
            # Outward normal of the section at this point, for the bumps.
            before = profile[max(0, j - 1)]
            after = profile[min(count - 1, j + 1)]
            ny, nz = -(after[1] - before[1]), after[0] - before[0]
            length = math.hypot(ny, nz) or 1
            ny, nz = ny / length, nz / length
            if j in (0, count - 1):
                ny, nz = 0, 0
            world = Vector((x * 6, inset * 6, z * 6)) + seed
            bump = (.009 * noise.noise(world) + .005 * noise.noise(world * 2.7)) * fade
            py = min(.5, max(0, inset + ny * bump))
            pz = z + nz * bump if j not in (0, count - 1) else z
            local.append((x, py, pz))
            # A dark body: it only shows as the shadow between the leaves.
            shades.append(min(1, max(0, .05 + .3 * pz / height)))
    faces = []
    for i in range(columns):
        for j in range(count - 1):
            a, b = i * count + j, (i + 1) * count + j
            faces.append((a, a + 1, b + 1, b))
        # The base, closing the section.
        a, b = i * count + count - 1, (i + 1) * count + count - 1
        faces.append((a, i * count, (i + 1) * count, b))
    # Flat end caps at the tile seams.
    faces.append(tuple(range(count)))
    faces.append(tuple(columns * count + j for j in reversed(range(count))))

    def place(points):
        return [(*edge_point(edge, x, inset), z) for x, inset, z in points]

    builder.island(place(local), faces, [2] * len(faces), shades, smooth=True, lift=.12)
    axis = Vector((0, depth / 2, height * .45))
    leaves, leaf_faces, swatches, leaf_shades = leaf_skin(
        local, faces, rng,
        lambda c: Vector((c.x * .15, c.y - axis.y, c.z - axis.z)), height=height)
    # Leaves stay in the tile, inside their band and under the height limit;
    # one that would cross is left out rather than squashed flat.
    leaves, leaf_faces, swatches, leaf_shades = keep_leaves(
        leaves, leaf_faces, swatches, leaf_shades,
        lambda x, inset, z: -.5 <= x <= .5 and 0 <= inset <= depth + .05 and 0 <= z <= .995)
    if builder.compact:
        # The underlying surface, roots and seam profiles remain untouched.
        # Cull leaves buried in the adjacent run first, then favour the
        # larger leaves, silhouette tips and distinctive yellow flecks.
        peaks = {max(range(len(leaves)), key=lambda i: leaves[i][axis]) // 4 * 4
                 for axis in (1, 2)}

        def coverage(i):
            a, b, c, d = leaves[i:i + 4]
            area = math.dist(a, c) * math.dist(b, d)
            buried = c[2] < height - HEDGE_ROUND and any(
                (edge + sign) % 4 in edges and .025 < .5 - sign * c[0] < depth - .01
                for sign in (-1, 1))
            return (i in peaks, not buried, swatches[i] == 3, area * (1.3 if c[2] > .90 else 1))

        budget = 172 if len(edges) == 3 else 255
        for i in sorted(range(0, len(leaves), 4), key=coverage, reverse=True)[:budget]:
            indices = [tuple(j - i for j in face) for face in leaf_faces[i:i + 4]]
            builder.island(place(leaves[i:i + 4]), indices, swatches[i:i + 4],
                           leaf_shades[i:i + 4], lift=.35)
    else:
        builder.island(place(leaves), leaf_faces, swatches, leaf_shades, lift=.35)


def make_hedge(builder, config, variation, rng):
    """Box hedge on each decorated border; runs overlap where they meet."""
    builder.compact = config == 'end' or (config == 'corner' and variation < 2)
    edges = {'edge':(0,),'corner':(0,1),'strip':(0,2),'end':(0,1,3)}[config]
    band = BANDS['hedge']
    seed = Vector((rng.uniform(0, 50), rng.uniform(0, 50), rng.uniform(0, 50)))
    for edge in edges:
        hedge_run(builder, edge, rng, seed + Vector((edge * 7.3, 0, 0)), band, HEDGE_HEIGHT, edges)
    low, high = builder.bounds()
    reach = (-low[1], high[0], high[1], -low[0])
    assert max(reach) <= .5 + 1e-6 and all(abs(reach[edge] - .5) < 1e-6 for edge in edges), \
        'Every decorated border is reached, and none is crossed'
    focus = [0, -.5 + band / 2, 0]
    if config == 'corner':
        focus = [.5 - band / 2, -.5 + band / 2, 0]
    builder.focal_points = [focus]
    if config == 'strip':
        builder.focal_points.append([0, .5 - band / 2, 0])
    return focus


# Dry-stone wall: knee-high courses of flat field stones under broad
# capping stones. Every piece shares the courses and the wall's section,
# so runs on neighbouring tiles meet course for course.
DRYSTONE_COURSES = (.100, .096, .092, .090, .088, .086, .084, .082, .080, .078, .060)
DRYSTONE_BASE = .2          # the wall's depth at its foot
DRYSTONE_BATTER = .035      # how far each face leans in by the top course
DRYSTONE_LENGTH = (.10, .20)  # how long a stone runs along the wall
DRYSTONE_GAP = .0045        # the open joint between two stones
DRYSTONE_BEVEL = .0045


def stone_block(builder, corners, swatch, shade, bevel=DRYSTONE_BEVEL):
    """A stone from its eight corners (bottom four, then top four, each
    anticlockwise from above), its edges chamfered."""
    bm = bmesh.new()
    verts = [bm.verts.new(corner) for corner in corners]
    for face in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6),
                 (3, 0, 4, 7)):
        bm.faces.new([verts[i] for i in face])
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    if bevel:
        # On long runs the top rim catches the light and defines the bed
        # joint. Keep the sides and underside flat between neighbouring stones.
        edges = list(bm.edges)
        if builder.compact:
            edges = [e for e in edges if all(v in verts[4:] for v in e.verts)]
        bmesh.ops.bevel(bm, geom=edges, offset=bevel, segments=1,
                        affect='EDGES', profile=.5)
    bm.verts.index_update()
    points = [tuple(v.co) for v in bm.verts]
    faces = [tuple(v.index for v in face.verts) for face in bm.faces]
    bm.free()
    if builder.compact:
        # Mitres on a sloping top can project a few microns beyond the
        # original block. Keep the exact joint clearance at each tile seam.
        xmin, ymin = min(p[0] for p in corners), min(p[1] for p in corners)
        xmax, ymax = max(p[0] for p in corners), max(p[1] for p in corners)
        points = [(max(xmin, min(xmax, x)), max(ymin, min(ymax, y)), z) for x, y, z in points]
    low = min(p[2] for p in points)
    high = max(p[2] for p in points)
    shades = [min(1, max(0, shade - .14 + .28 * (p[2] - low) / max(high - low, 1e-6)))
              for p in points]
    builder.island(points, faces, [swatch] * len(faces), shades)


def drystone_section(z):
    """The wall's outer and inner face at height z, measured into the tile."""
    lean = DRYSTONE_BATTER * z / sum(DRYSTONE_COURSES)
    return lean, DRYSTONE_BASE - lean


def drystone_stone_swatch(rng):
    return rng.choices(range(8), weights=(4, 4, 3, 3, 3, 3, 1.4, 1))[0]


def drystone_run(builder, edge, rng, start, end):
    """One wall along a border. start(level) and end(level) say how far the
    run stops short of the border's two ends at each course, the last level
    being the capping: where two runs meet at a corner they take turns to
    reach it, as bonded stones do."""
    def place(x, inset, z):
        return (*edge_point(edge, x, inset), z)

    bottom = 0.0
    for level, height in enumerate(DRYSTONE_COURSES):
        top = bottom + height
        outer, inner = drystone_section((bottom + top) / 2)
        x = -.5 + start(level)
        stop = .5 - end(level)
        while stop - x > 1e-6:
            length = rng.uniform(*DRYSTONE_LENGTH)
            if stop - (x + length) < DRYSTONE_LENGTH[0] * .6:
                length = stop - x
            x0, x1 = x + DRYSTONE_GAP / 2, x + length - DRYSTONE_GAP / 2
            # The bottom course stands on the border itself; the stones above
            # sit a little back or forward in the face, as laid by hand.
            front = 0 if level == 0 else outer + rng.uniform(-.004, .006)
            back = inner - rng.uniform(0, .012)
            z0 = bottom + DRYSTONE_GAP / 2
            lift = rng.uniform(-.006, 0)
            z1 = top - DRYSTONE_GAP / 2 + lift
            tilt = rng.uniform(-.004, .004)
            corners = [place(x0, front, z0), place(x1, front, z0), place(x1, back, z0),
                       place(x0, back, z0), place(x0, front, z1 + tilt), place(x1, front, z1 - tilt),
                       place(x1, back, z1 - tilt), place(x0, back, z1 + tilt)]
            stone_block(builder, corners, drystone_stone_swatch(rng), rng.uniform(.45, .9))
            x += length
        bottom = top
    # The capping: broad flat stones laid across the top, each settled at
    # its own slight tilt, overhanging the faces a little.
    outer, inner = drystone_section(bottom)
    level = len(DRYSTONE_COURSES)
    x = -.5 + start(level)
    stop = .5 - end(level)
    while stop - x > 1e-6:
        length = rng.uniform(.1, .18)
        if stop - (x + length) < .06:
            length = stop - x
        x0, x1 = x + DRYSTONE_GAP / 2, x + length - DRYSTONE_GAP / 2
        front, back = max(0, outer - .006), inner + .006
        z0 = bottom + DRYSTONE_GAP / 2
        z1 = z0 + rng.uniform(.04, .055)
        rock = rng.uniform(-.006, .006)
        roll = rng.uniform(-.005, .005)
        corners = [place(x0, front, z0), place(x1, front, z0), place(x1, back, z0),
                   place(x0, back, z0), place(x0, front, z1 + rock + roll),
                   place(x1, front, z1 - rock + roll), place(x1, back, z1 - rock - roll),
                   place(x0, back, z1 + rock - roll)]
        stone_block(builder, corners, drystone_stone_swatch(rng), rng.uniform(.55, .95))
        x += length


def make_drystone(builder, config, variation, rng):
    """A dry-stone wall on each decorated border. Where two borders meet,
    their runs bond at the corner: on alternate courses one runs through
    to the corner and the other butts against its back."""
    builder.compact = config != 'edge'
    edges = {'edge':(0,),'corner':(0,1),'strip':(0,2),'end':(0,1,3)}[config]
    levels = len(DRYSTONE_COURSES) + 1
    depth = [drystone_section(sum(DRYSTONE_COURSES[:level]) + (DRYSTONE_COURSES[level] / 2
                                  if level < len(DRYSTONE_COURSES) else 0))[1] + .004
             for level in range(levels)]
    for chain in edge_chains(edges):
        for index, edge in enumerate(chain):
            after = index + 1 < len(chain)
            before = index > 0

            def start(level, before=before):
                # The run before this one reaches the corner on even levels.
                return depth[level] if before and level % 2 == 0 else 0

            def end(level, after=after):
                return depth[level] if after and level % 2 == 1 else 0

            drystone_run(builder, edge, rng, start, end)
    low, high = builder.bounds()
    reach = (-low[1], high[0], high[1], -low[0])
    assert max(reach) <= .5 + 1e-6 and all(abs(reach[edge] - .5) < 1e-6 for edge in edges), \
        'Every decorated border is reached, and none is crossed'
    band = DRYSTONE_BASE
    focus = [0, -.5 + band / 2, 0]
    if config == 'corner':
        focus = [.5 - band / 2, -.5 + band / 2, 0]
    builder.focal_points = [focus]
    if config == 'strip':
        builder.focal_points.append([0, .5 - band / 2, 0])
    return focus


# A topiary block's sides, in the game's N/E/S/W order; North is -Y.
TOPIARY_SIDES = ((1, -1), (0, 1), (1, 1), (0, -1))


def topiary_block(builder, rng, seed, height=1.0, radius=.12, cuts=8, joined=(),
                  margin=.03, overlap=.03):
    """A clipped block of hedge centred on its cell: a dark rounded box under a
    skin of clipped leaves.

    `joined` lists the sides (0 North, 1 East, 2 South, 3 West) that meet
    another hedge block. Those sides are cut flat on the cell's border with no
    rounding, and the box's unevenness fades out toward them, so two blocks
    form one continuous hedge. Leaves may reach a little past a joined side to
    cover the seam; on an open side the leaves stay inside the cell.
    """
    from mathutils import noise
    low = Vector((-.5, -.5, 0.0))
    high = Vector((.5, .5, height - margin))
    low_radius = Vector((radius, radius, radius * .6))
    high_radius = Vector((radius, radius, radius))
    for side, (axis, sign) in enumerate(TOPIARY_SIDES):
        if side in joined:
            (high_radius if sign > 0 else low_radius)[axis] = 0.0
        elif sign > 0:
            high[axis] -= margin
        else:
            low[axis] += margin
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=2)
    bmesh.ops.subdivide_edges(bm, edges=list(bm.edges), cuts=cuts, use_grid_fill=True)
    bm.verts.ensure_lookup_table()
    verts = []
    for v in bm.verts:
        p = Vector(tuple(low[i] + (v.co[i] + 1) / 2 * (high[i] - low[i]) for i in range(3)))
        q = Vector(tuple(max(low[i] + low_radius[i], min(high[i] - high_radius[i], p[i]))
                         for i in range(3)))
        d = p - q
        radii = [high_radius[i] if d[i] > 0 else low_radius[i] for i in range(3)]
        scaled = Vector(tuple(d[i] / radii[i] if radii[i] > 0 else 0.0 for i in range(3)))
        if scaled.length > 1e-9:
            point = q + d / scaled.length
            normal = Vector(tuple(d[i] / radii[i] ** 2 if radii[i] > 0 else 0.0
                                  for i in range(3))).normalized()
        else:
            point = p.copy()
            axis = max(range(3), key=lambda i: abs(v.co[i]))
            normal = Vector((0, 0, 0))
            normal[axis] = 1 if v.co[axis] > 0 else -1
        # Unevenness fades out toward a joined side so the neighbour's
        # surface carries on from the same flat section.
        fade = 1.0
        for side in joined:
            axis, sign = TOPIARY_SIDES[side]
            fade = min(fade, abs(.5 * sign - point[axis]) / .15)
        world = point * 5 + seed
        bump = (.012 * noise.noise(world) + .006 * noise.noise(world * 2.6)) * min(1.0, fade)
        point += normal * bump
        point.z = max(0.0, point.z)
        verts.append(tuple(point))
    faces = [tuple(v.index for v in f.verts) for f in bm.faces]
    bm.free()
    shades = [min(1, max(0, .05 + .3 * v[2] / height)) for v in verts]

    def on_joined_side(face):
        for side in joined:
            axis, sign = TOPIARY_SIDES[side]
            if all(abs(verts[i][axis] - .5 * sign) < 1e-6 for i in face):
                return True
        return False

    # A joined side is left open: the neighbour closes it, and a hidden wall
    # there would bend the smooth shading of the top into a dark seam.
    faces = [face for face in faces if not on_joined_side(face)]
    builder.island(verts, faces, [2] * len(faces), shades, smooth=True, lift=.1)
    centre = Vector((0, 0, height / 2))
    leaves, leaf_faces, swatches, leaf_shades = leaf_skin(
        verts, faces, rng,
        lambda c: c - centre, height=height, floor=.01)
    reach = [.5 + (overlap if side in joined else 0.0) for side in range(4)]
    leaves, leaf_faces, swatches, leaf_shades = keep_leaves(
        leaves, leaf_faces, swatches, leaf_shades,
        lambda x, y, z: -reach[3] <= x <= reach[1] and -reach[0] <= y <= reach[2]
        and 0 <= z <= height)
    builder.island(leaves, leaf_faces, swatches, leaf_shades, lift=.35)


SNOW_DRIFT_HEIGHT = .24
# A drift's height at the tile seams, as a share of its full height.
SNOW_DRIFT_SADDLE = .17
# A snow cap is a surface of snow that cuts through the wall top it rests
# on: where the snow stands higher than the top it shows, and where lower
# the stone shows. Wall tops are uneven: the stone wall's top blocks stand
# at the cell's top, its other stones .1 to .18 below it. SNOW_CAP_BASE is
# the snow's mean level between its mounds, and where the snow runs out it
# dives as far as SNOW_CAP_DIVE below that, under the lowest stones.
SNOW_CAP_DIVE = .13
# Sand drifts share the snow drift's shape, a little lower, with wind
# ripples running along the border across their face.
SAND_DRIFT_HEIGHT = .21
SAND_RIPPLE_SPACING = .052
PINE_SEAM_REACH = .14
PINE_NEEDLE_DENSITY = 330
SAND_RIPPLE_DEPTH = .011
SNOW_CAP_BASE = -.048


def heightfield_box(builder, columns, rows, place, top, bottom, shade, swatch=0, *, strides=None):
    """A closed slab over a (u, v) rectangle, both 0..1: top(u, v) and
    bottom(u, v) give its two surfaces, place(u, v, z) puts a point in the
    tile and shade(u, v, z) picks the place along the palette ramp."""
    verts, shades, normals = [], [], []
    for surface in (top, bottom):
        for i in range(columns + 1):
            for j in range(rows + 1):
                u, v = i / columns, j / rows
                z = surface(u, v)
                verts.append(place(u, v, z))
                shades.append(shade(u, v, z))
                if surface is top:
                    # The top's own slope, so the sides do not bend its
                    # shading at the borders where neighbouring pieces meet.
                    e = 1e-3
                    du = Vector(place(u + e, v, top(u + e, v))) - Vector(place(u - e, v, top(u - e, v)))
                    dv = Vector(place(u, v + e, top(u, v + e))) - Vector(place(u, v - e, top(u, v - e)))
                    normal = du.cross(dv).normalized()
                    normals.append(normal if normal.z > 0 else -normal)
                else:
                    normals.append(None)
    layer = (columns + 1) * (rows + 1)

    def index(i, j, lower=False):
        return i * (rows + 1) + j + (layer if lower else 0)

    faces = []
    if strides:
        # Preserve every sample and its normal on all four borders. At the
        # edge of a coarser interior cell, fan out to the fine seam vertices
        # from a corner opposite the seam. No T-junctions or skinny end caps.
        peak = divmod(max(range(layer), key=lambda i: verts[i][2]), rows + 1)
        for lower, (du, dv) in enumerate(strides):
            xs = sorted(set(range(0, columns, du)) | {columns, peak[0]})
            ys = sorted(set(range(0, rows, dv)) | ({rows} if lower else {rows, peak[1]}))
            for x, x1 in zip(xs, xs[1:]):
                for y, y1 in zip(ys, ys[1:]):
                    sides = [[index(x, y, lower)], [index(x1, y, lower)],
                             [index(x1, y1, lower)], [index(x, y1, lower)]]
                    if y == 0:
                        sides[0].extend(index(i, y, lower) for i in range(x + 1, x1))
                    if x1 == columns:
                        sides[1].extend(index(x1, j, lower) for j in range(y + 1, y1))
                    if y1 == rows:
                        sides[2].extend(index(i, y1, lower) for i in range(x1 - 1, x, -1))
                    if x == 0:
                        sides[3].extend(index(x, j, lower) for j in range(y1 - 1, y, -1))
                    start = next(k for k in range(4) if len(sides[k-1]) == len(sides[k]) == 1)
                    ring = [v for side in sides[start:] + sides[:start] for v in side]
                    if lower:
                        ring[1:] = reversed(ring[1:])
                    if len(ring) == 4:
                        faces.append(tuple(ring))
                    else:
                        faces.extend((ring[0], a, b) for a, b in zip(ring[1:], ring[2:]))
            if not lower:
                top_count = len(faces)
        smooth = [True] * top_count + [False] * (len(faces) - top_count)
    else:
        for i in range(columns):
            for j in range(rows):
                faces.append((index(i, j), index(i + 1, j), index(i + 1, j + 1), index(i, j + 1)))
                faces.append((index(i, j + 1, True), index(i + 1, j + 1, True),
                              index(i + 1, j, True), index(i, j, True)))
        smooth = [True, False] * (columns * rows)
    # The four sides, joining each border of the top to the bottom's.
    border = ([(i, 0) for i in range(columns)] + [(columns, j) for j in range(rows)] +
              [(i, rows) for i in range(columns, 0, -1)] + [(0, j) for j in range(rows, 0, -1)])
    for k, (i, j) in enumerate(border):
        ni, nj = border[(k + 1) % len(border)]
        faces.append((index(i, j), index(i, j, True), index(ni, nj, True), index(ni, nj)))
    smooth.extend([False] * len(border))
    if strides:
        used = sorted({v for face in faces for v in face})
        remap = {v: i for i, v in enumerate(used)}
        verts, shades, normals = ([values[i] for i in used] for values in (verts, shades, normals))
        faces = [tuple(remap[v] for v in face) for face in faces]
    builder.island(verts, faces, [swatch] * len(faces), shades, smooth=smooth, lift=0,
                   normals=normals)


def edge_chains(edges):
    """The decorated borders as runs of neighbouring borders, each in
    clockwise order: a corner is one run of two, a strip two runs of one."""
    edges = set(edges)
    chains = []
    for edge in sorted(edges):
        if (edge - 1) % 4 in edges and len(edges) < 4:
            continue        # not the start of its run
        chain = [edge]
        while (chain[-1] + 1) % 4 in edges and (chain[-1] + 1) % 4 != edge:
            chain.append((chain[-1] + 1) % 4)
        chains.append(chain)
    return chains


def make_snowdrift(builder, config, variation, rng, style='snowdrift'):
    """Snow banked against the decorated borders, as wind leaves it at the
    foot of a wall: highest against the border, thinning to a toe in the
    tile. Neighbouring borders share one drift that sweeps round the corner
    between them, piled higher there. Along the drift its height, reach and
    steepness wander. Toward the tile seams the drift tapers down to a low
    saddle, so where the snow ends it slopes away rather than stopping in a
    wall, and where it carries on into the next tile's drift the two meet
    at the same low height."""
    from mathutils import noise
    edges = {'edge':(0,),'corner':(0,1),'strip':(0,2),'end':(0,1,3)}[config]
    band = BANDS[style]
    sand = style == 'sanddrift'
    height = SAND_DRIFT_HEIGHT if sand else SNOW_DRIFT_HEIGHT
    seed = Vector((rng.uniform(0, 50), rng.uniform(0, 50), rng.uniform(0, 50)))
    for number, chain in enumerate(edge_chains(edges)):
        length = len(chain)
        offset = seed + Vector((number * 7.3, 0, 0))
        # Each run gets its own lie of heaps: one to three per border, of
        # any size, anywhere along it, over a floor that may sink almost
        # to nothing between them. A run may lean, one end deeper.
        heaps = []
        for _ in range(sum(rng.choice((1, 1, 2, 2, 3)) for _ in range(length))):
            heaps.append((rng.uniform(.02, length - .02), rng.uniform(.18, .42), rng.uniform(.45, 1.3)))
        floor = rng.uniform(.12, .55)
        lean = rng.uniform(-.35, .35)
        softness = rng.uniform(.8, 2.1)

        def settle(s):
            """0 at the run's ends, where it meets the next tile, else 1."""
            return min(1.0, min(s, length - s) / .14) ** 2

        def wander(s, scale, channel):
            return settle(s) * noise.noise(Vector((s * scale, channel * 3.7, 0)) + offset)

        def taper(s):
            """Eases from the heaps in the run to SADDLE at its ends."""
            t = min(1.0, min(s, length - s) / .13)
            t = t * t * (3 - 2 * t)
            # Heaps merge softly where they overlap, with rounded tops.
            total = sum(h / (1 + ((s - c) / w) ** 2) ** 2 for c, w, h in heaps)
            heap = floor + (1.3 - floor) * (1 - math.exp(-total / (1.3 - floor)))
            heap *= 1 + lean * (2 * s / length - 1)
            return SNOW_DRIFT_SADDLE + (heap - SNOW_DRIFT_SADDLE) * t

        def corner_pile(s):
            return sum(math.exp(-((s - joint) / .22) ** 2) for joint in range(1, length))

        def reach(s):
            full = min(1.0, .72 + .3 * wander(s, 1.7, 1) + .12 * wander(s, 4.1, 7) + .25 * corner_pile(s))
            return band * full * min(1.0, .45 + .5 * taper(s))

        def point(s, v):
            """s runs along the chain, one unit a border; v from the border
            (0) to the toe (1)."""
            index = min(int(s), length - 1)
            t = s - index
            edge = chain[index]
            r = reach(s)
            low = -.5 + (r if index > 0 else 0)
            high = .5 - (r if index < length - 1 else 0)
            border = edge_point(edge, t - .5, 0)
            inner = edge_point(edge, low + t * (high - low), r)
            return (border[0] + (inner[0] - border[0]) * v, border[1] + (inner[1] - border[1]) * v)

        def ripple(u, v):
            """0 in a ripple's trough to 1 on its crest: a long gentle
            windward slope and a short steep lee."""
            s = u * length
            phase = v * reach(s) / SAND_RIPPLE_SPACING + 1.6 * wander(s, 1.3, 8) + .12 * s
            frac = phase - math.floor(phase)
            wave = frac / .65 if frac < .65 else (1 - frac) / .35
            # The ripples come and go along the drift.
            strength = .55 + .45 * noise.noise(Vector((s * 2.4, v * 1.5, 9.1)) + offset)
            return .5 + (wave * wave * (3 - 2 * wave) - .5) * strength

        def top(u, v):
            s = u * length
            crest = height * (1 + .3 * wander(s, 2.2, 2) + .15 * wander(s, 6.5, 3)
                              + .35 * corner_pile(s)) * taper(s)
            crest = max(.006, min(crest, .285))
            # From a soft rounded bank to a steeper wind-cut face.
            steep = softness + .6 * wander(s, 1.6, 4)
            ripple_z = .012 * wander(s, 4.5, 5) * math.sin(math.pi * v)
            if sand:
                ripple_z += (SAND_RIPPLE_DEPTH * (ripple(u, v) - .5)
                             * math.sin(math.pi * min(1.0, v * 1.1)))
            return -.006 + max(.006, crest * (1 - v * v * (3 - 2 * v)) ** steep + ripple_z * taper(s))

        def place(u, v, z):
            return (*point(u * length, v), z)

        def shade(u, v, z):
            if sand:
                # Ground-coloured at the toe, pale on the crest and the
                # ripple tops.
                return min(1, max(0, .45 + 2.4 * z + .13 * (ripple(u, v) - .5)
                                  + .08 * wander(u * length, 2.3, 6 + v)))
            # Blue-shadowed at the toe, white on the crest.
            return min(1, max(0, .35 + 3.2 * z + .1 * wander(u * length, 2.3, 6 + v)))

        rows = 28 if sand else 12
        # Respect the full run of crests and toes. Spend the interior
        # samples on the rippled face, with a single span across the base.
        strides = ((1, 2 if sand else 1), (1, rows)) if sand or config != 'edge' else None
        heightfield_box(builder, (24 if sand else 30) * length, rows, place, top,
                        lambda u, v: -.012, shade, swatch=rng.choice((0, 1, 2)), strides=strides)
    focus = [0, -.5 + band / 2, 0]
    if config == 'corner':
        focus = [.5 - band / 2, -.5 + band / 2, 0]
    builder.focal_points = [focus]
    if config == 'strip':
        builder.focal_points.append([0, .5 - band / 2, 0])
    return focus


def slate_shard(builder, rng, centre, size, heading, dip, swatch):
    """One flat, angular slate: a thin prism with a ragged outline, laid
    at centre and tipped by dip about the border's direction. Returns its
    vertices, or None if they leave the tile."""
    count = rng.choice((4, 5, 5, 6, 7))
    angles = sorted(rng.uniform(0, math.tau) for _ in range(count))
    stretch = rng.uniform(1.0, 1.9)
    thickness = rng.uniform(.010, .018) * (size / .05) ** .5
    outline = [(math.cos(a) * size * rng.uniform(.6, 1) * stretch, math.sin(a) * size * rng.uniform(.6, 1))
               for a in angles]
    cos_h, sin_h = math.cos(heading), math.sin(heading)
    tilt_axis, tilt = dip
    rotation = Matrix.Rotation(tilt, 3, tilt_axis)
    verts = []
    for level in (0, thickness):
        for px, py in outline:
            local = Vector((px * cos_h - py * sin_h, px * sin_h + py * cos_h, level))
            verts.append(tuple(Vector(centre) + rotation @ local))
    shade = rng.uniform(.6, .95)
    shades = [.25] * count + [shade] * count
    faces = [tuple(reversed(range(count))), tuple(range(count, 2 * count))]
    for k in range(count):
        faces.append((k, (k + 1) % count, count + (k + 1) % count, count + k))
    return verts, faces, shades


def make_scree(builder, config, variation, rng):
    """Loose slate scree heaped against the decorated borders: the shards
    pile highest and largest at the border, tipped down the slope, and
    thin out to a few small chips in the tile."""
    edges = {'edge':(0,),'corner':(0,1),'strip':(0,2),'end':(0,1,3)}[config]
    band = BANDS['scree']
    cells = 60
    ground = [[0.0] * cells for _ in range(cells)]

    def cell(x, y):
        return (min(cells - 1, max(0, int((x + .5) * cells))), min(cells - 1, max(0, int((y + .5) * cells))))

    def owner_distance(x, y):
        return min((y + .5, .5 - x, .5 - y, x + .5)[edge] for edge in edges)

    height = rng.uniform(.15, .22)
    fall = rng.uniform(.08, .12)
    attempts = []
    for edge in edges:
        # Each border's heap wanders: thicker here, sparser there.
        phase = rng.uniform(0, math.tau)
        for _ in range(170):
            t = rng.uniform(-.5, .5)
            strength = .65 + .35 * math.sin(t * rng.choice((4, 6)) + phase)
            inset = min(band * .92, abs(rng.gauss(0, .14 * strength + .04)))
            attempts.append((edge, t, inset, strength))
    rng.shuffle(attempts)
    # Bigger shards first, so the small ones settle over and around them.
    attempts.sort(key=lambda a: a[2] + rng.uniform(0, .05))
    placed = 0
    for edge, t, inset, strength in attempts:
        x, y = edge_point(edge, t, inset)
        size = rng.uniform(.06, .11) * (1.2 - 1.2 * inset) * (.8 + .3 * strength)
        if size < .012:
            continue
        cap = height * strength * math.exp(-inset / fall) + .012
        reach = size * 1.4
        footprint = [cell(x + dx * reach, y + dy * reach) for dx in (-1, 0, 1) for dy in (-1, 0, 1)]
        base = max(ground[i][j] for i, j in footprint)
        if base > cap:
            continue
        inward = Vector(edge_point(edge, t, inset + 1)) - Vector(edge_point(edge, t, inset))
        inward = Vector((inward.x, inward.y, 0)).normalized()
        along = Vector((-inward.y, inward.x, 0))
        slope = min(.75, rng.uniform(.05, .35) + 2.2 * height * strength * math.exp(-inset / fall) / fall * .12)
        dip = (along, -slope + rng.uniform(-.15, .15))
        shard = slate_shard(builder, rng, (x, y, base * rng.uniform(.75, .95) - .002), size,
                            rng.uniform(0, math.tau), dip, 0)
        verts, faces, shades = shard
        # A shard may run up against the wall: what would pass behind the
        # border is cut off flat there.
        if any(abs(vx) > .53 or abs(vy) > .53 for vx, vy, _ in verts):
            continue
        half = len(verts) // 2
        cut = [(vx > .5, vx < -.5, vy > .5, vy < -.5) for vx, vy, _ in verts]
        # Cut along one side only, and through no more than two corners of
        # the slab's outline, so that its faces stay flat and whole.
        if (len({side for flags in cut for side, hit in enumerate(flags) if hit}) > 1
                or any(sum(any(flags) for flags in cut[level:level + half]) > 2
                       for level in (0, half))):
            continue
        verts = [(min(.5, max(-.5, vx)), min(.5, max(-.5, vy)), vz) for vx, vy, vz in verts]
        if any(owner_distance(vx, vy) > band - .003 for vx, vy, _ in verts):
            continue
        lowest = min(v[2] for v in verts)
        if lowest < -.004:
            verts = [(vx, vy, vz - lowest - .004) for vx, vy, vz in verts]
        if max(v[2] for v in verts) > .28:
            continue
        builder.island(verts, faces, [rng.choice((0, 0, 0, 1, 1, 1, 2, 2, 3))] * len(faces),
                       shades, [0] * len(verts), smooth=False, lift=.3)
        top = sum(v[2] for v in verts) / len(verts) + .006
        for i, j in [cell(x + dx * size * .7, y + dy * size * .7) for dx in (-1, 0, 1) for dy in (-1, 0, 1)]:
            ground[i][j] = max(ground[i][j], top)
        placed += 1
    focus = [0, -.5 + band / 2, 0]
    if config == 'corner':
        focus = [.5 - band / 2, -.5 + band / 2, 0]
    builder.focal_points = [focus]
    if config == 'strip':
        builder.focal_points.append([0, .5 - band / 2, 0])
    return focus


def make_pine(builder, config, variation, rng):
    """A carpet of fallen pine needles along the decorated borders: a low
    rusty mat thick with loose needles, widest against the wall, that sweeps
    round shared corners and reaches each tile seam at the same width and
    density, so that neighbouring tiles join into one litter. Cones lie
    about on it, anywhere along the run."""
    from mathutils import noise
    compact = config != 'edge'
    edges = {'edge':(0,),'corner':(0,1),'strip':(0,2),'end':(0,1,3)}[config]
    band = BANDS['pine']
    seed = Vector((rng.uniform(0, 50), rng.uniform(0, 50), rng.uniform(0, 50)))

    def owner_distance(x, y):
        return min((y + .5, .5 - x, .5 - y, x + .5)[edge] for edge in edges)

    def inside(verts, margin=.004):
        return all(abs(x) <= .4995 and abs(y) <= .4995 and owner_distance(x, y) <= band - margin
                   for x, y, _ in verts)

    for number, chain in enumerate(edge_chains(edges)):
        length = len(chain)
        offset = seed + Vector((number * 7.3, 0, 0))
        fullness = rng.uniform(.55, 1)

        def wander(s, scale, channel):
            return noise.noise(Vector((s * scale, channel * 3.7, 0)) + offset)

        def reach(s):
            """How far the carpet runs into the tile: the same at every seam."""
            t = min(1.0, min(s, length - s) / .18)
            t = t * t * (3 - 2 * t)
            inner = band * min(.93, max(.25, .62 + .45 * wander(s, 2.1, 1) * fullness
                                        + .15 * wander(s, 5.3, 2)))
            return PINE_SEAM_REACH + (inner - PINE_SEAM_REACH) * t

        def point(s, v):
            index = min(int(s), length - 1)
            t = s - index
            edge = chain[index]
            r = reach(s)
            low = -.5 + (r if index > 0 else 0)
            high = .5 - (r if index < length - 1 else 0)
            border = edge_point(edge, t - .5, 0)
            inner = edge_point(edge, low + t * (high - low), r)
            return (border[0] + (inner[0] - border[0]) * v, border[1] + (inner[1] - border[1]) * v)

        def mat_top(u, v):
            return .0015 + .004 * (1 - v * v)

        # The mat stays well inside the needles, which fray out past it.
        # Keep all five rows at the unchanged seam profile, even on the
        # shorter strips used for the multi-edge layouts.
        heightfield_box(builder, (10 if compact else 16) * length, 5, lambda u, v, z: (*point(u * length, v * .72), z),
                        mat_top, lambda u, v: -.004,
                        lambda u, v, z: min(1, max(0, .45 + .25 * wander(u * length, 7, 5 + 3 * v))),
                        swatch=1 if compact else 3)
        # Loose needles, thick against the wall and thinning into the tile.
        for i in range(int(PINE_NEEDLE_DENSITY * length)):
            s = rng.uniform(0, length)
            v = min(1.15, abs(rng.gauss(0, .55)))
            x, y = point(s, v)
            pile = .006 * max(0, 1 - v) * rng.random()
            # Keep the seed sequence of the entire scatter field so that
            # each variant retains its cone groups and positions.
            spray = compact and i % 4 == 0
            needle = MeshBuilder(compact=spray)
            z = mat_top(0, min(v, 1)) + (.0005 if spray else .001 + pile)
            pine_needle(needle, rng, x, y, z, rng.choice((0, 0, 1, 2, 2)))
            if (spray or not compact) and inside(needle.vertices):
                builder.add(needle, lambda px, py, pz: (px, py, pz))
        # Cones, alone or in a pair, anywhere along the run.
        for _ in range(rng.choice((1, 1, 2, 2, 3)) + (length - 1)):
            group = rng.choice((1, 1, 1, 2))
            s, v = rng.uniform(0, length), rng.uniform(.1, .7)
            for member in range(group):
                for _attempt in range(25):
                    size = 1 if member == 0 else rng.uniform(.6, .8)
                    cone = make_patch(lambda patch, seed: pine_cone(patch, seed, size), rng, compact)
                    cx, cy = point(min(length, max(0, s + rng.uniform(-.12, .12) * member)), v)
                    moved = [(px + cx, py + cy, pz + .003) for px, py, pz in cone.vertices]
                    if inside(moved, .006):
                        builder.add(cone, lambda px, py, pz, cx=cx, cy=cy: (px + cx, py + cy, pz + .003))
                        break
                    s, v = rng.uniform(0, length), rng.uniform(.1, .7)
    focus = [0, -.5 + band / 2, 0]
    if config == 'corner':
        focus = [.5 - band / 2, -.5 + band / 2, 0]
    builder.focal_points = [focus]
    if config == 'strip':
        builder.focal_points.append([0, .5 - band / 2, 0])
    return focus


def make_snowcap(builder, config, variation, rng):
    """Snow over a whole wall top in several soft mounds of different sizes.
    The snow rises above the top in the mounds and sinks below it between
    them, where the stone shows through, and it thins to the decorated
    borders, where the wall's edge is open and the snow rounds off over the
    rim.

    Where the snow runs out the cap dives SNOW_CAP_DIVE into the top. Along
    the undecorated borders, where the wall carries on, the snow settles to
    one even depth, so the caps of neighbouring walls meet in one sheet.
    """
    from mathutils import noise
    edges = {'edge':(0,),'corner':(0,1),'strip':(0,2),'end':(0,1,3)}[config]
    seed = Vector((rng.uniform(0, 50), rng.uniform(0, 50), rng.uniform(0, 50)))
    settle = .012

    def distances(x, y):
        return [y + .5, .5 - x, .5 - y, x + .5]

    # The mounds, kept clear of the open rims.
    mounds = []
    wanted = rng.choice((2, 3, 3, 4))
    for attempt in range(80):
        if len(mounds) == wanted:
            break
        x, y = rng.uniform(-.34, .34), rng.uniform(-.34, .34)
        radius = rng.uniform(.22, .38)
        if min(distances(x, y)[e] for e in edges) < .1 + radius * .3:
            continue
        if any(math.hypot(x - mx, y - my) < (radius + mr) * .6 for mx, my, mr, _ in mounds):
            continue
        mounds.append((x, y, radius, rng.uniform(.09, .15)))

    # The biggest mound always rises clear of the wall's highest stones.
    if mounds:
        biggest = max(range(len(mounds)), key=lambda i: mounds[i][2])
        mx, my, mr, mh = mounds[biggest]
        mounds[biggest] = (mx, my, mr, max(mh, .15))

    def top(u, v):
        x, y = u - .5, v - .5
        world = Vector((x, y, 0))
        borders = distances(x, y)
        exposed = min(borders[e] for e in edges)
        joined = min([borders[e] for e in range(4) if e not in edges] + [1.0])
        # Soft union of the mounds: each a smooth dome.
        piled = 0.0
        for mx, my, radius, height in mounds:
            d = math.hypot(x - mx, y - my) / radius
            if d < 1:
                dome = height * (1 - d * d) ** 1.6
                piled = piled + dome - piled * dome / max(height, piled, 1e-6) * .5
        depth = -.03 + piled + .014 * noise.noise(world * 4 + seed) + .005 * noise.noise(world * 11 + seed)
        # Settle to one depth along the joined borders.
        blend = min(1.0, joined / .12)
        blend = blend * blend * (3 - 2 * blend)
        depth = settle + (depth - settle) * blend
        # Thin out toward the open rims, the reach wandering along them.
        rim = .14 * (1 + .3 * noise.noise(world * 3.1 + seed))
        fall = min(1.0, exposed / rim)
        fall = fall * fall * (3 - 2 * fall)
        depth = -.09 + (depth + .09) * fall
        if depth >= 0:
            return SNOW_CAP_BASE + depth
        return SNOW_CAP_BASE + max(-SNOW_CAP_DIVE + .003, depth * 1.6)

    def shade(u, v, z):
        x, y = u - .5, v - .5
        # Measured from the cap's base, so the rim of the snow stays white
        # rather than darkening as it dives into the wall.
        depth = max(0, z - SNOW_CAP_BASE)
        return min(1, max(0, .58 + 3 * depth + .1 * noise.noise(Vector((x, y, 0)) * 9 + seed)))

    heightfield_box(builder, 44, 44, lambda u, v, z: (u - .5, v - .5, z), top,
                    lambda u, v: max(top(u, v) - .04, SNOW_CAP_BASE - SNOW_CAP_DIVE - .003),
                    shade,
                    swatch=rng.choice((0, 1, 2)), strides=((2, 2), (2, 2)))
    # The biggest mound.
    if mounds:
        mx, my, _, _ = max(mounds, key=lambda m: m[2] * m[3])
        focus = [round(mx, 3), round(my, 3), 0]
    else:
        focus = [0, 0, 0]
    builder.focal_points = [focus]
    if config == 'strip':
        focus = [0, -.3, 0]
        builder.focal_points = [focus, [0, .3, 0]]
    return focus


def enlarge_fern_leaflets(patch, low, high, scale):
    """Grow each folded blade from its midrib after the clump is fitted."""
    for span in patch.fern_leaflets:
        root, *blade = patch.vertices[span]
        # Limit a whole fold together on axes where it meets the patch edge.
        factors = [scale] * 3
        for point in blade:
            for i, x in enumerate(point):
                delta = x - root[i]
                if delta:
                    edge = high[i] if delta > 0 else low[i]
                    factors[i] = min(factors[i], (edge - root[i]) / delta)
        patch.vertices[span] = [root] + [
            tuple(x if factors[i] <= 1 else max(low[i], min(high[i], root[i] + (x - root[i]) * factors[i]))
                  for i, x in enumerate(point)) for point in blade]


def make_patch(maker, rng, compact=False):
    """Use the original patch as a placement envelope.

    Rejection sampling depends on exact bounds and RNG state. Replaying
    accepted shapes on a separate stream keeps neighbouring plants, twigs
    and mushrooms at their authored positions when we simplify a canopy.
    """
    if compact:
        detail = random.Random(0)
        detail.setstate(rng.getstate())
    patch = MeshBuilder()
    maker(patch, rng)
    if not compact:
        return patch
    simple = MeshBuilder(compact=True)
    maker(simple, detail)
    low, high = patch.bounds()
    source_min, source_max = simple.bounds()

    def fit(value, axis):
        if value == source_min[axis]:
            return low[axis]
        if value == source_max[axis]:
            return high[axis]
        fraction = (value - source_min[axis]) / (source_max[axis] - source_min[axis])
        return low[axis] + fraction * (high[axis] - low[axis])

    simple.vertices = [tuple(fit(v, i) for i, v in enumerate(point)) for point in simple.vertices]
    enlarge_fern_leaflets(simple, low, high, 1.18)
    ground_still(simple, 0)
    return simple


def style_pieces(style, rng):
    """What lies along one decorated edge: an even run first, then the strays."""
    if style == 'grass':
        return ([grass_leaf] * rng.choice((14, 15, 16, 17)),
                [grass_leaf] * rng.choice((6, 7, 8)) + [grass_sprig] * rng.choice((1, 2, 2)))
    if style == 'moss':
        return [moss_clump] * rng.choice((2, 3, 3)), [moss_dot] * rng.choice((1, 2, 3))
    if style == 'leaves':
        return ([fallen_leaf] * rng.choice((9, 10, 11)),
                [small_fallen_leaf] * rng.choice((3, 4, 5)))
    if style == 'reeds':
        return ([reed_clump] * rng.choice((6, 7, 7, 8)),
                [reed_sprig] * rng.choice((2, 3, 4)) + [grass_leaf] * rng.choice((2, 3)))
    if style == 'tufts':
        large = [rng.choice((dry_tuft, dry_tuft, fallen_twig)) for _ in range(rng.choice((2, 3, 3, 4)))]
        if dry_tuft not in large:
            large[0] = dry_tuft
        rng.shuffle(large)
        return large, ([small_tuft] * rng.choice((0, 1, 2, 3)) + [small_twig] * rng.choice((0, 1, 2)))
    if style == 'pine':
        # Each border its own litter: one long drift or a few scraps of
        # any size, none to three cones, sometimes a pair together.
        def patch(size):
            return lambda builder, rng: needle_patch(builder, rng, size)
        layout = rng.choice(('long', 'scraps', 'scraps', 'sparse'))
        if layout == 'long':
            large = [patch(rng.uniform(1.5, 1.9))]
        elif layout == 'scraps':
            large = [patch(rng.uniform(.55, 1.3)) for _ in range(rng.choice((2, 3, 4)))]
        else:
            large = [patch(rng.uniform(.5, .9))]
        large += [pine_cone] * rng.choice((0, 1, 1, 2, 3))
        rng.shuffle(large)
        return large, ([small_cone] * rng.choice((0, 0, 1, 2)) + [stray_needles] * rng.choice((1, 3, 5, 7)))
    if style == 'shore':
        large = [rng.choice((driftwood, shell_cluster))
                 for _ in range(rng.choice((2, 2, 3, 3)))]
        if large.count(driftwood) > 1:
            large = [driftwood] + [shell_cluster] * (len(large) - 1)
        rng.shuffle(large)
        return large, [stray_shell] * rng.choice((1, 2, 3, 4))
    if style == 'ferns':
        large = [rng.choice((fern_clump, fern_clump, mushroom_cluster))
                 for _ in range(rng.choice((2, 2, 3, 3, 4)))]
        if fern_clump not in large:
            large[0] = fern_clump
        rng.shuffle(large)
        return large, ([small_mushroom] * rng.choice((0, 1, 2, 3, 4))
                       + [fern_sprig] * rng.choice((0, 0, 1, 2)))
    if style == 'flowers':
        return ([flower_clump] * rng.choice((5, 6, 6, 7)),
                [grass_leaf] * rng.choice((4, 5, 6)) + [single_flower] * rng.choice((2, 3, 3)))
    return [pebble] * rng.choice((5, 6, 7)), [small_pebble] * rng.choice((1, 2, 3))


def decoration_distribution(style):
    """The depth of a style's border band, and how tightly its pieces pack."""
    return BANDS[style], CROWDING[style]


def plant_corner(builder, style, edge, rng, placed, reserved):
    """One piece in the corner two decorated borders share, reaching both."""
    for _ in range(20):
        large, _ = style_pieces(style, rng)
        patch = make_patch(large[0], rng, builder.compact)
        low, high = patch.bounds()
        # It reaches along the other border as far as it reaches along this.
        if high[0] - low[0] <= .6:
            break
    t, inset = .5 - high[0], -low[1]
    builder.add(patch, edge_placement(edge, t, inset),
                scale=FALLEN_LEAF_SCALE if style == 'leaves' else 1)
    placed.append((edge_point(edge, t, inset), max(high[0] - low[0], high[1] - low[1]) / 2))
    # Neither border spreads its own run over the corner.
    reserved[edge][1] = high[0] - low[0]
    reserved[(edge + 1) % 4][0] = high[1] - low[1]


def scatter_edge(builder, style, edge, edges, rng, placed, reserved):
    """Lay one border out: an even run of pieces along it, then a few strays."""
    band, crowding = decoration_distribution(style)
    large, small = style_pieces(style, rng)
    before, after = reserved[edge]
    # A corner piece already reaches this border and stands in for one piece.
    touching = before > 0 or after > 0
    large = large[(before > 0) + (after > 0):]

    def fits(center, radius):
        x, y = center
        distances = (y + .5, .5 - x, .5 - y, x + .5)
        # Each decorated border owns the nearer half of a shared corner.
        if any(distances[other] < distances[edge] for other in edges if other != edge):
            return False
        return all(math.dist(center, other) >= crowding * (radius + other_radius)
                   for other, other_radius in placed)

    def grow(makers, stratified, depth_bias):
        nonlocal touching
        count = len(makers)
        for index, maker in enumerate(makers):
            for attempt in range(400):
                patch = make_patch(maker, rng, builder.compact)
                low, high = patch.bounds()
                radius = max(high[0] - low[0], high[1] - low[1]) / 2
                t_low, t_high = -.5 - low[0], .5 - high[0]
                if stratified:
                    inside_low, inside_high = t_low, t_high
                    t_low, t_high = t_low + before * .8, t_high - after * .8
                    width = (t_high - t_low) / count
                    jitter = (-.15, 1.15) if style == 'ferns' else (-.4, 1.4) if style == 'pine' else (.18, .82)
                    t = t_low + (index + rng.uniform(*jitter)) * width
                    if style in ('ferns', 'pine'):
                        # Loose layouts may stray from their stratum, never off the tile.
                        t = min(max(t, inside_low), inside_high)
                else:
                    t = rng.uniform(t_low, t_high)
                near, far = -low[1], band - high[1]
                if far < near:
                    continue
                inset = near + (far - near) * rng.random() ** depth_bias
                if not touching:
                    # The first piece of a border without a corner reaches it.
                    inset = near
                center = edge_point(edge, t, inset)
                # Later attempts settle for a tighter fit rather than a gap.
                if not fits(center, radius * (1 if attempt < 200 else .6)):
                    continue
                builder.add(patch, edge_placement(edge, t, inset),
                            scale=FALLEN_LEAF_SCALE if style == 'leaves' else 1)
                placed.append((center, radius))
                touching = True
                break

    grow(large, True, 1.3)
    grow(small, False, 1)


def make_uniform_decoration(builder, style, config, variation, rng):
    # Only dense variants need the grouped shapes. Catalog variants start at 1.
    variant = variation + 1
    builder.compact = (
        (style == 'ferns' and (config != 'edge' or variant == 2))
        or (style == 'tufts' and (config in ('end', 'strip') or
                                  (config == 'corner' and variant <= 3)))
        or (style == 'reeds' and config != 'edge')
        or (style == 'shore' and (config == 'strip' or (config == 'end' and variant <= 3)
                                 or (config == 'corner' and variant == 3)))
        or (style == 'flowers' and (config == 'end' or
                                   (config == 'corner' and variant in (1, 3)) or
                                   (config == 'strip' and variant in (3, 4)))))
    band, _ = decoration_distribution(style)
    edges = {'edge':(0,),'corner':(0,1),'strip':(0,2),'end':(0,1,3)}[config]
    placed = []
    reserved = {edge: [0, 0] for edge in range(4)}
    for edge in edges:
        if (edge + 1) % 4 in edges:
            plant_corner(builder, style, edge, rng, placed, reserved)
    for edge in edges:
        scatter_edge(builder, style, edge, edges, rng, placed, reserved)
    low, high = builder.bounds()
    reach = (-low[1], high[0], high[1], -low[0])
    assert max(reach) <= .5 and all(reach[edge] == .5 for edge in edges), \
        'Every decorated border is reached, and none is crossed'
    # Retain compatible representative points for existing catalog readers.
    focus=[0,-.5+band/2,0]
    if config=='corner':
        focus=[.5-band/2,-.5+band/2,0]
    builder.focal_points=[focus]
    if config=='strip':
        builder.focal_points.append([0,.5-band/2,0])
    return focus


def make_decoration(builder, style, config, variation, rng):
    if style == 'hedge':
        return make_hedge(builder, config, variation, rng)
    if style == 'drystone':
        return make_drystone(builder, config, variation, rng)
    if style in ('snowdrift', 'sanddrift'):
        return make_snowdrift(builder, config, variation, rng, style)
    if style == 'scree':
        return make_scree(builder, config, variation, rng)
    if style == 'pine':
        return make_pine(builder, config, variation, rng)
    if style == 'snowcap':
        return make_snowcap(builder, config, variation, rng)
    return make_uniform_decoration(builder,style,config,variation,rng)


def link_display(obj):
    for collection in list(obj.users_collection):
        collection.objects.unlink(obj)
    display_collection.objects.link(obj)


def display_box(name, center, size, material, bevel=0):
    bpy.ops.mesh.primitive_cube_add(size=1, location=center)
    obj=bpy.context.object
    obj.name=name
    obj.dimensions=size
    bpy.ops.object.transform_apply(location=False,rotation=False,scale=True)
    obj.data.materials.append(material)
    if bevel:
        mod=obj.modifiers.new('Soft display corners','BEVEL')
        mod.width=bevel
        mod.segments=2
    link_display(obj)
    return obj


font_path=Path('C:/Windows/Fonts/segoeui.ttf')
bold_path=Path('C:/Windows/Fonts/segoeuib.ttf')
font = bpy.data.fonts.load(str(font_path)) if font_path.exists() else None
bold_font = bpy.data.fonts.load(str(bold_path)) if bold_path.exists() else font
ink = solid_material('Presentation | forest ink',(.055,.095,.065))
secondary = solid_material('Presentation | muted ink',(.23,.29,.22))


def label(text, location, size, bold=False, mat=ink):
    data=bpy.data.curves.new('Label | '+text,'FONT')
    data.body=text
    data.size=size
    data.align_x='CENTER'
    chosen_font=bold_font if bold else font
    if chosen_font:
        data.font=chosen_font
    data.materials.append(mat)
    obj=bpy.data.objects.new('Label | '+text,data)
    display_collection.objects.link(obj)
    obj.location=location
    return obj


tile_mats={'pebbles':solid_material('Presentation | sandstone',(.57,.44,.26)),
           'grass':solid_material('Presentation | meadow',(.39,.46,.18)),
           'moss':solid_material('Presentation | moss stone',(.50,.49,.32)),
           'leaves':solid_material('Presentation | leaf stone',(.57,.53,.39))}
board_mat=solid_material('Presentation | warm paper',(.80,.79,.70))
display_box('Catalog backdrop',(8,3.7,-.18),(19.1,9.8,.10),board_mat,.08)
label('T I L E   D E T A I L S',(8,7.75,-.119),.36,True)
label('Pebbles, meadow grass & moss  /  modular edge dressing',(8,7.30,-.119),.16,False,secondary)
for style,offset in [('pebbles',0),('grass',6.0),('moss',12.0),('leaves',18.0)]:
    label(style.upper(),(offset+1.95,6.65,-.119),.24,True)
    label('four variations per layout',(offset+1.95,6.33,-.119),.115,False,secondary)

catalog=[]
objects=[]
for style_index,style in enumerate(('pebbles','grass','moss','leaves')):
    for row,(config,mask,edges,title) in enumerate(CONFIGS):
        for variation in range(4):
            rng=random.Random(44071+style_index*17003+row*713+variation*101)
            builder=MeshBuilder()
            focus=make_decoration(builder,style,config,variation,rng)
            name=f'tile_{style}_{config}_{variation+1:02d}'
            obj=builder.object(name,materials[style])
            obj.location=(style_index*6+variation*1.30,(3-row)*1.57+.55,0)
            obj['style']=style
            obj['configuration']=config
            obj['edge_mask']=mask
            obj['variation']=variation+1
            obj['placement']='Origin at tile center on supporting top; preserve source scale.'
            obj.asset_mark()
            obj.asset_data.description=f'{style.title()} / {title.lower()} / variation {variation+1}. 1x1 tile, Z=0 base.'
            for tag in ('Tile decorations',style,config,'Sokoban'):
                obj.asset_data.tags.new(tag)
            objects.append(obj)
            display_box('Display tile | '+name,(obj.location.x,obj.location.y,-.065),
                        (1.05,1.05,.13),tile_mats[style],.045)
            label(f'{title}  /  {variation+1:02d}',(obj.location.x,obj.location.y-.75,-.119),.105,False,secondary)
            obj.data.calc_loop_triangles()
            coords=[v.co for v in obj.data.vertices]
            catalog.append({'id':name,'style':style,'configuration':config,'variant':variation+1,
                            'edge_mask':mask,'focal_point':focus,'focal_points':builder.focal_points,
                            'model':f'assets/custom/models/tile_decorations/{name}.glb',
                            'triangles':len(obj.data.loop_triangles),'vertex_count':len(coords),
                            'bounds':{'min':[min(p[i] for p in coords) for i in range(3)],
                                      'max':[max(p[i] for p in coords) for i in range(3)]}})

label('64 MESHES     /     1 × 1 TILE     /     ROTATE IN QUARTER TURNS',(8,-.86,-.119),.14,True,secondary)

# Soft orthographic studio lighting, set up in the native file for re-rendering.
world=bpy.data.worlds.new('TileDetails | studio')
world.use_nodes=True
background=next(n for n in world.node_tree.nodes if n.type=='BACKGROUND')
background.inputs['Color'].default_value=(.76,.82,.88,1)
background.inputs['Strength'].default_value=.5
scene.world=world


def area_light(name,location,power,size):
    data=bpy.data.lights.new(name,'AREA')
    data.energy=power
    data.shape='DISK'
    data.size=size
    obj=bpy.data.objects.new(name,data)
    display_collection.objects.link(obj)
    obj.location=location
    obj.rotation_euler=(Vector((8,3,0))-obj.location).to_track_quat('-Z','Y').to_euler()
    return obj


area_light('Studio | broad key',(-2,-1,10),1600,8)
area_light('Studio | sky fill',(11,5,8),950,7)
camera_data=bpy.data.cameras.new('TileDetails camera')
camera=bpy.data.objects.new('TileDetails camera',camera_data)
display_collection.objects.link(camera)
target=Vector((7.95,3.52,0))
camera.location=target+Vector((0,-7.7,19))
camera.rotation_euler=(target-camera.location).to_track_quat('-Z','Y').to_euler()
camera.data.type='ORTHO'
camera.data.ortho_scale=19.2
scene.camera=camera
scene.render.engine='BLENDER_EEVEE'
scene.render.resolution_x=3200
scene.render.resolution_y=1800
scene.render.resolution_percentage=100
scene.render.image_settings.file_format='PNG'
scene.render.filepath=str(PREVIEWS/'tile_decorations_catalog.png')
scene.render.film_transparent=False
scene.view_settings.view_transform='AgX'

# Export actual Blender meshes, never display tiles, type, lights or offsets.
for obj in objects:
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active=obj
    display_offset=obj.location.copy()
    obj.location=(0,0,0)
    export_path=MODELS/(obj.name+'.glb')
    bpy.ops.export_scene.gltf(filepath=str(export_path),
                             export_format='GLB',use_selection=True,use_active_scene=True,
                             export_animations=False,export_normals=True,
                             export_texcoords=True,export_yup=True,
                             export_attributes=True,export_materials='EXPORT')
    obj.location=display_offset
    payload=export_path.read_bytes()
    json_length=struct.unpack_from('<I',payload,12)[0]
    exported=json.loads(payload[20:20+json_length])
    record=next(a for a in catalog if a['id']==obj.name)
    record['source_vertex_count']=record['vertex_count']
    record['vertex_count']=sum(exported['accessors'][p['attributes']['POSITION']]['count']
                               for m in exported['meshes'] for p in m['primitives'])

manifest={'version':1,'revision':'Pebbles, grass, moss and resting fallen leaves; wind weights on living foliage',
          'tile_size':1,'coordinates':'Blender X/Y horizontal, Z up; origin at tile center and surface',
          'north':'-Y','placement_z':0,'preserveSourceScale':True,
          'configurations':{name:{'edge_mask':mask,'edges':[('N','E','S','W')[i] for i in edges]}
                            for name,mask,edges,title in CONFIGS},'assets':catalog}
# LF on every platform, as .gitattributes asks of the working tree.
(KIT/'catalog.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf-8',newline='\n')
bpy.ops.object.select_all(action='DESELECT')
bpy.context.view_layer.objects.active=objects[0]
# Share the same four-style presentations with in-place source refreshes.
import runpy
runpy.run_path(str(ROOT/'tools/present_tile_decorations.py'))
for screen in bpy.data.screens:
    for area in screen.areas:
        if area.type=='VIEW_3D':
            area.spaces.active.region_3d.view_perspective='CAMERA'
            area.spaces.active.shading.type='MATERIAL'
bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE/'tile_decorations.blend'))
print(json.dumps({'assets':len(catalog),'triangles_min':min(a['triangles'] for a in catalog),
                  'triangles_max':max(a['triangles'] for a in catalog),'blend':bpy.data.filepath}))
