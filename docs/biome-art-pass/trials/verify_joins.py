"""Check in-game wall trials against original GLBs. Reads files only.

Run from the checkout with python -B docs/biome-art-pass/trials/verify_joins.py.
The optional argument is the folder containing the 112 staged GLBs.
"""
import itertools
import json
import struct
import sys
from collections import defaultdict
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = next(p for p in Path(__file__).resolve().parents if (p / 'tools/pbr_gltf.py').is_file())
sys.path.insert(0, str(ROOT / 'tools'))
from pbr_gltf import Document

ORIGINAL = {m['name']: ROOT / 'assets' / m['source']
            for m in json.loads((ROOT / 'tools/pbr_art_pass.json').read_text())['models']}
TRIAL = ROOT / 'docs/biome-art-pass/trials'
STAGED = ROOT / 'out/biome-playtest/after/assets/custom/pbr/models'
# TileModuleGeometry.hpp, in N/E/S/W order. A set bit means exposed.
SHAPES = {'': 15, 'End': 11, 'Strip': 5, 'Corner': 3, 'Edge': 1, 'Interior': 0}
SIDES = [(1, 0), (0, 1), (1, 1), (0, 0)]
EPS = 2e-6
SAMPLES = 1025


def unit(v):
    return v / np.maximum(1e-15, np.linalg.norm(v, axis=-1, keepdims=True))


def board(v, turn, point=False):
    # Y-up glTF to the engine frame. Quarter-turns about the tile centre.
    x, h, z = v[..., 0], v[..., 1], v[..., 2]
    y = -z
    for _ in range(turn):
        x, y = float(point) - y, x
    return np.stack((x, y, h), -1)


def corners(doc):
    assert len(doc.data['meshes']) == len(doc.data['meshes'][0]['primitives']) == 1
    prim = doc.data['meshes'][0]['primitives'][0]
    assert prim.get('mode', 4) == 4
    ix = doc.accessor(prim['indices']).reshape(-1, 3)
    return {k: doc.accessor(v)[ix].astype(float) for k, v in prim['attributes'].items()}


@lru_cache(None)
def image(path):
    with Image.open(path) as im:
        return np.asarray(im.convert('RGB'))


def maps(doc):
    mat, = doc.data['materials']
    pbr = mat['pbrMetallicRoughness']
    tex = (pbr['baseColorTexture'], mat['normalTexture'], pbr['metallicRoughnessTexture'])
    assert mat['occlusionTexture']['index'] == tex[2]['index']
    assert all(t.get('texCoord', 0) == 0 for t in (*tex, mat['occlusionTexture']))
    assert pbr.get('baseColorFactor', [1]*4) == [1]*4 and pbr.get('roughnessFactor', 1) == 1
    files = tuple((doc.path.parent / doc.data['images'][doc.data['textures'][t['index']]['source']]['uri']).resolve()
                  for t in tex)
    assert len(set(files)) == 3 and len({image(p).shape for p in files}) == 1
    return files, mat['normalTexture'].get('scale', 1)


def sample(img, uv):
    # Texel centres and bilinear filtering, LOD 0. Compare in 8-bit channel units.
    h, w = img.shape[:2]
    x, y = np.clip(uv * [w, h] - .5, 0, [w-1, h-1]).T
    i, j = x.astype(int), y.astype(int)
    k, l = np.minimum(i+1, w-1), np.minimum(j+1, h-1)
    u, v = (x-i)[:, None], (y-j)[:, None]
    return ((1-v)*((1-u)*img[j, i] + u*img[j, k]) +
            v*((1-u)*img[l, i] + u*img[l, k]))


def check_model(doc, original, mask=15):
    a, b = corners(doc), corners(original)
    a['old_p'] = b['POSITION']
    assert a['POSITION'].shape == b['POSITION'].shape
    # Only sandstone may be reshaped, and only near its joined planes.
    old = board(a['old_p'], 0, True)
    fixed = np.ones(old.shape[:2], dtype=bool)
    for side, (axis, boundary) in enumerate(SIDES):
        if not mask & (1 << side):
            fixed &= abs(old[..., axis] - boundary) > .25 + EPS
    np.testing.assert_allclose(a['POSITION'][fixed], b['POSITION'][fixed], rtol=0, atol=EPS)
    uv, n, t = a['TEXCOORD_0'], a['NORMAL'], a['TANGENT']
    assert all(np.isfinite(v).all() for v in a.values())
    p = a['POSITION']
    face = np.cross(p[:, 1]-p[:, 0], p[:, 2]-p[:, 0])
    assert np.linalg.norm(face, axis=1).min() > 1e-12, f'collapsed face in {doc.path}'
    assert np.all((face*n.mean(1)).sum(1) > 0), f'reversed face in {doc.path}'
    assert uv.min() >= 0 and uv.max() <= 1
    assert abs(np.linalg.det(uv[:, 1:] - uv[:, :1])).min() > 1e-14
    assert abs((t[..., :3]*n).sum(-1)).max() < .001
    assert np.max(abs(np.linalg.norm(t[..., :3], axis=-1)-1)) < .001
    assert np.max(abs(np.linalg.norm(n, axis=-1)-1)) < .001
    assert np.all(abs(t[..., 3]) == 1)
    a['old'] = b['TEXCOORD_0']
    return a


def profile(values, axis, textures, scale, previous, count):
    # Sort the actual boundary triangle edges into a monotonic polyline.
    s = values[..., axis]
    assert len(s) == count, (count, len(s))
    flip = s[:, 1] < s[:, 0]
    values[flip] = values[flip, ::-1]
    values = values[values[:, 0, axis].argsort()]
    np.testing.assert_allclose(values[:-1, 1, :3], values[1:, 0, :3], rtol=0, atol=EPS)
    start, end = values[:, 0, axis], values[:, 1, axis]
    assert np.all(end > start)
    u = np.linspace(0, 1, SAMPLES)
    valid = (u >= start[0]-EPS) & (u <= end[-1]+EPS)
    ix = np.searchsorted(end, u).clip(max=count-1)
    f = ((u-start[ix])/(end[ix]-start[ix])).clip(0, 1)[:, None]
    data = values[ix, 0]*(1-f) + values[ix, 1]*f
    pos, uv, old, n, t, w = np.split(data, [3, 5, 7, 10, 13], axis=1)
    color, normal, orm = (sample(image(p), uv) for p in textures)
    # The first study scaled both charts toward their individual centres.
    baseline = old*.968 + np.column_stack((np.where(old[:, 0] > .5, .024, .008), np.full(len(old), .016)))
    oldmaps = [sample(image(p), baseline) for p in previous]
    n = unit(n)
    t = unit(t - n*(n*t).sum(-1, keepdims=True))
    b = np.cross(n, t) * np.where(w < 0, -1., 1.)
    d = (normal / 127.5 - 1) * [scale, scale, 1]
    mapped = unit(t*d[:, :1] + b*d[:, 1:2] + n*d[:, 2:])
    # Segment endpoints catch cracks between samples on a reshaped shoulder.
    return (valid, pos, np.hstack((color, normal, orm, *oldmaps)), n, mapped, values[..., :3], uv, textures)


def sandstone(a, turn, side, exposed, textures, scale, previous):
    p = board(a['POSITION'], turn, True)
    axis, plane = SIDES[side]
    # New shoulder vertices can also sit on an *open* face plane. The original
    # points uniquely identify each authored edge, including its two endpoints.
    old = board(a['old_p'], turn, True)
    on = abs(old[..., axis] - plane) < EPS
    assert (on.sum(1) <= 2).all()
    on &= (on.sum(1) == 2)[:, None]
    assert np.all(abs(p[..., axis][on] - plane) <= EPS)
    q = np.concatenate((p[on], a['TEXCOORD_0'][on], a['old'][on], board(a['NORMAL'][on], turn),
                        board(a['TANGENT'][on], turn), a['TANGENT'][on, 3:4]), axis=1).reshape(-1, 2, 14)
    q[..., axis] -= plane  # Compare the adjoining tile origins in one seam frame.
    # The old UV identifies the authored faces even if the new chart moved.
    cap = q[:, :, 5].mean(1) > .5
    across = 1-axis
    edges = {'cap': profile(q[cap], across, textures, scale, previous, 22)}
    assert edges['cap'][0].all(), 'cap fails to span entire joined edge'
    for j, direction in enumerate((3, 1) if across == 0 else (0, 2)):
        part = q[(~cap) & ((q[:, :, across].mean(1) > .5) == j)]
        if exposed & (1 << direction):
            edges['flank'+str(j)] = profile(part, 2, textures, scale, previous, 44)
            xyz = edges['flank'+str(j)][5]
            assert abs(xyz[0, 0, 2]) <= EPS
            endpoint = edges['cap'][5][0, 0] if j == 0 else edges['cap'][5][-1, 1]
            assert abs(xyz[-1, 1] - endpoint).max() <= EPS
        else:
            assert len(part) == 0
    return edges


def snow(a, turn, side):
    p = board(a['POSITION'].reshape(-1, 3), turn, True)
    axis, plane = SIDES[side]
    distance = p[:, axis] if not plane else 1-p[:, axis]
    assert distance.min() >= -EPS
    core = p[abs(distance) < EPS, 2]
    assert abs(core.min()) <= EPS and abs(core.max()-.8) <= EPS
    # Both cells leave .009 for the .018 mortar joint above the core.
    gap = distance[p[:, 2] > .8+EPS].min()
    assert abs(gap-.009) < EPS
    return gap


def basalt(a, mask):
    p = board(a['POSITION'], 0, True)
    # Column centres lie on a fixed staggered lattice. Odd northern centres
    # own the complete crossing hexagon, unless the north face is exposed.
    lattice = np.array([((i+.5)/6, (j + (.5 if i%2 == 0 else 0))/5)
                        for i in range(6) for j in range(5) if not (mask&1 and i%2 and j == 0)])
    delta = p[:, :, None, :2] - lattice
    delta[..., 1] /= 1.03923048454
    closest = (delta**2).sum(-1).argmin(-1)
    assert (closest == closest[:, :1]).all()
    assert (np.bincount(closest[:, 0], minlength=len(lattice)) == 28).all()
    foot = p[..., 2] < EPS
    # All six outer vertices, plus the bevel rings, must stay uncut.
    radius = np.linalg.norm(delta, axis=-1).min(-1)
    assert abs(radius[foot]-(1/9-.006)).max() < EPS
    assert (np.minimum(abs(radius-(1/9-.006)), abs(radius-(1/9-.006-.014))) < EPS).all()
    return len(lattice)


def compare(joins):
    worst = defaultdict(lambda: np.zeros(18))
    angles = defaultdict(lambda: np.ones(2))
    separation = defaultdict(float)
    counts = defaultdict(int)
    for axis in (0, 1):
        for left, right in itertools.product(joins[axis], joins[axis+2]):
            for part in left.keys() & right.keys():
                key = 'cap' if part == 'cap' else 'flank'
                a, b = left[part], right[part]
                shared = a[0] & b[0]
                assert shared.sum() > SAMPLES*.75
                counts[key] += 1
                worst[key] = np.maximum(worst[key], abs(a[2]-b[2])[shared].max(0))
                separation[key] = max(separation[key], abs(a[5]-b[5]).max())
                dots = [np.einsum('ij,ij->i', x, y)[shared].min() for x, y in zip(a[3:5], b[3:5])]
                angles[key] = np.minimum(angles[key], dots)
    print('Sandstone seam samples per profile:', SAMPLES)
    for key in ('cap', 'flank'):
        value = worst[key].reshape(6, 3).max(1)
        print(key, counts[key], 'comparisons, peak 8-bit differences (albedo, normal, ORM)')
        print('  initial trial', value[3:].round(3), 'staged', value[:3].round(3))
        print('  maximum XYZ separation at any segment endpoint, in tiles:', f'{separation[key]:.9f}')
        print('  maximum angle in degrees (vertex, mapped)', np.degrees(np.arccos(angles[key].clip(-1, 1))).round(3))
    assert counts['cap'] == 4608 and counts['flank'] > 0
    assert max(separation.values()) <= EPS, 'adjacent sandstone profiles do not coincide'
    assert max(w[:3].max() for w in worst.values()) < 3, 'sandstone albedo mismatch'
    assert max(w[3:6].max() for w in worst.values()) < 3, 'sandstone normal map mismatch'
    assert max(w[6:9].max() for w in worst.values()) < 3, 'sandstone ORM mismatch'
    assert min(v[0] for v in angles.values()) > .99999, 'sandstone geometric normal mismatch'


@lru_cache(None)
def bc7(root, path, space):
    # Mirror TextureSource.cpp and compressedTextureArtifactPath for the trial's
    # clamp-to-edge, linear/trilinear glTF sampler. Decode actual cooked images.
    rel = path.relative_to(root.resolve()).as_posix().lower()
    key = f'file:{len(rel)}:{rel}|{space}|0|0|1|5'
    digest = 14695981039346656037
    for byte in key.encode():
        digest = ((digest ^ byte)*1099511628211) % (1 << 64)
    data = (root / 'compiled-textures' / f'{digest:016x}.ktx2').read_bytes()
    fmt, _, w, h = struct.unpack_from('<IIII', data, 12)
    assert fmt == (146 if space == 'srgb' else 145)
    assert (h, w) == image(path).shape[:2]
    levels = []
    for lod in range(struct.unpack_from('<I', data, 40)[0]):
        off, length, _ = struct.unpack_from('<QQQ', data, 80+lod*24)
        mip = Image.frombytes('RGBA', (w, h), data[off:off+length], 'bcn', (7, 'BC7'))
        levels.append(np.asarray(mip)[..., :3])
        w, h = max(1, w//2), max(1, h//2)
    return levels


def check_compression(root, joins):
    if not (root / 'compiled-textures').is_dir():
        return
    # Group identical UV runs. Max(A)-min(B) and max(B)-min(A) cover the
    # entire cross product for each channel of each coincident sample.
    profiles = defaultdict(dict)
    for side, edges in joins.items():
        for edge in edges:
            for name, q in edge.items():
                uv, paths = q[6:]
                profiles[side, name][paths, uv.tobytes()] = (uv, paths)
    print('BC7 peak channel differences (albedo, normal, ORM) at actual mip levels, in 8-bit units')
    for lod in range(7):
        worst = defaultdict(lambda: np.zeros(3))
        for axis, name in itertools.product((0, 1), ('cap', 'flank0', 'flank1')):
            def samples(side):
                runs = []
                for uv, paths in profiles[side, name].values():
                    channels = [sample(bc7(root, p, space)[lod], uv)
                                for p, space in zip(paths, ('srgb', 'linear', 'linear'))]
                    runs.append(np.stack(channels))
                return np.stack(runs)
            a, b = samples(axis), samples(axis+2)
            peak = np.maximum(a.max(0)-b.min(0), b.max(0)-a.min(0)).max((1, 2))
            kind = 'cap' if name == 'cap' else 'flank'
            worst[kind] = np.maximum(worst[kind], peak)
        print('  LOD', lod, 'cap', worst['cap'].round(2), 'flank', worst['flank'].round(2))


def main(folder):
    previous, _ = maps(Document(TRIAL / 'SandstoneWall01.glb'))
    joins = defaultdict(list)
    count = defaultdict(int)
    tiles, columns, gaps = 0, 0, []
    for family in ('SandstoneWall', 'PackedSnowWall', 'BasaltWall'):
        parts = SHAPES.items() if family != 'BasaltWall' else [(f'{i:02d}_', i) for i in range(16)]
        for (suffix, mask), variant in itertools.product(parts, range(1, 5)):
            filename = f'{family}{suffix}{variant:02d}.glb'
            new = Document(folder / filename)
            textures, scale = maps(new)
            a = check_model(new, Document(ORIGINAL[Path(filename).stem]), mask if family == 'SandstoneWall' else 15)
            count[family] += 1
            tiles += len(a['POSITION'])
            if family == 'BasaltWall':
                columns += basalt(a, mask)
                continue
            # All distinct rotations, including authored turns of symmetric masks.
            for turn in range(4):
                exposed = ((mask << turn) | (mask >> (4-turn))) & 15
                for side in range(4):
                    if exposed & (1 << side):
                        continue
                    if family == 'PackedSnowWall':
                        gaps.append(snow(a, turn, side))
                    else:
                        joins[side].append(sandstone(a, turn, side, exposed, textures, scale, previous))
    print(dict(count), tiles, 'triangles; all positions, UVs and tangent frames checked')
    print('Basalt:', columns, 'complete lattice hexagons')
    print('Snow:', len(gaps), 'oriented edges, mortar width range', np.round([2*min(gaps), 2*max(gaps)], 6))
    compare(joins)
    check_compression(folder.parents[2], joins)


if __name__ == '__main__':
    main(Path(sys.argv[1]) if len(sys.argv) > 1 else STAGED)
