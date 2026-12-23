"""Collect mesh geometry evidence. Run from any directory with Python 3.10+ and NumPy."""
import csv
import json
import math
import struct
from collections import Counter, defaultdict

import numpy as np

from pbr_gltf import ASSETS, ROOT, Document

OUT = ROOT / "out/mesh-audit"
DOC = ROOT / "docs/mesh-audit"


def read_json(path):
    return json.loads(path.read_bytes())


def write_rows(path, rows):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, list(rows[0]), lineterminator="\n")
        w.writeheader()
        w.writerows(rows)


def records():
    manifest = read_json(ASSETS / "manifest.json")
    art = read_json(ROOT / "tools/pbr_art_pass.json")
    models = {r["name"]: r for r in manifest["models"]}
    entries = [dict(model=a["name"], path=models[a["name"]]["path"], source=a["source"],
                    kind=models[a["name"]].get("geometry", "static")) for a in art["models"]]
    assert len(entries) == len(models) == len(manifest["models"])
    for a in art["attachments"]:
        path = models[a["model"]]["attachments"][a["slot"]]["path"]
        entries.append(dict(model=a["name"], path=path, source=a["source"], kind="attachment"))
    assert len(entries) == len(models) + sum(len(r.get("attachments", [])) for r in models.values())
    assert len(set(e["model"] for e in entries)) == len(entries)
    return entries


def library(entries):
    """Read container metadata only. A glTF may contain no geometry or many mesh objects."""
    registered, source = defaultdict(list), defaultdict(list)
    for r in entries:
        registered[r["path"]].append(r["model"])
        source[r["source"]].append(r["model"])
    animation = {a["path"] for a in read_json(ASSETS / "manifest.json")["animations"]}
    attachments = {e["path"] for e in entries if e["kind"] == "attachment"}
    inventory = []
    formats = Counter()
    for p in sorted(ASSETS.rglob("*")):
        ext = p.suffix.lower()
        if ext in {".fbx", ".obj", ".blend"}:
            formats[ext] += 1
        if ext not in {".glb", ".gltf"}:
            continue
        path = p.relative_to(ASSETS).as_posix()
        if ext == ".glb":
            with p.open("rb") as f:
                magic, version, size, n, chunk = struct.unpack("<4sIII4s", f.read(20))
                assert magic == b"glTF" and version == 2 and chunk == b"JSON", path
                d = json.loads(f.read(n))
        else:
            d = read_json(p)
        meshes = d.get("meshes", [])
        triangles = vertices = other = 0
        for mesh in meshes:
            for prim in mesh["primitives"]:
                v = d["accessors"][prim["attributes"]["POSITION"]]["count"]
                vertices += v
                ct = d["accessors"][prim["indices"]]["count"] if "indices" in prim else v
                mode = prim.get("mode", 4)
                if mode == 4:
                    triangles += ct // 3
                elif mode in (5, 6):
                    triangles += max(ct - 2, 0)
                else:
                    other += 1
        role = ("attachment" if path in attachments else "registered" if path in registered
                else "source" if path in source else "animation" if path in animation
                else "other custom" if path.startswith("custom/") else "other pack")
        inventory.append(dict(path=path, role=role, runtime_ids="|".join(registered.get(path, [])),
                              source_for="|".join(source.get(path, [])), animation_input=int(path in animation),
                              meshes=len(meshes), triangles=triangles, vertices=vertices,
                              non_triangle_primitives=other))
    paths = {r["path"] for r in inventory}
    assert set(registered) <= paths and set(source) <= paths, (set(registered) | set(source)) - paths
    write_rows(DOC / "library.csv", inventory)
    print("Container roles", Counter(r["role"] for r in inventory), "Other formats", formats, flush=True)


def components(points, triangles):
    """Find connected sets after welding *positions* for measurement only."""
    parent = np.arange(len(points))
    a, b, c = triangles.T
    first, second = np.r_[a, b], np.r_[b, c]
    while True:
        x, y = parent[first], parent[second]
        diff = x != y
        if not diff.any():
            break
        np.minimum.at(parent, np.maximum(x[diff], y[diff]), np.minimum(x[diff], y[diff]))
        while not np.array_equal(parent, parent[parent]):
            parent = parent[parent]
    lo = np.full_like(points, np.inf)
    hi = -lo
    np.minimum.at(lo, parent, points)
    np.maximum.at(hi, parent, points)
    small = (hi - lo).max(axis=1) <= np.ptp(points, axis=0).max() * 4 / 96
    roots = parent[a]
    used = np.unique(roots)
    return dict(parts=len(used), small_parts=small[used].sum(), small_part_tris=small[roots].sum())


def footprint(points, cross):
    """Best projected area per triangle across four overhead views with independent fits."""
    best = np.zeros(len(cross))
    for angle in [22.5, 112.5, 202.5, 292.5]:
        s, c = math.sin(math.radians(angle)), math.cos(math.radians(angle))
        k = math.sqrt(.5)
        view = np.array([[c, 0, -s], [-k*s, k, -k*c], [k*s, k, k*c]])
        span = np.ptp(points @ view[:2].T, axis=0).max()
        best = np.maximum(best, np.abs(cross @ view[2]) * (.5 * (96 / span)**2))
    return dict(subpixel96_pct=round((best < 1).mean() * 100, 1),
                subpixel192_pct=round((best < .25).mean() * 100, 1))


def mesh_offsets(doc):
    """Bind space for a skin, accumulated rigid translations for static parts."""
    nodes = doc.data["nodes"]
    parents = {child: i for i, nd in enumerate(nodes) for child in nd.get("children", [])}
    offsets = {}
    for i, nd in enumerate(nodes):
        if "mesh" not in nd:
            continue
        assert nd["mesh"] not in offsets, doc.path
        offset = np.zeros(3)
        if "skin" not in nd:
            while i is not None:
                rigid = nodes[i]
                assert "matrix" not in rigid
                assert np.allclose(rigid.get("scale", [1, 1, 1]), 1, atol=1e-5)
                assert np.allclose(rigid.get("rotation", [0, 0, 0, 1]), [0, 0, 0, 1], atol=1e-5)
                offset += rigid.get("translation", [0, 0, 0])
                i = parents.get(i)
        offsets[nd["mesh"]] = offset
    assert len(offsets) == len(doc.data["meshes"])
    return offsets


def measure(entry):
    doc = Document(ASSETS / entry["path"])
    positions, indices, attrs = [], [], set()
    offset = 0
    translations = mesh_offsets(doc)
    for m, mesh in enumerate(doc.data["meshes"]):
        for prim in mesh["primitives"]:
            assert prim.get("mode", 4) == 4
            attrs.update(prim["attributes"])
            xyz = doc.accessor(prim["attributes"]["POSITION"]).astype(float)
            xyz += translations[m]
            tri = doc.accessor(prim["indices"]).reshape(-1, 3).astype(np.int64)
            assert np.isfinite(xyz).all() and tri.min() >= 0 and tri.max() < len(xyz)
            positions.append(xyz)
            indices.append(tri + offset)
            offset += len(xyz)
    points = np.vstack(positions)
    tris = np.vstack(indices)
    a, b, c = points[tris].transpose(1, 0, 2)
    cross = np.cross(b-a, c-a)
    zero = np.all(cross == 0, axis=1)
    welded, inverse = np.unique(points, axis=0, return_inverse=True)
    faces = inverse.reshape(-1)[tris]
    nonzero = np.sort(faces[~zero], axis=1)
    duplicate = len(nonzero) - len(np.unique(nonzero, axis=0))
    same_winding = 0
    if duplicate:
        oriented = faces[~zero]
        start = np.argmin(oriented, axis=1)[:, None]
        ordered = np.take_along_axis(oriented, (start + np.arange(3)) % 3, axis=1)
        same_winding = len(ordered) - len(np.unique(ordered, axis=0))
    return dict(**entry, triangles=len(tris), vertices=len(points), positions=len(welded),
                primitives=len(indices), zero_area=zero.sum(), coincident_extra=duplicate,
                same_winding_extra=same_winding,
                **components(welded, faces), **footprint(points, cross),
                attributes="|".join(sorted(a for a in attrs if a.startswith(("_", "JOINTS", "COLOR")))))


if __name__ == "__main__":
    entries = records()
    metrics = [measure(e) for e in entries]
    write_rows(OUT / "metrics.csv", metrics)
    print(len(metrics), "entries,", sum(r["triangles"] for r in metrics), "triangles", flush=True)
    library(entries)
