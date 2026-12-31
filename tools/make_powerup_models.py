#!/usr/bin/env python3
"""Author the Force Push, Rotator and Prism pickups on matching buckled packs.

The ivory sword, luminous circular arrow and glass prism with its fan of
colored light distinguish the shallow leather
packs from the game's high camera. Coordinates are in the
engine's unit tile (x east, y south, z up); load with preserveSourceScale.
Only standard-library Python and the shared procedural geometry helpers are used.
"""
from __future__ import annotations

import math

from make_energy_plate_models import OUTPUT_DIRECTORY, band, material, write_glb
from make_rotator_models import CENTER, ICON_BASE, ICON_TOP, Primitive, add_icon, circle_outline


def area(outline):
    return sum(a[0] * b[1] - b[0] * a[1]
               for a, b in zip(outline, outline[1:] + outline[:1])) * .5


def triangulate(outline):
    """Ear clip the concave sword silhouette, preserving its notched guard."""
    order = list(range(len(outline)))
    if area(outline) < 0:
        order.reverse()
    result = []

    def cross(a, b, c):
        return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])

    while len(order) > 3:
        for position, middle in enumerate(order):
            before, after = order[position - 1], order[(position + 1) % len(order)]
            a, b, c = (outline[index] for index in (before, middle, after))
            if cross(a, b, c) <= 1e-9:
                continue
            if any(cross(a, b, outline[index]) >= -1e-9 and
                   cross(b, c, outline[index]) >= -1e-9 and
                   cross(c, a, outline[index]) >= -1e-9
                   for index in order if index not in (before, middle, after)):
                continue
            result.append((before, middle, after))
            del order[position]
            break
        else:
            raise ValueError("Invalid sword outline")
    result.append(tuple(order))
    return result


def point(x, y, z):
    angle = math.radians(-18)
    return (.5 + x * math.cos(angle) - y * math.sin(angle),
            .5 + x * math.sin(angle) + y * math.cos(angle), z)


def cap(mesh, outline, z, up=True):
    for a, b, c in triangulate(outline):
        mesh.triangle(point(*outline[a], z), point(*outline[b], z),
                      point(*outline[c], z), (0, 0, 1 if up else -1))


def ring(mesh, bottom, z0, top, z1):
    for i, a in enumerate(bottom):
        j = (i + 1) % len(bottom)
        b = bottom[j]
        normal = (b[1] - a[1], a[0] - b[0], .05)
        mesh.quad(point(*a, z0), point(*b, z0),
                  point(*top[j], z1), point(*top[i], z1), normal)


def prism(mesh, outline, z0, z1):
    cap(mesh, outline, z0, False)
    cap(mesh, outline, z1)
    ring(mesh, outline, z0, outline, z1)


def rounded_rectangle(half_x, half_y, radius):
    return [(cx + radius * math.cos(math.radians(degree)),
             cy + radius * math.sin(math.radians(degree)))
            for cx, cy, start in ((half_x - radius, half_y - radius, 0),
                                  (-half_x + radius, half_y - radius, 90),
                                  (-half_x + radius, -half_y + radius, 180),
                                  (half_x - radius, -half_y + radius, 270))
            for degree in range(start, start + 91, 30)]


def leather_pack(emblem):
    materials = {
        "LeatherSides": material("LeatherSides", (.31, .135, .047), .0, .78),
        "LeatherTop": material("LeatherTop", (.46, .245, .092), .0, .72),
        "LeatherSeam": material("LeatherSeam", (.18, .075, .025), .0, .88),
        "Straps": material("Straps", (.36, .18, .052), .0, .74),
        "Brass": material("Brass", (.56, .36, .115), .62, .38),
        **emblem,
    }
    meshes = {name: Primitive() for name in materials}
    bottom = rounded_rectangle(.36, .175, .08)
    waist = rounded_rectangle(.405, .205, .09)
    shoulder = rounded_rectangle(.39, .19, .085)
    top = rounded_rectangle(.345, .155, .065)
    cap(meshes["LeatherSides"], bottom, .025, False)
    ring(meshes["LeatherSides"], bottom, .025, waist, .12)
    ring(meshes["LeatherSides"], waist, .12, shoulder, .235)
    ring(meshes["LeatherTop"], shoulder, .235, top, .285)
    cap(meshes["LeatherTop"], top, .285)
    # A continuous seam around the broad pack and two buckled retaining belts.
    upper_seam = [(x * 1.003, y * 1.003) for x, y in waist]
    ring(meshes["LeatherSeam"], upper_seam, .115, upper_seam, .126)
    for x in (-.245, .245):
        belt = [(x - .027, -.196), (x + .027, -.196),
                (x + .027, .196), (x - .027, .196)]
        prism(meshes["Straps"], belt, .218, .289)
        buckle = [(x - .041, -.201), (x + .041, -.201),
                  (x + .041, -.142), (x - .041, -.142)]
        prism(meshes["Brass"], buckle, .279, .305)
        inset = [(x - .020, -.188), (x + .020, -.188),
                 (x + .020, -.156), (x - .020, -.156)]
        prism(meshes["LeatherSeam"], inset, .305, .308)
    return meshes, materials


def force_push():
    meshes, materials = leather_pack({
        "SwordBorder": material("SwordBorder", (.060, .085, .074), .52, .38),
        "Blade": material("Blade", (.84, .94, .94), .20, .31),
        "BladeEdge": material("BladeEdge", (.52, .70, .70), .38, .29),
        "Gem": material("Gem", (.31, .77, .89), .18, .28, .16),
    })
    # Broad ivory blade with a dark outer edge, warm brass lip and flared guard.
    sword = [(-.425, -.045), (-.385, -.085), (-.315, -.070),
             (-.270, -.145), (-.225, -.145), (-.205, -.077),
             (.305, -.077), (.365, -.123), (.415, -.093),
             (.397, -.023), (.425, .045), (.382, .100),
             (.310, .077), (-.205, .077), (-.225, .145),
             (-.270, .145), (-.315, .070), (-.385, .085)]
    prism(meshes["Brass"], sword, .294, .308)
    border = [(x * .99, y * .92) for x, y in sword]
    prism(meshes["SwordBorder"], border, .308, .330)
    inset = [(x * .952, y * .73) for x, y in sword]
    prism(meshes["BladeEdge"], inset, .330, .340)
    white = [(x * .940, y * .65) for x, y in sword]
    cap(meshes["Blade"], white, .342)
    # The small sky-blue pommel gives the pickup a visible point of light.
    gem = [(-.386, -.029), (-.353, -.043), (-.325, 0),
           (-.353, .043), (-.386, .029)]
    prism(meshes["SwordBorder"], gem, .342, .348)
    cap(meshes["Gem"], [(x, y * .65) for x, y in gem], .349)
    return meshes, materials


def rotator():
    meshes, materials = leather_pack({
        "Dial": material("Dial", (.018, .042, .085), .36, .44),
        "Arrow": material("Arrow", (.08, .82, .94), .10, .26, .28),
    })
    # A midnight blue dial with a beveled brass rim and a central pivot.
    rim, face = circle_outline(.278, 40), circle_outline(.254, 40)
    brass = meshes["Brass"]
    brass.fan(CENTER, rim, .282, False)
    brass.prism_walls(rim, .282, .315)
    band(brass, rim, face, .315, .335)
    meshes["Dial"].fan(CENTER, face, .335, True)
    pin = circle_outline(.048, 12)
    brass.prism_walls(pin, .335, .358)
    brass.fan(CENTER, pin, .358, True)

    # Reuse the rotator plate's arrow, flattened to a raised enamel inlay.
    arrow = meshes["Arrow"]
    add_icon(arrow, 1)
    arrow.positions = [(.5 + (x - .5) * .78, .5 + (y - .5) * .78,
                        .330 + (z - ICON_BASE) * .040 / (ICON_TOP - ICON_BASE))
                       for x, y, z in arrow.positions]
    return meshes, materials


def color_prism():
    # The rays have the colors of the round that a lamp goes through.
    rays = (("RayRed", (.95, .07, .05)), ("RayGreen", (.16, .85, .32)),
            ("RayYellow", (.98, .84, .07)), ("RayOrange", (.98, .40, .06)))
    meshes, materials = leather_pack({
        "PrismPlate": material("PrismPlate", (.018, .042, .085), .36, .44),
        "PrismEdge": material("PrismEdge", (.56, .74, .80), .18, .24),
        "PrismGlass": material("PrismGlass", (.86, .96, 1.0), .04, .14, .22),
        "RayWhite": material("RayWhite", (.98, .98, .94), .0, .30, .45),
        **{name: material(name, color, .0, .30, .45) for name, color in rays},
    })
    plate = rounded_rectangle(.415, .230, .07)
    prism(meshes["Brass"], plate, .294, .312)
    prism(meshes["PrismPlate"], [(x * .95, y * .91) for x, y in plate], .312, .322)
    # White light comes in from the left and leaves in four colors.
    prism(meshes["RayWhite"], [(-.385, .052), (-.385, .012), (-.10, -.022), (-.10, .012)], .322, .334)
    for i, (name, _) in enumerate(rays):
        top, bottom = -.165 + i * .0825, -.165 + (i + 1) * .0825
        prism(meshes[name], [(.06, top * .20), (.385, top + .004),
                             (.385, bottom - .004), (.06, bottom * .20)], .322, .334)
    triangle = [(-.165, .150), (0, -.170), (.165, .150)]
    prism(meshes["PrismEdge"], triangle, .322, .362)
    ring(meshes["PrismGlass"], [(x * .86, y * .86 + .007) for x, y in triangle], .362,
         [(x * .52, y * .52 + .014) for x, y in triangle], .388)
    cap(meshes["PrismGlass"], [(x * .52, y * .52 + .014) for x, y in triangle], .388)
    return meshes, materials


if __name__ == "__main__":
    for name, generate in (("force_push", force_push), ("rotator", rotator),
                           ("prism", color_prism)):
        write_glb(OUTPUT_DIRECTORY / f"powerup_{name}.glb", *generate(),
                  generator="tools/make_powerup_models.py")
