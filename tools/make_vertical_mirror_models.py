#!/usr/bin/env python3
"""Deterministically author the four vertical mirrors.

Each is an open cube of bars with a pane slanting through it from edge to edge
at an eighth of a turn. The glass looks north and up in `mirror_up.glb` and
`magic_mirror_up.glb`, north and down in the two `_down` ones. The plain ones
are made like the plain mirror, of walnut with flat pale glass, and the magic
ones like the magic mirror, of silver with jewels around glowing glass.

Coordinates and the reasons for them are in make_mirror_models.py, whose parts
these are made with. The engine turns these by quarter turns only, so the cube
may fill the tile. The glass passes through the middle of the cell at
BEAM_HEIGHT, where a beam turns. From above, the glass that looks down is hidden behind its back, or
seen edge on, so those two have an arrow across the top to the side they face.

Only Python's standard library is required. Re-running produces identical GLBs.
"""
from __future__ import annotations

import itertools
import math

from make_energy_plate_models import OUTPUT_DIRECTORY, material
from make_mirror_models import (BEAM_HEIGHT, CENTER, Pane, cap, emissive, gem, glass_texture, loft,
                                pane_box, png, slab, srgb, write_glb)
from make_rotator_models import Primitive

HALF = .43                       # half of the cube's side, to the bars' outside
LOW, HIGH = BEAM_HEIGHT - HALF, BEAM_HEIGHT + HALF


class SlantedPane(Pane):
    """v runs up the slant and w out of the glass; both start at the middle."""

    def __init__(self, up):
        s = math.sqrt(.5)
        # The pane that looks up leans away from the north, the other toward it.
        self.up = (0.0, s, s) if up else (0.0, -s, s)
        self.out = (0.0, -s, s) if up else (0.0, -s, -s)
        self.origin = (*CENTER, BEAM_HEIGHT)


class Upright(Pane):
    """A side of the cube: v is straight up, w out of the side."""

    def __init__(self, turns):
        self.turns = turns
        self.origin = (*CENTER, BEAM_HEIGHT)

    def direction(self, u, v, w):
        x, y = u, -w
        for _ in range(self.turns):
            x, y = -y, x
        return (x, y, v)

    def point(self, u, v, w=0.0):
        return tuple(o + d for o, d in zip(self.origin, self.direction(u, v, w)))


def box(mesh, low, high, bevel=0.0):
    """A box with the edges along its length cut off at an eighth of a turn."""
    size = [high[i] - low[i] for i in range(3)]
    axis = size.index(max(size))
    a, b = (axis + 1) % 3, (axis + 2) % 3
    outline = [(low[a] + bevel, low[b]), (high[a] - bevel, low[b]), (high[a], low[b] + bevel),
               (high[a], high[b] - bevel), (high[a] - bevel, high[b]), (low[a] + bevel, high[b]),
               (low[a], high[b] - bevel), (low[a], low[b] + bevel)]

    def at(p, along):
        result = [0.0] * 3
        result[a], result[b], result[axis] = p[0], p[1], along
        return tuple(result)

    middle = ((low[a] + high[a]) / 2, (low[b] + high[b]) / 2)
    for index, p in enumerate(outline):
        q = outline[(index + 1) % 8]
        if math.dist(p, q) < 1e-9:
            continue
        outward = at(((p[0] + q[0]) / 2 - middle[0], (p[1] + q[1]) / 2 - middle[1]), 0.0)
        mesh.quad(at(p, low[axis]), at(q, low[axis]), at(q, high[axis]), at(p, high[axis]), outward)
        for end, side in ((low[axis], -1.0), (high[axis], 1.0)):
            mesh.triangle(at(middle, end), at(p, end), at(q, end), at((0.0, 0.0), side))


def cube(bars, corners, thick, corner, bevel):
    """The twelve bars, and a block over each corner."""
    low = (CENTER[0] - HALF, CENTER[1] - HALF, LOW)
    high = (CENTER[0] + HALF, CENTER[1] + HALF, HIGH)
    for axis in range(3):
        a, b = (axis + 1) % 3, (axis + 2) % 3
        for far_a, far_b in itertools.product((False, True), repeat=2):
            start, end = [0.0] * 3, [0.0] * 3
            start[axis], end[axis] = low[axis] + corner * .5, high[axis] - corner * .5
            for i, far in ((a, far_a), (b, far_b)):
                start[i] = high[i] - thick if far else low[i]
                end[i] = high[i] if far else low[i] + thick
            box(bars, start, end, bevel)
    grow = .010
    for far in itertools.product((False, True), repeat=3):
        start = [high[i] - corner if far[i] else low[i] - (grow if i < 2 else 0.0) for i in range(3)]
        end = [high[i] + grow if far[i] else low[i] + corner for i in range(3)]
        box(corners, start, end, .012)


def rectangle(half_u, half_v, inset):
    return [(-half_u + inset, -half_v + inset), (half_u - inset, -half_v + inset),
            (half_u - inset, half_v - inset), (-half_u + inset, half_v - inset)]


def glass_frame(frame, bead, half_u, half_v, bar, lip, front, back):
    """The pane's own frame, and a bead between it and the glass."""
    shape = lambda inset: rectangle(half_u, half_v, inset)
    pane = frame[1]
    loft(frame[0], pane, [(shape(bar), back), (shape(0.0), back), (shape(0.0), front - .010),
                          (shape(.010), front), (shape(bar - .010), front),
                          (shape(bar), front - .010), (shape(bar), back)])
    loft(bead, pane, [(shape(bar), front - .014), (shape(bar + lip), front - .020),
                      (shape(bar + lip), 0.0)])
    return shape(bar + lip), shape(bar)


def arrow(mesh):
    """Across the top, pointing to the side that the glass looks to."""
    top, back, front = Lying(), HALF - .05, -HALF + .05
    slab(mesh, top, [(-.045, front + .21), (.045, front + .21), (.045, back), (-.045, back)],
         HIGH - .050, HIGH - .006)
    slab(mesh, top, [(0.0, front), (.150, front + .22), (-.150, front + .22)],
         HIGH - .050, HIGH + .004)


def plain(up):
    frame, corners, bead, glass, glint, backing = (Primitive() for _ in range(6))
    thick = .070
    cube(frame, corners, thick, .098, .012)
    pane = SlantedPane(up)
    half_u, half_v = HALF - thick + .004, (HALF - thick * .75) * math.sqrt(2.0)
    opening, board = glass_frame((frame, pane), bead, half_u, half_v, .040, .014, .026, -.040)
    cap(glass, pane, opening, 0.0, True)
    left, right = opening[0][0] + .03, opening[1][0] - .03
    for low, width in ((-.20, .075), (-.055, .032)):
        rise = .42 * (right - left)
        glint.quad(pane.point(left, low, .004), pane.point(right, low + rise, .004),
                   pane.point(right, low + rise + width, .004), pane.point(left, low + width, .004),
                   pane.direction(0.0, 0.0, 1.0))
    # The back: a board with two battens across it.
    cap(backing, pane, board, -.030, False)
    for v in (-.27, .22):
        pane_box(frame, pane, -half_u + .03, v, half_u - .03, v + .05, -.044, -.030)

    if not up:
        arrow(corners)

    meshes = {"Frame": frame, "Corners": corners, "Bead": bead, "Glass": glass, "Glint": glint,
              "Backing": backing}
    materials = {
        "Frame": material("Frame", srgb(104, 62, 36), .0, .62),
        "Corners": material("Corners", srgb(196, 140, 76), .0, .55),
        "Bead": material("Bead", srgb(196, 140, 76), .0, .55),
        "Glass": emissive("Glass", srgb(170, 186, 232), srgb(170, 186, 232), .16, .25, .30),
        "Glint": emissive("Glint", srgb(226, 234, 252), srgb(226, 234, 252), .22, .25, .30),
        "Backing": material("Backing", srgb(138, 92, 56), .0, .74),
    }
    return meshes, materials, {}


def magic(up):
    frame, corners, edge, glass, backing, jewel, star, plinth, inlay = (Primitive() for _ in range(9))
    thick = .066
    cube(frame, corners, thick, .116, .018)
    pane = SlantedPane(up)
    half_u, half_v = HALF - thick + .004, (HALF - thick * .75) * math.sqrt(2.0)
    opening, board = glass_frame((frame, pane), edge, half_u, half_v, .042, .016, .032, -.046)
    cap(glass, pane, opening, 0.0, True)
    cap(backing, pane, board, -.034, False)
    # A saltire across the back.
    reach_u, reach_v, width = half_u - .04, half_v - .04, .022
    length = math.hypot(reach_u, reach_v)
    for sign in (-1.0, 1.0):
        across = (-reach_v / length * width, sign * reach_u / length * width)
        a, b = (-reach_u, -reach_v * sign), (reach_u, reach_v * sign)
        cap(frame, pane, [(a[0] + across[0], a[1] + across[1]), (a[0] - across[0], a[1] - across[1]),
                          (b[0] - across[0], b[1] - across[1]), (b[0] + across[0], b[1] + across[1])],
            -.044, False)
    gem(jewel, Flipped(pane), 0.0, 0.0, .044, .050, .030)

    # A pink stone at the middle of each upper bar, blue ones on the corners,
    # and a line of light along the lower bars.
    for turns in range(4):
        side = Upright(turns)
        gem(jewel, side, 0.0, HALF - thick * .5, HALF, .034, .026)
        for u in (-1.0, 1.0):
            gem(star, side, u * (HALF - .058), HALF - .058, HALF + .010, .030, .022)
        pane_box(plinth, side, -HALF - .012, -HALF, HALF + .012, -HALF + .078, HALF - .04, HALF + .014)
        pane_box(inlay, side, -HALF + .10, -HALF + .032, HALF - .10, -HALF + .048, HALF, HALF + .018)
    if not up:
        arrow(inlay)
    top = Lying()
    for x, y in itertools.product((-1.0, 1.0), repeat=2):
        gem(star, top, x * (HALF - .058), y * (HALF - .058), HIGH + .010, .034, .044)

    meshes = {"Frame": frame, "Corners": corners, "Glass": glass, "Edge": edge, "Backing": backing,
              "Jewel": jewel, "Star": star, "Plinth": plinth, "Inlay": inlay}
    glass_material = emissive("Glass", (1.0, 1.0, 1.0), (1.0, 1.0, 1.0), 1.0, .0, .22)
    glass_material["pbrMetallicRoughness"]["baseColorTexture"] = {"index": 0}
    glass_material["emissiveTexture"] = {"index": 0}
    materials = {
        "Frame": material("Frame", srgb(206, 210, 226), .25, .40),
        "Corners": material("Corners", srgb(222, 226, 240), .25, .36),
        "Glass": glass_material,
        "Edge": emissive("Edge", srgb(232, 238, 255), srgb(190, 215, 255), .55, .40, .30),
        "Backing": material("Backing", srgb(104, 110, 146), .10, .62),
        "Jewel": emissive("Jewel", srgb(255, 150, 215), srgb(255, 110, 200), 2.6, .0, .22),
        "Star": emissive("Star", srgb(150, 232, 255), srgb(110, 225, 255), 2.4, .0, .22),
        "Plinth": emissive("Plinth", srgb(132, 178, 228), srgb(110, 170, 240), .16, .10, .30),
        "Inlay": emissive("Inlay", srgb(215, 245, 255), srgb(150, 230, 255), 2.2, .0, .30),
    }
    uvs = {"Glass": [((p[0] - CENTER[0]) / (2.0 * half_u) + .5, .5 - (p[2] - BEAM_HEIGHT) / (2.0 * HALF))
                     for p in glass.positions]}
    return meshes, materials, {"uvs": uvs, "image": png(glass_texture())}


class Flipped(Pane):
    """The back of a pane, as its own front."""

    def __init__(self, pane):
        self.up, self.origin = pane.up, pane.origin
        self.out = tuple(-c for c in pane.out)


class Lying(Pane):
    """A level pane; u and v run from the middle of the tile, w is height."""

    def __init__(self):
        self.up, self.out, self.origin = (0.0, 1.0, 0.0), (0.0, 0.0, 1.0), (*CENTER, 0.0)


def main():
    for name, build in (("mirror", plain), ("magic_mirror", magic)):
        for way in ("up", "down"):
            write_glb(OUTPUT_DIRECTORY / f"{name}_{way}.glb", *build(way == "up"))


if __name__ == "__main__":
    main()
