"""Author and export the packed snow wall modules in Blender 5.

blender -b --factory-startup -P tools/make_snow_walls.py

A wall of cut snow blocks after the Packed snow wall mockup: four courses
of soft, rounded, faintly blue blocks laid in a running bond round a packed
core, topped by a fifth course of the same blocks laid right through the
wall, so the top is more of the same snow rather than a separate cap.

The courses are the same in every module and version, so neighbours meet
course for course whichever way a module is turned; a joined side reads as
one more joint. See joined_wall_kit.py for the shapes and placement.

Writes assets/custom/models/snow_walls/ and saves the editable source as
assets/custom/source/snow_walls.blend.
"""
from pathlib import Path
import math
import random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import numpy as np  # noqa: E402
from joined_wall_kit import (ROOT, HEIGHT, Module, atlas_material, atlas_shapes,  # noqa: E402
                             build_family, cut_positions, footprint, grid_blocks, open_sides,
                             periodic_noise, stretched_noise, smoothstep, SIDE_SPAN, TOP_SPAN)

MODELS = ROOT / 'assets/custom/models/snow_walls'
# Four courses of face blocks round the core, then the through course.
COURSES = (0, .2, .4, .6, .8, HEIGHT)
MARGIN = .04        # how far the blocks' faces stand back from the border
CORE = .12          # how far the packed core stands behind them
GAP = .018
BEVEL = .038
BOND = .16          # how far a corner block runs past the face it crosses
JITTER = (-.008, .006)  # how far a through block's face stands in or out

SNOW_BLOCK = np.array((.80, .86, .94))
SNOW_FRESH = np.array((.95, .97, 1.0))
SNOW_SHADE = np.array((.76, .82, .91))


def side_texture(rng, width, height):
    """Cut snow: soft and even, with faint saw marks and a little sparkle."""
    shape = (height, width)
    soft = periodic_noise(rng, shape, 30)
    scrapes = stretched_noise(rng, shape, 14, 1)
    shade = 1 + .03 * soft + .02 * scrapes + .02 * rng.standard_normal(shape)
    colour = SNOW_BLOCK[None, None, :] * shade[..., None]
    sparkle = smoothstep(2.6, 3.0, rng.standard_normal(shape)) * .15
    return colour * (1 - sparkle[..., None]) + SNOW_FRESH[None, None, :] * sparkle[..., None]


def top_texture(rng, size):
    """The tops of the blocks: the same cut snow as their faces, a shade
    brighter where loose snow has settled."""
    shape = (size, size)
    soft = periodic_noise(rng, shape, 30)
    shade = 1 + .03 * soft + .015 * rng.standard_normal(shape)
    colour = (SNOW_BLOCK * 1.04)[None, None, :] * shade[..., None]
    dusting = smoothstep(.6, 1.6, periodic_noise(rng, shape, 22)) * .35
    return colour * (1 - dusting[..., None]) + SNOW_FRESH[None, None, :] * dusting[..., None]


def core_texture(rng, width, height):
    shape = (height, width)
    return SNOW_SHADE[None, None, :] * (1 + .05 * periodic_noise(rng, shape, 3))[..., None]


def make_material(variant):
    rng = np.random.default_rng(613 + variant)
    (sh, sw), (ch, cw), (th, tw) = atlas_shapes()
    return atlas_material(f'PackedSnowWall{variant + 1:02d}_snow', side_texture(rng, sw, sh),
                          core_texture(rng, cw, ch), top_texture(rng, th), .7)


def side_line(box, side):
    """A box side as (start, end, inward), clockwise seen from above."""
    x0, x1, y0, y1 = box
    return [((x0, y0), (x1, y0), (0, 1)), ((x1, y0), (x1, y1), (-1, 0)),
            ((x1, y1), (x0, y1), (0, -1)), ((x0, y1), (x0, y0), (1, 0))][side]


def make_module(variant, joined):
    rng = random.Random(6271 + variant * 157)
    module = Module()
    is_open = open_sides(joined)
    box = footprint(joined, MARGIN)
    cx0, cx1, cy0, cy1 = footprint(joined, MARGIN + CORE)
    module.box(cx0, cx1, cy0, cy1, 0, COURSES[-2], 'core', (0, 0))
    for side in range(4):
        if not is_open[side]:
            continue
        start, end, inward = side_line(box, side)
        length = math.dist(start, end)
        direction = ((end[0] - start[0]) / length, (end[1] - start[1]) / length)
        before, after = (side - 1) % 4, (side + 1) % 4
        for course, (z0, z1) in enumerate(zip(COURSES[:-1], COURSES[1:-1])):
            # Bonded corners: where the next face is open too, the two take
            # turns to run through the corner; on alternate courses a face
            # stops short at both its ends or runs through both.
            stops = (course + side) % 2 == 1
            lead = BOND if is_open[before] and stops else 0.0
            trail = BOND if is_open[after] and stops else 0.0
            # A running bond: every other course starts with half a block.
            first = True
            t = lead
            while length - trail - t > 1e-6:
                size = rng.uniform(.28, .4)
                if first and course % 2:
                    size *= .5
                first = False
                if length - trail - (t + size) < .12:
                    size = length - trail - t
                t0, t1 = t + GAP / 2, t + size - GAP / 2
                t += size
                depth = rng.uniform(.15, .19)
                recess = rng.uniform(-.006, .008)
                back = recess + depth

                def point(along, into, z):
                    return (start[0] + direction[0] * along + inward[0] * into,
                            start[1] + direction[1] * along + inward[1] * into, z)

                zb, zt = z0 + GAP / 2, z1 - GAP / 2 + rng.uniform(-.008, 0)
                corners = [point(t0, recess, zb), point(t1, recess, zb), point(t1, back, zb),
                           point(t0, back, zb), point(t0, recess, zt), point(t1, recess, zt),
                           point(t1, back, zt), point(t0, back, zt)]
                module.block(corners, 'snow', (rng.uniform(0, SIDE_SPAN - 1), 0),
                             # The cap keeps two highlight bands. The lower
                             # courses on exposed ends use a single chamfer.
                             bevel=BEVEL, segments=1 if len(joined) < 2 else 2, smooth=True)
    # The through course: the same blocks laid across the whole wall, their
    # faces in line with the blocks below, so the top reads as more of them.
    z0, z1 = COURSES[-2], COURSES[-1]
    xcuts = cut_positions(rng, 1, .32, .68)
    ycuts = cut_positions(rng, 1, .32, .68)
    for bx0, bx1, by0, by1 in grid_blocks(rng, joined, xcuts, ycuts, MARGIN, JITTER, GAP):
        sag = rng.uniform(-.01, -.002)
        tilt = (rng.uniform(-.006, .006), rng.uniform(-.006, .006))
        module.box(bx0, bx1, by0, by1, z0 + GAP / 2, z1 - GAP / 2 + sag, 'snow',
                   (rng.uniform(0, SIDE_SPAN - 1), rng.uniform(0, TOP_SPAN - 1)),
                   bevel=BEVEL, segments=2, smooth=True, tilt=tilt)
    return module


build_family('Packed snow wall', 'snow_wall_', MODELS, 'snow_walls.blend', ('Snow', 'Winter'),
             make_material, make_module)
