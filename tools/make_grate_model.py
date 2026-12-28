#!/usr/bin/env python3
"""Deterministically author the grate floor: a rim of warm brown boards around
thin bars of blue-grey steel. It hangs from the top of its cell, where units
stand, and is open below and between the bars.

Coordinates use the engine's unit tile convention: x east, y south, z up. The
asset manifest must load it with preserveSourceScale.

Only Python's standard library is required. Re-running produces an identical GLB.
"""
from __future__ import annotations

from make_energy_plate_models import OUTPUT_DIRECTORY, material
from make_mirror_models import srgb, write_glb
from make_rotator_models import Primitive
from make_vertical_mirror_models import box

RIM = .085
RIM_LOW, TOP = .830, 1.0
BARS = 6
BAR_WIDTH = .046
BAR_LOW, BAR_TOP = .900, .984


def grate():
    rim, bars, studs = Primitive(), Primitive(), Primitive()
    edge = .004                  # a hairline between neighboring grates
    for low, high in (((edge, edge), (1 - edge, RIM)), ((edge, 1 - RIM), (1 - edge, 1 - edge)),
                      ((edge, RIM), (RIM, 1 - RIM)), ((1 - RIM, RIM), (1 - edge, 1 - RIM))):
        box(rim, (*low, RIM_LOW), (*high, TOP), .012)
    gap = (1 - 2 * RIM - BARS * BAR_WIDTH) / (BARS + 1)
    for index in range(BARS):
        x = RIM + gap + index * (gap + BAR_WIDTH)
        box(bars, (x, RIM - .01, BAR_LOW), (x + BAR_WIDTH, 1 - RIM + .01, BAR_TOP), .010)
    # One bar across, under the others.
    box(bars, (RIM - .01, .478, RIM_LOW + .02), (1 - RIM + .01, .522, BAR_LOW + .02), .008)
    for x in (RIM * .5, 1 - RIM * .5):
        for y in (RIM * .5, 1 - RIM * .5):
            box(studs, (x - .022, y - .022, TOP - .02), (x + .022, y + .022, TOP + .007), .008)
    meshes = {"Rim": rim, "Bars": bars, "Studs": studs}
    materials = {
        "Rim": material("Rim", srgb(142, 84, 54), .0, .66),
        "Bars": material("Bars", srgb(132, 152, 186), .35, .42),
        "Studs": material("Studs", srgb(178, 190, 212), .35, .40),
    }
    return meshes, materials, {}


if __name__ == "__main__":
    write_glb(OUTPUT_DIRECTORY / "grate_floor.glb", *grate())
