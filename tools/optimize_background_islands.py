"""Budget the game's painted background meshes after Blender writes the GLB.

Operate on the exported triangles so the editable kit, its socket positions,
the near meshes used to build the distant assemblies, and hand edits survive.
TEXCOORD_0 and TEXCOORD_1 carry the actual linear paint and the surface ID.
"""
import numpy as np

from pbr_gltf import Document, write_glb


def shells(vertices, triangles):
    """Connected by position, even on flat facets with separate paint at every corner."""
    group = np.arange(len(vertices))
    a, b, c = triangles.T
    left, right = np.r_[a, b], np.r_[b, c]
    while True:
        i, j = group[left], group[right]
        if np.array_equal(i, j):
            break
        np.minimum.at(group, np.maximum(i, j), np.minimum(i, j))
        while not np.array_equal(group, group[group]):
            group = group[group]
    low = np.full_like(vertices, np.inf)
    high = -low
    np.minimum.at(low, group, vertices)
    np.maximum.at(high, group, vertices)
    return group, low[group], high[group]


def face_normals(vertices, faces):
    a, b, c = vertices[faces].transpose(1, 0, 2)
    n = np.cross(b - a, c - a)
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-15)


def reduce_shells(v, tris, fixed, group, span, leaf, target):
    """Move corners only to existing neighbours. Use plane distance to choose
    short runs of nearly coplanar triangles before corners on the silhouette.
    A pass never moves two corners of the same face independently.
    """
    n = len(v)
    ids = np.arange(n)
    kept = np.arange(len(tris))
    original = face_normals(v, tris)
    cost_scale = np.maximum(.2, np.minimum(span, 1.5))
    while len(tris) > target:
        edge = np.vstack((tris[:, :2], tris[:, 1:], tris[:, (2, 0)]))
        x, y = edge.T
        codes, degree = np.unique(np.minimum(x, y) * n + np.maximum(x, y), return_counts=True)
        lo, hi = codes // n, codes % n
        a, b = np.r_[lo, hi], np.r_[hi, lo]
        # Preserve each lobe. Restrict an open strip to shortening its
        # boundary along the curve, never moving it into the interior.
        incidence = np.r_[degree, degree]
        boundary = incidence == 1
        num = np.bincount(a[boundary], minlength=n)
        locked = fixed | ((num > 0) & (num != 2))
        locked[a[incidence > 2]] = True
        size = np.bincount(group[tris[:, 0]], minlength=n)
        small = size[group] <= np.where(leaf, 8, 4)
        active = ~locked[a] & ~small[a] & ((num[a] == 0) | boundary)
        if not active.any():
            break
        normal = face_normals(v, tris)
        gram = np.zeros((n, 3, 3))
        planes = normal[:, :, None] * normal[:, None, :]
        for ix in tris.T:
            np.add.at(gram, ix, planes)
        # Extra perpendicular planes keep the outline on open leaves.
        tangents = v[a[boundary]] - v[b[boundary]]
        tangents /= np.maximum(1e-10, np.linalg.norm(tangents, axis=1, keepdims=True))
        np.add.at(gram, a[boundary], np.eye(3) - tangents[:, :, None] * tangents[:, None, :])
        src, dst = a[active], b[active]
        d = v[dst] - v[src]
        err = np.einsum('ij,ijk,ik->i', d, gram[src], d) + .06 * np.einsum('ij,ij->i', d, d)
        err /= cost_scale[src]
        # Retain the destination's attributes. Ties go to the lower vertex ID.
        best = np.full(n, np.inf)
        np.minimum.at(best, src, err)
        move = ids.copy()
        hit = err == best[src]
        move[src[hit]] = dst[hit]
        neighbour = np.full(n, np.inf)
        np.minimum.at(neighbour, a, best[b])
        take = (move != ids) & (best <= neighbour)
        equal = (best[a] == best[b]) & (a > b)
        take[a[equal]] = False
        # Exact budget comes after preserving topology. Reject a collapse
        # that turns another face inside out, flattens it or doubles it.
        move[~take] = ids[~take]
        test = move[tris]
        x, y, z = test.T
        keep = (x != y) & (y != z) & (z != x)
        direction = face_normals(v, test)
        invalid = keep & ((direction * original[kept]).sum(axis=1) < .45)
        p, q, r = np.sort(test, axis=1).T
        _, inv, counts = np.unique((p * n + q) * n + r, return_inverse=True, return_counts=True)
        invalid |= keep & (counts[inv.ravel()] > 1)
        take[tris[invalid].ravel()] = False
        chosen = ids[take]
        if not len(chosen):
            break
        limit = (len(tris) - target + 1) // 2
        chosen = chosen[np.argsort(best[chosen], kind='stable')[:limit]]
        # A short tubular vine can fold onto itself without creating a
        # duplicated face. Reject moves introducing a third face at an edge.
        # Recheck the final subset after trimming to the target size.
        while len(chosen):
            remap = ids.copy()
            remap[chosen] = move[chosen]
            test = remap[tris]
            x, y, z = test.T
            keep = (x != y) & (y != z) & (z != x)
            face = test[keep]
            p, q = np.vstack((face[:, :2], face[:, 1:], face[:, (2, 0)])).T
            code = np.minimum(p, q) * n + np.maximum(p, q)
            _, inv, incidence = np.unique(code, return_inverse=True, return_counts=True)
            # Existing nonmanifold edges on the original column joins are
            # immovable. Ignore their unchanged incidence.
            over = incidence[inv.ravel()] > 2
            if not over.any():
                break
            over &= ~np.isin(code, codes[degree > 2])
            affected = over.reshape(3, -1).any(axis=0)
            if not affected.any():
                break
            chosen = chosen[~np.isin(chosen, tris[keep][affected].ravel())]
        if not len(chosen):
            break
        tris = test
        x, y, z = tris.T
        ok = (x != y) & (y != z) & (z != x)
        kept, tris = kept[ok], tris[ok]
    return tris, kept


def compact(attrs, indices, target, tree):
    vertices, rep, weld = np.unique(attrs['POSITION'].astype(float), axis=0,
                                    return_index=True, return_inverse=True)
    weld = weld.ravel()
    faces = weld[indices]
    group, low, high = shells(vertices, faces)
    span = np.max(high - low, axis=1)
    surface = np.rint(attrs['TEXCOORD_1'][:, 1] * 8).astype(int)
    mixed = np.zeros(len(vertices), bool)
    mixed[weld[surface != surface[rep[weld]]]] = True
    # A tree retains all bark and roots, including the strands reaching down
    # its cliff. An island retains its connected column structure, the rock
    # drift seeds and all their attachment geometry exactly.
    if tree:
        fixed = np.isin(surface[rep], [3, 4])
        # Keep the two ends of each long, hanging strand.
        vertical = (high[:, 1] - low[:, 1]) > 2 * np.max((high - low)[:, (0, 2)], axis=1)
        fixed |= vertical & ((vertices[:, 1] == high[:, 1]) | (vertices[:, 1] == low[:, 1]))
        # The visible outline combines many separate bunches. Lock their
        # collective support points in a range of directions.
        directions = np.indices((5, 5, 5)).reshape(3, -1) - 2
        fixed[np.argmax(vertices @ directions, axis=0)] = True
    else:
        fixed = span > 6.0
    if '_GROUND_DEBRIS' in attrs:
        rock = np.zeros(len(vertices), bool)
        rock[group[weld[attrs['_GROUND_DEBRIS'].ravel() != 0]]] = True
        fixed |= rock[group]
    fixed[np.argmin(vertices, axis=0)] = True
    fixed[np.argmax(vertices, axis=0)] = True
    fixed[faces[mixed[faces].any(axis=1)].ravel()] = True
    changed, kept = reduce_shells(vertices, faces, fixed, group, span, surface[rep] == 8, target)
    # Smooth islands carry the paint and normal of each retained sample.
    # A flat facet keeps its own paint and gets a normal for the new plane.
    ix = indices[kept]
    moved = faces[kept] != changed
    flat = np.all(np.ptp(attrs['NORMAL'][ix], axis=1) < 1e-5, axis=1)
    source = np.where(moved & ~flat[:, None], rep[changed], ix)
    result = {name: values[source] for name, values in attrs.items()}
    result['POSITION'][:] = vertices[changed]
    # Preserve custom canopy shading. On an altered corner facing away from
    # its new triangle, rotate only as far as needed to face outward.
    normals = result['NORMAL']
    altered = moved.any(axis=1)
    geometric = face_normals(vertices, changed)[:, None, :]
    refit = flat & altered
    normals[refit] = geometric[refit]
    cosine = (normals * geometric).sum(axis=2, keepdims=True)
    repair = (~flat & altered)[:, None, None] & (cosine < .08)
    if tree:
        # Broadleaf bunches have hand-leaned canopy normals. Keep those
        # where the original triangle was already tilted in the same way.
        original = face_normals(vertices, faces[kept])[:, None, :]
        repair &= (attrs['NORMAL'][ix] * original).sum(axis=2, keepdims=True) >= .08
    normals += np.where(repair, (.18 - cosine) * geometric, 0)
    normals[:] = np.where(repair, normals / np.maximum(1e-10, np.linalg.norm(normals, axis=2, keepdims=True)), normals)
    rows = {name: np.ascontiguousarray(a.reshape(-1, a.shape[-1])) for name, a in result.items()}
    data = np.concatenate([a.view(np.uint8) for a in rows.values()], axis=1)
    key = np.ascontiguousarray(data).view(np.dtype(('V', data.shape[1]))).ravel()
    _, first, remap = np.unique(key, return_index=True, return_inverse=True)
    return {k: a[first] for k, a in rows.items()}, remap.reshape(-1, 1).astype(indices.dtype)


def optimize_export(path, output=None):
    """Return the final triangle count, skipping ponds, separate rocks and low-cost kits."""
    doc = Document(path)
    data = doc.data
    prim = data['meshes'][0]['primitives'][0]
    ix = prim['indices']
    count = data['accessors'][ix]['count'] // 3
    tree = path.stem.startswith('BackgroundTree')
    far = path.stem.endswith('_far')
    threshold = 3200 if tree else 4000 if far else 8000
    if count < threshold or path.stem == 'BackgroundPond' or path.stem.endswith('_rocks'):
        return count
    target = min(round(.95 * threshold), round(.65 * count))
    attrs = {k: doc.accessor(i, normalized=False) for k, i in prim['attributes'].items()}
    indices = doc.accessor(ix, normalized=False).reshape(-1, 3)
    reduced, indices = compact(attrs, indices, target, tree)
    binary = bytearray()
    arrays = {i: reduced[k] for k, i in prim['attributes'].items()}
    arrays[ix] = indices
    assert len(arrays) == len(data['accessors']) == len(data['bufferViews'])
    for index in sorted(arrays):
        a = data['accessors'][index]
        view = data['bufferViews'][a['bufferView']]
        values = arrays[index]
        assert not a.get('byteOffset') and not view.get('byteStride')
        assert np.isfinite(values).all()
        a['count'] = len(values)
        if 'min' in a:
            a['min'], a['max'] = values.min(axis=0).tolist(), values.max(axis=0).tolist()
        binary.extend(b'\0' * (-len(binary) % 4))
        view['byteOffset'], view['byteLength'] = len(binary), values.nbytes
        binary.extend(values.tobytes())
    write_glb(output or path, data, bytes(binary))
    return len(indices) // 3
