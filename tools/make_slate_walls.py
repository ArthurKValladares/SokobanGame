"""Author and export the stacked slate wall modules in Blender 5.

blender -b --factory-startup -P tools/make_slate_walls.py

A dry-laid wall of thin blue-grey slate after the Stacked slate wall
mockup: course on course of flat slabs, each a few fingers thick, their ends
standing in and out of the face so it reads as a stack of split stone, with
broad slabs laid flat over the top. The slabs of a course run through the
wall in two or three pieces each way, the joints shifting course to course.

The courses are the same in every module and version, so neighbours meet
course for course whichever way a module is turned; a joined side reads as
one more joint. See joined_wall_kit.py for the shapes and placement.

Writes assets/custom/models/slate_walls/ and saves the editable source as
assets/custom/source/slate_walls.blend.
"""
from pathlib import Path
import random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import numpy as np  # noqa: E402
from joined_wall_kit import (ROOT, HEIGHT, TEXTURE, Module, atlas_material, atlas_shapes,  # noqa: E402
                             build_family, cut_positions, footprint, grid_blocks,
                             periodic_noise, stretched_noise, smoothstep, SIDE_SPAN)

MODELS = ROOT / 'assets/custom/models/slate_walls'
MARGIN = .035       # how far an open face stands back from the cell's border
JITTER = (-.03, .022)   # how far a slab's end stands in or out of that
GAP = .005          # the joint between two slabs
CORE = .06          # how far the dark core stands behind the open faces
BEVEL = .0035


def course_tops():
    """The tops of the courses from the ground up: thin, uneven slabs, the
    same for every module and version."""
    rng = random.Random(4127)
    tops = [0.0]
    while tops[-1] < HEIGHT - .08:
        tops.append(tops[-1] + rng.uniform(.03, .056))
    tops.append(HEIGHT)
    return tops


COURSES = course_tops()

SLATE = np.array((.47, .51, .57))
TONES = np.array(((1.0, 1.0, 1.0), (1.12, 1.1, 1.06), (.86, .88, .92), (1.18, 1.14, 1.08),
                  (1.04, .95, .88)))


def course_tone(rng, height, width):
    """A tone for each course row band, varying along it in long stretches,
    so neighbouring slabs differ."""
    rows = np.zeros(height, dtype=int)
    for index, (z0, z1) in enumerate(zip(COURSES, COURSES[1:])):
        rows[int(z0 / HEIGHT * height):int(np.ceil(z1 / HEIGHT * height))] = index
    picks = rng.integers(0, len(TONES), size=(len(COURSES), 6))
    along = (np.arange(width) / width * 6).astype(int)
    tone = TONES[picks[rows[:, None], along[None, :]]]
    # Soften the switches along a course a little.
    return tone


def side_texture(rng, width, height):
    """Slab edges: fine laminations, broken and uneven."""
    shape = (height, width)
    laminae = stretched_noise(rng, shape, 1, 90)
    lines = .5 + .5 * np.sin(np.arange(height)[:, None] / height * 260 + 3 * laminae)
    grain = rng.standard_normal(shape)
    shade = 1 + .06 * periodic_noise(rng, shape, 30) + .05 * (lines - .5) + .04 * grain
    # A little paler than the tops: the faces mostly stand in shade.
    colour = SLATE[None, None, :] * 1.15 * course_tone(rng, height, width) * shade[..., None]
    # Pale weathering along some edges, a rusty stain now and then.
    pale = smoothstep(1.4, 2.4, stretched_noise(rng, shape, 2, 20)) * .18
    rust = smoothstep(2.0, 2.8, periodic_noise(rng, shape, 12)) * .5
    colour = colour * (1 - pale[..., None]) + np.array((.66, .68, .70)) * pale[..., None]
    colour = colour * (1 - rust[..., None]) + np.array((.46, .33, .24)) * rust[..., None]
    return colour


def top_texture(rng, size):
    """Cleaved slate faces: smooth, with soft streaks and broad tones."""
    shape = (size, size)
    # Faint, soft ripples of the cleavage rather than sharp streaks.
    ripples = stretched_noise(rng, shape, 7, 2)
    tone = smoothstep(-1.5, 1.5, periodic_noise(rng, shape, 70))
    mottle = periodic_noise(rng, shape, 14)
    base = SLATE * 1.02
    colour = base[None, None, :] * (.9 + .2 * tone + .025 * ripples + .03 * mottle
                                    + .012 * rng.standard_normal(shape))[..., None]
    lichen = smoothstep(2.1, 2.6, periodic_noise(rng, shape, 6)) * .5
    return colour * (1 - lichen[..., None]) + np.array((.62, .66, .58)) * lichen[..., None]


def core_texture(rng, width, height):
    shape = (height, width)
    return np.array((.16, .18, .22))[None, None, :] * (1 + .1 * periodic_noise(rng, shape, 3))[..., None]


def make_material(variant):
    rng = np.random.default_rng(311 + variant)
    (sh, sw), (ch, cw), (th, tw) = atlas_shapes()
    return atlas_material(f'StackedSlateWall{variant + 1:02d}_slate', side_texture(rng, sw, sh),
                          core_texture(rng, cw, ch), top_texture(rng, th), .72)


def make_module(variant, joined):
    # The same seed in every shape, so a version's slabs fall alike.
    rng = random.Random(9151 + variant * 233)
    module = Module()
    x0, x1, y0, y1 = footprint(joined, MARGIN + CORE)
    module.box(x0, x1, y0, y1, 0, HEIGHT - .02, 'core', (0, 0))
    last = len(COURSES) - 2
    for course, (z0, z1) in enumerate(zip(COURSES, COURSES[1:])):
        top = course == last
        if top:
            # Long, broad slabs laid side by side over the top.
            nx, ny = (rng.choice((2, 3)), 1) if rng.random() < .5 else (1, rng.choice((2, 3)))
        else:
            nx, ny = rng.choice((1, 2, 2, 3)), rng.choice((1, 1, 2))
        xcuts = cut_positions(rng, nx - 1)
        ycuts = cut_positions(rng, ny - 1)
        for bx0, bx1, by0, by1 in grid_blocks(rng, joined, xcuts, ycuts, MARGIN, JITTER, GAP):
            sag = rng.uniform(-.005, 0)
            tilt = (rng.uniform(-.006, .006), rng.uniform(-.006, .006))
            offset = (rng.uniform(0, SIDE_SPAN - 1), rng.uniform(0, .2))
            module.box(bx0, bx1, by0, by1, z0 + GAP / 2, z1 - GAP / 2 + sag, 'slab', offset,
                       bevel=BEVEL, tilt=tilt)
    return module


build_family('Stacked slate wall', 'slate_wall_', MODELS, 'slate_walls.blend', ('Slate', 'Stone'),
             make_material, make_module)
