"""Rebuild the pushable ice cube and its frost atlas with Python and NumPy.

The default board camera sees the +Y lid and -Z front in glTF coordinates.
Frost wraps over two opposite corners. The bubbles live under the surface
so they don't interrupt the silhouette or the blurred-solid depth pass.
"""
import numpy as np

from PIL import Image

from biome_details import encode_chart, field
from biome_mesh import unit
from biome_wall_materials import FACE, PAD, SIZE, mix, sample, smooth
from make_terrain_layers import save_image
from machinery import LAYERS, MAPS, PAINT, export


def bubbles(rgb, alpha, u, v, stroke):
    for x, y, radius in ((.568, .63, .041), (.676, .563, .033), (.651, .722, .037)):
        dx, dy = (u - x)/radius, (v - y)/radius
        # A soft shadow on the deeper ice and a pale crescent of reflected light.
        shadow = smooth(1.52, .76, np.hypot(dx - .31, dy - .3))
        rgb = mix(rgb, (29, 88, 166), .62*shadow)
        dist = np.hypot(dx, dy) + .038*stroke
        mask = smooth(1.02, .90, dist)
        pearl = mix((197, 237, 254), (112, 177, 211), smooth(-.75, .9, dx + dy))
        light = smooth(.56, .32, np.hypot(dx + .56, dy + .28)) + .3*smooth(.68, .94, dist)
        pearl = mix(pearl, (242, 248, 255), np.clip(.77*light, 0, 1))
        rgb = mix(rgb, pearl, mask)
        alpha = np.maximum(alpha, .93*mask)
    return rgb, alpha


def chart(sheet, lid):
    v, u = (np.indices((FACE, FACE)) + .5) / FACE
    # Borrow the painterly marks and the snow palette of the joined ice walls.
    pond = sample("ice_frozen_pond", .58*u + .02, .58*v + .26)
    blue = field(sheet, 14, FACE)
    snow = field(sheet, 15, FACE)
    if not lid:
        snow, blue = snow[::-1, ::-1], blue[::-1, ::-1]
    stroke = (blue[..., 0] - blue[..., 0].mean())/24
    cloud = (snow[..., 0] - snow[..., 0].mean())/19
    if lid:
        rgb = mix((24, 103, 178), (31, 174, 196), v)
        seam = np.minimum(u + .91*v - .56, (1-u) + .81*(1-v) - .41)
    else:
        rgb = mix((51, 157, 202), (56, 117, 186), v)
        seam = 1-u - (.41 + .39*v - .14*np.sin(np.pi*v))
    rgb += .52*(pond - [187, 218, 230]) + .89*(blue-blue.mean(axis=(0, 1)))
    rim = np.minimum.reduce((u, v, 1-u, 1-v)) + .008*stroke
    sheen = smooth(.080, .048, rim) * smooth(.005, .032, rim)
    rgb = mix(rgb, (201, 241, 255), (.49 if lid else .38)*sheen)
    # Layer rounded clumps and broken strokes on the leading edge of each drift.
    edge = seam + .053*stroke + .052*cloud
    frost = .32*smooth(.12, .006, edge) + .68*smooth(.029, -.045, edge)
    powder = mix((138, 180, 220), snow + [9, 6, 4], smooth(.06, -.14, edge))
    rgb = mix(rgb, powder, frost)
    # The Gaussian pass already supplies the background. Preserve about
    # half of it through clear ice, with denser rime at the corners.
    alpha = np.clip(.59 + .34*frost + .22*sheen + .026*stroke, .50, .97)
    if lid:
        rgb, alpha = bubbles(rgb, alpha, u, v, stroke)
    pixels = np.clip(np.rint(rgb), 0, 255).astype(np.uint8)
    normal, orm = encode_chart(pixels, "ice")
    orm[..., 1] = np.clip(orm[..., 1]*.72 + 108*frost, 0, 255)
    return np.dstack((pixels, np.rint(alpha*255).astype(np.uint8))), normal, orm


def cube():
    # Project six grids onto a rounded box. Sample four bevel segments per
    # edge, sharing positions and normals across all six chart boundaries.
    x, y, z = np.eye(3)
    steps = np.array([-1., -.94, -.88, .88, .94, 1.])
    s, t = np.meshgrid(steps, steps)
    rows, columns = np.indices((len(steps)-1,)*2).reshape(2, -1)
    corners = (rows*len(steps) + columns)[:, None] + [0, 1, len(steps)+1, len(steps)]
    triangles = corners[:, [0, 1, 2, 0, 2, 3]].reshape(-1, 3)
    vertices, faces = [], []
    for axis, across, down, panel in ((y, x, -z, 0), (-y, x, z, 0),
                                      (-z, x, -y, 1), (z, -x, -y, 1),
                                      (x, -z, -y, 1), (-x, z, -y, 1)):
        p = axis + s.reshape(-1, 1)*across + t.reshape(-1, 1)*down
        core = np.clip(p, -.88, .88)
        n = unit(p - core)
        pos = core + .12*n
        uv = (np.column_stack((s.ravel(), t.ravel()))*.5 + .5)*FACE + PAD
        uv = (uv/SIZE + [panel, 0]) / [2, 1]
        tangent = unit(across - n*(n @ across)[:, None])
        # Mirror the chart on the two end faces to meet the top frost.
        sign = np.dot(np.cross(across, down), axis)
        faces.append((triangles if sign > 0 else triangles[:, ::-1]) + len(vertices)*len(p))
        vertices.append((pos, n, uv, np.column_stack((tangent, np.full(len(p), sign)))))
    attrs = dict(zip(("POSITION", "NORMAL", "TEXCOORD_0", "TANGENT"),
                     (np.vstack(values) for values in zip(*vertices))))
    return attrs, np.vstack(faces).ravel()


def main():
    MAPS.mkdir(exist_ok=True, parents=True)
    sheet = Image.open(PAINT).convert("RGB")
    for layer, charts in zip(LAYERS, zip(chart(sheet, True), chart(sheet, False))):
        atlas = np.hstack([np.pad(c, ((PAD, PAD), (PAD, PAD), (0, 0)), "edge") for c in charts])
        save_image(MAPS / f"ice_{layer}.png", atlas)
    export("Glass", [("ice", *cube())])


if __name__ == "__main__":
    main()
