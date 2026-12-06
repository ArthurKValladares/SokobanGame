#!/usr/bin/env python3
"""Author the Force Push pickup: an ivory sword on a buckled leather pack.

The shallow prop keeps the reference's brown satchel, dark/brass sword border,
and bright blade readable from the game's high camera. Coordinates are in the
engine's unit tile (x east, y south, z up); load with preserveSourceScale.
Only standard-library Python and the shared procedural geometry helpers are used.
"""
from __future__ import annotations

import math

from make_energy_plate_models import OUTPUT_DIRECTORY, material, write_glb
from make_rotator_models import Primitive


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


def force_push():
    names = ("LeatherSides", "LeatherTop", "LeatherSeam", "Straps", "Brass", "SwordBorder", "Blade", "BladeEdge", "Gem")
    meshes = {name: Primitive() for name in names}
    materials = {
        "LeatherSides": material("LeatherSides", (.31, .135, .047), .0, .78),
        "LeatherTop": material("LeatherTop", (.46, .245, .092), .0, .72),
        "LeatherSeam": material("LeatherSeam", (.18, .075, .025), .0, .88),
        "Straps": material("Straps", (.36, .18, .052), .0, .74),
        "Brass": material("Brass", (.56, .36, .115), .62, .38),
        "SwordBorder": material("SwordBorder", (.060, .085, .074), .52, .38),
        "Blade": material("Blade", (.84, .94, .94), .20, .31),
        "BladeEdge": material("BladeEdge", (.52, .70, .70), .38, .29),
        "Gem": material("Gem", (.31, .77, .89), .18, .28, .16),
    }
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


if __name__ == "__main__":
    meshes, materials = force_push()
    write_glb(OUTPUT_DIRECTORY / "powerup_force_push.glb", meshes, materials,
              generator="tools/make_powerup_models.py")
