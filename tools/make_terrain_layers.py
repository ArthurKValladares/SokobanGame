#!/usr/bin/env python3
"""Build the extra paintable ground-splat layers and register them.

Sources are the albedos in assets/custom/source/terrain_layers/: the ChatGPT
ones (prompts in tools/terrain_layer_prompts.json) and the lake, river and
sea beds `bed_*` from tools/make_underwater_layers.py. For each layer this writes

- custom/textures/ground_<stem>.png      sRGB albedo, 1024 square, tiling
- custom/pbr/ground_<stem>_normal.png    linear tangent-space normals
- custom/pbr/ground_<stem>_orm.png       linear AO / roughness / metallic

and adds `<Name>`, `<Name>Normal` and `<Name>Orm` to assets/manifest.json,
which is the naming GroundSplatTextures uses to find a layer's companions.
Once registered, a layer can be picked for any of a ground splat's four
channels in the editor's Ground Paint panel.

The ChatGPT images repeat their first column and row as their last one, so
the true period is 1023 px: the duplicate is dropped and the image resampled
periodically to 1024. There is no authored height source for these layers,
so height is estimated from the albedo (high-passed luminance: crevices are
darker and raised rims lighter in these painted textures) and encoded the
same way as tools/make_terrain_pbr.py. Re-running writes only changed bytes
and leaves existing manifest entries alone. Requires numpy and Pillow.
"""
from __future__ import annotations

import io
import json
import re
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets"
SOURCE = ASSETS / "custom/source/terrain_layers"
SIZE = 1024

# kind -> (normal gain, roughness, roughness variation, ao depth, high-pass sigma, min roughness)
PROFILES = {
    "grass": (5.0, .94, .035, .10, 10, .72),
    "sand": (8.0, .92, .03, .06, 14, .72),
    "soil": (12.0, .90, .05, .12, 12, .72),
    # Sealed timber on props. Keep the brush marks shallower than ground relief.
    "wood": (4.5, .82, .025, .045, 12, .70),
    "gravel": (16.0, .88, .06, .16, 10, .72),
    "rock": (16.0, .86, .07, .14, 16, .72),
    "snow": (6.0, .80, .04, .05, 16, .72),
    "ice": (6.0, .45, .10, .05, 16, .30),
    "mud": (10.0, .62, .15, .10, 12, .55),
}

# source stem -> (manifest name, profile)
LAYERS = {
    "grass_spring_meadow": ("GroundSpringMeadowGrass", "grass"),
    "grass_dry_steppe": ("GroundDrySteppeGrass", "grass"),
    "grass_forest_moss": ("GroundForestMoss", "grass"),
    "grass_flower_meadow": ("GroundFlowerMeadowGrass", "grass"),
    "grass_alpine": ("GroundAlpineGrass", "grass"),
    "grass_frosted": ("GroundFrostedGrass", "grass"),
    "sand_desert_dunes": ("GroundDesertSand", "sand"),
    "sand_pale_beach": ("GroundBeachSand", "sand"),
    "soil_packed_dirt": ("GroundPackedDirt", "soil"),
    "soil_wet_mud": ("GroundWetMud", "mud"),
    "soil_cracked_clay": ("GroundCrackedClay", "soil"),
    "soil_river_gravel": ("GroundRiverGravel", "gravel"),
    "snow_soft": ("GroundSoftSnow", "snow"),
    "ice_frozen_pond": ("GroundFrozenPondIce", "ice"),
    "rock_blue_slate": ("GroundBlueSlate", "rock"),
    "rock_red_sandstone": ("GroundRedSandstone", "rock"),
    "rock_dark_basalt": ("GroundDarkBasalt", "rock"),
    "rock_mossy_limestone": ("GroundMossyLimestone", "rock"),
    "rock_rounded_cobbles": ("GroundFieldStones", "rock"),
    "rock_white_marble": ("GroundWhiteMarble", "rock"),
    "bed_rippled_sea_sand": ("GroundBedRippledSand", "sand"),
    "bed_coral_rubble": ("GroundBedCoralRubble", "gravel"),
    "bed_seagrass_meadow": ("GroundBedSeagrass", "grass"),
    "bed_river_stones": ("GroundBedRiverStones", "gravel"),
    "bed_pondweed": ("GroundBedPondweed", "grass"),
    "bed_leafy_silt": ("GroundBedLeafySilt", "soil"),
    "bed_algae_stones": ("GroundBedAlgaeStones", "rock"),
    "bed_glacial_silt": ("GroundBedGlacialSilt", "sand"),
    "bed_icebound_gravel": ("GroundBedIceboundGravel", "gravel"),
    "bed_oasis_clay": ("GroundBedOasisClay", "soil"),
    "bed_mineral_crust": ("GroundBedMineralCrust", "rock"),
    "bed_black_sand": ("GroundBedBlackSand", "sand"),
    "bed_pillow_lava": ("GroundBedPillowLava", "rock"),
    "bed_sunken_mosaic": ("GroundBedMosaic", "gravel"),
    "bed_drowned_paving": ("GroundBedDrownedPaving", "rock"),
    "bed_slate_shingle": ("GroundBedSlateShingle", "gravel"),
}

# Albedos already registered from custom/textures that had no companions.
# Only their normal and ORM maps are written here; the albedo is left as it
# is (1254 square, seamless), and its height is estimated the same way.
EXISTING = {
    "autumn_grass": ("GroundAutumnGrass", "grass"),
    "autumn_rock": ("GroundAutumnRock", "rock"),
}


def blur(a, sigma):
    f = np.fft.fftfreq(a.shape[0])
    k = np.exp(-2 * np.pi ** 2 * sigma ** 2 * (f[:, None] ** 2 + f[None, :] ** 2))
    return np.fft.ifft2(np.fft.fft2(a) * k).real


def periodic_resample(a, size):
    tiled = Image.fromarray(np.tile(a, (3, 3, 1)))
    big = np.asarray(tiled.resize((3 * size, 3 * size), Image.Resampling.LANCZOS))
    return np.ascontiguousarray(big[size:2 * size, size:2 * size])


def albedo(path):
    a = np.asarray(Image.open(path).convert("RGB"))
    if (a[:, 0] == a[:, -1]).all() and (a[0] == a[-1]).all():
        a = a[:-1, :-1]
    return a if a.shape[:2] == (SIZE, SIZE) else periodic_resample(a, SIZE)


def encode(rgb, profile):
    gain, rough, var, ao_depth, high_pass, low = PROFILES[profile]
    lum = (rgb.astype(float) / 255) @ np.array([.2126, .7152, .0722])
    height = blur(lum - blur(lum, high_pass), 1.0)
    height /= max(float(np.percentile(np.abs(height), 99)), 1e-3) * 4
    dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * .5
    dy = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * .5
    n = np.stack((-dx * gain, -dy * gain, np.ones_like(height)), -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    normal = np.rint((n * .5 + .5) * 255).astype(np.uint8)
    recess = np.maximum(blur(height, 8) - height, 0)
    recess /= max(float(np.percentile(recess, 99)), .001)
    cavity = np.clip(recess, 0, 1)
    grain = np.clip((height - blur(height, 3)) * 12, -1, 1)
    orm = np.stack((1 - ao_depth * cavity,
                    np.clip(rough + var * cavity + var * grain, low, .99),
                    np.zeros_like(height)), -1)
    return normal, np.rint(orm * 255).astype(np.uint8)


def save_image(path, pixels):
    # Compare pixels, not bytes: a file re-encoded by another tool keeps its bytes.
    if path.exists() and np.array_equal(np.asarray(Image.open(path)), pixels):
        return
    encoded = io.BytesIO()
    Image.fromarray(pixels).save(encoded, format="PNG")
    raw = encoded.getvalue()
    if not path.exists() or path.read_bytes() != raw:
        path.write_bytes(raw)


def entry_text(name, path, linear):
    lines = ["    {", f'      "name": "{name}",', f'      "path": "{path}",',
             '      "tiling": true,', '      "filter": "linear"']
    if linear:
        lines[-1] += ","
        lines.append('      "colorSpace": "linear"')
    return "\n".join(lines + ["    }"])


def insert_after(text, anchor_name, entries):
    """Insert entries after the texture object named anchor_name, keeping the
    manifest's hand formatting (it is not json.dumps output)."""
    match = re.search(r'\{\s*"name": "' + re.escape(anchor_name) + r'".*?\n    \}', text, re.S)
    if not match:
        raise SystemExit(f"manifest anchor {anchor_name} not found")
    return text[:match.end()] + "".join(",\n" + e for e in entries) + text[match.end():]


def main():
    manifest_path = ASSETS / "manifest.json"
    text = manifest_path.read_text(encoding="utf-8")
    known = {t["name"] for t in json.loads(text)["textures"]}
    albedos, companions = [], []
    for stem, (name, profile) in LAYERS.items():
        rgb = albedo(SOURCE / f"{stem}.png")
        normal, orm = encode(rgb, profile)
        save_image(ASSETS / f"custom/textures/ground_{stem}.png", rgb)
        save_image(ASSETS / f"custom/pbr/ground_{stem}_normal.png", normal)
        save_image(ASSETS / f"custom/pbr/ground_{stem}_orm.png", orm)
        if name not in known:
            albedos.append(entry_text(name, f"custom/textures/ground_{stem}.png", False))
        for suffix, kind in (("Normal", "normal"), ("Orm", "orm")):
            if name + suffix not in known:
                companions.append(entry_text(name + suffix, f"custom/pbr/ground_{stem}_{kind}.png", True))
        print(f"{name}: {SIZE}x{SIZE} albedo, normal and ORM ({profile})")
    for stem, (name, profile) in EXISTING.items():
        rgb = np.asarray(Image.open(ASSETS / f"custom/textures/ground_{stem}.png").convert("RGB"))
        if rgb.shape[:2] != (SIZE, SIZE):
            rgb = periodic_resample(rgb, SIZE)
        normal, orm = encode(rgb, profile)
        save_image(ASSETS / f"custom/pbr/ground_{stem}_normal.png", normal)
        save_image(ASSETS / f"custom/pbr/ground_{stem}_orm.png", orm)
        for suffix, kind in (("Normal", "normal"), ("Orm", "orm")):
            if name + suffix not in known:
                companions.append(entry_text(name + suffix, f"custom/pbr/ground_{stem}_{kind}.png", True))
        print(f"{name}: {SIZE}x{SIZE} normal and ORM for the existing albedo ({profile})")
    if albedos:
        text = insert_after(text, "GroundAutumnRock", albedos)
    if companions:
        text = insert_after(text, "GroundRockSideOrm", companions)
    json.loads(text)
    if text != manifest_path.read_text(encoding="utf-8"):
        manifest_path.write_bytes(text.encode("utf-8"))


if __name__ == "__main__":
    main()
