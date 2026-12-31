"""Production material routing for the nine joined walls and their details."""
import numpy as np
from PIL import Image

import biome_charts
import biome_details
import biome_walls
from biome_mesh import MAPS, bake
from make_terrain_layers import save_image
from pbr_gltf import ASSETS, Document
from pbr_art_ownership import generated_output


WALLS = {"SandstoneWall": "sandstone", "PackedSnowWall": "snow", "BasaltWall": "basalt"}


def material(name):
    for prefix, stem in WALLS.items():
        if name.startswith(prefix):
            return stem
    for prefix, stem in biome_walls.FAMILIES.items():
        if name.startswith(prefix):
            return "wall_" + stem
    if name.startswith("TileDecoration"):
        part = name.removeprefix("TileDecoration")
        if part.startswith(("SnowDrift", "SnowCap")):
            return "snow"
        if part.startswith("SandDrift"):
            return "sand"
        if part.startswith(("FencePost", "FenceSlats", *biome_details.FENCES)):
            return "fence"
        if part.startswith((*biome_details.RAMPS, *biome_details.RUIN_RAMPS)):
            return "land"
    raise ValueError(f"No painted biome material for {name}")


def prepare_maps():
    MAPS.mkdir(exist_ok=True, parents=True)
    # The original three paintings are final albedos. Encode each side
    # and top separately to keep a crease out of their shared boundary.
    for stem in WALLS.values():
        rgb = np.asarray(Image.open(MAPS / f"{stem}_albedo.png").convert("RGB"))
        assert rgb.shape[1] == 2 * rgb.shape[0]
        charts = [biome_details.encode_chart(p, "snow" if stem == "snow" else "rock")
                  for p in np.hsplit(rgb, 2)]
        for k, layers in zip(("normal", "orm"), zip(*charts)):
            save_image(MAPS / f"{stem}_{k}.png", np.hstack(layers))
    biome_details.prepare_maps()
    biome_walls.prepare()


def projection(name):
    if biome_walls.supports(name):
        return biome_walls.charts
    kit = name.startswith((*WALLS, "TileDecorationSnowDriftEdge"))
    return biome_charts.prepare if kit else biome_details.prepare


def author(spec):
    name = spec["name"]
    return bake(Document(ASSETS / spec["source"]), ASSETS / generated_output(spec),
                material(name), projection(name), name)
