#!/usr/bin/env python3
"""Author the push arrow, clockwise dial and prism on charcoal leather packs.

Work about the origin in glTF coordinates (+Y up), then yaw the whole pack
eighteen degrees in its unit cell. Leave the rotator arrow aligned to the
board, just like the one on the floor plate.
"""

import math

import numpy as np

from make_lock_plate_model import rounded, strip
from make_rotator_models import ICON_BASE, ICON_TOP, Primitive, add_icon
from make_turret_model import lathe, plank
from painted_props import PaintedModel


def position(model):
    """Set the local model axes before attaching a world-aligned arrow."""
    a = math.radians(18)
    c, s = math.cos(a), math.sin(a)
    rotation = [[c, 0, s], [0, 1, 0], [-s, 0, c]]
    for vertices, _ in model.parts.values():
        v = np.asarray(vertices)
        for start in (0, 3, 8):
            v[:, start:start+3] = v[:, start:start+3] @ rotation
        v[:, :3] += (.5, 0, -.5)
        vertices[:] = v


def leather_pack(*, raised_lid=False):
    model = PaintedModel()

    # The two russet welts run all the way around the rolled edge.
    def rim(x, y, r, z):
        return rounded((-x, -y, x, y), r, z, steps=4)

    edge = rim(.350, .148, .066, .025)
    model.face("navy", edge[::-1])
    for paint, x, y, radius, height in (
        ("navy",    .391, .187, .087, .045),
        ("leather", .405, .205, .093, .079),
        ("leather", .405, .205, .093, .099),
        ("navy",    .400, .200, .090, .111),
        ("navy",    .396, .196, .090, .198),
        ("navy",    .385, .185, .085, .225),
        ("leather", .371, .171, .075, .241),
        ("navy",    .352, .152, .070, .252),
    ):
        next_edge = rim(x, y, radius, height)
        strip(model, paint, edge, next_edge)
        edge = next_edge
    model.face("navy", edge)

    # The iron straps follow the profile of the leather on both faces. A
    # brass rivet closes each strap on the front and another on the buckle.
    belt = [(-.148, .021), (.148, .021), (.196, .041), (.216, .079),
            (.208, .206), (.187, .246), (.148, .265), (-.148, .265),
            (-.187, .246), (-.208, .206), (-.216, .079), (-.196, .041)]
    # On the Prism the buckles must clear the rim of the raised lid.
    buckle = .304 if raised_lid else .255
    for x in (-.243, .243):
        plank(model, "iron", belt, x-.033, x+.033, .007, across=True)
        model.box("iron", (x, buckle, .176), (.088, .052, .070), .009,
                  top="iron_light")
        lathe(model, (x, buckle, .176), "up", [
            (.025, .023, None), (.034, .023, "brass_dark"),
            (.043, .017, "brass"),
        ], 10, cap="stud")
        lathe(model, (x, .194, 0), "front", [
            (-.233, .016, "stud"), (-.226, .022, "brass"),
            (-.204, .022, "brass_dark")
        ], 10)
    return model


def force_push():
    model = leather_pack()

    def arrow(height, tip=.398, neck=.105, tail=-.385, head=.195, shaft=.074):
        # Both face fans start at the tip so they leave the shoulders clear.
        return [(x, height, -y) for x, y in (
            (tip, 0), (neck, head), (neck, shaft), (tail, shaft),
            (tail, -shaft), (neck, -shaft), (neck, -head))]

    base = arrow(.260)
    border = arrow(.293)
    bevel = arrow(.303, .388, .110, -.380, .186, .069)
    face = arrow(.317, .371, .120, -.370, .167, .059)
    strip(model, "iron_dark", base, border)
    strip(model, "iron", border, bevel)
    strip(model, model.tint("ArrowEdge", "pearl", (.66, .82, .86)), bevel, face)
    model.face("iron_dark", [base[0], *base[:0:-1]])
    model.face(model.tint("Arrow", "pearl", (1, .98, .91)), face,
               [(.5+x, .5-z*2.5) for x, _, z in face])

    gem = [(1, 0), (0, 1), (-1, 0), (0, -1)]
    outer = [(-.305 + x*.044, .317, -y*.044) for x, y in gem]
    inset = [(-.305 + x*.033, .329, -y*.033) for x, y in gem]
    strip(model, "iron", outer, inset)
    model.face(model.tint("Gem", "cyan", glow=(.08, .16, .18)), inset)
    position(model)
    model.write("PowerupForcePush")


def rotator():
    model = leather_pack()
    position(model)
    center = (.5, 0, -.5)
    lathe(model, center, "up", [
        (.258, .261, "brass_dark"), (.266, .271, "brass_dark"),
        (.288, .271, "brass"), (.303, .265, "brass"),
        (.303, .251, "brass"), (.295, .245, "brass_dark")
    ], 40, cap="iron_dark")
    dial = model.tint("Dial", "navy", (.60, .69, .84))
    lathe(model, center, "up", [(.294, .245, None), (.298, .245, dial)], 40)
    lathe(model, center, "up", [
        (.296, .047, None), (.330, .047, "brass_dark"),
        (.341, .038, "brass")
    ], 16, cap="stud")

    arrow = Primitive()
    add_icon(arrow, 1)
    enamel = model.tint("Arrow", "cyan", (.79, 1, 1), (.10, .21, .24))
    edge = model.tint("ArrowEdge", "cyan", (.36, .73, .83))
    for i in range(0, len(arrow.positions), 3):
        tri = arrow.positions[i:i+3]
        points = [(.5 + (x-.5)*.78, .297 + (z-ICON_BASE)*.036 / (ICON_TOP-ICON_BASE),
                   -.5 - (y-.5)*.78) for x, y, z in tri]
        if arrow.normals[i][2] > .99:
            model.face(enamel, points, [(x, y) for x, y, _ in tri])
        else:
            model.face(edge, points)
    model.write("PowerupRotator")


def color_prism():
    model = leather_pack(raised_lid=True)

    def plate(x, y, z):
        return rounded((-x, -y, x, y), .073, z, steps=4)

    # A saddle leather rim around the recessed navy enamel.
    base = plate(.39, .191, .257)
    outer = plate(.405, .206, .283)
    top = plate(.391, .192, .301)
    inner = plate(.377, .178, .298)
    model.face("navy", base[::-1])
    strip(model, "leather", base, outer)
    strip(model, "leather", outer, top)
    strip(model, "leather", top, inner)
    model.face(model.tint("PrismPlate", "navy", (.67, .76, .93)), inner)

    # Keep the four projected rays in the same order as the lamp's cycle.
    rays = (("RayRed", (1, .14, .13)), ("RayGreen", (.19, .99, .43)),
            ("RayYellow", (1, .93, .16)), ("RayOrange", (1, .46, .12)))
    model.face(model.tint("RayWhite", "pearl", glow=(.35, .35, .35)), [
        (-.377, .301, -.008), (-.066, .301, .019),
        (-.066, .301, -.021), (-.377, .301, -.048)])
    for i, (name, tint) in enumerate(rays):
        a, b = -.145 + i*.0725, -.145 + (i+1)*.0725
        model.face(model.tint(name, "pearl", tint, [c*.33 for c in tint]), [
            (.039, .301, -a*.18), (.368, .301, -a),
            (.368, .301, -b), (.039, .301, -b*.18)])

    triangle = [(-.157, .142), (0, -.162), (.157, .142)]
    border = [(x, .298, -y) for x, y in triangle]
    shoulder = [(x, .341, -y) for x, y in triangle]
    face = [(x*.828, .359, -y*.828-.006) for x, y in triangle]
    strip(model, "iron_light", border, shoulder)
    strip(model, model.tint("PrismEdge", "pearl", (.56, .81, .88)), shoulder, face)
    model.face(model.tint("PrismGlass", "pearl", (.83, .97, 1), (.17, .20, .22)), face)
    position(model)
    model.write("PowerupPrism")


if __name__ == "__main__":
    force_push()
    rotator()
    color_prism()
