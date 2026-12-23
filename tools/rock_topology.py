"""Reduce the two playable rocks after painting, retaining UV islands and contacts."""
import numpy as np


def lighten(rock, target):
    mesh = rock.data
    mesh.calc_loop_triangles()
    loops = np.array([t.loops[:] for t in mesh.loop_triangles])
    positions = np.array([v.co[:] for v in mesh.vertices])
    verts = np.array([v.vertex_index for v in mesh.loops])
    uv = np.array([v.uv[:] for v in mesh.uv_layers.active.data])
    normals = np.array([v.vector[:] for v in mesh.corner_normals])
    # A contraction always ends at an existing sample. Lock split UVs,
    # the resting foot and all support points of the bounding box.
    pinned = (positions[:, 2] < 1e-5)
    pinned[positions.argmax(axis=0)] = True
    pinned[positions.argmin(axis=0)] = True
    first = np.zeros(len(positions), dtype=int)
    first[verts] = np.arange(len(verts))
    pinned[verts[np.any(uv != uv[first[verts]], axis=1)]] = True
    pinned[verts[np.linalg.norm(normals - normals[first[verts]], axis=1) > .003]] = True

    def area(ids):
        a, b, c = uv[ids].transpose(1, 0, 2)
        return (b[:, 0]-a[:, 0])*(c[:, 1]-a[:, 1]) - (b[:, 1]-a[:, 1])*(c[:, 0]-a[:, 0])

    def surface(ids):
        a, b, c = positions[verts[ids]].transpose(1, 0, 2)
        return np.cross(b-a, c-a)

    # Prioritize short edges in flat bevels. Only contract disjoint
    # neighbourhoods in each batch. Preserve topology and both windings.
    while len(loops) > target:
        faces = verts[loops]
        neighbours = [set() for _ in positions]
        incident = [[] for _ in positions]
        for i, face in enumerate(faces):
            for v in face:
                incident[v].append(i)
                neighbours[v].update(face)
        for i, row in enumerate(neighbours):
            row.discard(i)
        fr, to = np.array([(i, j) for i, row in enumerate(neighbours) if not pinned[i]
                           for j in sorted(row) if not pinned[j] and len(row & neighbours[j]) == 2],
                          dtype=int).reshape(-1, 2).T
        if not len(fr):
            break
        length = np.linalg.norm(positions[fr]-positions[to], axis=1)
        bend = np.linalg.norm(normals[first[fr]]-normals[first[to]], axis=1)
        cost = length * (.05 + bend)
        taken = set()
        drop = np.zeros(len(loops), dtype=bool)
        count = len(loops)
        for k in cost.argsort():
            i, j = fr[k], to[k]
            if i in taken or j in taken or cost[k] > .009:
                continue
            ids = np.array(incident[i])
            split = np.any(faces[ids] == j, axis=1)
            if split.sum() != 2:
                continue
            keep = ids[~split]
            old = loops[keep]
            new = np.where(verts[old] == i, first[j], old)
            if np.any(area(old) * area(new) <= 0):
                continue
            f, g = surface(old), surface(new)
            size = np.linalg.norm(g, axis=1)
            if np.any((f*g).sum(1) < .65 * np.linalg.norm(f, axis=1) * size):
                continue
            if np.any((normals[new].mean(axis=1)*g).sum(1) <= .01 * size):
                continue
            loops[keep] = new
            drop[ids[split]] = True
            taken.update(neighbours[i] | neighbours[j])
            count -= 2
            if count <= target:
                break
        if not drop.any():
            break
        loops = loops[~drop]

    used, inverse = np.unique(verts[loops], return_inverse=True)
    uv_name = mesh.uv_layers.active.name
    mesh.clear_geometry()
    mesh.from_pydata(positions[used].tolist(), [], inverse.reshape(-1, 3).tolist())
    mesh.update()
    layer = mesh.uv_layers.new(name=uv_name)
    layer.data.foreach_set('uv', uv[loops].astype('f').ravel())
    mesh.shade_smooth()
    split = normals[loops]
    geometric = surface(loops)
    geometric /= np.linalg.norm(geometric, axis=1, keepdims=True)
    # A few tiny bevels at the scar inherited weighted normals pointing
    # behind the face. Prevent inverted lighting on those triangles.
    bad = (split.mean(1)*geometric).sum(1) <= 0
    split[bad] = geometric[bad, None, :]
    mesh.normals_split_custom_set(split.reshape(-1, 3).tolist())
    mesh.update()
    print(rock.name, len(loops), 'game triangles')
