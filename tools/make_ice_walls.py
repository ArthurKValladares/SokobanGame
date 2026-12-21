"""Author and export the ice block wall modules in Blender 5.

blender -b --factory-startup -P tools/make_ice_walls.py

A wall of big sawn ice blocks after the Ice block wall mockup: three
courses of glassy, cloudy blue blocks with crisp bevelled edges, the joints
packed with white frost, and drifts of snow lying in patches on the top.
Each course splits the cell two ways, its joints shifting course to course.

The courses are the same in every module and version, so neighbours meet
course for course whichever way a module is turned; a joined side reads as
one more joint. See joined_wall_kit.py for the shapes and placement.

Writes assets/custom/models/ice_walls/ and saves the editable source as
assets/custom/source/ice_walls.blend.
"""
from pathlib import Path
import random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import numpy as np  # noqa: E402
from joined_wall_kit import (ROOT, HEIGHT, Module, atlas_material, atlas_shapes,  # noqa: E402
                             build_family, cut_positions, footprint, grid_blocks,
                             periodic_noise, stretched_noise, smoothstep, SIDE_SPAN, TOP_SPAN)

MODELS = ROOT / 'assets/custom/models/ice_walls'
COURSES = (0, .34, .67, HEIGHT)
MARGIN = .03
JITTER = (-.004, .004)
GAP = .016          # the frost-packed joint between two blocks
CORE = .025         # how far the frost behind the joints stands back
BEVEL = .014

ICE_DEEP = np.array((.50, .72, .86))
ICE_PALE = np.array((.80, .91, .97))
FROST = np.array((.93, .96, 1.0))
SNOW = np.array((.95, .97, 1.0))


def ice(rng, shape):
    """Clear ice clouded with paler, milky drifts, fine bright cracks and a
    few trapped bubbles."""
    # Soft, broad milky clouds rather than sharp blotches.
    cloud = periodic_noise(rng, shape, 60) + .25 * periodic_noise(rng, shape, 16)
    milk = smoothstep(-2.2, 2.2, cloud)
    colour = ICE_DEEP[None, None, :] + (ICE_PALE - ICE_DEEP)[None, None, :] * milk[..., None]
    # Fine fractures along the zero lines of a mid-size field, here and there.
    crack = smoothstep(.035, 0, np.abs(periodic_noise(rng, shape, 24)))
    crack *= smoothstep(.4, 1.4, periodic_noise(rng, shape, 45))
    bubbles = smoothstep(2.5, 3.0, periodic_noise(rng, shape, 1.3))
    bright = np.clip(.8 * crack + .6 * bubbles, 0, 1)
    colour = colour * (1 - bright[..., None]) + FROST[None, None, :] * bright[..., None]
    return colour * (1 + .015 * rng.standard_normal(shape))[..., None]


def side_texture(rng, width, height):
    shape = (height, width)
    # Paler and milkier on the faces, which mostly stand in shade, so they
    # read as frosted ice rather than deep blue.
    colour = ice(rng, shape) * .62 + ICE_PALE[None, None, :] * .38
    # Rime along each course's top and foot, where the blocks meet.
    z = (np.arange(height) + .5) / height
    nearest = np.min(np.abs(z[:, None] - np.array(COURSES)[None, :]), axis=1)[:, None]
    rough = .5 + .5 * periodic_noise(rng, shape, 4)
    rime = smoothstep(.035, .006, nearest + .01 * rough) * .7
    # Faint vertical melt streaks.
    streaks = smoothstep(.8, 2.2, stretched_noise(rng, shape, 1, 30)) * .12
    rime = np.clip(rime + streaks, 0, 1)
    return colour * (1 - rime[..., None]) + FROST[None, None, :] * rime[..., None]


def top_texture(rng, size):
    shape = (size, size)
    colour = ice(rng, shape)
    # Snow lying in soft-edged patches.
    drift = periodic_noise(rng, shape, 36) + .35 * periodic_noise(rng, shape, 8)
    snow = smoothstep(.45, .85, drift)
    sparkle = 1 + .03 * rng.standard_normal(shape)
    return colour * (1 - snow[..., None]) + (SNOW[None, None, :] * sparkle[..., None]) * snow[..., None]


def core_texture(rng, width, height):
    shape = (height, width)
    return FROST[None, None, :] * (.95 + .05 * periodic_noise(rng, shape, 3))[..., None]


def make_material(variant):
    rng = np.random.default_rng(521 + variant)
    (sh, sw), (ch, cw), (th, tw) = atlas_shapes()
    return atlas_material(f'IceBlockWall{variant + 1:02d}_ice', side_texture(rng, sw, sh),
                          core_texture(rng, cw, ch), top_texture(rng, th), .16)


def make_module(variant, joined):
    rng = random.Random(7333 + variant * 191)
    module = Module()
    x0, x1, y0, y1 = footprint(joined, MARGIN + CORE)
    # Its top stays below the blocks', so the joints show frost from above.
    module.box(x0, x1, y0, y1, 0, HEIGHT - .03, 'core', (0, 0))
    for course, (z0, z1) in enumerate(zip(COURSES, COURSES[1:])):
        if course % 2 == 0:
            nx, ny = 2, rng.choice((1, 2))
        else:
            nx, ny = rng.choice((1, 2)), 2
        xcuts = cut_positions(rng, nx - 1, .3, .7)
        ycuts = cut_positions(rng, ny - 1, .3, .7)
        for bx0, bx1, by0, by1 in grid_blocks(rng, joined, xcuts, ycuts, MARGIN, JITTER, GAP):
            tilt = (rng.uniform(-.004, .004), rng.uniform(-.004, .004))
            sag = rng.uniform(-.006, 0) if course < len(COURSES) - 2 else rng.uniform(-.008, -.002)
            offset = (rng.uniform(0, SIDE_SPAN - 1), rng.uniform(0, TOP_SPAN - 1))
            module.box(bx0, bx1, by0, by1, z0 + GAP / 2, z1 - GAP / 2 + sag, 'ice', offset,
                       bevel=BEVEL, segments=2, tilt=tilt)
    return module


build_family('Ice block wall', 'ice_wall_', MODELS, 'ice_walls.blend', ('Ice', 'Winter'),
             make_material, make_module)
