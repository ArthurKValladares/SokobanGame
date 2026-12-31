#!/usr/bin/env python3
"""Build the spiked gameplay fence. The retaining fence kit is separate."""

import numpy as np

from biome_mesh import unit
from make_turret_model import lathe
from painted_props import PaintedModel


def fence():
    # Work in world units for the bevels, brushed grain and iron points.
    model = PaintedModel()
    for x in (.05, .95):
        model.box("wood_light", (x, .422, 0), (.089, .719, .084), .011)
        model.box("iron", (x, .060, 0), (.100, .120, .100), .011, top="iron_light")
        model.box("iron", (x, .644, 0), (.098, .052, .095), .009, top="iron_light")
        model.box("wood_light", (x, .763, 0), (.097, .028, .095), .005)
        model.box("wood_dark", (x, .805, 0), (.088, .070, .087), .014, top="wood_light")

    birch = model.tint("Birch", "birch", (.69, .83, 1))
    for z in (.141, .697):
        model.box(birch, (.5, z, 0), (.839, .073, .069), .009)

    # Five wrought iron pickets with flared tips, leaving the spaces open.
    for i in range(5):
        x = .5 + (i - 2) * .146
        model.box("iron_dark", (x, .457, 0), (.041, .591, .039), .004)
        lathe(model, (x, 0, 0), "up", [
            (.744, .021, "black"), (.750, .036, "iron_dark"),
            (.760, .036, "iron_dark"), (.834, .004, "rail")
        ], 6, cap="iron_light")

    # fenceVisual scales the GLB unit cube to 1 x .10 x .84. Undo that scale
    # here, transforming the tangent and the normal in their respective spaces.
    extent = (1, .84, .10)
    for vertices, _ in model.parts.values():
        v = np.asarray(vertices)
        v[:, :3] = v[:, :3] / extent - (0, 0, .5)
        v[:, 3:6] = unit(v[:, 3:6] * extent)
        v[:, 8:11] = unit(v[:, 8:11] / extent)
        vertices[:] = v
    model.write("EdgeFence")


if __name__ == "__main__":
    fence()
