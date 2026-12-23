"""Register the six additional wall kits in the biome material bake.

Each GLB keeps its placement, triangle count, visible features and joins.
Continuous plaster and topiary bodies need shared edge profiles. Mortared
masonry keeps its authored joints and the posts keep their natural gaps.
"""
import numpy as np

from biome_charts import JOINS
from biome_mesh import unit
from biome_wall_materials import FACE, PAD, PANELS, SIZE, prepare as prepare


FAMILIES = {"AdobeWall": "adobe", "IceBlockWall": "ice", "LogPalisadeWall": "palisade",
            "MossyRuinWall": "ruin", "StackedSlateWall": "slate", "HedgeWall": "hedge"}


def supports(name):
    return name.startswith(tuple(FAMILIES))


def fit_body(pos, normals, ids, body, joins, hedge):
    """Undo the rounded profiles only near joined edges. Match even when
    the next tile turns away and its open-side margin disappears.
    """
    if not joins:
        return
    cuts = 9 if hedge else 23
    height = .97 if hedge else 1.
    radius = .12 if hedge else .09
    verts = np.unique(ids[body])
    start = pos[verts].copy()
    distance = np.min([abs(start[:, axis] - side) for axis, side in joins], axis=0)
    strength = np.clip(1 - distance / .18, 0, 1)
    strength = strength * strength * (3 - 2*strength)
    edge = distance < 1e-6

    # Find each border vertex in the source cube's known cross section.
    # The sides, top and (for the hedge) bottom round through different radii.
    for axis, side in joins:
        cross = 2 - axis
        sign = 1 if cross == 0 else -1
        low = 0 if (cross, 0) in joins else .03
        high = 1 if (cross, sign) in joins else .97
        h = np.linspace(0, 1, cuts + 1)
        grid = [np.column_stack((h, np.ones_like(h)))]
        if hedge:
            grid.append(np.column_stack((h, np.zeros_like(h))))
        if low:
            grid.append(np.column_stack((np.zeros_like(h), h)))
        if high < 1:
            grid.append(np.column_stack((np.ones_like(h), h)))
        ideal = np.unique(np.vstack(grid), axis=0) * [1, height]
        raw = ideal * [high - low, 1] + [low, 0]
        lower = radius*.6 if hedge else 0
        q = np.clip(raw, [low+radius if low else 0, lower],
                    [high-radius if high < 1 else 1, height-radius])
        delta = raw - q
        scale = np.where(delta < 0, [radius, lower or radius], radius)
        length = np.linalg.norm(delta / scale, axis=1, keepdims=True)
        rounded = q + delta / np.where(length < 1e-9, 1, length)
        # Only the closest border controls each shoulder. The exact ends
        # are shared grid coordinates, including every hidden bottom edge.
        mask = (abs(start[:, axis] - side) <= distance + 1e-8) & (strength > 0)
        observed = start[mask][:, [cross, 1]] * [sign, 1]
        dist = np.linalg.norm(observed[:, None] - rounded[None, :], axis=-1)
        nearest = dist.argmin(1)
        assert dist[edge[mask]].min(1).max() < 2e-6
        assert len(np.unique(nearest[edge[mask]])) == len(ideal)
        target = observed + (ideal - rounded)[nearest]
        target[edge[mask]] = ideal[nearest[edge[mask]]]
        pos[np.ix_(verts[mask], [cross, 1])] = (observed + (target-observed)*strength[mask, None]) * [sign, 1]
    # Reconstruct normals around the changed shoulders. The joined top
    # and bottom have vertical normals up to the common corner vertex.
    smooth_body(pos, normals, ids[body], verts, strength)
    seam = verts[edge]
    p = pos[seam]
    upward = p[:, 1] >= height - 1e-6
    downward = (p[:, 1] < 1e-6) & hedge
    normals[seam[upward]] = (0, 1, 0)
    normals[seam[downward]] = (0, -1, 0)
    for axis, side in JOINS["Interior"]:
        if (axis, side) in joins:
            continue
        on = (abs(p[:, axis]-side) < 1e-6) & ~upward & ~downward
        normals[seam[on]] = 0
        normals[seam[on], axis] = 1 if side == 1 or (axis == 2 and side == 0) else -1


def smooth_body(pos, normals, triangles, verts, strength):
    _, weld = np.unique(pos.astype("<f4"), axis=0, return_inverse=True)
    a, b, c = pos[triangles].transpose(1, 0, 2)
    fn = np.cross(b - a, c - a)
    totals = np.zeros_like(pos)
    np.add.at(totals, weld.ravel()[triangles.ravel()], np.repeat(unit(fn), 3, axis=0))
    current = normals[verts]
    normals[verts] = unit(current + (unit(totals[weld.ravel()[verts]]) - current) * strength[:, None])


def plaster_base(pos, normals, ids, bottom, body, joins):
    """Restore the hidden base using the 23×23 source grid. The source
    rounding collapses multiple rows of this grid onto the same perimeter,
    creating zero-area triangles. Match the plaster's actual outer ring.
    """
    free = np.setdiff1d(ids[bottom], ids[~bottom])
    assert len(free) >= 24**2 and bottom.sum() == 2 * 23**2
    x, z = np.meshgrid(np.linspace(0, 1, 24), np.linspace(0, 1, 24))
    base = np.stack((x, np.zeros_like(x), -z), -1)
    side = pos[ids[body]]
    ring = np.unique(side[side[..., 1] == 0], axis=0)
    for axis, value in JOINS["Interior"]:
        if (axis, value) in joins:
            continue
        cross = 2 - axis
        diff = abs(ring[:, cross] - (.5 if cross == 0 else -.5))
        exterior = ring[abs(ring[:, axis] - value) <= .5 - diff + 1e-6]
        assert len(exterior) == 24
        border = base[:, 23*value] if axis == 0 else base[-23*value, :]
        border[:] = exterior[np.argsort(exterior[:, cross] * (1 if cross == 0 else -1))]
    # Smoothly extend the corner offsets to the inside of the base.
    for axis, lines in [(0, base), (2, base.transpose(1, 0, 2))]:
        a, b = lines[1:-1, :1, axis], lines[1:-1, -1:, axis]
        lines[1:-1, 1:-1, axis] = a + (b-a) * np.linspace(0, 1, 24)[None, 1:-1]
    grid = free[:24**2].reshape(24, 24)
    pos[grid] = base
    normals[grid] = (0, -1, 0)
    a, b, c, d = grid[:-1, :-1], grid[:-1, 1:], grid[1:, :-1], grid[1:, 1:]
    ids[bottom] = np.stack((a, c, b, b, c, d), -1).reshape(-1, 3)


def ropes(pos, normals, uv, joins):
    """The Blender ropes have a tiny sinusoidal offset in Z even at
    their ends. Set both six-sided rings to the same height and normals.
    """
    for axis, side in joins:
        i = np.flatnonzero((uv[:, 0] > .75) & (abs(pos[:, axis] - side) < 1e-6))
        if not len(i):
            continue
        cross = 2 - axis
        center = .5 if cross == 0 else -.5
        outward = np.sign(pos[i, cross] - center)
        angle = np.rint((uv[i, 0] - .75)*24) * (np.pi/3)
        level = np.where(pos[i, 1] > .5, .76, .30)
        pos[i, 1] = level + .012*np.sin(angle)
        normals[i, axis] = 0
        normals[i, cross] = outward*np.cos(angle)
        normals[i, 1] = np.sin(angle)


def charts(name, pos, normals, ids, original):
    prefix = next(p for p in FAMILIES if name.startswith(p))
    kind = FAMILIES[prefix]
    joins = JOINS[name[len(prefix):-2]]
    source_u = original[ids, 0].mean(1)
    if kind == "adobe":
        bottom = pos[ids, 1].max(1) < 1e-6
        body = ((source_u < .4375) | (source_u > .5)) & ~bottom
        fit_body(pos, normals, ids, body, joins, False)
        plaster_base(pos, normals, ids, bottom, body, joins)
        # Do not pull the vertical plaster normals down onto the underside.
        foot = np.unique(ids[body & (pos[ids, 1].min(1) == 0)])
        foot = foot[pos[foot, 1] == 0]
        normals[foot, 1] = 0.
        normals[foot] = unit(normals[foot])
    elif kind == "hedge":
        # The shape generator's darker core is shaded by height. Leaf
        # polygons on the same swatch carry separate hand-varied shades.
        core = (abs(original[:, 0] - .3125) < 1e-6) & (abs(original[:, 1]-.878+.252*pos[:, 1]) < 1e-5)
        body = core[ids].all(1)
        assert body.sum() == 162*(6-len(joins))
        fit_body(pos, normals, ids, body, joins, True)
    elif kind == "palisade":
        ropes(pos, normals, original, joins)

    p = pos[ids]
    x, y, z = p.transpose(2, 0, 1)
    f = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
    assert np.linalg.norm(f, axis=1).min() > 1e-12
    axis = abs(f).argmax(1)
    along = np.where((axis == 0)[:, None], -z, x)
    flat = axis == 1
    # Box UVs for broad faces and the bevels where palette UVs collapse.
    u = np.where(flat[:, None], x, along)
    v = np.where(flat[:, None], 1 + z, 1 - y)
    if kind == "palisade":
        index = np.digitize(source_u, [.5, .75])
        u = (original[ids, 0] - np.array([0., .5, .75])[index, None]) * np.array([2., 4., 4.])[index, None]
        v = original[ids, 1]
    elif kind == "hedge":
        index = np.floor(source_u * 8).astype(int)
        leaf = ~body
        # Give each cut leaf room across the painted ramp, retaining the
        # original palette's shade and reserving the darker interior.
        u[leaf] = .06 + .88*u[leaf]
        # Orient the residual planar gradient with the authored shade
        # gradient so they cannot cancel on individual faces of a leaf.
        shade = original[ids[leaf], 1]
        plane = v[leaf]
        du = np.diff(u[leaf], axis=1)

        def area(ramp):
            dv = np.diff(ramp, axis=1)
            return du[:, 0]*dv[:, 1] - du[:, 1]*dv[:, 0]

        flip = area(shade)*area(plane) < 0
        plane[flip] = 2*plane[flip].mean(1, keepdims=True) - plane[flip]
        v[leaf] = .8*shade + .2*plane
        # The top and bottom return to the same colour all the way across.
        v[body & flat] = np.where(y[body & flat] > .5, .04 * (1+z[body & flat]),
                                  .96 + .04*(1+z[body & flat]))
        v[body & ~flat] = 1 - y[body & ~flat] / .97
    elif kind == "adobe":
        index = flat.astype(int)
        # The beams and their circular sawn ends use dedicated charts.
        beam = ~body & ~bottom
        cut = beam & (source_u > .46875)
        index[beam] = 2
        index[cut] = 3
        u[beam] = .1 + .8*u[beam]
        v[beam] = .1 + .8*v[beam]
        u[cut] = (original[ids[cut], 0]-.46875)*32
        v[cut] = original[ids[cut], 1]
        for _ in range(int(name[-2:])-1):
            cap = flat & body
            u[cap], v[cap] = 1-v[cap], u[cap]
    else:
        # The masonry, slate and ice blocks retain their bevels and mortar
        # lines. All courses read at the same V, irrespective of rotation.
        index = flat.astype(int)
        core = (source_u > .4375) & (source_u < .5)
        index[core] = 2
        for _ in range(int(name[-2:])-1):
            u[flat], v[flat] = 1-v[flat], u[flat]
    uv = np.stack((u, v), axis=-1)
    assert uv.min() > -.08 and uv.max() < 1.08
    return ((PAD + FACE*uv) / SIZE + np.column_stack((index, np.zeros_like(index)))[:, None]) / [PANELS[kind], 1]
