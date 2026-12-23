"""Bake the painted biome charts into the static game meshes.

The base colour, tangent normal, AO and roughness/metal all use UV0. Source
palettes often collapse a whole triangle onto a point or a gradient line.
The chart callback supplies UVs per triangle corner before welding vertices.
"""
import os
from pathlib import Path

import numpy as np

from pbr_gltf import ASSETS, write_glb

MAPS = ASSETS / "custom/pbr/biome"


def unit(v):
    return v / np.maximum(1e-14, np.linalg.norm(v, axis=-1, keepdims=True))


def rechart(source, prim, prepare, name):
    attrs = prim["attributes"]
    assert set(attrs) <= {"POSITION", "NORMAL", "TEXCOORD_0", "TANGENT", "_WIND"}
    assert prim.get("mode", 4) == 4 and "targets" not in prim
    ids = source.accessor(prim["indices"]).reshape(-1, 3)
    pos, norm = [source.accessor(attrs[k]).astype(float) for k in ("POSITION", "NORMAL")]
    # Retain the six projection groups used by the original PBR export. In
    # particular, the sculpted bevels must not average across opposing faces.
    a, b, c = pos[ids].transpose(1, 0, 2)
    face = np.cross(b - a, c - a)
    axis = np.argmax(abs(face), axis=1)
    group = axis * 2 + (face[np.arange(len(face)), axis] < 0)
    if "TANGENT" in attrs:  # Scenery already has authored splits.
        group.fill(0)
    uv = prepare(name, pos, norm, ids, source.accessor(attrs["TEXCOORD_0"]))
    assert uv.shape == (*ids.shape, 2) and uv.min() >= 0 and uv.max() <= 1, name
    # Check chart area at loader precision. Split mirrored faces before averaging
    # tangents to keep the tangent space continuous inside each chart.
    uv = uv.astype(float)
    p = pos[ids]
    e1, e2 = p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]
    du, dv = (uv[:, 1] - uv[:, 0]).T
    ds, dt = (uv[:, 2] - uv[:, 0]).T
    det = du * dt - dv * ds
    packed = uv.astype("<f4").astype(float)
    assert (abs(np.linalg.det(packed[:, 1:] - packed[:, :1])) > 1e-14).all(), f"{name}: collapsed chart"
    t = unit((e1 * dt[:, None] - e2 * dv[:, None]) / det[:, None])
    b = unit((e1 * ds[:, None] - e2 * du[:, None]) / det[:, None])
    w = np.where((np.cross(norm[ids], t[:, None]) * b[:, None]).sum(-1) < 0, -1, 1)
    keys = np.column_stack((ids.ravel(), uv.reshape(-1, 2), w.ravel(), np.repeat(group, 3)))
    keys, ix = np.unique(keys, axis=0, return_inverse=True)
    ix = ix.ravel()
    idx = keys[:, 0].astype(int)
    n = norm[idx]
    axis_normal = unit(n)
    tangent = np.zeros_like(n)
    np.add.at(tangent, ix, np.repeat(t, 3, axis=0))
    tangent = unit(tangent - axis_normal * (tangent * axis_normal).sum(1, keepdims=True))
    assert np.allclose(np.linalg.norm(tangent, axis=1), 1, atol=1e-5), name
    assert abs((n * tangent).sum(1)).max() < 1e-5, name
    arrays = {"POSITION": pos[idx], "NORMAL": n, "TEXCOORD_0": keys[:, 1:3],
              "TANGENT": np.column_stack((tangent, keys[:, 3]))}
    if "_WIND" in attrs:
        arrays["_WIND"] = source.accessor(attrs["_WIND"])[idx]
    return arrays, ix


def bake(source, destination_path, stem, prepare, name):
    output = Path(destination_path)
    original = source.data
    assert len(original["meshes"]) == 1 and "skins" not in original and "animations" not in original
    data = {k: original[k] for k in ("nodes", "scene", "scenes")}
    data.update(asset={"version": "2.0", "generator": "Sokoban / tools/biome_mesh.py"},
                accessors=[], bufferViews=[])
    binary = bytearray()

    def append(values, indices=False):
        raw = values.astype("<u4" if indices else "<f4").tobytes()
        data["bufferViews"].append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(raw)})
        binary.extend(raw)
        width = 1 if indices else values.shape[1]
        a = {"bufferView": len(data["bufferViews"]) - 1, "componentType": 5125 if indices else 5126,
             "count": len(values), "type": "SCALAR" if width == 1 else f"VEC{width}"}
        if width == 3:
            a.update(min=values.min(0).tolist(), max=values.max(0).tolist())
        data["accessors"].append(a)
        return len(data["accessors"]) - 1

    triangles = before = after = 0
    mesh = original["meshes"][0]
    prims = []
    for prim in mesh["primitives"]:
        arrays, ids = rechart(source, prim, prepare, name)
        attrs = {k: append(v) for k, v in arrays.items()}
        prims.append({"attributes": attrs, "indices": append(ids, True), "material": prim["material"]})
        before += original["accessors"][prim["attributes"]["POSITION"]]["count"]
        after += len(arrays["POSITION"])
        triangles += len(ids) // 3
    data["meshes"] = [{"name": mesh.get("name", name), "primitives": prims}]
    data["samplers"] = [{"magFilter": 9729, "minFilter": 9987, "wrapS": 33071, "wrapT": 33071}]
    prefix = Path(os.path.relpath(MAPS, output.parent)).as_posix()
    data["images"] = [{"uri": f"{prefix}/{stem}_{k}.png", "mimeType": "image/png"}
                      for k in ("albedo", "normal", "orm")]
    data["textures"] = [{"source": i, "sampler": 0} for i in range(3)]
    data["materials"] = []
    for mat in original["materials"]:
        assert "emissiveTexture" not in mat and mat.get("alphaMode", "OPAQUE") == "OPAQUE"
        data["materials"].append({
            "name": mat.get("name", stem), "doubleSided": mat.get("doubleSided", False),
            "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicRoughnessTexture": {"index": 2}},
            "normalTexture": {"index": 1, "scale": .68}, "occlusionTexture": {"index": 2, "strength": .6}})
    write_glb(output, data, binary)
    return {"name": name, "source": source.path.relative_to(ASSETS).as_posix(),
            "output": output.relative_to(ASSETS).as_posix(), "triangles": triangles,
            "source_vertices": before, "output_vertices": after, "surface_triangles": {stem: triangles}}
