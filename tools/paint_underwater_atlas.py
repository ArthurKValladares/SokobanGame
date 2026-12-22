#!/usr/bin/env python3
"""Paint the textures that every underwater decoration shares.

    python tools/paint_underwater_atlas.py

Writes albedo.png, normal.png and orm.png, each 2048 square, to
assets/custom/pbr/underwater_decorations/: eight by eight swatches of 256. A
smaller emissive.png beside them lights only the lava swatch. A swatch is one
material painted from shadow (its bottom row) to light (its top row); across
it runs the brushwork, taken from the painted ground textures as the beds'
is. tools/make_underwater_decorations.py lays each vertex between the two by
how much light it should hold, so shading and paint come from one picture.

The order of SWATCHES is the order of the cells, and the Blender script reads
it from here: append, never reorder. Requires what make_underwater_layers does.
"""
from __future__ import annotations

import io

import numpy as np
from PIL import Image

CELL = 256
GRID = 8

# name: (surface, colours from shadow to light, roughness, metallic)
SWATCHES = {
    "kelp_olive": ("blade", ("#2c3a10", "#66701a", "#a8a636", "#d6cc62"), .62, 0),
    "kelp_gold": ("blade", ("#4a3a0e", "#8e741c", "#cfa838", "#f0d877"), .62, 0),
    "kelp_green": ("blade", ("#1d3a16", "#3f6b22", "#7fa03a", "#bccd66"), .62, 0),
    "kelp_bulb": ("smooth", ("#6e4d14", "#b08428", "#e2b956", "#fbe6a2"), .45, 0),
    "ribbon_green": ("blade", ("#0f4326", "#20713a", "#4db35c", "#a4e492"), .6, 0),
    "ribbon_lime": ("blade", ("#1c5426", "#3b8a38", "#7ccb5a", "#cdf29a"), .6, 0),
    "ribbon_teal": ("blade", ("#0b3a33", "#1b6554", "#3fa284", "#92dcb6"), .6, 0),
    "feather_green": ("blade", ("#1c4412", "#3d7a20", "#79b938", "#c3e872"), .7, 0),
    "feather_lime": ("blade", ("#2d5716", "#5b9626", "#a0d248", "#e2f698"), .7, 0),
    "feather_red": ("blade", ("#4a1c14", "#8a3a22", "#c9693a", "#f0a86a"), .7, 0),
    "bark": ("wood", ("#33241a", "#6b4e36", "#a88560", "#dcc098"), .9, 0),
    "bark_grey": ("wood", ("#2e2822", "#645648", "#a39480", "#d9ceba"), .9, 0),
    "endgrain": ("rings", ("#6e4a2a", "#b98d5a", "#e8c990"), .88, 0),
    "fungus": ("stone", ("#a08058", "#dcc296", "#f6e7c6", "#fffaf0"), .8, 0),
    "moss": ("moss", ("#1f4210", "#3f7a1c", "#77b02f", "#b6dc58"), .95, 0),
    "moss_deep": ("moss", ("#12300f", "#285a1c", "#4c8a30", "#86ba55"), .95, 0),
    "rock_grey": ("stone", ("#3f4240", "#777a74", "#aeb0a6", "#dedccf"), .88, 0),
    "rock_warm": ("stone", ("#4c4135", "#8d7c66", "#c4b396", "#ecdfc4"), .88, 0),
    "rock_blue": ("stone", ("#2f3d4b", "#5d7286", "#94a9ba", "#cddbe4"), .85, 0),
    "rock_pale": ("stone", ("#8d7663", "#bfa78f", "#dccab4", "#f4e9d8"), .9, 0),
    "coral_red": ("polyps", ("#7a1420", "#c93034", "#f56a55", "#ffc2a4"), .8, 0),
    "coral_orange": ("polyps", ("#8a3208", "#d9661c", "#fb9a42", "#ffd9a0"), .8, 0),
    "coral_pink": ("polyps", ("#7c1c50", "#cb4586", "#f585b4", "#ffd2e2"), .8, 0),
    "coral_cream": ("polyps", ("#94765a", "#d3b792", "#f3e2c4", "#fffaf0"), .85, 0),
    "brain_yellow": ("polyps", ("#5c4a0c", "#ab8d1e", "#e2c848", "#fbee9c"), .85, 0),
    "brain_violet": ("polyps", ("#43205a", "#7e4aa0", "#b683d2", "#e6c6f4"), .85, 0),
    "tube_teal": ("polyps", ("#0b4a4c", "#1a8786", "#4cc4b8", "#b4f0de"), .8, 0),
    "fan_violet": ("polyps", ("#421458", "#81319f", "#bb66d6", "#ebb6f6"), .82, 0),
    "fan_red": ("polyps", ("#6a1022", "#b52a3e", "#ec6468", "#ffb8ac"), .82, 0),
    "fan_gold": ("polyps", ("#7a4c08", "#c48a18", "#f2bf44", "#ffe99a"), .82, 0),
    "star_orange": ("polyps", ("#8a3008", "#dc6a1e", "#fb9d4c", "#ffdcae"), .82, 0),
    "star_red": ("polyps", ("#70101c", "#c22e34", "#ee6a5a", "#ffc0a8"), .82, 0),
    "star_cream": ("polyps", ("#8a6c44", "#cfb07c", "#f2dcae", "#fff8e2"), .85, 0),
    "urchin": ("blade", ("#1c1230", "#43305f", "#7d64a0", "#c5b0de"), .5, 0),
    "clam_shell": ("shell", ("#77695c", "#b9a996", "#ece0cd", "#fffaf0"), .6, 0),
    "clam_blue": ("spots", ("#0c3658", "#1c79a0", "#48c4d4", "#b6f4ee"), .4, 0),
    "clam_violet": ("spots", ("#3a1658", "#7a3aa6", "#b970dc", "#f0c0fa"), .4, 0),
    "ice_clear": ("ice", ("#1f6ca6", "#469fd0", "#92d5ee", "#f4fdff"), .22, 0),
    "ice_deep": ("ice", ("#0f3f7c", "#2a74b4", "#6cbbe2", "#e2f7ff"), .22, 0),
    "ice_frost": ("stone", ("#92b4cc", "#c6deea", "#eef8fb", "#ffffff"), .7, 0),
    "clay_red": ("clay", ("#5a2212", "#a54c28", "#d9804c", "#f6b98a"), .82, 0),
    "clay_orange": ("clay", ("#6e3816", "#ba6d32", "#e6a062", "#fbd3a2"), .82, 0),
    "clay_glaze": ("clay", ("#0c3c50", "#1d7c8e", "#54bcc0", "#c0f0e4"), .4, 0),
    "clay_dark": ("clay", ("#120a08", "#24150f", "#3c251a"), .9, 0),
    "sand": ("stone", ("#a47e4a", "#d8b67c", "#f0d9a6", "#fff2d2"), .95, 0),
    "mineral_rim": ("clay", ("#a07a4c", "#dcbf90", "#f8eacb", "#fffdf4"), .7, 0),
    "mineral_ochre": ("clay", ("#8a4316", "#cd7a30", "#f0b064", "#ffe0ae"), .75, 0),
    "mineral_pool": ("spots", ("#0c4c5e", "#1a8c94", "#4cc6b8", "#bdf2da"), .15, 0),
    "mineral_white": ("stone", ("#a89678", "#ddcfb4", "#f6efde", "#ffffff"), .8, 0),
    "lava_rock": ("stone", ("#1f1b24", "#48414e", "#7c7282", "#b9adb8"), .85, 0),
    "lava_rust": ("stone", ("#33201e", "#6d4438", "#a86e54", "#dca888"), .88, 0),
    "lava_glow": ("glow", ("#b32206", "#f2480e", "#ff861a", "#ffd95c"), .6, 0),
    "sulfur": ("moss", ("#6e5a14", "#b99e28", "#e8d254", "#fff6ae"), .95, 0),
    "worm_tube": ("shell", ("#6e6656", "#b1a892", "#e8e0cd", "#fffaf0"), .7, 0),
    "worm_red": ("blade", ("#6a060c", "#c01c1e", "#f2523e", "#ffb294"), .55, 0),
    "worm_rose": ("blade", ("#7a1a2c", "#cd4450", "#f7867e", "#ffd2c0"), .55, 0),
    "marble": ("stone", ("#6e7064", "#aeb0a0", "#dfdecd", "#fffef4"), .75, 0),
    "marble_worn": ("stone", ("#4e5648", "#8b927e", "#c0c3ac", "#ebe9d6"), .85, 0),
    "plank": ("wood", ("#3a1f10", "#7c4826", "#b97a46", "#e8b27c"), .82, 0),
    "plank_dark": ("wood", ("#1c100a", "#3d2516", "#664226", "#966840"), .88, 0),
    "gold": ("metal", ("#6a4408", "#bb8418", "#f0c040", "#fff2a4"), .34, .85),
    "brass": ("metal", ("#3e3a18", "#8a6e24", "#cfa443", "#f8e09a"), .42, .8),
    "gem_red": ("ice", ("#6a0620", "#c01a3c", "#f45a70", "#ffd0d6"), .15, 0),
    "gem_blue": ("ice", ("#082a6a", "#1a62c0", "#4ea6f2", "#c8ecff"), .15, 0),
}


def paint_atlas(folder, swatches, glows, columns=GRID, rows=GRID):
    """Paint `swatches` into columns by rows cells. `glows` also give light.
    tools/paint_scenery_atlas.py paints the scenery's atlas with this too."""
    import make_underwater_layers as bed
    from scipy import ndimage as ndi
    out = bed.ROOT / folder
    out.mkdir(parents=True, exist_ok=True)
    n = CELL
    y, x = np.mgrid[0:n, 0:n].astype(np.float32) / (n - 1)
    lit = 1 - y
    soft = lambda a, s: ndi.gaussian_filter(a, s, mode="nearest")

    # Fields big enough to cut a different patch for every swatch from.
    # Strokes run up a blade and along a log, which is the width of its cell.
    rock = bed.brush("rock_side", 24) * 7
    slab = bed.brush("rock", 40) * 4
    turf = bed.brush("grass_forest_moss", 14) * 7
    bands = bed.combed(701, 0, 90, 1.6, .16)[0]
    grain = bed.combed(702, 0, 120, 1.2, .10)[0]
    up = bed.combed(703, 90, 120, 1.4, .10)[0]
    mottle, fleck, wide = bed.fbm(704, 34), bed.noise(705, 3.2), bed.noise(706, 60)
    crack = np.exp(-(bed.noise(707, 22) / .05) ** 2)
    spot = bed.step(1.25, 1.9, bed.noise(708, 6))
    quarry = bed.luminance(np.asarray(Image.open(
        bed.ROOT / "assets/custom/pbr/wall_quarry_marble/albedo.png").convert("RGB"), np.float32) / 255)
    quarry = quarry / bed.blur(quarry, 60) - 1

    albedo = np.zeros((rows * n, columns * n, 3), np.float32)
    height = np.zeros((rows * n, columns * n), np.float32)
    orm = np.zeros((rows * n, columns * n, 3), np.float32)
    for index, (name, (surface, colors, rough, metal)) in enumerate(swatches.items()):
        rng = np.random.default_rng(900 + index)
        oy, ox = rng.integers(0, bed.S - n, 2)
        cut = lambda f: f[oy:oy + n, ox:ox + n]
        tone, relief, gleam = lit.copy(), np.zeros((n, n), np.float32), 0
        if surface == "blade":
            rib = np.exp(-((x - .5) / .035) ** 2)
            side = np.abs(x - .5)
            veins = np.sin((lit * 9 - side * 7) * 2 * np.pi + cut(mottle) * .8)
            edge = bed.step(.40, .5, side + .02 * cut(fleck))
            tone += .06 * cut(up) + .05 * cut(mottle) + .035 * veins + .20 * rib * (.4 + lit) + .16 * edge
            relief = .5 * cut(up) * .2 + .3 * rib + .10 * veins
        elif surface == "smooth":
            tone += .05 * cut(mottle) + .06 * cut(rock)
            relief = .2 * cut(mottle)
        elif surface == "wood":
            fissure = np.exp(-(cut(bands) / .30) ** 2)
            tone += .10 * cut(grain) * .7 + .09 * cut(mottle) - .26 * fissure + .05 * cut(rock)
            relief = .3 * cut(grain) - .8 * fissure
        elif surface == "rings":
            r = np.hypot(x - .5, y - .5) * 2
            rings = np.sin((r + .035 * cut(mottle)) * 2 * np.pi * 7)
            tone = .62 + .15 * rings - .30 * bed.step(.86, .95, r) + .07 * cut(rock) - .5 * cut(crack) * bed.step(.2, .6, r)
            relief = .4 * rings
        elif surface == "moss":
            tuft = cut(turf)
            tone += .11 * tuft + .09 * cut(mottle) + .06 * cut(fleck)
            relief = .5 * tuft + .5 * cut(fleck)
        elif surface == "polyps":
            pore = np.clip(cut(fleck), -1.5, 2)
            tone += .055 * pore + .08 * cut(mottle) + .04 * cut(rock)
            relief = .7 * pore
        elif surface == "spots":
            tone += .10 * cut(mottle) + .07 * cut(up) + .34 * cut(spot)
            relief = .3 * cut(mottle)
        elif surface == "shell":
            growth = np.sin((lit * 13 + .22 * cut(mottle)) * 2 * np.pi)
            tone += .055 * growth + .06 * cut(mottle) + .05 * cut(rock)
            relief = .6 * growth
        elif surface == "clay":
            turn = np.sin((lit * 15 + .30 * cut(wide)) * 2 * np.pi) * .5 + cut(bands) * .25
            tone += .045 * turn + .085 * cut(mottle) + .07 * cut(rock)
            relief = .4 * turn + .4 * cut(rock)
        elif surface == "ice":
            tone += .07 * cut(mottle) + .05 * cut(slab) + .42 * cut(crack) * (.35 + .65 * lit)
            relief = .35 * cut(slab) + .5 * cut(crack)
        elif surface == "metal":
            tone += .07 * cut(mottle) + .06 * cut(rock) + .05 * cut(fleck)
            relief = .4 * cut(mottle) + .3 * cut(fleck)
            gleam = .16 * np.clip(cut(mottle), -1, 1)
        elif surface == "leaf":
            rib = np.exp(-((x - .5) / .03) ** 2)
            side = np.abs(x - .5)
            veins = np.sin((lit * 6 - side * 5) * 2 * np.pi + cut(mottle) * .5)
            tone += .07 * cut(mottle) + .05 * cut(rock) + .045 * veins + .16 * rib * (.4 + lit)
            relief = .5 * rib + .16 * veins + .1 * cut(mottle)
        elif surface == "needles":
            comb = cut(up)
            tone += .13 * comb + .07 * cut(mottle) + .05 * cut(fleck)
            relief = .6 * comb
        elif surface == "birch":
            # Dark lenticels across the trunk, whose length is the cell's width.
            mark = bed.step(1.25, 1.8, cut(wide) * .5 + cut(up) * 1.1)
            tone = .30 + .62 * lit + .05 * cut(mottle) + .03 * cut(rock) - .95 * mark
            relief = .2 * cut(mottle) - .6 * mark
        elif surface == "rung":
            # A palm's leaf scars: a ledge every eighth of the length.
            saw = (x * 8 + .10 * cut(mottle)) % 1
            tone += .20 * (saw - .5) + .08 * cut(grain) * .6 + .06 * cut(mottle) - .25 * np.exp(-(saw / .10) ** 2)
            relief = 1.1 * saw + .2 * cut(grain)
        elif surface == "strata":
            # Beds of stone, wavy and uneven, lying across the light.
            bed_ = np.sin((lit * 7 + .45 * cut(wide) + .10 * cut(mottle)) * 2 * np.pi)
            tone += .10 * bed_ + .08 * cut(rock) + .07 * cut(mottle) - .12 * cut(crack) * (1 - lit)
            relief = .5 * bed_ + .5 * cut(rock)
        elif surface == "marble":
            tone += 1.6 * cut(quarry) + .05 * cut(mottle)
            relief = 1.5 * cut(quarry)
        elif surface == "cloth":
            weave = np.sin(x * 2 * np.pi * 42) * np.sin(lit * 2 * np.pi * 42)
            fold = cut(up)
            tone += .035 * weave + .06 * fold + .06 * cut(mottle) + .03 * cut(rock)
            relief = .22 * weave + .25 * fold
        elif surface == "painted":
            # Boards under old paint: the grain shows, and a few worn places.
            worn = bed.step(1.2, 1.7, cut(grain) * .6 + cut(mottle) * .7)
            fissure = np.exp(-(cut(bands) / .22) ** 2)
            tone += .06 * cut(grain) * .6 + .06 * cut(mottle) - .14 * fissure - .20 * worn
            relief = .25 * cut(grain) - .5 * fissure - .3 * worn
        elif surface == "glow":
            tone += .12 * cut(mottle) + .05 * cut(fleck)
        else:
            tone += .085 * cut(rock) + .09 * cut(mottle) + .05 * cut(slab) - .10 * cut(crack) * (1 - lit)
            relief = .7 * cut(rock) + .4 * cut(slab)
        cy, cx = divmod(index, columns)
        at = np.s_[cy * n:(cy + 1) * n, cx * n:(cx + 1) * n]
        paint = bed.ramp(tone, *colors)
        # Warm the lights and cool the shadows a little, as the ground's are.
        hue = np.clip(cut(wide) * .5 + cut(mottle) * .5, -1.5, 1.5)[..., None]
        albedo[at] = np.clip(paint * (1 + hue * np.array([.035, .008, -.035])), 0, 1)
        height[at] = soft(relief, .8)
        cavity = np.clip(soft(relief, 6) - relief, 0, 1)
        orm[at] = np.stack((1 - .22 * cavity * (metal == 0), np.clip(rough + .06 * cavity + gleam + .03 * cut(fleck), .08, .98),
                            np.full((n, n), metal)), -1)

    dx, dy = np.zeros_like(height), np.zeros_like(height)
    for cy in range(rows):
        for cx in range(columns):
            at = np.s_[cy * n:(cy + 1) * n, cx * n:(cx + 1) * n]
            dy[at], dx[at] = np.gradient(height[at])
    # glTF's green channel points to the top of the image.
    normal = np.stack((-dx * 2.2, dy * 2.2, np.ones_like(dx)), -1)
    normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
    for name, pixels in (("albedo", albedo), ("normal", normal * .5 + .5), ("orm", orm)):
        pixels = np.rint(np.clip(pixels, 0, 1) * 255).astype(np.uint8)
        path = out / f"{name}.png"
        if not path.exists() or not np.array_equal(np.asarray(Image.open(path)), pixels):
            data = io.BytesIO()
            Image.fromarray(pixels).save(data, format="PNG")
            path.write_bytes(data.getvalue())
        print("painted", path.relative_to(bed.ROOT))

    # A quarter of the size is enough for a glow.
    glow = np.zeros_like(albedo)
    for name in glows:
        cy, cx = divmod(list(swatches).index(name), columns)
        at = np.s_[cy * n:(cy + 1) * n, cx * n:(cx + 1) * n]
        glow[at] = albedo[at]
    pixels = np.rint(glow * 255).astype(np.uint8)
    Image.fromarray(pixels).resize((columns * n // 4, rows * n // 4), Image.BOX).save(out / "emissive.png")
    print("painted", (out / "emissive.png").relative_to(bed.ROOT))


def main():
    # Lava alone gives light.
    paint_atlas("assets/custom/pbr/underwater_decorations", SWATCHES, ("lava_glow",))


if __name__ == "__main__":
    main()
