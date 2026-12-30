#!/usr/bin/env python3
"""Deterministically author the beam emitters.

An emitter is a caged lantern: a cube of glowing glass held in a heavy iron
frame, with a round lens on the one face its beam leaves through and, on its
top, a bright arrow pointing the same way, which is what shows from above
which way it will cast. Each beam color has its own model,
`beam_emitter_<color>.glb`, differing only in the color of the glass, the
lens and the arrow. Each also has a crystal one, `crystal_beam_emitter_<color>.glb`,
whose cage is cut from the crystal of the crystal blocks: the same texture,
which `make_crystals.py` paints, and the same finish.

Coordinates use the engine's unit tile convention: x east, y south, z up.
The asset manifest must load these with preserveSourceScale. The lens faces
+y, south, which is the facing every directional model has at no turns. Its
centre is LENS_HEIGHT above the tile's floor: keep `beamElevation` in
`src/engine/BeamConfig.hpp` equal to it, or the beam leaves the cage beside
the lens.

Requires Pillow, for the crystal's texture. Re-running produces identical GLBs.
"""
from __future__ import annotations

import copy
import io
import math
import random
from pathlib import Path

from PIL import Image

from make_energy_plate_models import OUTPUT_DIRECTORY, material, write_glb
from make_mirror_models import write_glb as write_textured_glb
from make_rotator_models import Primitive

CENTER = (.5, .5)
HALF = .36                 # half the cube's width and depth
FLOOR = .08                # underside of the cube, on four short feet
TOP = FLOOR + 2 * HALF     # .80
BAR = .075                 # thickness of the frame's bars
CORNER = .105              # the frame's corner blocks, a little proud of the bars
INSET = .022               # how far the glass sits behind the frame's face
LENS_HEIGHT = FLOOR + HALF  # .44, the middle of the cube
LENS_RING_OUTER = .215
LENS_RING_INNER = .150
LENS_PROUD = .034          # the ring stands out of the front face
LENS_SEGMENTS = 40
# The arrow on the top pane, measured from the cube's centre along the way
# the lens faces: its point, the line where head meets shaft, and the shaft's
# end behind; then half the width of the head and of the shaft.
ARROW_TIP = .225
ARROW_NECK = .015
ARROW_TAIL = .215
ARROW_BARB = .175
ARROW_SHAFT = .062
ARROW_PROUD = .014         # how far it stands out of the pane

# The glass is colored in both its base and its emission so that it still
# reads as that color in shadow and in the flat light of a thumbnail.
COLORS = {
    "green": {
        "glass": (.020, .340, .100),
        "glass_emission": (.04, 1.0, .26),
        "lens_emission": (.42, 1.0, .58),
    },
    "orange": {
        "glass": (.420, .095, .012),
        "glass_emission": (1.0, .25, .025),
        "lens": (1.0, .82, .61),
        "lens_emission": (1.0, .54, .19),
    },
    "pink": {
        "glass": (.360, .012, .370),
        "glass_emission": (1.0, .03, 1.0),
        "lens": (.99, .70, 1.0),
        "lens_emission": (1.0, .25, 1.0),
    },
    "blue": {
        "glass": (.008, .310, .370),
        "glass_emission": (.025, .95, 1.0),
        "lens": (.65, 1.0, 1.0),
        "lens_emission": (.16, 1.0, 1.0),
    },
    "yellow": {
        "glass": (.410, .330, .008),
        "glass_emission": (1.0, .92, .025),
        "lens": (1.0, .97, .62),
        "lens_emission": (1.0, .94, .19),
    },
    "red": {
        "glass": (.410, .008, .006),
        "glass_emission": (1.0, .035, .025),
        "lens": (1.0, .68, .62),
        "lens_emission": (1.0, .18, .12),
    },
}


def emissive(name, color, emission_color, strength, metallic=.0, roughness=.35):
    result = material(name, color, metallic, roughness)
    result["emissiveFactor"] = list(emission_color)
    result["extensions"] = {
        "KHR_materials_emissive_strength": {"emissiveStrength": strength}}
    return result


def box(mesh, x0, y0, z0, x1, y1, z1):
    """An axis-aligned box with outward faces."""
    mesh.quad((x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0), (0, 0, -1))
    mesh.quad((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), (0, 0, 1))
    mesh.quad((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), (0, -1, 0))
    mesh.quad((x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1), (0, 1, 0))
    mesh.quad((x0, y0, z0), (x0, y1, z0), (x0, y1, z1), (x0, y0, z1), (-1, 0, 0))
    mesh.quad((x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1), (1, 0, 0))


def frame(mesh):
    low, high = CENTER[0] - HALF, CENTER[0] + HALF
    # Four bars along each axis, then the corner blocks that cover their ends.
    for a in (low, high - BAR):
        for z in (FLOOR, TOP - BAR):
            box(mesh, low + BAR, a, z, high - BAR, a + BAR, z + BAR)   # along x
            box(mesh, a, low + BAR, z, a + BAR, high - BAR, z + BAR)   # along y
        for b in (low, high - BAR):
            box(mesh, a, b, FLOOR + BAR, a + BAR, b + BAR, TOP - BAR)  # uprights
    grow = (CORNER - BAR) * .5
    for x in (low - grow, high - CORNER + grow):
        for y in (low - grow, high - CORNER + grow):
            for z in (FLOOR - grow, TOP - CORNER + grow):
                box(mesh, x, y, z, x + CORNER, y + CORNER, z + CORNER)
    # Short feet lift the cage off the ground so its underside catches light.
    foot = .11
    for x in (low + .01, high - foot - .01):
        for y in (low + .01, high - foot - .01):
            box(mesh, x, y, 0.0, x + foot, y + foot, FLOOR - grow)


# The painted facets of the crystal blocks: 80 square islands in 10 columns.
FACETS = Path(__file__).resolve().parent.parent / "assets/custom/source/crystals/crystal_facets.png"
FACET_COLUMNS, FACET_ROWS, FACET_CELL, FACET_PIXELS = 10, 8, 128, 64


def facet_texture():
    islands = Image.open(FACETS).convert("RGB").crop(
        (0, 0, FACET_COLUMNS * FACET_CELL, FACET_ROWS * FACET_CELL))
    encoded = io.BytesIO()
    islands.resize((FACET_COLUMNS * FACET_PIXELS, FACET_ROWS * FACET_PIXELS),
                   Image.Resampling.LANCZOS).save(encoded, format="PNG", optimize=True)
    return encoded.getvalue()


class Crystal(Primitive):
    """Cut facets, each painted with an island of the crystal's texture."""

    def __init__(self):
        super().__init__()
        self.uvs = []
        self.random = random.Random(4517)

    def facet(self, corners, outward):
        """A triangle, or a quad that is broken along its shorter diagonal."""
        island = self.random.randrange(FACET_COLUMNS * FACET_ROWS)
        turn = self.random.randrange(4)
        square = [(.13, .13), (.87, .13), (.87, .87), (.13, .87)]
        painted = dict(zip(corners, square[turn:] + square[:turn]))
        if len(corners) == 4 and math.dist(corners[1], corners[3]) < math.dist(corners[0], corners[2]):
            corners = corners[1:] + corners[:1]
        for index in range(2, len(corners)):
            start = len(self.positions)
            self.triangle(corners[0], corners[index - 1], corners[index], outward)
            for point in self.positions[start:]:
                u, v = painted[point]
                self.uvs.append(((island % FACET_COLUMNS + u) / FACET_COLUMNS,
                                 (island // FACET_COLUMNS + v) / FACET_ROWS))

    def shard(self, low, high, axis, cut, cuts=1):
        """A box with cut edges along `axis`. Its corners only move inward."""
        across = [i for i in range(3) if i != axis]
        inner = [[low[i] + cut, high[i] - cut] for i in across]
        outer = [[low[i], high[i]] for i in across]
        outline = [(outer[0][1], inner[1][0]), (outer[0][1], inner[1][1]), (inner[0][1], outer[1][1]),
                   (inner[0][0], outer[1][1]), (outer[0][0], inner[1][1]), (outer[0][0], inner[1][0]),
                   (inner[0][0], outer[1][0]), (inner[0][1], outer[1][0])]
        middle = [(low[i] + high[i]) * .5 for i in range(3)]

        def ring(along, scale, loose):
            points = []
            for a, b in outline:
                keep = scale * (1 - self.random.uniform(0, loose))
                point = [0.0] * 3
                point[axis] = along + self.random.uniform(-loose, loose) * cut
                point[across[0]] = middle[across[0]] + (a - middle[across[0]]) * keep
                point[across[1]] = middle[across[1]] + (b - middle[across[1]]) * keep
                points.append(tuple(point))
            return points

        length = high[axis] - low[axis]
        shrink = 1 - 2 * cut / min(high[i] - low[i] for i in across)
        rings = [ring(low[axis], shrink, 0)]
        rings += [ring(low[axis] + cut + (length - 2 * cut) * i / cuts, 1, .10) for i in range(cuts + 1)]
        rings.append(ring(high[axis], shrink, 0))
        away = lambda points: tuple(sum(p[i] for p in points) / len(points) - (
            sum(p[i] for p in points) / len(points) if i == axis and len(points) == 4 else middle[i])
            for i in range(3))
        for near, far in zip(rings, rings[1:]):
            for i in range(8):
                j = (i + 1) % 8
                corners = [near[i], near[j], far[j], far[i]]
                self.facet(corners, away(corners))
        for end, sign in ((rings[0], -1), (rings[-1], 1)):
            outward = tuple(sign if i == axis else 0 for i in range(3))
            for a, b, c, d in ((0, 1, 2, 3), (0, 3, 4, 7), (4, 5, 6, 7)):
                self.facet([end[a], end[b], end[c], end[d]], outward)


def crystal_frame(mesh):
    """The cage of `frame`, cut from crystal, with a gem at each corner."""
    bar, corner = BAR + .012, CORNER + .025
    low, high = CENTER[0] - HALF, CENTER[0] + HALF
    grow = (corner - bar) * .5
    ends = ((low, low + bar), (high - bar, high))
    heights = ((FLOOR, FLOOR + bar), (TOP - bar, TOP))
    inside = corner * .6
    for a in ends:
        for z in heights:
            mesh.shard((low + inside, a[0], z[0]), (high - inside, a[1], z[1]), 0, .024, 3)
            mesh.shard((a[0], low + inside, z[0]), (a[1], high - inside, z[1]), 1, .024, 3)
        for b in ends:
            mesh.shard((a[0], b[0], FLOOR + inside), (a[1], b[1], TOP - inside), 2, .024, 3)
            for z in heights:
                mesh.shard((a[0] - grow, b[0] - grow, z[0] - grow),
                           (a[1] + grow, b[1] + grow, z[1] + grow), 2, .036)
            foot = .010
            mesh.shard((a[0] + foot, b[0] + foot, 0.0), (a[1] - foot, b[1] - foot, FLOOR), 2, .018)


def glass(mesh):
    low, high = CENTER[0] - HALF + INSET, CENTER[0] + HALF - INSET
    box(mesh, low, low, FLOOR + INSET, high, high, TOP - INSET)


def lens_point(radius, angle, y):
    return (CENTER[0] + radius * math.cos(angle), y,
            LENS_HEIGHT + radius * math.sin(angle))


def lens(ring, core):
    """A ring standing out of the south face around a bright disc."""
    face = CENTER[1] + HALF - INSET
    front = CENTER[1] + HALF + LENS_PROUD
    south = (0, 1, 0)
    for step in range(LENS_SEGMENTS):
        a = math.tau * step / LENS_SEGMENTS
        b = math.tau * (step + 1) / LENS_SEGMENTS
        middle = (a + b) * .5
        radial = (math.cos(middle), 0, math.sin(middle))
        inward = (-radial[0], 0, -radial[2])
        # The ring's front face, its outer wall and its inner wall.
        ring.quad(lens_point(LENS_RING_INNER, a, front), lens_point(LENS_RING_OUTER, a, front),
                  lens_point(LENS_RING_OUTER, b, front), lens_point(LENS_RING_INNER, b, front), south)
        ring.quad(lens_point(LENS_RING_OUTER, a, face), lens_point(LENS_RING_OUTER, b, face),
                  lens_point(LENS_RING_OUTER, b, front), lens_point(LENS_RING_OUTER, a, front), radial)
        ring.quad(lens_point(LENS_RING_INNER, a, face), lens_point(LENS_RING_INNER, b, face),
                  lens_point(LENS_RING_INNER, b, front), lens_point(LENS_RING_INNER, a, front), inward)
        # The disc sits a little behind the ring's lip.
        depth = front - LENS_PROUD * .45
        core.triangle((CENTER[0], depth, LENS_HEIGHT),
                      lens_point(LENS_RING_INNER, a, depth),
                      lens_point(LENS_RING_INNER, b, depth), south)


def arrow(mesh):
    """An arrow lying on the top pane, pointing the way the lens faces."""
    cx, cy = CENTER
    pane = TOP - INSET
    # Counter-clockwise as the numbers run, which is what prism_walls wants.
    outline = [
        (cx + ARROW_SHAFT, cy - ARROW_TAIL), (cx + ARROW_SHAFT, cy + ARROW_NECK),
        (cx + ARROW_BARB, cy + ARROW_NECK), (cx, cy + ARROW_TIP),
        (cx - ARROW_BARB, cy + ARROW_NECK), (cx - ARROW_SHAFT, cy + ARROW_NECK),
        (cx - ARROW_SHAFT, cy - ARROW_TAIL),
    ]
    mesh.prism_walls(outline, pane, pane + ARROW_PROUD)
    # Every corner can be seen from the middle of the neck, so one fan from
    # there covers the head and the shaft without spilling into the notches.
    mesh.fan((cx, cy + ARROW_NECK), outline, pane + ARROW_PROUD, True)


def emitter(color, crystal=False):
    palette = COLORS[color]
    panes, ring, core, pointer = (Primitive() for _ in range(4))
    iron = Crystal() if crystal else Primitive()
    (crystal_frame if crystal else frame)(iron)
    glass(panes)
    lens(ring, core)
    arrow(pointer)
    meshes = {"Frame": iron, "Glass": panes, "LensRing": ring, "LensCore": core,
              "Arrow": pointer}
    materials = {
        "Frame": material("Frame", (.105, .112, .130), .70, .46),
        "Glass": emissive("Glass", palette["glass"], palette["glass_emission"], .85),
        "LensRing": material("LensRing", (.300, .315, .345), .80, .34),
        "LensCore": emissive("LensCore", palette.get("lens", (.80, .95, .84)), palette["lens_emission"], 6.0),
        # Paler and brighter than the glass it lies on, and no brighter than
        # it needs to be: a lit shape this size blooms.
        "Arrow": emissive("Arrow", palette.get("lens", (.80, .95, .84)), palette["lens_emission"], 2.4),
    }
    if crystal:
        # As make_crystals.py finishes its blocks.
        materials["Frame"] = {
            "name": "Frame", "emissiveFactor": [.055, .022, .008],
            "pbrMetallicRoughness": {
                "baseColorTexture": {"index": 0}, "metallicFactor": .04, "roughnessFactor": .38}}
    return meshes, materials


def unpowered(materials):
    """The cage keeps its finish when unpowered. Glass, lens and pointer retain
    their color but stop glowing, making receivers' board-wide power condition
    visible even at the emitter itself."""
    result = copy.deepcopy(materials)
    for name in ("Glass", "LensCore", "Arrow"):
        surface = result[name]
        surface.pop("emissiveFactor", None)
        surface.pop("extensions", None)
        base = surface["pbrMetallicRoughness"]["baseColorFactor"]
        strength = .45 if name == "Glass" else .32
        surface["pbrMetallicRoughness"]["baseColorFactor"] = [
            *(component * strength for component in base[:3]), base[3]]
    return result


def main():
    generator = "tools/make_beam_emitter_model.py"
    facets = facet_texture()
    for color in COLORS:
        meshes, materials = emitter(color)
        path = OUTPUT_DIRECTORY / f"beam_emitter_{color}.glb"
        write_glb(path, meshes, materials, generator=generator)
        write_glb(path.with_stem(path.stem + "_off"), meshes, unpowered(materials), generator=generator)

        meshes, materials = emitter(color, crystal=True)
        extras = {"uvs": {"Frame": meshes["Frame"].uvs}, "image": facets}
        path = OUTPUT_DIRECTORY / f"crystal_beam_emitter_{color}.glb"
        write_textured_glb(path, meshes, materials, extras, generator)
        write_textured_glb(
            path.with_stem(path.stem + "_off"), meshes, unpowered(materials), extras, generator)


if __name__ == "__main__":
    main()
