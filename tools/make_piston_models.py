#!/usr/bin/env python3
"""Build the piston housing, telescoping rod, head, and retracted tile model,
and the same four for the piston that points up.

Models use engine coordinates (east, south, up), face south, and retain their
source scale. The static tile is shared by Maker and palette thumbnails;
gameplay moves the head and stretches the rod without deforming the housing.
Only Python's standard library and the existing deterministic GLB writer are
required. Run from any directory with `python tools/make_piston_models.py`.
"""

from __future__ import annotations

import math

import make_rotator_models as glb
from make_lock_plate_model import rectangle


def prism(mesh, outline, z0, z1):
    center = tuple(sum(p[axis] for p in outline) / len(outline)
                   for axis in range(2))
    mesh.fan(center, outline, z0, up=False)
    mesh.fan(center, outline, z1, up=True)
    mesh.prism_walls(outline, z0, z1)


def bevel_box(mesh, x0, y0, x1, y1, z0, z1, bevel=0.045):
    outline = [(x0 + bevel, y0), (x1 - bevel, y0),
               (x1, y0 + bevel), (x1, y1 - bevel),
               (x1 - bevel, y1), (x0 + bevel, y1),
               (x0, y1 - bevel), (x0, y0 + bevel)]
    prism(mesh, outline, z0, z1)


def bolt(mesh, x, y, z0, z1):
    outline = [(x + 0.034 * math.cos(math.tau * i / 6),
                y + 0.034 * math.sin(math.tau * i / 6)) for i in range(6)]
    prism(mesh, outline, z0, z1)


def housing():
    metal, dark = glb.Primitive(), glb.Primitive()
    # A broad anchored foot and rear casing distinguish the immovable base
    # from the shallow moving head. Side ribs read even at gameplay zoom.
    bevel_box(dark, 0.035, 0.045, 0.965, 0.79, 0.025, 0.15)
    bevel_box(dark, 0.13, 0.11, 0.87, 0.71, 0.15, 0.83, 0.065)
    for y in (0.17, 0.31, 0.45):
        bevel_box(metal, 0.095, y, 0.905, y + 0.065, 0.18, 0.75, 0.02)
    # Front collar surrounds the rod and marks its starting plane.
    bevel_box(metal, 0.20, 0.67, 0.80, 0.77, 0.21, 0.76, 0.035)
    rectangle(dark, 0.34, 0.771, 0.66, 0.775, 0.34, 0.65)
    for x in (0.09, 0.91):
        for y in (0.10, 0.70):
            bolt(metal, x, y, 0.15, 0.185)
    # A single raised arrow points at the working face in every static view.
    rectangle(metal, 0.43, 0.21, 0.57, 0.42, 0.835, 0.875)
    prism(metal, [(0.31, 0.42), (0.69, 0.42), (0.50, 0.63)], 0.835, 0.875)
    return [("Icon", dark), ("Plate", metal)]


def rod(length=1.0, start=0.0):
    mesh = glb.Primitive()
    # A horizontal octagonal steel shaft; gameplay stretches only this mesh.
    points = [(0.5 + 0.105 * math.cos(math.tau * i / 8),
               0.495 + 0.105 * math.sin(math.tau * i / 8)) for i in range(8)]
    for i, (x, z) in enumerate(points):
        nx, nz = points[(i + 1) % len(points)]
        mesh.quad((x, start, z), (nx, start, nz),
                  (nx, start + length, nz), (x, start + length, z),
                  ((x + nx) * 0.5 - 0.5, 0, (z + nz) * 0.5 - 0.495))
        mesh.triangle((0.5, start, 0.495), (x, start, z),
                      (nx, start, nz), (0, -1, 0))
        mesh.triangle((0.5, start + length, 0.495),
                      (x, start + length, z), (nx, start + length, nz), (0, 1, 0))
    return [("Plate", mesh)]


def head():
    metal, dark = glb.Primitive(), glb.Primitive()
    # Wide vertical pressure plate; a bright rim encloses a darker inset.
    bevel_box(metal, 0.055, 0.805, 0.945, 0.955, 0.08, 0.86, 0.035)
    rectangle(dark, 0.11, 0.956, 0.89, 0.965, 0.16, 0.76)
    # Three transverse raised contact strips give the pushing face a useful
    # silhouette without relying on text or tiny texture detail.
    for x in (0.21, 0.46, 0.71):
        rectangle(metal, x, 0.965, x + 0.08, 0.985, 0.20, 0.72)
    for x in (0.16, 0.78):
        rectangle(dark, x, 0.82, x + 0.06, 0.94, 0.862, 0.872)
    return [("Plate", metal), ("Icon", dark)]


def up_housing():
    metal, dark = glb.Primitive(), glb.Primitive()
    # The same foot, casing and ribs, around a head that lies on top.
    bevel_box(dark, 0.035, 0.035, 0.965, 0.965, 0.025, 0.15)
    bevel_box(dark, 0.13, 0.13, 0.87, 0.87, 0.15, 0.70, 0.065)
    for z in (0.21, 0.36, 0.51):
        bevel_box(metal, 0.095, 0.095, 0.905, 0.905, z, z + 0.065, 0.05)
    # The collar that the rod comes out of.
    bevel_box(metal, 0.20, 0.20, 0.80, 0.80, 0.70, 0.76, 0.06)
    bevel_box(dark, 0.34, 0.34, 0.66, 0.66, 0.76, 0.765, 0.06)
    for x in (0.09, 0.91):
        for y in (0.09, 0.91):
            bolt(metal, x, y, 0.15, 0.185)
    return [("Icon", dark), ("Plate", metal)]


def up_rod():
    mesh = glb.Primitive()
    # A standing shaft; gameplay stretches it upward from its foot.
    prism(mesh, [(0.5 + 0.13 * math.cos(math.tau * i / 8),
                  0.5 + 0.13 * math.sin(math.tau * i / 8)) for i in range(8)], 0.0, 1.0)
    return [("Plate", mesh)]


def up_head():
    metal, dark = glb.Primitive(), glb.Primitive()
    # A platform to stand on: a bright rim around a darker inset, with the
    # contact strips of the other head in a square that has no direction.
    bevel_box(metal, 0.045, 0.045, 0.955, 0.955, 0.80, 0.965, 0.06)
    bevel_box(dark, 0.12, 0.12, 0.88, 0.88, 0.965, 0.975, 0.05)
    for near, far in ((0.21, 0.29), (0.71, 0.79)):
        rectangle(metal, 0.21, near, 0.79, far, 0.975, 0.99)
        rectangle(metal, near, 0.29, far, 0.71, 0.975, 0.99)
    bevel_box(metal, 0.43, 0.43, 0.57, 0.57, 0.975, 0.99, 0.04)
    return [("Plate", metal), ("Icon", dark)]


def main():
    glb.OUTPUT_DIRECTORY.mkdir(parents=True, exist_ok=True)
    glb.ICON_SHADE = 0.28
    glb.PLATE_METALLIC = 0.55
    glb.PLATE_ROUGHNESS = 0.40
    base, shaft, plate = housing(), rod(), head()
    models = {
        "piston_base": base,
        "piston_rod": shaft,
        "piston_head": plate,
        "piston": base + rod(0.30, 0.56) + plate,
        "piston_up_base": up_housing(),
        "piston_up_rod": up_rod(),
        "piston_up_head": up_head(),
        "piston_up": up_housing() + up_head(),
    }
    for name, parts in models.items():
        glb.write_glb(glb.OUTPUT_DIRECTORY / f"{name}.glb", parts)
    print(f"Wrote {len(models)} piston models to {glb.OUTPUT_DIRECTORY}")


if __name__ == "__main__":
    main()
