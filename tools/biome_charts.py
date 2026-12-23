"""Wall and scenery chart projections for the three painted biome kits."""
import numpy as np

from biome_mesh import bake, unit
from pbr_gltf import Document

SCENERY = {"canyon_hoodoo": ("SceneryCanyonHoodoo", "sandstone"),
           "volcanic_basalt_steps": ("SceneryVolcanicBasaltSteps", "basalt")}


def finish_scenery(path):
    """Run after exporting original Blender geometry with the scenery atlas."""
    name, stem = SCENERY[path.stem]
    return bake(Document(path), path, stem, prepare, name)


def charts(name, p, original):
    """One chart per triangle. Preserve the wall layouts and open up palette UVs."""
    x, y, z = p.transpose(2, 0, 1)
    face = unit(np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]))
    top = abs(face[:, 1]) > .74
    along = np.where((abs(face[:, 0]) > abs(face[:, 2]))[:, None], z, x)
    if name in ("SandstoneWall01", "PackedSnowWall01", "BasaltWall15_01"):
        u, v = original.transpose(2, 0, 1).copy()
        top = u.mean(1) > .5
        u = u * 2 - top[:, None]
        if name == "BasaltWall15_01":
            # All crowns shared one tiny central patch. Distribute the cut
            # across the whole outcrop so each column gets its own brush marks.
            u[top], v[top] = .04 + .92 * x[top], 1 + z[top]
        if name == "PackedSnowWall01":
            # Box project the core and the bevels where clamped UVs collapse.
            core = (~top) & (u.mean(1) > .875)
            repair = core | (abs(np.linalg.det(original[:, 1:] - original[:, :1])) < 1e-10)
            cap = repair & (abs(face[:, 1]) > .66)
            top[repair] = cap[repair]
            u[repair] = abs(along[repair])
            v[repair] = 1 - y[repair]
            v[core] = .99 - y[core] * .36
            u[cap], v[cap] = x[cap], 1 + z[cap]
    elif name == "SceneryCanyonHoodoo":
        # Let the strata travel through the stack. Only the crown takes the
        # lighter cut surface, so the lower rocks don't have pale patches.
        top &= y.mean(1) > 2.52
        u, v = .5 + .65 * along, .956 - y * .324
        u[top], v[top] = .5 + .65 * x[top], .5 + .88 * z[top]
    elif name == "TileDecorationSnowDriftEdge01":
        # An oblique projection keeps the crest and slope continuous.
        top[:] = False
        u, v = .5 + .95 * x, .62 - 1.87 * y + 1.06 * (.5 - z)
        ends = np.ptp(x, axis=1) < 1e-6
        u[ends] += np.sign(x[ends]) * (z[ends] - .5)
    elif name == "SceneryVolcanicBasaltSteps":
        u, v = .44 + .79 * along, .934 - .92 * y
        u[top], v[top] = .44 + .79 * x[top], .486 + .91 * z[top]
    else:
        raise ValueError(name)
    # Inset each chart to protect the mip chain.
    return np.stack((.5 * (top[:, None] + .016 + .968 * u), .016 + .968 * v), axis=-1)


# Coordinates in glTF (board X, height, minus board Y).
JOINS = {"": (), "End": ((2, -1),), "Strip": ((0, 0), (0, 1)),
         "Corner": ((2, -1), (0, 0)), "Edge": ((0, 1), (2, -1), (0, 0)),
         "Interior": ((0, 0), (0, 1), (2, 0), (2, -1))}


def join_sandstone(shape, pos, normals, ids, uv):
    """Reconstruct the generator's 22 x 44 grid only at shared ends.

    A setback on an open face leaves a hole when its neighbour turns away
    at a T. All edges must span the full tile even when the opposite tile
    has a different set of open faces. Keep the erosion in the middle.
    """
    if not shape:
        return
    joins = JOINS[shape]
    distance = np.min([abs(pos[:, axis] - side) for axis, side in joins], axis=0)
    at_edge = distance < 1e-6
    cap = uv[:, 0] > .5
    # Unpack the 1.5 texel inset of the 256 px source charts.
    u, h = ((uv * [2, 1] - np.column_stack((cap, np.zeros(len(pos)))) - 1.5 / 256)
            / (1 - 3 / 256)).T
    u = np.round(u * 22) / 22
    v = np.round((1 - h) * 44) / 44
    grid = np.column_stack((u, np.ones_like(u), -v))
    # Side chart U runs in the increasing board axis along the exposed edge.
    for axis, side in JOINS["Interior"]:
        if (axis, side) in joins:
            continue
        mask = ~cap & (abs(pos[:, axis] - side) < .15) & (distance < .25)
        grid[mask, axis] = side
        grid[mask, 2-axis] = u[mask] * (1 if axis == 2 else -1)
        grid[mask, 1] = v[mask]
    blend = np.clip(1 - distance / .25, 0, 1)
    blend = blend * blend * (3 - 2 * blend)
    pos += (grid - pos) * blend[:, None]
    # Rebuild smooth normals on the deformed strip, welding split UV vertices.
    _, weld = np.unique(pos.astype("<f4"), axis=0, return_inverse=True)
    a, b, c = pos[ids].transpose(1, 0, 2)
    fn = np.cross(b - a, c - a)
    assert np.linalg.norm(fn, axis=1).min() > 1e-9
    sums = np.zeros_like(pos)
    np.add.at(sums, weld[ids.ravel()], np.repeat(unit(fn), 3, axis=0))
    normals[:] = unit(normals + (unit(sums[weld]) - normals) * blend[:, None])
    # Every rotated module shares one tangent plane on its border.
    normals[at_edge] = (0, 1, 0)
    for axis, side in JOINS["Interior"]:
        if (axis, side) in joins:
            continue
        mask = at_edge & ~cap & (abs(pos[:, axis] - side) < 1e-6)
        angle = np.clip((pos[mask, 1] - .93) / .07, 0, 1) * np.pi / 2
        normals[mask, axis] = np.cos(angle) * (1 if side == 1 or (axis == 2 and side == 0) else -1)
        normals[mask, 1] = np.sin(angle)


def prepare(name, pos, normals, ids, original):
    if name.startswith("SandstoneWall"):
        join_sandstone(name[len("SandstoneWall"):-2], pos, normals, ids, original)
        # Both charts include their own 68 texels of extrusion for filtering.
        uv = original.astype(float)
        # Turn the cap marks independently on the four authored variants.
        # All cap borders share a profile. Keep the side strata upright.
        cap = uv[:, 0] > .5
        x, y = (uv[cap] * [2, 1] - [1, 0]).T
        for _ in range(int(name[-2:]) - 1):
            x, y = 1 - y, x
        uv[cap] = np.column_stack(((x + 1) * .5, y))
        uv = uv[ids]
        offset = np.zeros_like(uv)
        offset[:, :, 0] = (uv[:, :, 0] > .5) * .5
        return offset + ((uv - offset) * 887 + [34, 68]) / 1024
    if name.startswith("PackedSnowWall"):
        return charts("PackedSnowWall01", pos[ids], original[ids])
    if name.startswith("BasaltWall"):
        uv = charts("BasaltWall15_01", pos[ids], original[ids])
        # The north row owns whole hexagons extending beyond the cell.
        cap = uv[:, :, 0] > .5
        uv[:, :, 1][cap] = .016 + .968 * (.90 + .88 * pos[ids, 2][cap])
        return uv
    if name.startswith("TileDecorationSnowDriftEdge"):
        return charts("TileDecorationSnowDriftEdge01", pos[ids], original[ids])
    return charts(name, pos[ids], original[ids])
