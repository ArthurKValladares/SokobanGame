"""Build the open, two-way character booth. Coordinates are glTF X, up, -south."""
from math import cos, pi, sin

import numpy as np

from biome_mesh import unit
from make_minecart_models import button
from painted_props import PaintedModel


def arch(model, x):
    # Bend one chamfered chestnut timber between the shoulder cuffs.
    spring, radius = .602, .415
    profile = np.array(((.062, -.040), (.062, .040), (.046, .056), (-.046, .056),
                        (-.062, .040), (-.062, -.040), (-.046, -.056), (.046, -.056)))
    # Fold the chart at the two outer corners. Each broad surface gets
    # enough of the brushwork to read lengthwise, even on this long bend.
    # The lighter part of the swatch falls just inside the rolled edge.
    across = (.86, .24, .17, .89, .96, .34, .27, .93, .86)
    edges = np.roll(profile, -1, axis=0) - profile
    # Average the adjoining normals by edge length to leave broad faces
    # nearly flat. Sweep each normal through the bend along with its vertex.
    normals = unit((edges + np.roll(edges, 1, axis=0))[:, ::-1] * (1, -1))
    sections = 20

    def ring(t):
        axes = np.array(((1, 0, 0), (0, cos(t), sin(t))))
        positions = (profile + (0, radius)) @ axes + (x, spring, -.5)
        return positions, normals @ axes

    rings = [ring(pi*(i/sections-.5)) for i in range(sections+1)]
    for j, ((a, na), (b, nb)) in enumerate(zip(rings, rings[1:])):
        u, v = j/sections, (j+1)/sections
        for i in range(len(profile)):
            end = (i+1) % len(profile)
            low, high = across[i:i+2]
            model.face('wood', (a[i], a[end], b[end], b[i]),
                       [(u, low), (u, high), (v, high), (v, low)],
                       (na[i], na[end], nb[end], nb[i]))
    for z in (-.5-radius, -.5+radius):
        model.box('wood', (x, .341, z), (.124, .54, .112), .016)
        for y, h in ((.066, .114), (spring-.024, .106)):
            model.box('brass_dark', (x, y-.008, z), (.153, h, .142), .019)
            model.box('gold', (x, y+.006, z), (.161, h, .149), .022)


def runner(model):
    model.box('wine', (.5, .017, -.5), (1, .034, .665), .009)
    model.box('felt', (.5, .031, -.5), (.994, .014, .626), .006)
    for side in (-1, 1):
        model.box('thread', (.5, .036, -.5+side*.315), (.99, .011, .033), .004)
        for i in range(14):
            x, z = .045+i*.070, -.5+side*.272
            model.face('ink', [(x-.022,.040,z-.005), (x-.022,.040,z+.005),
                               (x+.022,.040,z+.005), (x+.022,.040,z-.005)])
        # Both arrows point out, towards the two open ends. Keep the
        # center clear so the character standing inside is easy to read.
        for half in (-1, 1):
            points = [(.5+side*u, .041, -.5+half*v) for u, v in
                      ((.262,0), (.167,0), (.035,.162), (.120,.194))]
            model.face('thread', points if half==side else points[::-1])


def wardrobe():
    m = PaintedModel()
    runner(m)
    for x in (.118, .882):
        arch(m, x)
    # appendWardrobeMarker draws the current character's live rig centered
    # in the cell, with its feet 1.15 units above the tile. Never bake a
    # particular character into this model, even for the Maker.
    m.box('wood', (.5, 1.017, -.5), (.764, .094, .099), .013)
    button(m, .5, -.5, 1.050, 1.150, .135)
    return m


if __name__ == '__main__':
    wardrobe().write("Wardrobe")
