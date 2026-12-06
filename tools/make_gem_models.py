#!/usr/bin/env python3
"""Author the blue puzzle gem and its open bronze receiver.

Both use the game's flat-faceted, bevelled PBR style. Geometry is in tile
coordinates (east, south, up); preserveSourceScale keeps the receiver's low
profile instead of stretching its prongs to a solid block. The occupied
receiver differs only in its small luminous blue inlays. No dependencies
beyond the standard library and the shared procedural model helpers.
"""
from __future__ import annotations

import math

from make_energy_plate_models import OUTPUT_DIRECTORY, material, write_glb
from make_rotator_models import Primitive, _cross, _sub


def face(mesh, *points):
    normal = _cross(_sub(points[1], points[0]), _sub(points[2], points[0]))
    for index in range(1, len(points) - 1):
        mesh.triangle(points[0], points[index], points[index + 1], normal)


def glow(name, color, strength):
    result = material(name, color, .08, .32)
    result["emissiveFactor"] = list(color)
    result["extensions"] = {
        "KHR_materials_emissive_strength": {"emissiveStrength": strength}}
    return result


def gem():
    # A princess-cut diamond: four strong corners, a shallow crown high above
    # the floor, and a long pointed pavilion. A circular waist reads as a
    # ball from the high game camera, so the planform is a clipped diamond.
    meshes = {f"Sapphire{index}": Primitive() for index in range(7)}
    palettes = (
        (.055, .39, .80), (.070, .46, .87), (.040, .32, .71),
        (.085, .43, .82), (.105, .51, .90), (.050, .36, .78),
        (.125, .54, .92),
    )
    materials = {name: glow(name, palettes[index], .045)
                 for index, name in enumerate(meshes)}
    facets = list(meshes.values())
    # Put each clipped corner over one of the receiver's diagonal claws.
    angle = math.radians(45)
    c, s = math.cos(angle), math.sin(angle)

    def ring(radius, z, count=8):
        corners = ((1, .14), (.14, 1), (-.14, 1), (-1, .14),
                   (-1, -.14), (-.14, -1), (.14, -1), (1, -.14))
        points = [(.5 + radius * (x * c - y * s),
                   .5 + radius * (x * s + y * c), z)
                  for x, y in corners]
        if count == 16:
            return [point for i, a in enumerate(points)
                    for point in (a, tuple((a[axis] + points[(i + 1) % 8][axis]) * .5
                                          for axis in range(3)))]
        return points

    table = ring(.180, .830)
    crown = ring(.300, .755, 16)
    girdle = ring(.425, .640, 16)
    lower_girdle = ring(.425, .620, 16)
    pavilion = ring(.0924, .170, 8)
    tip = (.5, .5, .045)
    # The table is one uninterrupted flat face, with small triangular crown
    # cuts alternating around its perimeter as on the reference gemstone.
    for i in range(8):
        j = (i + 1) % 8
        k, mid, end = 2 * i, (2 * i + 1) % 16, (2 * i + 2) % 16
        face(facets[4], (.5, .5, .830), table[i], table[j])
        face(facets[(i + 1) % 7], table[i], crown[k], crown[mid])
        face(facets[(i + 4) % 7], table[i], crown[mid], table[j])
        face(facets[(i + 2) % 7], table[j], crown[mid], crown[end])
    for i in range(16):
        j = (i + 1) % 16
        face(facets[(i * 3 + 1) % 7], crown[i], girdle[i], girdle[j])
        face(facets[(i * 3 + 2) % 7], crown[i], girdle[j], crown[j])
        face(facets[2], girdle[i], lower_girdle[i], lower_girdle[j], girdle[j])
        p, q = i // 2, ((i + 1) // 2) % 8
        if p == q:
            face(facets[(i + 3) % 7], lower_girdle[i], pavilion[p], lower_girdle[j])
        else:
            face(facets[(i + 3) % 7], lower_girdle[i], pavilion[p], pavilion[q], lower_girdle[j])
    for i in range(8):
        face(facets[(i + 2) % 7], pavilion[i], tip, pavilion[(i + 1) % 8])
    return meshes, materials


def chamfered_square(half, cut):
    return [( .5 + x, .5 + y) for x, y in (
        (half, half - cut), (half - cut, half), (-half + cut, half),
        (-half, half - cut), (-half, -half + cut), (-half + cut, -half),
        (half - cut, -half), (half, -half + cut))]


def strip(mesh, outer, inner, outer_z, inner_z, up=True):
    for i in range(len(outer)):
        j = (i + 1) % len(outer)
        mesh.quad((*outer[i], outer_z), (*outer[j], outer_z),
                  (*inner[j], inner_z), (*inner[i], inner_z),
                  (0, 0, 1 if up else -1))


def prism(mesh, outline, z0, z1):
    center = tuple(sum(p[axis] for p in outline) / len(outline) for axis in (0, 1))
    mesh.fan(center, outline, z0, False)
    mesh.fan(center, outline, z1, True)
    mesh.prism_walls(outline, z0, z1)


def radial_point(radius, sideways, angle):
    c, s = math.cos(angle), math.sin(angle)
    return (.5 + radius * c - sideways * s, .5 + radius * s + sideways * c)


def receiver(active=False):
    meshes = {name: Primitive() for name in
              ("Bronze", "WornEdges", "DarkInset", "BlueInlay")}
    bronze, edges, dark, blue = meshes.values()
    materials = {
        "Bronze": material("Bronze", (.225, .210, .145), .58, .50),
        "WornEdges": material("WornEdges", (.395, .355, .220), .64, .43),
        "DarkInset": material("DarkInset", (.070, .091, .079), .38, .64),
        "BlueInlay": glow("BlueInlay", (.040, .39, .60), 2.5 if active else .0),
    }
    bottom = chamfered_square(.455, .115)
    outer = chamfered_square(.438, .110)
    shoulder = chamfered_square(.420, .105)
    inner = chamfered_square(.340, .085)
    inner_bottom = chamfered_square(.328, .080)
    # A genuine open annulus: the floor remains visible through its center.
    strip(dark, bottom, inner_bottom, .012, .012, False)
    bronze.prism_walls(bottom, .012, .052)
    strip(edges, bottom, outer, .052, .080)
    strip(bronze, outer, shoulder, .080, .091)
    strip(bronze, shoulder, inner, .091, .091)
    strip(edges, inner, inner_bottom, .091, .063)
    for i, p in enumerate(inner_bottom):
        q = inner_bottom[(i + 1) % len(inner_bottom)]
        dark.quad((*p, .012), (*q, .012), (*q, .063), (*p, .063),
                  (p[1] - q[1], q[0] - p[0], 0))

    # Four diagonally raised claws hold the gem, with narrow blue grooves.
    # Thin spokes below them form the recognizable empty X-shaped socket.
    for quarter in range(4):
        angle = math.pi / 4 + quarter * math.pi / 2
        spoke = [radial_point(r, side, angle) for r, side in
                 ((.045, -.020), (.385, -.027), (.385, .027), (.045, .020))]
        prism(dark, spoke, .017, .037)
        claw = [radial_point(r, side, angle) for r, side in
                ((.215, -.018), (.468, -.057), (.493, -.025),
                 (.493, .025), (.468, .057), (.215, .018))]
        rim = [radial_point(r, side, angle) for r, side in
               ((.227, -.009), (.468, -.040), (.480, -.014),
                (.480, .014), (.468, .040), (.227, .009))]
        prism(bronze, claw, .060, .118)
        strip(edges, claw, rim, .118, .135)
        edges.fan(radial_point(.36, 0, angle), rim, .135, True)
        groove = [radial_point(r, side, angle) for r, side in
                  ((.258, -.006), (.461, -.009), (.461, .009), (.258, .006))]
        prism(blue, groove, .1355, .139)

    # A small hexagonal pivot gives the empty receiver a centered seat.
    hub = [(.5 + .064 * math.cos(i * math.tau / 8),
            .5 + .064 * math.sin(i * math.tau / 8)) for i in range(8)]
    inset = [(.5 + .033 * math.cos(i * math.tau / 8),
              .5 + .033 * math.sin(i * math.tau / 8)) for i in range(8)]
    prism(bronze, hub, .020, .052)
    strip(edges, hub, inset, .052, .060)
    dark.fan((.5, .5), inset, .060, True)
    return meshes, materials


def main():
    models = (("gem", gem()), ("gem_receiver", receiver()),
              ("gem_receiver_active", receiver(True)))
    for name, (meshes, materials) in models:
        write_glb(OUTPUT_DIRECTORY / f"{name}.glb", meshes, materials,
                  generator="tools/make_gem_models.py")


if __name__ == "__main__":
    main()
