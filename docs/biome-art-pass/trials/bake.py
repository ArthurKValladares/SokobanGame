"""Rebuild only this study's six models and their companion maps from the painted PNGs."""
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "tools"))
import make_terrain_layers as terrain
from biome_charts import charts
from biome_mesh import unit
from pbr_gltf import ASSETS, Document, write_glb

PAIRS = {
    "sandstone": ("SandstoneWall01", "SceneryCanyonHoodoo"),
    "snow": ("PackedSnowWall01", "TileDecorationSnowDriftEdge01"),
    "basalt": ("BasaltWall15_01", "SceneryVolcanicBasaltSteps"),
}
MODELS = {m["name"]: ASSETS / m["path"] for m in json.loads((ASSETS / "manifest.json").read_text())["models"]}


def companions(stem, folder=HERE):
    # Isolate the two charts. Reflect into the high-pass filter's margins to
    # avoid a false crease between the cap and wall, or across the outer edge.
    rgb = np.asarray(Image.open(folder / f"{stem}_albedo.png").convert("RGB"))
    assert rgb.shape[1] == 2 * rgb.shape[0]
    results = []
    for region in np.hsplit(rgb, 2):
        # Local +V is up on the model, opposite to the terrain encoder's rows.
        padded = np.pad(region[::-1], ((64, 64), (64, 64), (0, 0)), "symmetric")
        maps = terrain.encode(padded, "snow" if stem == "snow" else "rock")
        results.append([channel[64:-64, 64:-64][::-1] for channel in maps])
    normal, orm = [np.hstack(charts) for charts in zip(*results)]
    assert normal.shape == orm.shape == rgb.shape
    n = normal / 127.5 - 1
    assert abs(np.linalg.norm(n, axis=2) - 1).max() < .008 and n[:, :, 2].min() > 0
    assert not orm[:, :, 2].any() and np.ptp(orm[:, :, 0]) and np.ptp(orm[:, :, 1])
    for suffix, image in (("normal", normal), ("orm", orm)):
        terrain.save_image(folder / f"{stem}_{suffix}.png", image)
    print(stem, "normal XY mean", round(np.linalg.norm(n[:, :, :2], axis=2).mean(), 3),
          "ORM mean", (orm.mean((0, 1)) / 255).round(3))


def rechart(name, source, prepare=None):
    pr = source.data["meshes"][0]["primitives"][0]
    a = pr["attributes"]
    assert set(a) <= {"POSITION", "NORMAL", "TEXCOORD_0", "TEXCOORD_1", "TANGENT"}
    ids = source.accessor(pr["indices"]).reshape(-1, 3)
    pos, norm = [source.accessor(a[key]).astype(float) for key in ("POSITION", "NORMAL")]
    original = source.accessor(a["TEXCOORD_0"])
    if prepare is not None:
        uv = prepare(name, pos, norm, ids, original)
    else:
        uv = charts(name, pos[ids], original[ids])
    p = pos[ids]
    assert uv.min() > 0 and uv.max() < 1
    assert np.all((uv[:, :, 0] > .5) == (uv[:, :1, 0] > .5))
    # Build an explicit tangent frame in the new chart. Split mirrored seams,
    # accumulate like the engine, then orthogonalize against authored normals.
    e1, e2 = p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]
    du, dv = (uv[:, 1] - uv[:, 0]).T
    ds, dt = (uv[:, 2] - uv[:, 0]).T
    det = du * dt - dv * ds
    assert np.all(abs(det) > 1e-14), name
    t = unit((e1 * dt[:, None] - e2 * dv[:, None]) / det[:, None])
    b = unit((e1 * ds[:, None] - e2 * du[:, None]) / det[:, None])
    w = np.where((np.cross(norm[ids], t[:, None]) * b[:, None]).sum(-1) < 0, -1, 1)
    keys = np.column_stack((ids.ravel(), uv.reshape(-1, 2), w.ravel()))
    keys, ix = np.unique(keys, axis=0, return_inverse=True)
    idx = keys[:, 0].astype(int)
    n = norm[idx]
    tangent = np.zeros_like(n)
    np.add.at(tangent, ix, np.repeat(t, 3, axis=0))
    tangent = unit(tangent - n * (tangent * n).sum(1, keepdims=True))
    assert abs(np.linalg.norm(tangent, axis=1) - 1).max() < .0001
    assert abs((n * tangent).sum(1)).max() < .0001
    return {"POSITION": pos[idx], "NORMAL": n, "TEXCOORD_0": keys[:, 1:3],
            "TANGENT": np.column_stack((tangent, keys[:, 3]))}, ix


def model(stem, name, *, destination=None, prefix="", prepare=None):
    src = Document(MODELS[name])
    assert len(src.data["meshes"]) == len(src.data["meshes"][0]["primitives"]) == 1
    arrays, indices = rechart(name, src, prepare)
    data = {key: src.data[key] for key in ("nodes", "scene", "scenes")}
    data.update(asset={"version": "2.0", "generator": "Biome art study / bake.py"},
                accessors=[], bufferViews=[])
    binary = bytearray()

    def append(values, kind):
        raw = values.astype("<u4" if kind == "SCALAR" else "<f4").tobytes()
        data["bufferViews"].append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(raw)})
        binary.extend(raw)
        a = {"bufferView": len(data["bufferViews"]) - 1, "componentType": 5125 if kind == "SCALAR" else 5126,
             "count": len(values), "type": kind}
        if kind == "VEC3":
            a.update(min=values.min(0).tolist(), max=values.max(0).tolist())
        data["accessors"].append(a)
        return len(data["accessors"]) - 1

    attrs = {key: append(values, f"VEC{values.shape[1]}") for key, values in arrays.items()}
    pr = {"attributes": attrs, "indices": append(indices, "SCALAR"), "material": 0}
    data["meshes"] = [{"name": name, "primitives": [pr]}]
    data["samplers"] = [{"magFilter": 9729, "minFilter": 9987, "wrapS": 33071, "wrapT": 33071}]
    data["images"] = [{"uri": f"{prefix}{stem}_{k}.png", "mimeType": "image/png"} for k in ("albedo", "normal", "orm")]
    data["textures"] = [{"source": i, "sampler": 0} for i in range(3)]
    data["materials"] = [{"name": stem, "doubleSided": src.data["materials"][0].get("doubleSided", False),
                          "pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                                  "metallicRoughnessTexture": {"index": 2}},
                          "normalTexture": {"index": 1, "scale": .68},
                          "occlusionTexture": {"index": 2, "strength": .6}}]
    path = destination or HERE / f"{name}.glb"
    write_glb(path, data, binary)
    trial = Document(path)
    for key in ("POSITION", "NORMAL"):
        def corners(doc):
            prim = doc.data["meshes"][0]["primitives"][0]
            return doc.accessor(prim["attributes"][key])[doc.accessor(prim["indices"]).ravel()]
        expected = arrays[key][indices].astype("<f4") if prepare else corners(src)
        np.testing.assert_array_equal(expected, corners(trial))
    assert trial.image(0).size == trial.image(1).size == trial.image(2).size
    print(name, len(indices) // 3, "triangles verified")


if __name__ == "__main__":
    for stem, pair in PAIRS.items():
        if "--models-only" not in sys.argv:
            companions(stem)
        for name in pair:
            model(stem, name)
