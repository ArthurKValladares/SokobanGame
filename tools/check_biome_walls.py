"""Check the six additional joined wall kits in the production asset tree.

Run python -B tools/check_biome_walls.py. The general PBR checker verifies
the bake against its inputs. This check independently tests the geometry
and texture profiles that can actually meet on the board.
"""
import json
from collections import defaultdict

import numpy as np

from biome_charts import JOINS
from biome_walls import FAMILIES
from pbr_art_ownership import generated_output
from pbr_gltf import ASSETS, ROOT, Document


def corners(doc):
    mesh, = doc.data["meshes"]
    prim, = mesh["primitives"]
    indices = doc.accessor(prim["indices"]).reshape(-1, 3)
    return tuple(doc.accessor(prim["attributes"][k])[indices].astype(float)
                 for k in ("POSITION", "NORMAL", "TEXCOORD_0"))


def sample(maps, uv):
    """Bilinear samples at 65 points per segment, in 8-bit channel units."""
    t = np.linspace(0, 1, 65)[None, :, None]
    points = (uv[:, :1] * (1 - t) + uv[:, 1:] * t).reshape(-1, 2)
    x, y = (points * [maps.shape[1], maps.shape[0]] - .5).T
    i, j = x.astype(int), y.astype(int)
    a, b = (x - i)[:, None], (y - j)[:, None]
    return ((1 - b) * ((1 - a)*maps[j, i] + a*maps[j, i+1])
            + b * ((1 - a)*maps[j+1, i] + a*maps[j+1, i+1]))


def border(vertices, axis, plane):
    hits = abs(vertices[..., axis] - plane) < 1e-6
    assert not (hits.sum(1) == 3).any(), "Hidden face on a shared edge"
    rows = hits & (hits.sum(1) == 2)[:, None]
    return vertices[rows].reshape(-1, 2, vertices.shape[2])


def shell_profiles(edges, across, sign, cap, cuts, maps, profiles):
    # Every strip is compared with a fixed unit grid. This catches gaps,
    # changes in subdivision and even cracks smaller than the sample pitch.
    top = edges[:, :, 1].min(1) >= cap - 1e-6
    floor = edges[:, :, 1].max(1) <= 1e-6
    flanks = edges[~(floor | top)]

    def record(label, pairs, axis, direction, extent):
        assert len(pairs) == cuts, f"{label} has {len(pairs)} segments, expected {cuts}"
        pairs = pairs.copy()
        flip = (pairs[:, 0, axis] - pairs[:, 1, axis]) * direction > 0
        pairs[flip] = pairs[flip, ::-1]
        pairs = pairs[(pairs[:, 0, axis] * direction).argsort()]
        expected = np.linspace(0, extent, cuts + 1)
        np.testing.assert_allclose(pairs[..., axis] * direction,
                                   np.stack((expected[:-1], expected[1:]), -1), atol=1e-6, rtol=0)
        samples = sample(maps, pairs[:, :, 6:8])
        profiles[label].append(samples)
        if label != "side":
            profiles[label].append(samples[::-1])

    record("top", edges[top], across, sign, 1.)
    record("base", edges[floor], across, sign, 1.)
    for edge in (0, sign):
        side = flanks[abs(flanks[:, 0, across] - edge) < 1e-6]
        if len(side):
            assert np.max(abs(side[:, :, across] - edge)) < 1e-6
            record("side", side, 1, 1, cap)


def rope_profiles(edges, across, sign, maps, profiles):
    # The ropes on two open faces run in opposite directions along the
    # perimeter. Compare their physical end rings in the outward frame.
    ends = edges[edges[:, :, 6].mean(1) > 2/3]
    for side in (0, 1):
        for height in (.30, .76):
            mask = ((abs(ends[:, 0, across]*sign - side) < .05)
                    & (abs(ends[:, 0, 1] - height) < .05))
            ring = ends[mask]
            if not len(ring):
                continue
            assert len(ring) == 6
            flip = ring[:, 0, 6] > ring[:, 1, 6]
            ring[flip] = ring[flip, ::-1]
            ring = ring[ring[:, 0, 6].argsort()]
            angle = np.arange(7)*np.pi/3
            target = np.stack((.0112-.012*np.cos(angle), .012*np.sin(angle)), -1)
            coords = ring[..., [across, 1]] * [sign, 1] - [side, height]
            coords[..., 0] *= (1 - 2*side)
            np.testing.assert_allclose(coords, np.stack((target[:-1], target[1:]), 1), atol=1e-6)
            profiles["rope"].append(sample(maps, ring[:, :, 6:8]))


def check_family(prefix, kind, specs):
    profiles = defaultdict(list)
    kits = triangles = edges_checked = 0
    for shape, joins in JOINS.items():
        for variant in range(1, 5):
            name = f"{prefix}{shape}{variant:02}"
            spec = specs[name]
            doc = Document(ASSETS / generated_output(spec))
            if kits == 0:
                maps = np.concatenate([np.asarray(doc.image(i)) for i in range(3)], -1)
            p, n, uv = corners(doc)
            source, normal, _ = corners(Document(ASSETS / spec["source"]))
            assert p.shape == source.shape
            geometric = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
            assert np.all((geometric * n.mean(1)).sum(-1) > 0), f"Collapsed or flipped face on {name}"
            assert abs(np.linalg.det(uv[:, 1:] - uv[:, :1])).min() > 1e-14, name
            kits += 1
            triangles += len(p)
            edges_checked += len(joins)
            if kind in ("ice", "ruin", "slate"):
                np.testing.assert_array_equal(source, p)
                np.testing.assert_array_equal(normal, n)
                core = uv[..., 0] > 2/3
                gap = {"ice": .016, "slate": .005, "ruin": 0.}[kind]
                for axis, plane in joins:
                    # The rubble beneath the masonry and the outer slabs
                    # are separate meshes. Test the slab faces themselves.
                    width = 2*abs(p[..., axis][~core] - plane).min()
                    assert abs(width - gap) < 1e-6, f"{name} joint {width}, expected {gap}"
                continue
            visible = source[:, :, 1].max(1) > 1e-6 if kind == "adobe" else np.ones(len(p), bool)
            movement = np.linalg.norm(p - source, axis=-1)
            assert movement[visible].max() < (.005 if kind == "palisade" else .08), name
            dist = np.ones(movement.shape)
            for axis, plane in joins:
                dist = np.minimum(dist, abs(source[:, :, axis] - plane))
                edges = border(np.concatenate((p, n, uv), -1), axis, plane)
                assert np.all(abs(edges[:, :, 3+axis]) < 1e-6)
                across, sign = 2-axis, 1 if axis == 2 else -1
                if kind == "palisade":
                    rope_profiles(edges, across, sign, maps, profiles)
                else:
                    cap, cuts = (.97, 9) if kind == "hedge" else (1., 23)
                    shell_profiles(edges, across, sign, cap, cuts, maps, profiles)
            assert not np.any((dist > .18) & visible[:, None] & (movement > 0))
    expected = {"palisade": {"rope": 80}, "adobe": {"top": 96, "base": 96, "side": 40},
                "hedge": {"top": 96, "base": 96, "side": 40}}
    assert {k: len(v) for k, v in profiles.items()} == expected.get(kind, {})
    for label, runs in profiles.items():
        peak = np.ptp(runs, axis=0).max(0).reshape(3, 3).max(1)
        assert np.all(peak <= [1e-3, 1.01, 1.01]), f"{prefix} {label} albedo/normal/ORM mismatch {peak}"
    print(f"{prefix}: {kits} models, {triangles} triangles, {edges_checked} joined edges")


if __name__ == "__main__":
    plan = json.loads((ROOT / "tools/pbr_art_pass.json").read_text(encoding="utf-8"))
    models = {m["name"]: m for m in plan["models"]}
    for family, material in FAMILIES.items():
        check_family(family, material, models)
