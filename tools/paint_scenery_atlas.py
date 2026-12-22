#!/usr/bin/env python3
"""Paint the textures that every free-standing scenery model shares.

    python tools/paint_scenery_atlas.py

Writes albedo.png, normal.png and orm.png, each 2048 by 4096, and a smaller
emissive.png to assets/custom/pbr/scenery/: eight by sixteen swatches of 256.
They are painted the way the underwater decorations' are, by the same code
(paint_atlas in tools/paint_underwater_atlas.py): a swatch runs from shadow at
its bottom to light at its top, with its brushwork across it.

The order of SWATCHES is the order of the cells, and tools/scenery/kit.py
reads it from here: append, never reorder.
"""
COLUMNS, ROWS = 8, 16

# name: (surface, colours from shadow to light, roughness, metallic)
SWATCHES = {
    # leaves
    "leaf_green": ("leaf", ("#1f4a17", "#3f7d26", "#77b53c", "#c0e272"), .72, 0),
    "leaf_deep": ("leaf", ("#143a1c", "#2a6130", "#4f9444", "#98cb74"), .72, 0),
    "leaf_lime": ("leaf", ("#3a6416", "#6ba32a", "#a8d64a", "#e6f896"), .72, 0),
    "leaf_pink": ("leaf", ("#9a3f64", "#d9779c", "#f7aec6", "#ffe3ec"), .75, 0),
    "leaf_blush": ("leaf", ("#b5688a", "#eaa3bd", "#ffd3e0", "#fff6f9"), .75, 0),
    "leaf_red": ("leaf", ("#6a1410", "#b1321c", "#e4602f", "#ffad72"), .75, 0),
    "leaf_orange": ("leaf", ("#8a340c", "#cf6418", "#f6993a", "#ffd590"), .75, 0),
    "leaf_gold": ("leaf", ("#8a5a0c", "#cf961c", "#f8c83e", "#fff0a0"), .75, 0),
    "leaf_olive": ("leaf", ("#33401a", "#5f7030", "#96a54c", "#d3da8c"), .75, 0),
    "leaf_jungle": ("leaf", ("#0e4220", "#1f7034", "#48a648", "#a6e07a"), .6, 0),
    "leaf_palm": ("leaf", ("#1d4e24", "#3b8238", "#76b84c", "#cdea88"), .62, 0),
    "leaf_banana": ("leaf", ("#2a5e18", "#56982a", "#98d044", "#e4f79a"), .55, 0),
    "leaf_cypress": ("needles", ("#10301e", "#235238", "#437f50", "#86b87a"), .8, 0),
    "leaf_agave": ("leaf", ("#1f5450", "#3f8878", "#78bda0", "#cdeed0"), .6, 0),
    "leaf_ivy": ("leaf", ("#17421c", "#2f6f2c", "#5fa040", "#b0d878"), .7, 0),
    "leaf_brown": ("leaf", ("#4a2610", "#8a4e22", "#c08040", "#ecc284"), .85, 0),
    "pine_green": ("needles", ("#0f3320", "#22573a", "#43854e", "#8fbd74"), .85, 0),
    "pine_blue": ("needles", ("#11303a", "#26545a", "#4a8680", "#9cc8b2"), .85, 0),
    "grass": ("blade", ("#2b5218", "#4d7e26", "#7dac3e", "#b8d672"), .8, 0),
    "grass_dry": ("blade", ("#6a5420", "#a48838", "#d6bd62", "#f8e8a6"), .85, 0),
    "grass_bog": ("blade", ("#33421a", "#62742e", "#9aa84a", "#d2d888"), .8, 0),
    "straw": ("needles", ("#7a4e14", "#bf8a2e", "#ebbf56", "#ffeba4"), .92, 0),
    "heather": ("polyps", ("#4e2058", "#8e4a94", "#c584c4", "#f1c8ea"), .9, 0),
    "moss": ("moss", ("#22401a", "#3f6c28", "#6a9638", "#a0c25c"), .95, 0),
    # bark and wood
    "bark": ("wood", ("#3a2618", "#704c32", "#a87e58", "#dcb98e"), .92, 0),
    "bark_dark": ("wood", ("#2a1c14", "#523a2a", "#80604a", "#b89878"), .92, 0),
    "bark_grey": ("wood", ("#38322a", "#6e6252", "#a4967e", "#d8ccb2"), .92, 0),
    "bark_pine": ("wood", ("#40201a", "#7e4630", "#b87850", "#e6b488"), .92, 0),
    "bark_birch": ("birch", ("#2c2826", "#8e867c", "#dcd6ca", "#fffdf6"), .8, 0),
    "bark_palm": ("rung", ("#4c3420", "#86643f", "#bc986a", "#e8cea0"), .9, 0),
    "bark_char": ("wood", ("#120f12", "#292428", "#484044", "#786c70"), .95, 0),
    "bark_dead": ("wood", ("#5a4634", "#957a60", "#c6ab8c", "#eedcc0"), .9, 0),
    "bamboo": ("needles", ("#4c6a1c", "#82a232", "#b8d058", "#eaf4a2"), .5, 0),
    "endgrain": ("rings", ("#74502e", "#bd925e", "#ebce96"), .88, 0),
    "plank": ("wood", ("#4a2c18", "#875834", "#bf8c58", "#ebc490"), .86, 0),
    "plank_dark": ("wood", ("#24160e", "#48301e", "#74523a", "#a88462"), .88, 0),
    "plank_pale": ("wood", ("#6e5030", "#ad875a", "#dbbb8a", "#f8e6c0"), .86, 0),
    "plank_grey": ("wood", ("#3e3a34", "#726a5e", "#a69c8a", "#d8cfbc"), .9, 0),
    "paint_red": ("painted", ("#5a120e", "#9c2a1e", "#cf4e36", "#f2927a"), .7, 0),
    "paint_white": ("painted", ("#8e867a", "#cfc8b8", "#f2ecdc", "#fffdf4"), .7, 0),
    "paint_blue": ("painted", ("#164a62", "#2c829c", "#5cb8c8", "#b4e8ea"), .7, 0),
    "paint_yellow": ("painted", ("#8a5c0c", "#d09a22", "#f8cc48", "#fff0a4"), .7, 0),
    "paint_teal": ("painted", ("#10463e", "#24786c", "#4cac98", "#a6e0cc"), .7, 0),
    "paint_violet": ("painted", ("#2a1a3a", "#4e3666", "#7c5e96", "#b8a0ca"), .7, 0),
    # stone
    "stone": ("stone", ("#46463f", "#7e7c72", "#b2aea0", "#e2decf"), .9, 0),
    "stone_warm": ("stone", ("#50463a", "#8e7f6a", "#c4b498", "#ece0c6"), .9, 0),
    "stone_dark": ("stone", ("#2c2e32", "#54575c", "#84868a", "#bcbcba"), .9, 0),
    "stone_blue": ("stone", ("#2f3a4c", "#5c6c84", "#93a4b8", "#cfdae4"), .88, 0),
    "stone_moss": ("stone", ("#36402a", "#68725a", "#9ca488", "#d2d6ba"), .92, 0),
    "stone_ruin": ("stone", ("#40463a", "#757c68", "#a8ae96", "#dadcc6"), .92, 0),
    "stone_ruin_dark": ("stone", ("#262e22", "#4c5644", "#78826a", "#aab29a"), .92, 0),
    "sandstone": ("strata", ("#7a5224", "#b98a4e", "#e2bc7e", "#fbe8bc"), .92, 0),
    "sandstone_dark": ("strata", ("#583a1a", "#8f6636", "#bf945c", "#e6c896"), .92, 0),
    "rock_red": ("strata", ("#5a1c12", "#a8432a", "#dc7446", "#f8b480"), .92, 0),
    "rock_rust": ("strata", ("#44140e", "#84301e", "#b85434", "#e08e62"), .92, 0),
    "rock_orange": ("strata", ("#8a3c1a", "#cc6e36", "#f0a262", "#ffd6a4"), .92, 0),
    "basalt": ("stone", ("#1c1a20", "#3c383e", "#686268", "#a29a9c"), .86, 0),
    "basalt_warm": ("stone", ("#241a1a", "#4e3c3a", "#7e6662", "#b49c94"), .88, 0),
    "ash": ("stone", ("#4a4444", "#807878", "#b2aaa6", "#dedad4"), .96, 0),
    "obsidian": ("ice", ("#0c0a14", "#241e36", "#4c4268", "#a094c4"), .16, 0),
    "sulfur": ("moss", ("#6e4e18", "#b28a34", "#dfc05c", "#faeca6"), .95, 0),
    "marble": ("marble", ("#74767f", "#b0b0b6", "#dcdad6", "#f3f1ec"), .55, 0),
    "marble_warm": ("marble", ("#766e62", "#b2a898", "#dad1c0", "#f3ecdd"), .6, 0),
    "marble_shade": ("stone", ("#5e626c", "#9698a0", "#c8c8c8", "#eeece6"), .7, 0),
    # snow, ice, sand, earth
    "snow": ("stone", ("#93aed0", "#cbdcee", "#f0f6fc", "#ffffff"), .8, 0),
    "snow_shade": ("stone", ("#6f8fba", "#a6c0de", "#d5e4f2", "#f4faff"), .8, 0),
    "ice": ("ice", ("#2a78b4", "#58acdc", "#9edaf2", "#f4fdff"), .2, 0),
    "ice_deep": ("ice", ("#14468a", "#3480c0", "#72c0e6", "#e0f6ff"), .2, 0),
    "ice_pale": ("ice", ("#7eb0d4", "#b2d8ec", "#e0f3fb", "#ffffff"), .25, 0),
    "sand": ("stone", ("#a67e48", "#d8b67a", "#f2dba8", "#fff4d6"), .95, 0),
    "earth": ("moss", ("#3a2416", "#694428", "#9a6c44", "#caa072"), .96, 0),
    # walls and roofs
    "plaster": ("stone", ("#a08a68", "#d6c49e", "#f4e8cc", "#fffaec"), .9, 0),
    "adobe": ("stone", ("#8a4e2a", "#c88452", "#ecb27c", "#ffdeb0"), .92, 0),
    "adobe_pale": ("stone", ("#a06c40", "#d8a66e", "#f4cc98", "#ffecc8"), .92, 0),
    "roof_red": ("clay", ("#5e1c12", "#a43e28", "#d66c48", "#f6ac84"), .8, 0),
    "roof_slate": ("stone", ("#2a2c3a", "#50546a", "#82889e", "#bcc4d2"), .8, 0),
    "roof_mossy": ("wood", ("#2e3224", "#585e42", "#868c64", "#bcc094"), .92, 0),
    "terracotta": ("clay", ("#6a2a14", "#b45c32", "#e29058", "#fbc89a"), .82, 0),
    "terracotta_pale": ("clay", ("#7e4822", "#c4864c", "#ebb880", "#fee4b8"), .82, 0),
    "glaze_teal": ("clay", ("#0e4252", "#208094", "#58bec2", "#c2f0e6"), .35, 0),
    # cactus, fruit, flowers
    "cactus": ("needles", ("#143e24", "#2c6e3c", "#54a052", "#a2d482"), .7, 0),
    "cactus_rib": ("needles", ("#2a6632", "#50994a", "#8cca68", "#d6f2a8"), .7, 0),
    "cactus_blue": ("leaf", ("#184a3c", "#347a5a", "#62ae7c", "#b2e2b2"), .7, 0),
    "spine": ("smooth", ("#b09a6c", "#dccb9c", "#f6ecca", "#fffdf0"), .7, 0),
    "pumpkin": ("needles", ("#8a3008", "#d65c12", "#f88c2c", "#ffc67c"), .6, 0),
    "pumpkin_pale": ("needles", ("#a08258", "#d8c094", "#f6e8c8", "#fffbea"), .6, 0),
    "vine": ("needles", ("#33481a", "#5e7c2c", "#94b04a", "#ced88a"), .8, 0),
    "petal_pink": ("leaf", ("#a02a5a", "#e0608e", "#fb9cba", "#ffdce6"), .7, 0),
    "petal_white": ("leaf", ("#b0a88c", "#e4ddc4", "#fdf9ea", "#ffffff"), .7, 0),
    "petal_yellow": ("leaf", ("#b06a08", "#eca418", "#ffd43e", "#fff4a8"), .7, 0),
    "petal_violet": ("leaf", ("#46207a", "#7e4cb8", "#b48ae0", "#e8d2fa"), .7, 0),
    "petal_red": ("leaf", ("#6e0a1e", "#b8203a", "#ea5060", "#ffa8a4"), .7, 0),
    "seeds": ("polyps", ("#24120a", "#4c2a16", "#7c4c28", "#b8844c"), .95, 0),
    "cap_red": ("smooth", ("#6e0e10", "#b82620", "#e85540", "#ffa486"), .4, 0),
    "cap_brown": ("smooth", ("#7a3c12", "#c07430", "#eeac5c", "#ffdfa4"), .5, 0),
    "stalk": ("needles", ("#9a8462", "#d2c09a", "#f4e8cc", "#fffaec"), .8, 0),
    "pitcher": ("spots", ("#54201e", "#8a8a34", "#c0cc5c", "#eef2a4"), .4, 0),
    # bone, shell, cloth, metal, liquids
    "bone": ("stone", ("#85704e", "#c4b08a", "#eee0c0", "#fffaea"), .8, 0),
    "horn": ("wood", ("#38281e", "#75604c", "#ac967a", "#e0ceac"), .6, 0),
    "shell": ("shell", ("#b05c48", "#e6997c", "#fccbb0", "#fff0e2"), .4, 0),
    "shell_cream": ("shell", ("#a88868", "#dcc4a4", "#f8ead2", "#fffcf2"), .45, 0),
    "cloth_red": ("cloth", ("#7a1616", "#bc3630", "#ea6452", "#ffaa94"), .92, 0),
    "cloth_cream": ("cloth", ("#9c8a68", "#d8c8a4", "#f8eed6", "#fffcf0"), .92, 0),
    "cloth_blue": ("cloth", ("#152c52", "#30568e", "#5c8ac4", "#a8c8ec"), .92, 0),
    "cloth_yellow": ("cloth", ("#90600e", "#d49e26", "#fad04e", "#fff0a8"), .92, 0),
    "cloth_green": ("cloth", ("#174a26", "#317e40", "#5fb264", "#b0e2a2"), .92, 0),
    "cloth_violet": ("cloth", ("#481a42", "#82386e", "#b8669e", "#eab0d4"), .92, 0),
    "cloth_orange": ("cloth", ("#8a3a0c", "#d46c1e", "#fb9e42", "#ffd696"), .92, 0),
    "rope": ("needles", ("#6a5030", "#a88a58", "#d8bf8a", "#f8eac2"), .92, 0),
    "iron": ("metal", ("#181a22", "#363a46", "#5e6472", "#a0a6b2"), .5, .7),
    "steel": ("metal", ("#4a5058", "#868e98", "#bcc4cc", "#f0f4f6"), .34, .85),
    "gold": ("metal", ("#6a4408", "#bb8418", "#f0c040", "#fff2a4"), .34, .85),
    "verdigris": ("moss", ("#1e5650", "#4a958a", "#8cc6b6", "#d2eee0"), .7, .1),
    "water": ("spots", ("#0e4a74", "#2484b2", "#5cc0dc", "#c4f0f8"), .12, 0),
    "foam": ("moss", ("#7eb8d2", "#bcdfec", "#eaf8fc", "#ffffff"), .6, 0),
    "dark": ("smooth", ("#0a0708", "#171113", "#261d1e", "#3a2e2c"), .95, 0),
    "feather": ("blade", ("#0e0c12", "#24202a", "#443e4c", "#7c7486"), .7, 0),
    # what gives light
    "glow_lava": ("glow", ("#a81c04", "#ee440c", "#ff7c18", "#ffc64c"), .6, 0),
    "glow_fire": ("glow", ("#e2500a", "#ff8c1a", "#ffc23c", "#fff2a0"), .6, 0),
    "glow_lamp": ("glow", ("#c87818", "#f4ac3c", "#ffd878", "#fff6cc"), .6, 0),
    "glow_brew": ("glow", ("#3a7a10", "#6fbe22", "#aaee48", "#e8ffa0"), .4, 0),
    "glow_rune": ("glow", ("#0c6a7c", "#22aeb8", "#64e6de", "#d2fff4"), .5, 0),
    "glow_cap_teal": ("spots", ("#0c4a44", "#1c8a7c", "#46cab0", "#b8f8e2"), .4, 0),
    "glow_cap_blue": ("spots", ("#1c2a78", "#3a5cc0", "#7098f0", "#cce0ff"), .4, 0),
}
GLOWS = tuple(name for name in SWATCHES if name.startswith("glow_"))


def main():
    from paint_underwater_atlas import paint_atlas
    assert len(SWATCHES) <= COLUMNS * ROWS
    paint_atlas("assets/custom/pbr/scenery", SWATCHES, GLOWS, COLUMNS, ROWS)


if __name__ == "__main__":
    main()
