#!/usr/bin/env python3
"""Deterministically author the beam emitters.

An emitter is a caged lantern: a cube of glowing glass held in a heavy iron
frame, with a round lens on the one face its beam leaves through and, on its
top, a bright arrow pointing the same way, which is what shows from above
which way it will cast. Each beam color has its own model,
`beam_emitter_<color>.glb`, differing only in the color of the glass, the
lens and the arrow.

Coordinates use the engine's unit tile convention: x east, y south, z up.
The asset manifest must load these with preserveSourceScale. The lens faces
+y, south, which is the facing every directional model has at no turns. Its
centre is LENS_HEIGHT above the tile's floor: keep `beamElevation` in
`src/engine/BeamConfig.hpp` equal to it, or the beam leaves the cage beside
the lens.

Only Python's standard library is required. Re-running produces identical GLBs.
"""
from __future__ import annotations

import math
import copy

from make_energy_plate_models import OUTPUT_DIRECTORY, material, write_glb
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


def emitter(color):
    palette = COLORS[color]
    iron, panes, ring, core, pointer = (Primitive() for _ in range(5))
    frame(iron)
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
    return meshes, materials


def main():
    for color in COLORS:
        meshes, materials = emitter(color)
        write_glb(OUTPUT_DIRECTORY / f"beam_emitter_{color}.glb", meshes, materials,
                  generator="tools/make_beam_emitter_model.py")
        # The cage keeps its metal finish when unpowered. Glass, lens and
        # pointer retain their color but stop glowing, making receivers'
        # level-wide power condition visible even at the emitter itself.
        unpowered = copy.deepcopy(materials)
        for name in ("Glass", "LensCore", "Arrow"):
            surface = unpowered[name]
            surface.pop("emissiveFactor", None)
            surface.pop("extensions", None)
            base = surface["pbrMetallicRoughness"]["baseColorFactor"]
            strength = .45 if name == "Glass" else .32
            surface["pbrMetallicRoughness"]["baseColorFactor"] = [
                *(component * strength for component in base[:3]), base[3]]
        write_glb(OUTPUT_DIRECTORY / f"beam_emitter_{color}_off.glb", meshes, unpowered,
                  generator="tools/make_beam_emitter_model.py")


if __name__ == "__main__":
    main()
