"""Chestnut reading desk with a sloped top and a bound, open book."""
from itertools import product
from math import cos, sin

import numpy as np

from painted_props import PaintedModel


def book(desk):
    # The red bookmark runs down a narrow gutter between two curved leaves.
    desk.box('teal', (0, .022, .005), (.655, .043, .517), .014)
    desk.box('ink', (0, .058, .009), (.60, .042, .472), .011)
    for side in (-1, 1):
        center = side*.158
        desk.box('paper', (center, .079, .009), (.282, .032, .466), .011)
        desk.box('paper', (center, .094, .009), (.276, .015, .459), .006,
                 angle=side*.023)
        for i, width in enumerate((.214, .195, .215, .204, .194, .106 if side < 0 else .202)):
            x, z = center - .107 + width*.5, .17 - .059*i
            desk.box('ink', (x, .103, z), (width, .006, .014), .0025, angle=side*-.032)
    desk.box('wine', (0, .084, -.029), (.045, .035, .532), .009)
    desk.box('felt', (0, .101, -.028), (.036, .017, .532), .007)
    # The loose end follows the fore-edge of the book and ends in a V.
    for s in (-1, 1):
        a = [(0,.107,-.29), (s*.018,.107,-.29), (s*.018,.018,-.314), (0,.037,-.309)]
        desk.face('felt', a if s == 1 else a[::-1])


def lectern():
    desk = PaintedModel()
    desk.box('wood_dark', (0, -.093, 0), (.788, .075, .612), .021)
    desk.box('wood', (0, -.057, 0), (.851, .114, .672), .025)
    # L-shaped brass corner shoes are raised slightly above the writing bed.
    for sx, sz in product((-1, 1), repeat=2):
        desk.box('gold', (sx*.397, -.045, sz*.277), (.065, .132, .127), .016)
        desk.box('gold', (sx*.355, -.047, sz*.308), (.122, .132, .062), .014)
    book(desk)

    base = PaintedModel()
    base.box('wood_dark', (0, .052, 0), (.644, .104, .531), .04)
    base.box('gold', (0, .085, 0), (.648, .053, .539), .019)
    base.box('wood', (0, .12, 0), (.597, .099, .49), .036)
    base.box('wood', (0, .46, 0), (.244, .64, .216), .021)
    for y in (.193, .676):
        base.box('gold', (0, y, 0), (.294, .06, .274), .016)
    base.box('wood_dark', (0, .73, 0), (.359, .073, .291), .017)

    # Tilt the entire assembly toward the reader, including shading frames.
    c, s = cos(.308), sin(.308)
    tilt = np.array([[1,0,0], [0,c,-s], [0,s,c]])
    for obj in (desk, base):
        for verts, _ in obj.parts.values():
            data = np.array(verts)
            if obj is desk:
                for i in (0, 3, 8):
                    data[:, i:i+3] = data[:, i:i+3] @ tilt
                data[:, 1] += .859
            data[:, :3] += (.5, 0, -.5)
            verts[:] = data
    # Merge before exporting so wood, brass, paper and cloth share one draw.
    for paint, (verts, indices) in desk.parts.items():
        target, faces = base.parts.setdefault(paint, ([], []))
        faces.extend(len(target)+i for i in indices)
        target.extend(verts)
    return base


if __name__ == '__main__':
    lectern().write('Lectern')
