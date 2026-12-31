#!/usr/bin/env python3
"""Build both pistons and their moving parts in assets/custom/pbr/models.

The static Maker models use the same pieces as the animated ones. Only the rod
stretches. PistonVisuals.hpp plants it at y=.56 (z=.50 when vertical), scales
its unit length to .30 + extension and translates the head by extension.
Dimensions below are in engine coordinates (east, south, up).
"""

from itertools import product

import numpy as np

from machinery import Model
from make_minecart_models import button
from make_turret_model import lathe


def rectangle(x0, y0, x1, y1, left, right=None):
    if right is None:
        right = left
    return [(x0+left, y0), (x1-right, y0), (x1, y0+right), (x1, y1-right),
            (x1-right, y1), (x0+left, y1), (x0, y1-left), (x0, y0+left)]


def slab(model, shape, bottom, top, side, face, bevel, *, trim=None, across=False):
    """A convex board with a broken edge and grain running along the piston."""
    xy = np.asarray(shape)
    edges = np.roll(xy, -1, axis=0) - xy
    n = np.column_stack((-edges[:, 1], edges[:, 0]))
    n /= np.linalg.norm(n, axis=1, keepdims=True)
    prev = np.roll(n, 1, axis=0)
    inset = xy + bevel * (n+prev) / (1 + (prev*n).sum(axis=1, keepdims=True))

    def loop(points, height):
        return [(x, height, -y) for x, y in points]

    rings = [loop(inset, bottom), loop(xy, bottom+bevel),
             loop(xy, top-bevel), loop(inset, top)]
    model.face(side, rings[0][::-1])
    for paint, a, b in zip((side, side, trim or face), rings, rings[1:]):
        for i in range(len(shape)):
            model.face(paint, [a[i-1], a[i], b[i], b[i-1]])
    uv = (inset - inset.min(0)) / np.ptp(inset, axis=0)
    if face == 'link':
        uv = inset
    elif not across:
        uv = uv[:, ::-1]
    model.face(face, rings[-1], uv)


def arrow(model):
    # Continuous local XY for the moving light, even across the arrowhead.
    shape = [(.426, .175), (.574, .175), (.574, .395),
             (.694, .395), (.5, .589), (.306, .395), (.426, .395)]
    bottom, top = .836, .868
    for face in ((0, 1, 2, 6), (3, 4, 5)):
        points = [shape[i] for i in face]
        model.face('link', [(x, top, -y) for x, y in points], points)
    for i, (u, v) in enumerate(shape):
        x, y = shape[i-1]
        model.face('iron_dark', [(x, bottom, -y), (u, bottom, -v), (u, top, -v), (x, top, -y)])


def corners(model, bounds, bottom, top, clip, *, brass=True):
    """Fold the four shoes down over the clipped corners and pin them."""
    x0, y0, x1, y1 = bounds
    width = .155 if brass else .112
    for (x, sx), (y, sy) in product(((x0, 1), (x1, -1)), ((y0, 1), (y1, -1))):
        outline = [(0, clip), (clip, 0), (width, 0), (width, width*.54),
                   (width*.54, width), (0, width)]
        points = [(x+sx*u, y+sy*v) for u, v in outline[::sx*sy]]
        slab(model, points, bottom, top, 'brass_dark' if brass else 'iron',
             'brass' if brass else 'iron_light', .009)
        d = .073 if brass else .061
        button(model, x+sx*d, -y-sy*d, top-.002, top+.024, .033)


def foot(model, up):
    front = .958 if up else .706
    slab(model, rectangle(.04, .04, .96, front, .063), .012, .154,
         'wood_dark', 'wood', .021, trim='wood_light')
    corners(model, (.033, .033, .967, front+.007), .021, .162, .065, brass=False)


def collar(model, up):
    # The bushing should still surround the shaft when the head moves away.
    if up:
        center, axis = (.5, 0, -.5), 'up'
        profile = [(.639, .207, None), (.705, .207, 'iron'),
                   (.721, .19, 'iron_light'), (.721, .165, 'iron_light'),
                   (.733, .157, 'iron_dark')]
    else:
        center, axis = (.5, .495, 0), 'front'
        profile = [(-.715, .156, 'iron_dark'), (-.703, .167, 'iron_dark'),
                   (-.703, .182, 'iron_light'), (-.688, .197, 'iron_light'),
                   (-.62, .197, 'iron')]
    lathe(model, center, axis, profile, 12, cap='iron_dark')


def housing(model):
    foot(model, False)
    slab(model, rectangle(.125, .082, .875, .644, .074), .139, .793,
         'wood_dark', 'wood_dark', .023)
    # Three standing iron ribs down each side. Hammered pins catch the light.
    for sign in (-1, 1):
        for y in (.201, .363, .525):
            model.box('iron', (.5+sign*.39, .427, -y), (.071, .534, .082), .014)
            lathe(model, (.5, .618, -y), 'right' if sign > 0 else 'left',
                  [(.424, .020, None), (.435, .017, 'iron')], 8, cap='iron_light')
    for x in (.278, .722):
        model.box('iron', (x, .427, -.076), (.078, .534, .064), .014)
    collar(model, False)

    # Leave the centre of the lid free for one large direction cue.
    for i in range(3):
        x = .128 + .248*i
        outline = rectangle(x, .084, x+.246, .642,
                            .074 if i == 0 else .019, .074 if i == 2 else .019)
        slab(model, outline, .765, .837, 'wood', 'wood_light', .009)
    corners(model, (.119, .076, .881, .650), .747, .853, .076)
    arrow(model)


def head(model):
    # Light steel edges, a broad pressure face and a small signal bar above.
    slab(model, rectangle(.057, .801, .943, .977, .048), .073, .833,
         'iron_light', 'iron_light', .026)
    slab(model, rectangle(.237, .836, .763, .942, .027), .83, .873,
         'iron', 'link', .009, trim='iron')
    for x in (.297, .703):
        button(model, x, -.889, .872, .892, .031)


def up_housing(model):
    foot(model, True)
    slab(model, rectangle(.131, .131, .869, .869, .064), .145, .66,
         'wood_dark', 'wood', .016)
    # Two continuous iron hoops leave the timber visible between them.
    for z in (.236, .449):
        slab(model, rectangle(.103, .103, .897, .897, .068), z, z+.101,
             'iron', 'iron_light', .014)
        for t in (.227, .773):
            for center, axis in (((.5, z+.05, -t), 'right'), ((t, z+.05, -.5), 'front')):
                lathe(model, center, axis, [(-.407, .016, 'iron_light'),
                      (-.396, .019, 'iron'), (.396, .019, 'iron'),
                      (.407, .016, 'iron')], 8, cap='iron_light')
    collar(model, True)


def up_head(model):
    slab(model, rectangle(.054, .054, .946, .946, .078), .767, .932,
         'wood_dark', 'wood_light', .021, across=True)
    for i in range(3):
        y = .141 + .24*i
        outline = rectangle(y, .141, y+.238, .859,
                            .042 if i == 0 else .016, .042 if i == 2 else .016)
        slab(model, [(x, y) for y, x in reversed(outline)], .921, .944,
             'wood_dark', 'wood', .006, trim='wood_dark', across=True)
    corners(model, (.046, .046, .954, .954), .774, .958, .082)
    # One square signal, without a direction, around the brass centre bolt.
    outer, inner = rectangle(.256, .256, .744, .744, .034), rectangle(.318, .318, .682, .682, .016)
    height = .971
    for i in range(len(outer)):
        a, b, c, d = outer[i-1], outer[i], inner[i], inner[i-1]
        model.face('link', [(x, height, -y) for x, y in (a, b, c, d)], [a, b, c, d])
        for (x, y), (u, v) in ((a, b), (c, d)):
            model.face('iron_dark', [(x, .944, -y), (u, .944, -v), (u, height, -v), (x, height, -y)])
    button(model, .5, -.5, .943, .992, .069)


def rod(model, up, retracted=False):
    if up:
        start, end = (.50, .80) if retracted else (0, 1)
        center, axis = (.5, 0, -.5), 'up'
    else:
        start, end = (-.86, -.56) if retracted else (-1, 0)
        center, axis = (.5, .495, 0), 'front'
    lathe(model, center, axis, [(start, .129, 'iron'), (end, .129, 'iron_light')], 8)


def main():
    for name, base, plate in (('Piston', housing, head), ('PistonUp', up_housing, up_head)):
        up = name == 'PistonUp'
        for suffix, build in (('Base', base), ('Head', plate)):
            model = Model()
            build(model)
            model.write(name+suffix)
        shaft = Model()
        rod(shaft, up)
        shaft.write(name+'Rod')
        full = Model()
        base(full)
        rod(full, up, retracted=True)
        plate(full)
        full.write(name)


if __name__ == '__main__':
    main()
