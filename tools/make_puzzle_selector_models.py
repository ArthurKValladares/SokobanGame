#!/usr/bin/env python3
"""Author the two overworld star meshes and their three progress finishes."""

import math
from pathlib import Path

from make_energy_plate_models import band, material, write_glb
from make_rotator_models import Primitive
from painted_props import PaintedModel


OUTPUT = Path(__file__).resolve().parent.parent / "assets/custom/pbr/models"
CENTER = (.5, .5)
UP = (0, 0, 1)


def polar(radius, angle):
    return (.5 + radius * math.cos(angle), .5 + radius * math.sin(angle))


def star_outline(rays, radius, valley, rotation):
    return [
        polar(radius if i % 2 == 0 else radius * valley,
              rotation + math.pi * i / rays)
        for i in range(2 * rays)
    ]


def reserve_geometry():
    rays, radius, valley = 12, .47, .62
    rotation = math.pi / 2
    base, trim, light, shade = (Primitive() for _ in range(4))

    outer = star_outline(rays, radius, valley, rotation)
    bevel = star_outline(rays, radius * .94, valley, rotation)
    face = star_outline(rays, radius * .80, valley, rotation)
    base.prism_walls(outer, .012, .028)
    base.fan(CENTER, outer, .012, up=False)
    band(base, outer, bevel, .028, .052)
    band(trim, bevel, face, .052, .058)

    hub = [polar(radius * .29, rotation + math.pi * i / rays)
           for i in range(2 * rays)]
    for i, tip in enumerate(face):
        next_i = (i + 1) % len(face)
        facet = light if i % 2 == 0 else shade
        facet.quad((*tip, .058), (*face[next_i], .058),
                   (*hub[next_i], .079), (*hub[i], .079), UP)

    inset = star_outline(rays, radius * .22, .74, rotation)
    band(trim, hub, inset, .079, .105)
    light.fan(CENTER, inset, .105, up=True)
    # Raised inlays between the rays form a second ring of small diamonds.
    for i in range(rays):
        angle = rotation + (2 * i + 1) * math.pi / rays
        diamond = [
            polar(radius * .49, angle),
            polar(radius * .395, angle + .065),
            polar(radius * .33, angle),
            polar(radius * .395, angle - .065),
        ]
        trim.quad(*[(*point, .084) for point in diamond], UP)
    return {"Base": base, "Trim": trim, "Light": light, "Shade": shade}


def finishes(status):
    colors = {
        "Playable": ((.08, .64, .055), (.025, .34, .025), .14),
        "Unavailable": ((.24, .24, .24), (.13, .13, .13), 0),
        "Solved": ((.92, .96, 1), (.58, .65, .74), 2.1),
    }
    light, shade, glow = colors[status]
    result = {
        "Base": material("Dark metal", (.105, .12, .14), .68, .47),
        "Trim": material("Beveled silver", (.45, .48, .52), .65, .36),
        "Light": material("Light facet", light, .10, .30, glow),
        "Shade": material("Dark facet", shade, .18, .40, glow * .52),
    }
    if status == "Playable":
        for key in ("Light", "Shade"):
            result[key]["emissiveFactor"] = [.11, 1, .08]
    return result


def selector(status):
    # Model identities A/B are historic. A is the live eight-point model.
    # Keep its .70 diameter and .079 elevation for selection and picking.
    m = PaintedModel()
    color, glow = {
        "Playable": ("lime", (.01, .21, .012)),
        "Solved": ("pearl", (.40, .47, .60)),
        "Unavailable": ("smoke", (0, 0, 0)),
    }[status]
    tint = (.42, .93, .72) if status == "Playable" else (1, 1, 1)
    m.tint("glass", color, color=tint, glow=glow)
    m.tint("shade", color, color=tuple(k*.73 for k in tint), glow=tuple(g*.7 for g in glow))

    # Round the tips in plan. The valleys widen toward the middle so the
    # cast bezel has a steady thickness even along the shallow diagonals.
    def ring(tip, valley, height):
        points = []
        for i in range(8):
            for r, angle in ((tip-.013, -.037), (tip, 0), (tip-.013, .037),
                             (valley, math.pi/8)):
                a = math.pi*i/4 + angle
                points.append((.5 + r*math.cos(a), height, -.5 - r*math.sin(a)))
        return points

    def bevel(outer, inner, paint):
        for j in range(len(outer)):
            m.face(paint, [outer[j-1], outer[j], inner[j], inner[j-1]])

    sole = ring(.350, .208, .012)
    wall = ring(.350, .208, .029)
    shoulder = ring(.335, .195, .049)
    lip = ring(.278, .155, .054)
    setting = ring(.265, .146, .045)
    bevel(sole, wall, "wood_dark")
    bevel(wall, shoulder, "brass")
    bevel(shoulder, lip, "gold")
    bevel(lip, setting, "brass_dark")
    for j in range(len(sole)):
        m.face("brass_dark", [sole[j], sole[j-1], (.5,.012,-.5)])

    # The shallow crown catches light on the left of each ray. Carry one
    # continuous radial patch of paint across the whole stone.
    def inset(paint, vertices):
        uv = [(.5 + (x-.5)*1.73, .5 - (z+.5)*1.73) for x, _, z in vertices]
        m.face(paint, vertices, uv)

    table = [(.5+.095*math.cos(math.pi*i/8), .079, -.5-.095*math.sin(math.pi*i/8))
             for i in range(16)]
    inset("glass", table)
    for i in range(8):
        at = 4*i+1
        peak = table[2*i]
        for side, paint in ((1, "glass"), (-1, "shade")):
            points = [setting[at], setting[at+side], setting[at+side*2],
                      table[2*i+side], peak]
            for k in range(3):
                tri = [peak, points[k], points[k+1]]
                inset(paint, tri if side > 0 else tri[::-1])
    return m


def main():
    ornate = reserve_geometry()
    for status in ("Playable", "Unavailable", "Solved"):
        selector(status).write(f"PuzzleSelectorA{status}Detail")
        write_glb(OUTPUT / f"PuzzleSelectorB{status}.glb", ornate, finishes(status),
                  "tools/make_puzzle_selector_models.py")


if __name__ == "__main__":
    main()
