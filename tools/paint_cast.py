"""Lay the cast's albedo over the bind pose, leaving the detail UVs independent.

The source palettes have eight columns and four rows of vertical ramps.
Their cell numbers below count across, from zero at top left. Keep using
those ramps to select the PBR profile before mapping to the painted swatches.
"""
from __future__ import annotations

from copy import deepcopy

import numpy as np

HAIR, STEEL, PELT, BLADE = range(4)
INK, SLATE, SILVER, IVORY = range(4, 8)
LEATHER, RED, CHESTNUT, UMBER = range(8, 12)
SKIN, BLUE, BRASS, GOLD = range(12, 16)

SWATCH = {
    "Paladin": {0: LEATHER, 1: HAIR, 2: INK, 3: BRASS, 4: GOLD, 26: HAIR},
    "Knight": {0: SKIN, 1: BRASS, 2: INK, 3: STEEL, 4: SLATE, 6: LEATHER,
               7: SILVER, 8: RED, 9: IVORY, 10: SILVER, 15: HAIR},
    "Barbarian": {0: SKIN, 1: CHESTNUT, 2: INK, 3: STEEL, 6: LEATHER, 7: PELT,
                  8: RED, 10: IVORY, 11: STEEL, 13: LEATHER, 14: CHESTNUT,
                  15: CHESTNUT, 19: UMBER, 23: SILVER, 25: IVORY},
    "BarbarianAxe": {11: BLADE, 13: LEATHER, 18: BLADE},
}

# Swatch and useful vertical interval on adventurers_albedo.png. Keep the
# original light-to-dark ramps on small parts like straps and raised trim.
PINE, DENIM, MOSS, TEAL = (0, .46, .82), (1, .47, .8), (2, .13, .88), (3, .2, .91)
PUMPKIN, AUBURN, BLOND, GINGER = (4, .47, .82), (5, .49, .81), (6, .43, .74), (7, .47, .9)
RIBBON, ROSE, CREAM, PEACH = (8, .12, .85), (9, .12, .84), (10, .1, .4), (11, .16, .7)
BONE, LINEN = (10, .21, .69), (10, .55, .9)
PEWTER, IRON, AMBER = (12, .14, .6), (12, .58, .91), (13, .12, .86)
TAN, HIDE, BOOT = (14, .1, .43), (14, .19, .68), (14, .39, .83)
VIOLET, BLACK = (15, .1, .34), (15, .81, .91)

ADVENTURERS = {
    "Thief": {0: PEACH, 1: BOOT, 2: BLACK, 3: PEWTER, 5: TAN, 6: HIDE,
              8: TEAL, 9: PINE, 15: BOOT, 19: HIDE, 23: HIDE},
    "Cleric": {0: PEACH, 1: PEWTER, 2: BLACK, 3: PEWTER, 4: IRON, 5: TAN, 7: BOOT,
               9: DENIM, 10: CREAM, 11: PEWTER, 13: TEAL, 15: HIDE},
    "Druid": {0: PEACH, 1: AUBURN, 2: BLACK, 3: PEWTER, 5: TAN, 6: HIDE, 8: MOSS,
              9: PINE, 10: BONE, 15: HIDE, 17: TEAL, 24: PINE, 29: LINEN},
    "Witch": {0: PEACH, 1: ROSE, 2: BLACK, 3: IRON, 6: HIDE, 7: BOOT, 8: MOSS,
              9: PUMPKIN, 16: BONE, 17: PUMPKIN, 18: AMBER, 19: CREAM},
    "Bard": {0: PEACH, 1: BLOND, 2: BLACK, 8: CREAM, 9: BONE, 10: CREAM,
             11: BLOND, 12: ROSE, 13: ROSE, 14: RIBBON, 15: RIBBON},
    "Ranger": {0: PEACH, 1: AUBURN, 2: BLACK, 3: PEWTER, 5: LINEN, 6: LINEN,
               7: HIDE, 8: DENIM, 9: BOOT, 13: TAN, 14: HIDE, 15: BOOT, 19: HIDE, 23: BOOT},
    "Engineer": {0: PEACH, 1: GINGER, 2: BLACK, 3: PEWTER, 4: IRON, 5: AMBER,
                 6: HIDE, 7: BOOT, 8: PEWTER, 9: RIBBON, 10: CREAM, 11: PEWTER,
                 13: HIDE, 15: AMBER, 16: CREAM, 17: AMBER, 19: BOOT, 20: IRON,
                 23: AMBER, 24: AMBER, 25: LINEN},
    "Lorekeeper": {0: PEACH, 1: CREAM, 2: BLACK, 3: PEWTER, 4: IRON, 5: HIDE,
                   6: BOOT, 7: BOOT, 9: LINEN, 10: CREAM, 11: TEAL, 12: RIBBON,
                   14: TAN, 15: VIOLET},
}


def atlas(name):
    return "adventurers_albedo.png" if name in ADVENTURERS else "cast_albedo.png"


def prepare_slots(name, data):
    """Isolate the original tabards with hand-drawn sun and star emblems."""
    if name in ("Paladin", "Cleric"):
        # The Paladin only needs a new slot for his head. The Cleric
        # keeps slot 0 for paint and the existing glass in slot 1.
        part = "Paladin_Head" if name == "Paladin" else "Cleric_Body"
        mesh = next(m for m in data["meshes"] if m["name"] == part)
        primitive, = mesh["primitives"]
        materials = data["materials"]
        materials.append(deepcopy(materials[primitive["material"]]))
        primitive["material"] = len(materials) - 1


def painted(name, slot):
    if name in ADVENTURERS:
        return slot == 0  # Leave glass and the Cleric's tabard alone.
    return name != "Paladin" or slot != 0


def finish(name, data, texture):
    for slot, material in enumerate(data["materials"]):
        if not painted(name, slot):
            continue
        pbr = material["pbrMetallicRoughness"]
        pbr["baseColorTexture"] = {"index": texture}
        # Mute the fine grain. Short brush marks now carry most of the glint.
        material["normalTexture"]["scale"] = .42
        if name == "Paladin":
            pbr["roughnessFactor"] = .6 if slot == 1 else .86
        elif name in ADVENTURERS:
            material["normalTexture"]["scale"] = .24
            pbr["roughnessFactor"] = 1.


def connected(seed, faces):
    """Grow a vertex selection to whole disconnected mesh islands."""
    while True:
        adjacent = faces[seed[faces].any(axis=1)]
        if seed[adjacent].all():
            return seed
        seed[adjacent] = True


def adventurer_paint(name, mesh, source, x, y, z, u, v, faces):
    swatch, light, dark = np.array([ADVENTURERS[name][key] for key in source]).T
    v = light + (dark - light) * v

    # Project across the crown in the bind pose. +X faces screen left,
    # +Z runs towards the brow. Keep the glints clear of the eyes.
    if mesh in ("RogueHooded_Head", "Cleric_Head", "Druid_Head"):
        hood = source == (8 if name == "Druid" else 9)
        u[hood] = .45 - .67*x[hood] + .13*z[hood]
        v[hood] = .32 + .56*z[hood] + .64*(2.17 - y[hood]) - .17*x[hood]
    elif mesh == "Lorekeeper_Head":
        skin = source == 0
        u[skin] = .5 - .69*x[skin]
        v[skin] = .18 + .27*z[skin] + .59*(2.14 - y[skin])
    elif mesh == "Witch_Hat":
        # Give the cone its own light, independent of the wide brim.
        cone = connected((source == 9) & (y > 2.3), faces)
        u[cone] = .4 - .56*x[cone] + .08*z[cone]
        v[cone] = .39 + .35*z[cone] + .69*(2.33 - y[cone]) - .21*x[cone]
        brim = (source == 9) & ~cone
        u[brim] = .5 - .43*x[brim]
        v[brim] = .48 + .24*z[brim] - .26*x[brim]
    elif mesh in ("Ranger_Head", "Engineer_Head", "MagicalGirl_Head"):
        hair = source == 1
        u[hair] = .45 - .61*x[hair] + .08*z[hair]
        v[hair] = .31 + .5*z[hair] + .72*(2.26 - y[hair]) - .12*x[hair]
        if name == "Bard":
            # Repeat the highlight on each bun, in the same light direction.
            buns = connected(hair & (np.abs(x) > .65), faces)
            u[buns] = .43 - .98*(x[buns] - .43*np.sign(x[buns]))
            v[buns] = .32 + .78*(z[buns] + .49) + .95*(2.31 - y[buns])
    return swatch, u, v


def albedo_uv(name, mesh, slot, positions, uv, faces):
    """Project broad strokes across ridges, keeping strokes fixed during motion."""
    if not painted(name, slot):
        return uv
    cells = np.floor(uv * (8, 4)).astype(int)
    source = cells[:, 0] + 8 * cells[:, 1]
    x, y, z = positions.astype(float).T
    # Pull the light edge of a ramp up over the old bevels. Project across
    # the local part so neighbouring vertices see the same brush strokes.
    u = .51 - .57*x + .16*z
    v = 4*uv[:, 1] - cells[:, 1]
    if name in ADVENTURERS:
        swatch, u, v = adventurer_paint(name, mesh, source, x, y, z, u, v, faces)
    else:
        swatch = np.array([SWATCH[name][key] for key in source])
        # Reserve the brightest dabs for the hero surfaces below.
        v = np.where(np.isin(swatch, (HAIR, STEEL, PELT, BLADE)), .35 + .62*v, v)
    if mesh == "Paladin_Head":
        crown = source == 26
        u[crown] = .43 - .73*x[crown]
        v[crown] = .23 + .62*z[crown] + .73*(2.36 - y[crown]) - .27*x[crown]
    elif mesh == "Knight_Helmet":
        dome = source == 3
        u[dome] = .49 - .8*x[dome]
        v[dome] = .22 + .53*z[dome] + .88*(2.32 - y[dome])
    elif mesh == "Knight_HelmetVisor":
        # The raised brow is both higher and farther back than the slits.
        # Bend the highlight along that lip on the lit half of the visor.
        u = .42 - .63*x
        v = np.minimum(.26 + 1.53*(v - .46), .15 + 3.8*(2.56 - y - .66*np.abs(x)))
        # Each vent is a separate island. Start at the dark interior and
        # follow its shared vertices so no triangle straddles two paints.
        vent = connected(uv[:, 1] > .18, faces)
        swatch[vent] = INK
        v[vent] = uv[vent, 1]*3.5
    elif mesh == "Barbarian_BearHat":
        fur = source == 7
        u[fur] = .52 - .64*x[fur] + .19*z[fur]
        v[fur] = .27 + .53*z[fur] + .98*(2.4 - y[fur])
    elif mesh == "axe_1handed":
        # The axe is nearly edge-on in play. The bevel running down its
        # left side catches a narrow broken ivory stroke.
        blade = source == 11
        u[blade] = .32 - 3*z[blade]
        v[blade] = .12 + .15*(y[blade] - .4)
    # Leave 9% around each patch for the mip chain, including the much
    # smaller destination hero on the wardrobe's ridge.
    local = np.clip(np.column_stack((u, v)), .09, .91)
    corner = np.column_stack((swatch % 4, swatch // 4))
    return ((corner + local) / 4).astype("<f4")
