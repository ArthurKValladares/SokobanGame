"""Bake the intact platform and the rigid-shard break clip into one glTF."""
import io
from math import cos, sin
from collections import defaultdict

import numpy as np
from PIL import Image, ImageDraw

from pbr_gltf import ASSETS, write_glb


def terracotta():
    """Worn border, mineral flecks and fine cracks that run off the major breaks."""
    rng = np.random.default_rng(431)
    size = 512
    y, x = np.mgrid[:size, :size] / size
    edge = np.minimum.reduce([x, 1 - x, y, 1 - y])

    def noise(n):
        field = Image.fromarray(rng.standard_normal((n, n)).astype("f"))
        return np.array(field.resize((size, size), Image.Resampling.BICUBIC))

    patina = noise(7) * 8 + noise(23) * 5 + noise(83) * 3 + noise(size) * 4
    patina -= 42 * (noise(205) > 1.85)
    patina += 24 * (noise(160) > 1.65)
    patina -= 28 * ((edge > .055) & (edge < .082))
    patina += 58 * ((edge > .061) & (edge < .074) & (noise(65) > -1))
    patina += 22 * (edge < .039)
    pixels = [222, 148, 98] + patina[:, :, None]
    image = Image.fromarray(np.clip(pixels, 0, 255).astype("uint8"))
    draw = ImageDraw.Draw(image)
    for line in [
        [(22, 32), (15, 25), (16, 22), (9, 15)],
        [(57, 17), (64, 22), (68, 21), (76, 27)],
        [(69, 49), (78, 58), (84, 57), (89, 62)],
        [(50, 72), (46, 78), (48, 83), (42, 90)],
        [(29, 61), (23, 58), (17, 59), (14, 57)],
    ]:
        path = [(round(u * size / 100), round(v * size / 100)) for u, v in line]
        draw.line([(u, v + 2) for u, v in path], (235, 169, 110), 4)
        for i in range(3):
            draw.line(path[i:i + 2], (86, 46, 35), 5 - 2 * i)
    png = io.BytesIO()
    image.save(png, format="PNG")
    return png.getvalue()


def build():
    # Shared fracture paths in hundredths of a tile. Work around the perimeter,
    # splitting again at the branches rather than cutting straight radial wedges.
    a, b, c, d = (37, 40), (67, 47), (31, 63), (55, 71)
    west = [(0, 38), (15, 36), (22, 32), a]
    north = [(52, 0), (57, 17), (47, 25), (49, 29), a]
    east = [(100, 31), (92, 30), (86, 35), (79, 34), b]
    foot = [(65, 100), (61, 87), (64, 84), d]
    ab = [a, (51, 44), (55, 42), b]
    bd = [b, (59, 60), (60, 65), d]
    dc = [d, (46, 70), (38, 65), c]
    ca = [c, (36, 53), (33, 50), a]
    right = [(100, 78), (84, 73), (81, 66), (73, 64), b]
    left = [(0, 72), (19, 63), (22, 66), c]
    low = [(18, 100), (28, 84), (25, 79), c]
    pieces = [
        ((26, 17), [(0, 3), (3, 0)] + north + west[-2::-1]),
        ((70, 21), north[::-1] + [(95, 0), (100, 5)] + east + ab[-2:0:-1]),
        ((88, 50), east[::-1] + right[:-1]),
        ((78, 84), right[::-1] + [(100, 97), (97, 100)] + foot + bd[-2:0:-1]),
        ((43, 85), foot[::-1] + low + dc[-2:0:-1]),
        ((12, 81), low[::-1] + [(5, 100), (0, 95)] + left[:-1]),
        ((16, 51), west + ca[-2::-1] + left[-2::-1]),
        ((49, 56), ab[:-1] + bd[:-1] + dc[:-1] + ca[:-1]),
    ]

    rng = np.random.default_rng(234)
    faces = defaultdict(list)
    pivots = []
    # glTF is Y-up. A rigid weight per vertex keeps the ceramic pieces solid.
    def point(xy, h):
        return np.array([xy[0], h, -xy[1]])

    def triangle(material, p, q, r):
        normal = np.cross(q - p, r - p)
        normal /= np.linalg.norm(normal)
        for v in (p, q, r):
            faces[material].append((v, normal, (v[0], -v[2]), (len(pivots) - 1, 0, 0, 0)))

    for core, path in pieces:
        center = np.array(core) / 100
        pivots.append(point(center, .07))
        rim = np.array(path) / 100
        delta = center - rim
        inward = delta / np.linalg.norm(delta, axis=1)[:, None]
        # Narrow the seams below the chipped lip so the slab still looks joined.
        inset = rim + inward * rng.uniform(.006, .011, (len(path), 1))
        top = rng.uniform(.132, .14)
        rings = [
            [point(p + v * rng.uniform(.008, .015), top) for p, v in zip(inset, inward)],
            [point(p, top - rng.uniform(.012, .026)) for p in inset],
            [point(p + v * .002, .046) for p, v in zip(rim, inward)],
            [point(p + v * rng.uniform(.014, .041), rng.uniform(0, .016)) for p, v in zip(inset, inward)],
        ]
        for i in range(len(path)):
            j = (i + 1) % len(path)
            triangle(0, point(center, top), rings[0][i], rings[0][j])
            assert faces[0][-1][1][1] > 0, (core, path[i], path[j])
            triangle(4, point(center, .004), rings[-1][j], rings[-1][i])
            outer = any(rim[i, k] == rim[j, k] in (0, 1) for k in (0, 1))
            for layer, (upper, lower) in enumerate(zip(rings, rings[1:])):
                material = (1, 2, 3)[layer] if outer else (1, 4, 4)[layer]
                triangle(material, upper[i], lower[i], lower[j])
                triangle(material, upper[i], lower[j], upper[j])

    # Splinters start inside the lip. Their quicker tumble and wider arcs
    # break up the silhouette as the larger slabs fall.
    for core in [a, b, c, d, (49, 29), (81, 66), (15, 36), (28, 84), (51, 44)]:
        pivot = point(np.array(core) / 100, .082)
        pivots.append(pivot)
        p, q, r, s = pivot + np.array([
            [-.035, -.017, -.016], [.040, -.019, -.014],
            [.006, -.009, .031], [0, .034, .004]])
        triangle(2, p, q, r)
        triangle(3, p, s, q)
        triangle(1, q, s, r)
        triangle(2, r, s, p)

    data = dict(asset=dict(version="2.0"), accessors=[], bufferViews=[])
    binary = bytearray()

    def view(raw):
        binary.extend(b"\0" * (-len(binary) % 4))
        data["bufferViews"].append(dict(buffer=0, byteOffset=len(binary), byteLength=len(raw)))
        binary.extend(raw)
        return len(data["bufferViews"]) - 1

    def accessor(values, kind, component=5126):
        values = np.array(values, dtype="<f4" if component == 5126 else "<u2")
        data["accessors"].append(dict(bufferView=view(values.tobytes()), type=kind,
            componentType=component, count=len(values), min=values.min(axis=0).tolist(),
            max=values.max(axis=0).tolist()))
        return len(data["accessors"]) - 1

    data["images"] = [dict(bufferView=view(terracotta()), mimeType="image/png")]
    data["textures"] = [dict(source=0)]
    data["materials"] = []
    primitives = []
    shades = [("Fired stone", [.77, .72, .69]), ("Bevel", [1, 1, 1]),
              ("Edge", [.60, .52, .48]), ("Foot", [.32, .27, .27]),
              ("Fracture", [.10, .085, .095])]
    for index, (name, color) in enumerate(shades):
        pbr = dict(baseColorTexture=dict(index=0), metallicFactor=0, roughnessFactor=.86,
                   baseColorFactor=color + [1])
        data["materials"].append(dict(name=name, pbrMetallicRoughness=pbr))
        position, normal, uv, joints = zip(*faces[index])
        attributes = dict(POSITION=accessor(position, "VEC3"), NORMAL=accessor(normal, "VEC3"),
                          TEXCOORD_0=accessor(uv, "VEC2"), JOINTS_0=accessor(joints, "VEC4", 5123),
                          WEIGHTS_0=accessor([(1, 0, 0, 0)] * len(position), "VEC4"))
        primitives.append(dict(attributes=attributes, material=index,
                               indices=accessor(np.arange(len(position))[:, None], "SCALAR", 5123)))

    data["meshes"] = [dict(primitives=primitives)]
    data["nodes"] = [dict(name="Floor", mesh=0, skin=0), dict(name="Rig", children=[])]
    clip = dict(name="Crumble", samplers=[], channels=[])
    inverse_bind = []
    t = np.linspace(0, .60, 19)
    time = accessor(t[:, None], "SCALAR")
    for i, pivot in enumerate(pivots):
        node = len(data["nodes"])
        data["nodes"][1]["children"].append(node)
        data["nodes"].append(dict(name=f"Shard{i}", translation=pivot.tolist()))
        matrix = np.eye(4)
        matrix[3, :3] = -pivot
        inverse_bind.append(matrix.flatten())
        chip = i >= len(pieces)
        age = np.maximum(0, t - rng.uniform(0, .08))
        outward = (pivot - [.5, .07, -.5]) * (3.6 if chip else 1.45)
        outward[1] = rng.uniform(1.0, 2.1) if chip else rng.uniform(-.30, .53)
        positions = pivot + np.outer(age, outward)
        positions[:, 1] -= 8.8 * age ** 2
        axis = rng.standard_normal(3)
        axis /= np.linalg.norm(axis)
        speed = rng.uniform(10, 19) if chip else rng.uniform(3.8, 7.8)
        rotations = [[*(axis * sin(a)), cos(a)] for a in age * speed / 2]
        scale = 1 - .99 * np.clip((age - .28) / .23, 0, 1) ** 2
        for path, values in [("translation", positions), ("rotation", rotations),
                             ("scale", np.repeat(scale[:, None], 3, axis=1))]:
            clip["channels"].append(dict(sampler=len(clip["samplers"]), target=dict(node=node, path=path)))
            clip["samplers"].append(dict(input=time, output=accessor(
                values, "VEC4" if path == "rotation" else "VEC3")))
    data["animations"] = [clip]
    data["skins"] = [dict(skeleton=1, joints=data["nodes"][1]["children"],
                          inverseBindMatrices=accessor(inverse_bind, "MAT4"))]
    data["scenes"] = [dict(nodes=[0, 1])]
    data["scene"] = 0
    write_glb(ASSETS / "custom/models/crumbling_floor.glb", data, binary)


if __name__ == "__main__":
    build()
