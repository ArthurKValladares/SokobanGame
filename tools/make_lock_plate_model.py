#!/usr/bin/env python3
"""Build the iron-rimmed Lock Plate in its unit tile, including a closed lock.

The plate shares rotatorPlateHeight. PlateEnergy tints and dims the enamel
and keyhole together, leaving both the lip and the embossed lock unpainted.
"""
from math import cos, pi, sin

from machinery import LAYERS, Model


def rounded(bounds, radius, z, steps=5):
    """Clockwise seen from above the board, returned in glTF coordinates."""
    x0, y0, x1, y1 = bounds
    corners = ((x1-radius, y1-radius), (x0+radius, y1-radius),
               (x0+radius, y0+radius), (x1-radius, y0+radius))
    outline = []
    for side, (x, y) in enumerate(corners):
        for step in range(steps+1):
            angle = (side + step/steps) * pi/2
            outline.append((x + radius*cos(angle), z, -y - radius*sin(angle)))
    return outline


def strip(model, paint, outer, inner, closed=True):
    for i in range(0 if closed else 1, len(outer)):
        model.face(paint, [outer[i-1], outer[i], inner[i], inner[i-1]])


def add_plate(model):
    # The rolled lip has a dark inner seam where it meets the enamel.
    def rim(inset, z):
        return rounded((inset, inset, 1-inset, 1-inset), .152-inset, z)

    edge = rim(.015, 0)
    model.face("black", edge[::-1])
    for paint, inset, z in (
        ("black", .000, .14), ("iron_dark", .000, .73),
        ("guide", .016, .96), ("iron", .039, .98),
        ("black", .048, .84),
    ):
        next_edge = rim(inset, z)
        strip(model, paint, edge, next_edge)
        edge = next_edge

    # Give the neutral brush strokes a separate, slightly luminous material
    # while reusing the exact same charts and tangent frames as the iron.
    enamel = Model()
    face = rim(.065, .965)
    strip(enamel, "iron_light", edge, face)
    enamel.face("iron_light", face, [(x, -z) for x, _, z in face])
    model.parts["Enamel"] = enamel.parts["fittings"]


def add_lock(model):
    # Each end of the U is buried in the raised lock body.
    def shackle(radius, z):
        arc = [pi + pi * i/16 for i in range(17)]
        return ([(.5-radius, z, -.44)] +
                [(.5+radius*cos(a), z, -.35-radius*sin(a)) for a in arc] +
                [(.5+radius, z, -.44)])

    outer, inner = shackle(.161, 1.077), shackle(.099, 1.077)
    strip(model, "iron_dark", shackle(.161, .965), outer, False)
    strip(model, "iron_dark", outer, inner, False)
    strip(model, "black", inner, shackle(.099, .965), False)

    bottom = rounded((.286, .411, .714, .73), .016, .965, 3)
    shoulder = [(x, 1.108, z) for x, _, z in bottom]
    body = rounded((.293, .418, .707, .723), .009, 1.172, 3)
    strip(model, "black", bottom, shoulder)
    strip(model, "guide", shoulder, body)
    model.face("iron_dark", body)

    # A single outline around the keyhole avoids coplanar overlapping caps.
    angles = [pi * (2/3 + i/12) for i in range(21)]
    hole = [(.5+.055*cos(a), 1.19, -.54-.055*sin(a)) for a in angles]
    hole += [(.533, 1.19, -.65), (.467, 1.19, -.65)]
    strip(model, "iron_dark", [(x, 1.172, z) for x, _, z in hole], hole)
    for i, point in enumerate(hole):
        model.face("Keyhole", [(.5, 1.19, -.54), hole[i-1], point],
                   [(.5, .54), (hole[i-1][0], -hole[i-1][2]), (point[0], -point[2])])


def main():
    model = Model()
    add_plate(model)
    add_lock(model)
    maps = [f"../machinery/fittings_{layer}.png" for layer in LAYERS]
    iron = {
        "name": "Iron",
        "pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                 "metallicRoughnessTexture": {"index": 2}},
        "normalTexture": {"index": 1, "scale": .27},
        "occlusionTexture": {"index": 2, "strength": .7},
    }
    enamel = {
        "name": "Enamel",
        "pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                 "roughnessFactor": .49, "metallicFactor": .025},
        "emissiveFactor": [.30]*3,
    }
    keyhole = {
        "name": "Keyhole",
        "pbrMetallicRoughness": {"roughnessFactor": .57, "metallicFactor": .015},
        "emissiveFactor": [.49]*3,
    }
    model.write("LockPlate", {"fittings": iron, "Enamel": enamel, "Keyhole": keyhole}, maps)


if __name__ == "__main__":
    main()
