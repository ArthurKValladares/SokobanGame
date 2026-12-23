#!/usr/bin/env python3
"""Paint the textures that every underwater decoration shares.

    python tools/paint_underwater_atlas.py

Writes albedo.png, normal.png and orm.png, each 2048 square, to
assets/custom/pbr/underwater_decorations/: eight by eight swatches of 256. A
smaller emissive.png beside them lights only the lava swatch. Each material
runs from shadow on the bottom row to light at the top. The generator in
tools/make_underwater_decorations.py places each vertex on that ramp. The
biome paintings add brushwork across it.

The Blender script reads the order of SWATCHES to place UVs. Append new
cells at the end to keep existing indices stable. Requires NumPy and Pillow.
"""
from __future__ import annotations

import numpy as np
from PIL import Image

CELL = 256
GRID = 8

# name: (brush in BRUSHES, colours from shadow to light, roughness, metallic)
SWATCHES = {
    "kelp_olive": ("kelp", ("#2c3a10", "#66701a", "#a8a636", "#d6cc62"), .62, 0),
    "kelp_gold": ("kelp", ("#4a3a0e", "#8e741c", "#cfa838", "#f0d877"), .62, 0),
    "kelp_green": ("kelp", ("#1d3a16", "#3f6b22", "#7fa03a", "#bccd66"), .62, 0),
    "kelp_bulb": ("smooth", ("#6e4d14", "#b08428", "#e2b956", "#fbe6a2"), .45, 0),
    "ribbon_green": ("kelp", ("#0f4326", "#20713a", "#4db35c", "#a4e492"), .6, 0),
    "ribbon_lime": ("kelp", ("#1c5426", "#3b8a38", "#7ccb5a", "#cdf29a"), .6, 0),
    "ribbon_teal": ("kelp", ("#0b3a33", "#1b6554", "#3fa284", "#92dcb6"), .6, 0),
    "feather_green": ("blade", ("#1c4412", "#3d7a20", "#79b938", "#c3e872"), .7, 0),
    "feather_lime": ("blade", ("#2d5716", "#5b9626", "#a0d248", "#e2f698"), .7, 0),
    "feather_red": ("blade", ("#4a1c14", "#8a3a22", "#c9693a", "#f0a86a"), .7, 0),
    "bark": ("wood", ("#33241a", "#6b4e36", "#a88560", "#dcc098"), .9, 0),
    "bark_grey": ("weathered", ("#2e2822", "#645648", "#a39480", "#d9ceba"), .9, 0),
    "endgrain": ("rings", ("#6e4a2a", "#b98d5a", "#e8c990"), .88, 0),
    "fungus": ("cap", ("#a08058", "#dcc296", "#f6e7c6", "#fffaf0"), .8, 0),
    "moss": ("moss", ("#1f4210", "#3f7a1c", "#77b02f", "#b6dc58"), .95, 0),
    "moss_deep": ("moss", ("#12300f", "#285a1c", "#4c8a30", "#86ba55"), .95, 0),
    "rock_grey": ("stone", ("#3f4240", "#777a74", "#aeb0a6", "#dedccf"), .88, 0),
    "rock_warm": ("stone", ("#4c4135", "#8d7c66", "#c4b396", "#ecdfc4"), .88, 0),
    "rock_blue": ("slate", ("#2f3d4b", "#5d7286", "#94a9ba", "#cddbe4"), .85, 0),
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
    "ice_frost": ("snow", ("#92b4cc", "#c6deea", "#eef8fb", "#ffffff"), .7, 0),
    "clay_red": ("clay", ("#5a2212", "#a54c28", "#d9804c", "#f6b98a"), .82, 0),
    "clay_orange": ("clay", ("#6e3816", "#ba6d32", "#e6a062", "#fbd3a2"), .82, 0),
    "clay_glaze": ("smooth", ("#0c3c50", "#1d7c8e", "#54bcc0", "#c0f0e4"), .4, 0),
    "clay_dark": ("clay", ("#120a08", "#24150f", "#3c251a"), .9, 0),
    "sand": ("sand", ("#a47e4a", "#d8b67c", "#f0d9a6", "#fff2d2"), .95, 0),
    "mineral_rim": ("clay", ("#a07a4c", "#dcbf90", "#f8eacb", "#fffdf4"), .7, 0),
    "mineral_ochre": ("clay", ("#8a4316", "#cd7a30", "#f0b064", "#ffe0ae"), .75, 0),
    "mineral_pool": ("spots", ("#0c4c5e", "#1a8c94", "#4cc6b8", "#bdf2da"), .15, 0),
    "mineral_white": ("smooth", ("#a89678", "#ddcfb4", "#f6efde", "#ffffff"), .8, 0),
    "lava_rock": ("basalt", ("#1f1b24", "#48414e", "#7c7282", "#b9adb8"), .865, 0),
    "lava_rust": ("stone", ("#33201e", "#6d4438", "#a86e54", "#dca888"), .88, 0),
    "lava_glow": ("glow", ("#b32206", "#f2480e", "#ff861a", "#ffd95c"), .6, 0),
    "sulfur": ("moss", ("#6e5a14", "#b99e28", "#e8d254", "#fff6ae"), .95, 0),
    "worm_tube": ("shell", ("#6e6656", "#b1a892", "#e8e0cd", "#fffaf0"), .7, 0),
    "worm_red": ("blade", ("#6a060c", "#c01c1e", "#f2523e", "#ffb294"), .55, 0),
    "worm_rose": ("blade", ("#7a1a2c", "#cd4450", "#f7867e", "#ffd2c0"), .55, 0),
    "marble": ("marble", ("#6e7064", "#aeb0a0", "#dfdecd", "#fffef4"), .75, 0),
    "marble_worn": ("marble", ("#4e5648", "#8b927e", "#c0c3ac", "#ebe9d6"), .85, 0),
    "plank": ("boards", ("#3a1f10", "#7c4826", "#b97a46", "#e8b27c"), .82, 0),
    "plank_dark": ("boards", ("#1c100a", "#3d2516", "#664226", "#966840"), .88, 0),
    "gold": ("gold", ("#6a4408", "#bb8418", "#f0c040", "#fff2a4"), .34, .85),
    "brass": ("gold", ("#3e3a18", "#8a6e24", "#cfa443", "#f8e09a"), .42, .8),
    "gem_red": ("ice", ("#6a0620", "#c01a3c", "#f45a70", "#ffd0d6"), .15, 0),
    "gem_blue": ("ice", ("#082a6a", "#1a62c0", "#4ea6f2", "#c8ecff"), .15, 0),
}


# brush -> panel (0-15 in details.png, 16-31 in props.png) or material name,
# terrain profile, light span,
# amount of the panel's own colour to keep. The other hues come from the
# original palettes. A flower can change colour without losing its veins.
BRUSHES = {
    "wood":      (0,  "soil",  .57, .14),
    "boards":    (1,  "soil",  .54, .16),
    "rings":     (2,  "soil",  .00, .80),
    "rope":      (3,  "grass", .55, .45),
    "painted":   (5,  "soil",  .56, .00),
    "metal":     (6,  "ice",   .67, .12),
    "moss":      (8,  "grass", .65, .14),
    "blade":     (9,  "grass", .78, .10),
    "straw":     (10, "grass", .62, .26),
    "needles":   (11, "grass", .58, .08),
    "slate":     (12, "rock",  .54, .20),
    "stone":     (13, "rock",  .51, .10),
    "sand":      (14, "sand",  .55, .55),
    "weathered": (15, "soil",  .62, .18),
    "petal":     (16, "grass", .72, .00),
    "leaf":      (17, "grass", .71, .05),
    "autumn":    (18, "grass", .67, .09),
    "spruce":    (19, "grass", .61, .12),
    "polyps":    (20, "sand",  .73, .00),
    "shell":     (21, "sand",  .65, .11),
    "spots":     (22, "snow",  .68, .00),
    "kelp":      (23, "grass", .81, .07),
    "clay":      (24, "soil",  .52, .06),
    "cloth":     (25, "grass", .62, .00),
    "gold":      (26, "ice",   .69, .27),
    "ice":       (27, "ice",   .72, .00),
    "smooth":    (28, "snow",  .63, .00),
    "cap":       (29, "grass", .58, .16),
    "glow":      (30, "snow",  .72, .00),
    "bone":      (31, "sand",  .59, .34),
    "birch":     (15, "soil",  .48, .24),
    "rung":      (0,  "soil",  .52, .12),
    "strata":    ("sandstone", "rock", .35, .61),
    "dune":      ("sandstone", "rock", .40, .11),
    "basalt":    ("basalt", "rock", .36, .68),
    "snow":      ("snow", "snow", .60, .58),
    "marble":    ("rock_white_marble", "rock", .54, .16),
    "ruin":      ("rock_mossy_limestone", "rock", .52, .18),
}


def painted_panels(size):
    """Use the tile paintings and matching wall faces as brush sources."""
    from biome_details import PAINT, field
    from biome_mesh import MAPS
    from pbr_gltf import ASSETS

    panels = {}
    for offset, path in [(0, PAINT), (16, PAINT.with_name("props.png"))]:
        with Image.open(path) as sheet:
            sheet = sheet.convert("RGB")
            for i in range(16):
                panels[offset + i] = field(sheet, i, size)
    for stem in ("snow", "basalt", "sandstone"):
        with Image.open(MAPS / f"{stem}_albedo.png") as sheet:
            # Omit padding around the seam-matched sandstone chart.
            m = 72 if stem == "sandstone" else 6
            h = sheet.height
            panels[stem] = np.array(sheet.resize((size, size), Image.Resampling.LANCZOS,
                                                box=(m, m, h-m, h-m)), float)
    for stem in ("rock_white_marble", "rock_mossy_limestone"):
        with Image.open(ASSETS / f"custom/textures/ground_{stem}.png") as sheet:
            # A scenery swatch spans about one tile. Ground covers four.
            q = sheet.height // 4
            panels[stem] = np.array(sheet.crop((q, q, 2*q, 2*q)).resize((size, size)), float)
    return panels


def swatch(brush, colors, panels, index, size):
    panel, profile, span, weight = BRUSHES[brush]
    paint = panels[panel]
    if brush == "rung":
        # Palm scars run across the trunk. Its length is U in the kit.
        paint = paint.transpose(1, 0, 2)
    if index % 2:
        paint = paint[:, ::-1]
    lit = np.linspace(.5, -.5, size)[:, None]
    # Retain the value difference between branch roots and upturned tips
    # without the deep bands in the original procedurally shaded surfaces.
    tones = .54 + lit * span
    if brush == "birch":
        tones += .13
    ramp = np.stack([np.interp(tones, np.linspace(0, 1, len(colors)),
                               [int(c[k:k+2], 16) for c in colors]) for k in (1, 3, 5)], -1)
    # Reuse the shape of the brush marks even for differently hued swatches.
    # Remove the vertical light gradient in the painting before adding its
    # marks to the kit ramp, so pale tips don't burn out twice.
    luma = paint @ [.2126, .7152, .0722]
    drift = (lit*luma).mean() / (lit**2).mean()
    stroke = luma - luma.mean() - lit*drift
    gain = np.clip(9 / max(stroke.std(), .1), .30, 1.8)
    rgb = weight*paint + (1-weight)*(ramp + gain*stroke[..., None])
    return np.rint(np.clip(rgb, 0, 255)).astype(np.uint8), profile


def paint_atlas(folder, swatches, glows, columns=GRID, rows=GRID):
    """Encode each cell independently. Scenery and underwater meshes use UV0."""
    from biome_details import encode_chart
    from make_terrain_layers import ROOT, save_image

    out = ROOT / folder
    out.mkdir(parents=True, exist_ok=True)
    # Both Blender generators inset UVs by .035 of the 256 px cell.
    margin = 8
    size = CELL - 2*margin
    panels = painted_panels(size)
    data = np.zeros((rows*CELL, columns*CELL, 3), np.uint8)
    normal = np.full_like(data, (128, 128, 255))
    orm = np.full_like(data, (255, 255, 0))
    glow = np.zeros_like(data)
    for i, (name, (brush, colors, rough, metal)) in enumerate(swatches.items()):
        rgb, profile = swatch(brush, colors, panels, i, size)
        n, packed = encode_chart(rgb, profile)
        # Limit relief on the small silhouettes. AO, roughness variation
        # and the direction of the tangent normal all follow this same paint.
        vector = n / 127.5 - 1
        vector[..., :2] *= .38 if profile in ("rock", "soil") else .55
        vector /= np.linalg.norm(vector, axis=-1, keepdims=True)
        n = np.rint((vector + 1) * 127.5).astype(np.uint8)
        variation = packed[..., 1].astype(float)
        packed[..., 1] = np.clip(np.rint(variation - variation.mean() + rough*255), 0, 255)
        packed[..., 2] = round(metal*255)
        cy, cx = divmod(i, columns)
        at = np.s_[cy*CELL:(cy+1)*CELL, cx*CELL:(cx+1)*CELL]
        for image, value in ((data, rgb), (normal, n), (orm, packed)):
            image[at] = np.pad(value, ((margin, margin), (margin, margin), (0, 0)), mode="edge")
        if name in glows:
            glow[at] = data[at]

    glow = np.asarray(Image.fromarray(glow).resize((columns*CELL//4, rows*CELL//4), Image.BOX))
    for key, image in (("albedo", data), ("normal", normal), ("orm", orm), ("emissive", glow)):
        save_image(out / f"{key}.png", image)
        print("painted", (out / f"{key}.png").relative_to(ROOT))


def main():
    # Lava alone gives light.
    paint_atlas("assets/custom/pbr/underwater_decorations", SWATCHES, ("lava_glow",))


if __name__ == "__main__":
    main()
