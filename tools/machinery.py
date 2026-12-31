"""Shared paint, bevels and glTF export for the wooden machines.

Run this file to rebuild the shared finish from the machinery paint sheet.
All parts except the moving belt and signal lenses share a single draw
material. Leave room at the borders of each chart for the mip chain.
"""
from itertools import product
from math import cos, sin

import numpy as np
from PIL import Image

from biome_details import INSET, field, publish
from biome_wall_materials import mix, smooth
from biome_mesh import unit
from pbr_gltf import ASSETS, write_glb

MAPS = ASSETS / "custom/pbr/machinery"
LAYERS = ("albedo", "normal", "orm")
PAINT = ASSETS / 'custom/source/biome/machinery.png'
GRID = (4, 4)
# Source swatch, midpoint sRGB, contrast, roughness and metalness.
FINISH = {
    "wood":         (0, (148,  79,  51), .46, .83, 0),
    "wood_light":   (1, (163, 101,  61), .39, .81, 0),
    "wood_dark":    (2, (115,  65,  46), .45, .84, 0),
    "black":        (6, ( 33,  29,  35), .24, .85, 0),
    "iron":         (4, ( 82,  79,  91), .55, .64, .23),
    "iron_light":   (5, (146, 141, 139), .71, .55, .32),
    "iron_dark":    (6, ( 53,  49,  57), .74, .71, .18),
    "brass":        (8, (202, 148,  70), .69, .56, .25),
    "brass_dark":   (9, (130,  85,  46), .65, .64, .20),
    "green":       (12, ( 74, 106,  61), .43, .82, 0),
    "green_light": (13, ( 79, 111,  65), .46, .82, 0),
    "rail":         (7, ( 63,  61,  68), .83, .64, .26),
    "tank":        (11, (166,  53,  36), .79, .57, .12),
    "stud":         (8, (218, 164,  81), .72, .52, .23),
    "guide":        (7, ( 79,  78,  83), .88, .66, .26),
    "sleeper":      (3, (130,  76,  48), .44, .83, 0),
}
TIMBER = {"wood", "wood_light", "wood_dark", "sleeper", "green", "green_light"}


def finishes(sheet, size):
    v, u = (np.indices((size, size)) + .5) / size
    for name, (source, rgb, strength, roughness, metal) in FINISH.items():
        brush = field(sheet, source, size)
        marks = brush - brush.mean(axis=(0, 1))
        paint = rgb + marks*strength
        # Break up the waxed edges with the same brush marks as the surface.
        dab = marks[..., 0] / 40
        if name == "stud":
            # A little pool of light high on the turned brass cap.
            radius = np.hypot(u-.5, v-.5)
            shadow = .40*smooth(.31, .51, radius) + .15*smooth(.38, .95, v)
            paint = mix(paint, (96, 54, 31), shadow)
            shine = np.hypot((u-.35)*.75, v-.29) + .035*dab
            paint = mix(paint, (255, 227, 158), .91*smooth(.24, .055, shine))
        if name in ("green", "green_light", "sleeper", "guide"):
            # These faces use a whole square each. Roll the color off into
            # the joins and catch a broken stroke on one long edge.
            edge = np.minimum(v, 1-v) + .018*dab
            across = np.minimum(u, 1-u) + .008*dab
            shade = .33*smooth(.19, -.02, edge) + .27*smooth(.10, 0, across)
            if name == "sleeper":
                # Soft contact shadows from the rails above each tie.
                shade += .26*smooth(.124, .044, abs(abs(u-.5) - .25))
            # Keep the guide's harder iron edge. Painted boards catch a softer light.
            edge_strength = .72 if name in TIMBER else 1
            paint = mix(paint, (37, 27, 34), shade*edge_strength)
            glint = smooth(.015, .064, edge)*smooth(.15, .07, edge)
            paint += (glint*(15+7*dab)*(v < .5)*edge_strength)[..., None]
        profile = "wood" if name in TIMBER else "ice" if metal else "soil"
        yield paint, profile, roughness, metal


def export(name, parts, materials=None, textures=()):
    """Each part is (finish, vertex arrays, indices), in glTF coordinates.

    Optional glTF materials keyed by finish can override the shared paints.
    Their texture indices refer to the supplied sequence of image URIs.
    """
    binary, views, accessors = bytearray(), [], []
    images = [{"uri": uri} for uri in textures]
    surfaces, primitives = [], []

    def append(key, values):
        indices = key == "indices"
        assert not indices or values.max() < 65536
        raw = values.astype("<u2" if indices else "<f4").tobytes()
        accessor = {"bufferView": len(views), "componentType": 5123 if indices else 5126,
                    "count": len(values), "type": "SCALAR" if indices else f"VEC{values.shape[1]}"}
        if key == "POSITION":
            accessor.update(min=values.min(0).tolist(), max=values.max(0).tolist())
        accessors.append(accessor)
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(raw)})
        binary.extend(raw)
        binary.extend(bytes(-len(binary) % 4))
        return len(views) - 1

    for finish, attrs, indices in parts:
        primitives.append({"attributes": {k: append(k, v) for k, v in attrs.items()},
                           "indices": append("indices", indices), "material": len(surfaces)})
        if materials and finish in materials:
            surfaces.append(materials[finish])
            continue
        pbr = {}
        mat = {"name": finish, "pbrMetallicRoughness": pbr}
        if finish in ("stop", "link"):
            # The link lens alone picks up the cart's live plate color.
            mat["emissiveFactor"] = [.20, .005, .002] if finish == "stop" else [.4]*3
            pbr.update(metallicFactor=.06, roughnessFactor=.38,
                       baseColorFactor=[1, .04, .02, 1] if finish == "stop" else [1]*4)
        else:
            base = len(images)
            images.extend({"uri": f"../machinery/{finish}_{k}.png"} for k in LAYERS)
            pbr.update(baseColorTexture={"index": base}, metallicRoughnessTexture={"index": base+2})
            ice = finish == "ice"
            if ice:
                mat["alphaMode"] = "BLEND"
            mat.update(normalTexture={"index": base+1, "scale": .16 if ice else .27},
                       occlusionTexture={"index": base+2, "strength": .45 if ice else .7})
        surfaces.append(mat)
    write_glb(MAPS.parent / "models" / f"{name}.glb", {
        "asset": {"version": "2.0", "generator": "Sokoban / tools/machinery.py"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": name}],
        "meshes": [{"name": name, "primitives": primitives}],
        "accessors": accessors, "bufferViews": views, "images": images,
        "textures": [{"source": i} for i in range(len(images))], "materials": surfaces,
    }, binary)


class Model:
    def __init__(self):
        self.parts = {}

    def face(self, paint, points, uv=None, normals=None):
        p = np.asarray(points, float)
        edges = np.roll(p, -1, axis=0) - p
        normal = unit(np.cross(edges[0], edges[1]))
        if uv is None:
            # Run the grain down the longest edge of a timber.
            u = unit(edges[np.argmax(np.linalg.norm(edges, axis=1))])
            chart = p @ np.stack((u, np.cross(normal, u))).T
            # Narrow parts take a strip of paint to keep the scale of the
            # brush strokes even across the broad faces and the bevels.
            uv = .5 + (chart - .5*(chart.max(0) + chart.min(0))) / np.ptp(chart, axis=0).max()
        uv = np.asarray(uv, float)
        finish = paint
        if paint in FINISH:
            row, col = divmod(list(FINISH).index(paint), GRID[0])
            uv = (uv*(1-2*INSET) + INSET + [col, row]) / GRID
            finish = "fittings"
        n = np.broadcast_to(normal, p.shape) if normals is None else np.asarray(normals, float)
        # Keep the glTF tangent frame split along creases and grain changes.
        t, b = np.linalg.solve(uv[1:3] - uv[0], p[1:3] - p[0])
        tangent = unit(t - n*(n @ t)[:, None])
        sign = np.sign(np.cross(n, tangent) @ b)
        vertices, indices = self.parts.setdefault(finish, ([], []))
        start = len(vertices)
        vertices.extend(np.column_stack((p, n, uv, tangent, sign)))
        for i in range(2, len(p)):
            indices.extend((start, start+i-1, start+i))

    def box(self, paint, center, size, bevel=0, angle=0, top=None, flip=False):
        half = np.array(size) / 2
        c, s = cos(angle), sin(angle)
        rotation = np.array([[c, 0, -s], [0, 1, 0], [s, 0, c]])
        assert 0 <= bevel < min(half)
        inner = half - bevel

        def side(points, outward):
            p = np.array(points)
            if np.dot(np.cross(p[1]-p[0], p[2]-p[0]), outward) < 0:
                p = p[::-1]
            if np.count_nonzero(outward) > 1:
                # Ease the chamfer into its neighbours but keep the broad faces flat.
                adjacent = np.sign(p) * np.isclose(abs(p), half)
                normals = unit(.74*adjacent + .26*unit(np.asarray(outward)))
                self.face(paint, p @ rotation + center, normals=normals @ rotation)
            elif top and outward[1] == 1:
                uv = .5 + .5*p[:, (0, 2)] / inner[[0, 2]]
                if size[0] < size[2]:
                    uv = uv[:, ::-1]
                self.face(top, p @ rotation + center, 1-uv if flip else uv)
            else:
                self.face(paint, p @ rotation + center)

        # Six flat faces, then twelve edge strips and eight clipped corners.
        axes = np.eye(3)
        for i in range(3):
            a, b, d = np.roll(axes, -i, axis=0)
            for sign in (-1, 1):
                side([sign*a*half + (u*b+v*d)*inner
                      for u, v in ((-1,-1), (1,-1), (1,1), (-1,1))], sign*a)
            if bevel:
                for u, v in product((-1, 1), repeat=2):
                    end = u*b + v*d
                    side([(end+k*a)*inner + face*bevel
                          for k, face in ((1, u*b), (-1, u*b), (-1, v*d), (1, v*d))], end)
        if bevel:
            for signs in product((-1, 1), repeat=3):
                side((inner + axes*bevel)*signs, signs)

    def primitives(self):
        for finish, (vertices, indices) in self.parts.items():
            v = np.asarray(vertices, "<f4")
            assert np.isfinite(v).all() and np.all(np.abs(v[:, 11]) == 1)
            assert np.allclose(np.linalg.norm(v[:, 3:6], axis=1), 1)
            assert np.allclose(np.linalg.norm(v[:, 8:11], axis=1), 1)
            attrs = dict(zip(("POSITION", "NORMAL", "TEXCOORD_0", "TANGENT"),
                             np.split(v, (3, 6, 8), axis=1)))
            yield finish, attrs, np.array(indices)

    def write(self, name, materials=None, textures=()):
        export(name, self.primitives(), materials, textures)


if __name__ == "__main__":
    MAPS.mkdir(parents=True, exist_ok=True)
    publish("fittings", finishes(Image.open(PAINT).convert("RGB"), 192), GRID, 256, MAPS)
