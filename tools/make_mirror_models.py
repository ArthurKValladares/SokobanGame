#!/usr/bin/env python3
"""Deterministically author the two mirrors.

Both are standing mirrors: a framed pane leaning back on a plinth, propped
from behind by a leg. They are told apart at a glance and from any side, and
what tells them apart is what the two do: the magic mirror has the more
ornate frame and the brighter glass.

`mirror.glb` is the plain mirror: a walnut frame with a round-arched head,
flat pale glass and a board to stand on. `magic_mirror.glb` is the magic one:
a silver frame with a pointed head, horns, a jewelled crest and a toothed
inner edge, on a plinth of pale crystal, around glass that glows in bands of
shifting color. The glass is the one textured surface; its image is painted
here and embedded.

Coordinates use the engine's unit tile convention: x east, y south, z up.
The asset manifest must load these with preserveSourceScale. The glass faces
-y, north, and the engine turns every mirror an eighth of a turn further
(`mirrorModelRotationOffsetRadians`), so in the game it faces a corner of its
cell, which is the way a mirror turns a beam. Everything here must stay
inside the unit tile, and what is far from the pane's line must stay nearer
the middle, or that eighth of a turn swings it into the next cell. The glass
passes through the middle of the cell at BEAM_HEIGHT: keep that equal to
`beamElevation` in `src/engine/BeamConfig.hpp`, or a beam turns in the air
beside the pane. The back of each mirror stops a beam, so the back must not
look like the front: a board, battens and the leg are what say so.

Only Python's standard library is required. Re-running produces identical GLBs.
"""
from __future__ import annotations

import json
import math
import struct
import zlib

from make_energy_plate_models import OUTPUT_DIRECTORY, material
from make_rotator_models import Primitive, _to_gltf

CENTER = (.5, .5)
BEAM_HEIGHT = .44
LEAN = math.radians(14.0)   # how far the pane leans back from upright
ARC_SEGMENTS = 14           # samples along each curve of a frame's head


def srgb(red, green, blue):
    """A color given as it should look, as the linear factor glTF stores."""
    def linear(value):
        value /= 255.0
        return value / 12.92 if value <= .04045 else ((value + .055) / 1.055) ** 2.4
    return (round(linear(red), 4), round(linear(green), 4), round(linear(blue), 4))


def emissive(name, color, emission_color, strength, metallic=.0, roughness=.35):
    result = material(name, color, metallic, roughness)
    result["emissiveFactor"] = list(emission_color)
    result["extensions"] = {
        "KHR_materials_emissive_strength": {"emissiveStrength": strength}}
    return result


# ------------------------------------------------------------------ the pane
class Pane:
    """Maps the pane's own coordinates onto the tile.

    u runs along the pane (east at no turn), v up its leaning face from the
    foot, and w out of the glass toward whoever looks into it.
    """

    def __init__(self, foot_height):
        sin, cos = math.sin(LEAN), math.cos(LEAN)
        self.up = (0.0, sin, cos)
        self.out = (0.0, -cos, sin)
        # The glass (w = 0) is to cross the cell's middle at beam height.
        along = (BEAM_HEIGHT - foot_height) / cos
        self.origin = (CENTER[0], CENTER[1] - along * sin, foot_height)

    def point(self, u, v, w=0.0):
        return tuple(self.origin[i] + (u if i == 0 else 0.0) +
                     v * self.up[i] + w * self.out[i] for i in range(3))

    def direction(self, u, v, w):
        return tuple((u if i == 0 else 0.0) + v * self.up[i] + w * self.out[i]
                     for i in range(3))

    def height_at(self, v, w=0.0):
        return self.point(0.0, v, w)[2]


def polygon_center(outline):
    return tuple(sum(p[i] for p in outline) / len(outline) for i in range(2))


def loft(mesh, pane, loops, hollow=False):
    """Join closed outlines sampled alike, each at its own depth.

    `loops` is a list of (outline, w). Consecutive loops are joined by quads
    that face away from the middle of the bar the loops wrap, or toward it
    when `hollow` says they line a channel cut into something.
    """
    count = len(loops[0][0])
    depth = sum(w for _, w in loops) / len(loops)
    sign = -1.0 if hollow else 1.0
    for (near, near_w), (far, far_w) in zip(loops, loops[1:]):
        for index in range(count):
            following = (index + 1) % count
            quad = [(near[index], near_w), (near[following], near_w),
                    (far[following], far_w), (far[index], far_w)]
            middle = tuple(sum(p[i] for p, _ in quad) / 4 for i in range(2))
            core = tuple(sum(outline[index][i] + outline[following][i]
                             for outline, _ in loops) / (2 * len(loops))
                         for i in range(2))
            outward = pane.direction(sign * (middle[0] - core[0]),
                                     sign * (middle[1] - core[1]),
                                     sign * ((near_w + far_w) * .5 - depth))
            mesh.quad(*(pane.point(p[0], p[1], w) for p, w in quad), outward)


def cap(mesh, pane, outline, w, front):
    """Fill a convex outline at depth w, facing out of the glass or behind."""
    center = polygon_center(outline)
    outward = pane.direction(0.0, 0.0, 1.0 if front else -1.0)
    middle = pane.point(center[0], center[1], w)
    for index, p in enumerate(outline):
        q = outline[(index + 1) % len(outline)]
        mesh.triangle(middle, pane.point(p[0], p[1], w), pane.point(q[0], q[1], w), outward)


def slab(mesh, pane, outline, back, front):
    """A convex outline thickened between two depths."""
    cap(mesh, pane, outline, front, True)
    cap(mesh, pane, outline, back, False)
    center = polygon_center(outline)
    for index, p in enumerate(outline):
        q = outline[(index + 1) % len(outline)]
        outward = pane.direction((p[0] + q[0]) * .5 - center[0],
                                 (p[1] + q[1]) * .5 - center[1], 0.0)
        mesh.quad(pane.point(p[0], p[1], back), pane.point(q[0], q[1], back),
                  pane.point(q[0], q[1], front), pane.point(p[0], p[1], front), outward)


def pane_box(mesh, pane, u0, v0, u1, v1, back, front):
    slab(mesh, pane, [(u0, v0), (u1, v0), (u1, v1), (u0, v1)], back, front)


def strip(mesh, pane, left, right, back, front):
    """A band thickened between two depths, given by its two edges.

    The edges are sampled alike from one end to the other; an end where they
    meet in a point needs no cap, and the others are closed.
    """
    face, behind = pane.direction(0.0, 0.0, 1.0), pane.direction(0.0, 0.0, -1.0)
    for index in range(len(left) - 1):
        a, b, c, d = left[index], left[index + 1], right[index + 1], right[index]
        mesh.quad(*(pane.point(p[0], p[1], front) for p in (a, b, c, d)), face)
        mesh.quad(*(pane.point(p[0], p[1], back) for p in (a, b, c, d)), behind)
        for p, q, other in ((a, b, d), (d, c, a)):
            outward = pane.direction(p[0] - other[0], p[1] - other[1], 0.0)
            mesh.quad(pane.point(p[0], p[1], back), pane.point(q[0], q[1], back),
                      pane.point(q[0], q[1], front), pane.point(p[0], p[1], front), outward)
    for end, inner in ((0, 1), (len(left) - 1, len(left) - 2)):
        p, q = left[end], right[end]
        if math.dist(p, q) < 1e-9:
            continue
        outward = pane.direction(p[0] - left[inner][0], p[1] - left[inner][1], 0.0)
        mesh.quad(pane.point(p[0], p[1], back), pane.point(q[0], q[1], back),
                  pane.point(q[0], q[1], front), pane.point(p[0], p[1], front), outward)


# ------------------------------------------------------- the frames' outlines
def round_head(half_width, shoulder, rise, inset):
    """A rectangle under a shallow round arch, `inset` inside its full size.

    Every inset gives the same number of points in the same order, so two
    insets can be lofted into the bar between them.
    """
    radius = (half_width * half_width + rise * rise) / (2.0 * rise)
    center = shoulder + rise - radius
    half = half_width - inset
    reach = math.asin(half / (radius - inset))
    points = [(-half, inset), (half, inset)]
    for step in range(2 * ARC_SEGMENTS + 1):
        angle = reach - 2.0 * reach * step / (2 * ARC_SEGMENTS)
        points.append(((radius - inset) * math.sin(angle),
                       center + (radius - inset) * math.cos(angle)))
    return points


def pointed_head(half_width, shoulder, spread, inset):
    """A rectangle under a pointed arch of two arcs, `inset` inside it.

    Each arc is struck from a point `spread` beyond the middle on the far
    side, at shoulder height, so a larger spread gives a taller point.
    """
    radius = half_width + spread - inset
    half = half_width - inset
    peak = math.acos(spread / radius)
    points = [(-half, inset), (half, inset)]
    for step in range(ARC_SEGMENTS + 1):          # the right arc, going up
        angle = peak * step / ARC_SEGMENTS
        points.append((-spread + radius * math.cos(angle),
                       shoulder + radius * math.sin(angle)))
    for step in range(1, ARC_SEGMENTS + 1):       # the left arc, coming down
        angle = peak * (1.0 - step / ARC_SEGMENTS)
        points.append((spread - radius * math.cos(angle),
                       shoulder + radius * math.sin(angle)))
    return points


# ----------------------------------------------------------- in tile coordinates
def footing(pane, half_width, front, back, grow=0.0):
    """A plinth's outline: a rectangle lying along the pane, from `front`
    ahead of the glass's foot to `back` behind it, where the leg comes down.
    Counter-clockwise as the numbers run, which is what prism_walls wants."""
    x0, x1 = CENTER[0] - half_width - grow, CENTER[0] + half_width + grow
    y0, y1 = pane.origin[1] - front - grow, pane.origin[1] + back + grow
    return [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]


def tier(mesh, low, high, z0, z1, top=True, bottom=False):
    """One step of a plinth, its sides running from outline `low` at z0 to
    outline `high` at z1."""
    middle = polygon_center(low)
    for index in range(len(low)):
        following = (index + 1) % len(low)
        outward = ((low[index][0] + low[following][0]) * .5 - middle[0],
                   (low[index][1] + low[following][1]) * .5 - middle[1], 0.0)
        mesh.quad((*low[index], z0), (*low[following], z0),
                  (*high[following], z1), (*high[index], z1), outward)
    if top:
        mesh.fan(polygon_center(high), high, z1, True)
    if bottom:
        mesh.fan(middle, low, z0, False)


def flat_band(mesh, outer, inner, z):
    """A flat ring lying on a plinth, between two outlines sampled alike."""
    for index in range(len(outer)):
        following = (index + 1) % len(outer)
        mesh.quad((*outer[index], z), (*outer[following], z),
                  (*inner[following], z), (*inner[index], z), (0, 0, 1))


def prop(mesh, pane, half_width, v_top, reach, back, thickness, foot_height):
    """The leg behind the pane: from the frame's back at height v_top along
    the pane, down and away to the plinth `reach` behind the glass's foot."""
    upper = pane.point(0.0, v_top, back)
    lower = pane.point(0.0, v_top - thickness * 1.5, back)
    foot = pane.origin[1] + reach
    # The leg's side, in the y-z plane, going round.
    profile = [(lower[1], lower[2]), (foot - thickness * 1.2, foot_height),
               (foot, foot_height), (upper[1], upper[2])]
    middle = (sum(p[0] for p in profile) / 4, sum(p[1] for p in profile) / 4)
    x0, x1 = CENTER[0] - half_width, CENTER[0] + half_width
    for index, p in enumerate(profile):
        q = profile[(index + 1) % 4]
        outward = (0.0, (p[0] + q[0]) * .5 - middle[0], (p[1] + q[1]) * .5 - middle[1])
        mesh.quad((x0, *p), (x1, *p), (x1, *q), (x0, *q), outward)
    for x, side in ((x0, -1.0), (x1, 1.0)):
        mesh.quad(*((x, *p) for p in profile), (side, 0.0, 0.0))


# ------------------------------------------------------------ the plain mirror
PLAIN_HALF_WIDTH = .420
PLAIN_SHOULDER = .600
PLAIN_RISE = .120
PLAIN_BAR = .086
PLAIN_BEAD = .020
PLAIN_FRONT = .034          # the frame stands this far out of the glass
PLAIN_BACK = -.062          # and this far behind it
PLAIN_BEVEL = .014
PLAIN_FOOT = .078           # the top of its board


def plain_mirror():
    frame, bead, glass, glint, backing, board, board_top = (Primitive() for _ in range(7))
    pane = Pane(PLAIN_FOOT)
    shape = lambda inset: round_head(PLAIN_HALF_WIDTH, PLAIN_SHOULDER, PLAIN_RISE, inset)

    # The bar: up its outer wall, over a bevelled front, down into the opening.
    loft(frame, pane, [
        (shape(PLAIN_BAR), PLAIN_BACK), (shape(0.0), PLAIN_BACK),
        (shape(0.0), PLAIN_FRONT - PLAIN_BEVEL), (shape(PLAIN_BEVEL), PLAIN_FRONT),
        (shape(PLAIN_BAR - PLAIN_BEVEL), PLAIN_FRONT),
        (shape(PLAIN_BAR), PLAIN_FRONT - PLAIN_BEVEL),
        (shape(PLAIN_BAR), PLAIN_BACK),
    ])
    # A paler bead between the bar and the glass.
    opening = PLAIN_BAR + PLAIN_BEAD
    loft(bead, pane, [
        (shape(PLAIN_BAR), PLAIN_FRONT - PLAIN_BEVEL - .010),
        (shape(opening), PLAIN_FRONT - PLAIN_BEVEL - .016),
        (shape(opening), 0.0),
    ])
    cap(glass, pane, shape(opening), 0.0, True)
    # Two slanting streaks of light, the way glass is drawn.
    for low, width in ((.21, .052), (.315, .023)):
        left, right = -PLAIN_HALF_WIDTH + opening + .03, PLAIN_HALF_WIDTH - opening - .03
        slope = .42
        a = (left, low)
        b = (right, low + slope * (right - left))
        glint.quad(pane.point(a[0], a[1], .004), pane.point(b[0], b[1], .004),
                   pane.point(b[0], b[1] + width, .004), pane.point(a[0], a[1] + width, .004),
                   pane.direction(0.0, 0.0, 1.0))
    # The back: a board set into the frame, with two battens across it.
    cap(backing, pane, shape(PLAIN_BAR), PLAIN_BACK + .012, False)
    for height in (.20, .49):
        pane_box(frame, pane, -PLAIN_HALF_WIDTH + PLAIN_BAR, height,
                 PLAIN_HALF_WIDTH - PLAIN_BAR, height + .05, PLAIN_BACK, PLAIN_BACK + .012)
    prop(frame, pane, .036, .49, .27, PLAIN_BACK, .052, PLAIN_FOOT)

    outline = footing(pane, PLAIN_HALF_WIDTH + .010, .075, .29)
    tier(board, outline, outline, 0.0, PLAIN_FOOT, top=True, bottom=True)
    # A paler panel let into the top, inside a border of the darker wood.
    panel = footing(pane, PLAIN_HALF_WIDTH + .010, .075, .29, -.032)
    board_top.fan(polygon_center(panel), panel, PLAIN_FOOT + .004, True)

    meshes = {"Frame": frame, "Bead": bead, "Glass": glass, "Glint": glint,
              "Backing": backing, "Board": board, "BoardTop": board_top}
    materials = {
        "Frame": material("Frame", srgb(104, 62, 36), .0, .62),
        "Bead": material("Bead", srgb(196, 140, 76), .0, .55),
        # Flat and pale, and lit only a little from within: enough to keep it
        # glass in shadow, far short of the magic mirror's glow.
        "Glass": emissive("Glass", srgb(170, 186, 232), srgb(170, 186, 232), .16, .25, .30),
        "Glint": emissive("Glint", srgb(226, 234, 252), srgb(226, 234, 252), .22, .25, .30),
        "Backing": material("Backing", srgb(138, 92, 56), .0, .74),
        "Board": material("Board", srgb(112, 70, 42), .0, .68),
        "BoardTop": material("BoardTop", srgb(206, 164, 110), .0, .66),
    }
    return meshes, materials, {}


# ------------------------------------------------------------ the magic mirror
MAGIC_HALF_WIDTH = .385
MAGIC_SHOULDER = .300
MAGIC_SPREAD = .160
MAGIC_BAR = .096
MAGIC_BEAD = .022
MAGIC_FRONT = .044
MAGIC_BACK = -.072
MAGIC_BEVEL = .020
MAGIC_FOOT = .090
GLASS_TEXTURE_SIZE = 64


def horn(mesh, pane, side, back, front):
    """A horn rising out of a shoulder of the frame and curling back in."""
    reach, rise = MAGIC_HALF_WIDTH, MAGIC_SHOULDER
    spine = [(reach - .050, rise - .040), (reach + .034, rise + .028),
             (reach + .076, rise + .112), (reach + .070, rise + .205),
             (reach + .022, rise + .282)]
    width = [.058, .050, .039, .024, .0]
    left, right = [], []
    for index, (point, half) in enumerate(zip(spine, width)):
        before = spine[max(index - 1, 0)]
        after = spine[min(index + 1, len(spine) - 1)]
        along = (after[0] - before[0], after[1] - before[1])
        length = math.hypot(*along)
        normal = (-along[1] / length, along[0] / length)
        left.append((side * (point[0] + normal[0] * half), point[1] + normal[1] * half))
        right.append((side * (point[0] - normal[0] * half), point[1] - normal[1] * half))
    strip(mesh, pane, left, right, back, front)


def crest(mesh, pane, apex, back, front):
    """A spire over the point of the arch, with a shoulder to either side."""
    outline = [(-.105, apex - .070), (.105, apex - .070), (.062, apex - .004),
               (.030, apex + .022), (0.0, apex + .105), (-.030, apex + .022),
               (-.062, apex - .004)]
    slab(mesh, pane, outline, back, front)


def gem(mesh, pane, u, v, w, radius, height):
    """A cut stone: a low eight-sided pyramid standing out of the frame."""
    ring = [(u + radius * math.cos(math.tau * i / 8), v + radius * math.sin(math.tau * i / 8))
            for i in range(8)]
    tip = pane.point(u, v, w + height)
    for index, p in enumerate(ring):
        q = ring[(index + 1) % 8]
        outward = pane.direction((p[0] + q[0]) * .5 - u, (p[1] + q[1]) * .5 - v, radius)
        mesh.triangle(pane.point(p[0], p[1], w), pane.point(q[0], q[1], w), tip, outward)


def stud(mesh, pane, u, v, w, half, height):
    """A square boss, its corners to the compass."""
    ring = [(u + half, v), (u, v + half), (u - half, v), (u, v - half)]
    tip = pane.point(u, v, w + height)
    for index, p in enumerate(ring):
        q = ring[(index + 1) % 4]
        outward = pane.direction((p[0] + q[0]) * .5 - u, (p[1] + q[1]) * .5 - v, half)
        mesh.triangle(pane.point(p[0], p[1], w), pane.point(q[0], q[1], w), tip, outward)


def teeth(mesh, pane, outline, depth):
    """Small points reaching in over the glass from the arch's inner edge."""
    center = polygon_center(outline)
    # The arch is everything after the two bottom corners.
    arch = outline[2:]
    for index in range(1, len(arch) - 2, 2):
        a, b = arch[index], arch[index + 1]
        middle = ((a[0] + b[0]) * .5, (a[1] + b[1]) * .5)
        inward = (center[0] - middle[0], center[1] - middle[1])
        length = math.hypot(*inward)
        tip = (middle[0] + inward[0] / length * .034, middle[1] + inward[1] / length * .034)
        mesh.triangle(pane.point(a[0], a[1], depth), pane.point(b[0], b[1], depth),
                      pane.point(tip[0], tip[1], depth), pane.direction(0.0, 0.0, 1.0))


def glass_texture():
    """Soft bands of color slanting across the glass, as RGB rows."""
    size = GLASS_TEXTURE_SIZE
    rows = []
    for y in range(size):
        row = bytearray()
        for x in range(size):
            s, t = (x + .5) / size, (y + .5) / size
            phase = 1.55 * t + .45 * s + .06 * math.sin(math.tau * (s * 1.3 + t * .4))
            sheen = math.exp(-((s - .30) ** 2 + (t - .26) ** 2) / .055) * .16
            for offset in (.02, .36, .68):
                wave = .5 + .5 * math.cos(math.tau * (phase + offset))
                value = .60 + .40 * wave + sheen
                row.append(max(0, min(255, round(255 * value))))
        rows.append(bytes(row))
    return rows


def png(rows):
    """An RGB PNG whose bytes do not depend on the zlib that wrote them."""
    height, width = len(rows), len(rows[0]) // 3
    raw = b"".join(b"\0" + row for row in rows)
    # One stored deflate block: no compressor has a say in the bytes.
    assert len(raw) < 65536
    stream = (b"\x78\x01" + b"\x01" + struct.pack("<HH", len(raw), len(raw) ^ 0xFFFF) + raw +
              struct.pack(">I", zlib.adler32(raw)))

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data +
                struct.pack(">I", zlib.crc32(kind + data)))

    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", stream) + chunk(b"IEND", b""))


def magic_mirror():
    (frame, recess, glass, edge, backing, jewel, star, plinth, plinth_top,
     inlay) = (Primitive() for _ in range(10))
    pane = Pane(MAGIC_FOOT)
    shape = lambda inset: pointed_head(MAGIC_HALF_WIDTH, MAGIC_SHOULDER, MAGIC_SPREAD, inset)
    apex = MAGIC_SHOULDER + math.sqrt(
        (MAGIC_HALF_WIDTH + MAGIC_SPREAD) ** 2 - MAGIC_SPREAD ** 2)

    # The bar, cut deeper than the plain mirror's: a wide bevel either side of
    # a narrow face, and a channel sunk into that face.
    channel = MAGIC_BAR * .5
    loft(frame, pane, [
        (shape(MAGIC_BAR), MAGIC_BACK), (shape(0.0), MAGIC_BACK),
        (shape(0.0), MAGIC_FRONT - MAGIC_BEVEL), (shape(MAGIC_BEVEL), MAGIC_FRONT),
        (shape(channel - .013), MAGIC_FRONT),
    ])
    loft(recess, pane, [
        (shape(channel - .013), MAGIC_FRONT), (shape(channel - .013), MAGIC_FRONT - .012),
        (shape(channel + .013), MAGIC_FRONT - .012), (shape(channel + .013), MAGIC_FRONT),
    ], hollow=True)
    loft(frame, pane, [
        (shape(channel + .013), MAGIC_FRONT), (shape(MAGIC_BAR - MAGIC_BEVEL), MAGIC_FRONT),
        (shape(MAGIC_BAR), MAGIC_FRONT - MAGIC_BEVEL), (shape(MAGIC_BAR), MAGIC_BACK),
    ])
    opening = MAGIC_BAR + MAGIC_BEAD
    loft(edge, pane, [
        (shape(MAGIC_BAR), MAGIC_FRONT - MAGIC_BEVEL - .008),
        (shape(opening), MAGIC_FRONT - MAGIC_BEVEL - .016),
        (shape(opening), 0.0),
    ])
    teeth(edge, pane, shape(opening), .012)
    cap(glass, pane, shape(opening), 0.0, True)

    crest(frame, pane, apex, MAGIC_BACK + .016, MAGIC_FRONT + .010)
    for side in (-1.0, 1.0):
        horn(frame, pane, side, MAGIC_BACK + .026, MAGIC_FRONT - .012)
    # A sill for the frame to stand on, wider than the frame.
    pane_box(frame, pane, -MAGIC_HALF_WIDTH - .030, -.004, MAGIC_HALF_WIDTH + .030, .058,
             MAGIC_BACK - .018, MAGIC_FRONT + .026)

    # Stones: one in the crest, one at each shoulder, three along the sill.
    gem(jewel, pane, 0.0, apex - .022, MAGIC_FRONT + .010, .034, .030)
    for side in (-1.0, 1.0):
        gem(star, pane, side * (MAGIC_HALF_WIDTH - channel), MAGIC_SHOULDER + .010,
            MAGIC_FRONT, .026, .022)
        gem(star, pane, side * .215, .027, MAGIC_FRONT + .026, .020, .018)
        for height in (.110, .200):
            stud(frame, pane, side * (MAGIC_HALF_WIDTH - channel), height,
                 MAGIC_FRONT - .012, .020, .020)
    gem(jewel, pane, 0.0, .027, MAGIC_FRONT + .026, .026, .022)

    cap(backing, pane, shape(MAGIC_BAR), MAGIC_BACK + .014, False)
    # A saltire across the back.
    for sign in (-1.0, 1.0):
        reach = MAGIC_HALF_WIDTH - MAGIC_BAR
        a, b = (-reach * sign, .080), (.215 * sign, .530)
        along = (b[0] - a[0], b[1] - a[1])
        length = math.hypot(*along)
        across = (-along[1] / length * .022, along[0] / length * .022)
        outline = [(a[0] + across[0], a[1] + across[1]), (a[0] - across[0], a[1] - across[1]),
                   (b[0] - across[0], b[1] - across[1]), (b[0] + across[0], b[1] + across[1])]
        if sign < 0:
            outline.reverse()
        slab(frame, pane, outline, MAGIC_BACK, MAGIC_BACK + .014)
    prop(frame, pane, .040, .47, .27, MAGIC_BACK, .056, MAGIC_FOOT)

    # Two steps of crystal with a lit line where the upper is set back.
    low, step = footing(pane, MAGIC_HALF_WIDTH + .034, .105, .30), .016
    tier(plinth, low, footing(pane, MAGIC_HALF_WIDTH + .034, .105, .30, -step), 0.0, .052,
         top=True, bottom=True)
    flat_band(inlay, footing(pane, MAGIC_HALF_WIDTH + .034, .105, .30, -step - .008),
              footing(pane, MAGIC_HALF_WIDTH + .034, .105, .30, -step - .026), .056)
    high = footing(pane, MAGIC_HALF_WIDTH + .034, .105, .30, -step - .034)
    tier(plinth_top, high, footing(pane, MAGIC_HALF_WIDTH + .034, .105, .30, -step - .046),
         .052, MAGIC_FOOT)

    meshes = {"Frame": frame, "Recess": recess, "Glass": glass, "Edge": edge,
              "Backing": backing, "Jewel": jewel, "Star": star, "Plinth": plinth,
              "PlinthTop": plinth_top, "Inlay": inlay}
    glass_material = emissive("Glass", (1.0, 1.0, 1.0), (1.0, 1.0, 1.0), 1.0, .0, .22)
    glass_material["pbrMetallicRoughness"]["baseColorTexture"] = {"index": 0}
    glass_material["emissiveTexture"] = {"index": 0}
    materials = {
        # Silver, but barely metallic: with nothing but sky to reflect, a
        # true metal goes dark, and this is to be the brighter mirror.
        "Frame": material("Frame", srgb(206, 210, 226), .25, .40),
        "Recess": material("Recess", srgb(94, 100, 140), .25, .50),
        "Glass": glass_material,
        "Edge": emissive("Edge", srgb(232, 238, 255), srgb(190, 215, 255), .55, .40, .30),
        "Backing": material("Backing", srgb(104, 110, 146), .10, .62),
        "Jewel": emissive("Jewel", srgb(255, 150, 215), srgb(255, 110, 200), 2.6, .0, .22),
        "Star": emissive("Star", srgb(150, 232, 255), srgb(110, 225, 255), 2.4, .0, .22),
        "Plinth": emissive("Plinth", srgb(132, 178, 228), srgb(110, 170, 240), .16, .10, .30),
        "PlinthTop": emissive("PlinthTop", srgb(176, 212, 244), srgb(150, 200, 250), .18, .10, .26),
        "Inlay": emissive("Inlay", srgb(215, 245, 255), srgb(150, 230, 255), 2.2, .0, .30),
    }
    # The glass is mapped across the frame's full width and height.
    top = apex
    uvs = {"Glass": [((p[0] - pane.origin[0]) / (2.0 * MAGIC_HALF_WIDTH) + .5,
                      1.0 - (p[2] - pane.height_at(0.0)) /
                      (pane.height_at(top) - pane.height_at(0.0)))
                     for p in glass.positions]}
    return meshes, materials, {"uvs": uvs, "image": png(glass_texture())}


def crystal_magic_mirror():
    """The magic mirror in a frame of the crystal blocks' orange. Other magic
    mirrors reflect it, as they do a crystal."""
    meshes, materials, extras = magic_mirror()
    materials.update({
        "Frame": emissive("Frame", srgb(244, 138, 72), srgb(255, 110, 40), .10, .05, .26),
        "Recess": material("Recess", srgb(150, 62, 30), .05, .40),
        "Backing": material("Backing", srgb(166, 84, 48), .05, .55),
        "Plinth": emissive("Plinth", srgb(226, 112, 54), srgb(255, 100, 40), .10, .05, .28),
        "PlinthTop": emissive("PlinthTop", srgb(250, 168, 104), srgb(255, 140, 70), .12, .05, .26),
        "Inlay": emissive("Inlay", srgb(255, 236, 200), srgb(255, 190, 110), 2.0, .0, .30),
    })
    return meshes, materials, extras


# -------------------------------------------------------------------- GLB writer
def validate(meshes):
    for name, mesh in meshes.items():
        if not mesh.positions or len(mesh.positions) % 3:
            raise ValueError(f"{name}: not a triangle list")
        for position, normal in zip(mesh.positions, mesh.normals):
            if not all(math.isfinite(c) for c in (*position, *normal)):
                raise ValueError(f"{name}: non-finite vertex")
            if abs(math.sqrt(sum(c * c for c in normal)) - 1.0) > 1e-6:
                raise ValueError(f"{name}: normal is not unit length")


def write_glb(path, meshes, materials, extras, generator="tools/make_mirror_models.py"):
    validate(meshes)
    binary = bytearray()
    views, accessors, primitives = [], [], []

    def view(data, target=None):
        binary.extend(b"\0" * (-len(binary) % 4))
        record = {"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)}
        if target is not None:
            record["target"] = target
        views.append(record)
        binary.extend(data)
        return len(views) - 1

    def accessor(data, count, kind, low=None, high=None, component=5126, target=34962):
        record = {"bufferView": view(data, target), "componentType": component,
                  "count": count, "type": kind}
        if low is not None:
            record.update(min=low, max=high)
        accessors.append(record)
        return len(accessors) - 1

    uvs = extras.get("uvs", {})
    for material_index, (name, mesh) in enumerate(meshes.items()):
        positions = [_to_gltf(p) for p in mesh.positions]
        normals = [_to_gltf(n) for n in mesh.normals]
        count = len(positions)
        low = [min(p[i] for p in positions) for i in range(3)]
        high = [max(p[i] for p in positions) for i in range(3)]
        pack = lambda vectors: b"".join(struct.pack("<3f", *v) for v in vectors)
        # The engine requires TEXCOORD_0 of every primitive; where nothing is
        # textured it is the top-down projection the other authored models use.
        coordinates = uvs.get(name, [(p[0], p[1]) for p in mesh.positions])
        primitives.append({
            "attributes": {
                "POSITION": accessor(pack(positions), count, "VEC3", low, high),
                "NORMAL": accessor(pack(normals), count, "VEC3"),
                "TEXCOORD_0": accessor(
                    b"".join(struct.pack("<2f", *uv) for uv in coordinates), count, "VEC2"),
            },
            "indices": accessor(struct.pack(f"<{count}I", *range(count)), count, "SCALAR",
                                component=5125, target=34963),
            "material": material_index, "mode": 4})
    document = {
        "asset": {"version": "2.0", "generator": generator},
        "extensionsUsed": ["KHR_materials_emissive_strength"],
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": path.stem}],
        "meshes": [{"name": path.stem, "primitives": primitives}],
        "materials": [materials[name] for name in meshes],
    }
    if "image" in extras:
        document["images"] = [{"bufferView": view(extras["image"]), "mimeType": "image/png"}]
        document["samplers"] = [{"magFilter": 9729, "minFilter": 9987,
                                 "wrapS": 33071, "wrapT": 33071}]
        document["textures"] = [{"source": 0, "sampler": 0}]
    binary.extend(b"\0" * (-len(binary) % 4))
    document.update(buffers=[{"byteLength": len(binary)}], bufferViews=views,
                    accessors=accessors)
    payload = json.dumps(document, sort_keys=True, separators=(",", ":")).encode("utf-8")
    payload += b" " * (-len(payload) % 4)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack("<III", 0x46546C67, 2, 28 + len(payload) + len(binary)) +
                     struct.pack("<II", len(payload), 0x4E4F534A) + payload +
                     struct.pack("<II", len(binary), 0x004E4942) + binary)
    positions = [p for mesh in meshes.values() for p in mesh.positions]
    low = [round(min(p[i] for p in positions), 5) for i in range(3)]
    high = [round(max(p[i] for p in positions), 5) for i in range(3)]
    print(f"{path.name}: {len(positions) // 3} triangles, engine bounds {low} .. {high}, "
          f"{len(meshes)} materials")


MODELS = {"mirror": plain_mirror, "magic_mirror": magic_mirror,
          "crystal_magic_mirror": crystal_magic_mirror}


def main():
    for name, build in MODELS.items():
        write_glb(OUTPUT_DIRECTORY / f"{name}.glb", *build())


if __name__ == "__main__":
    main()
