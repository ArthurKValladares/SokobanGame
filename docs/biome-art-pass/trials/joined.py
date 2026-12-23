"""Adapt the three material trials to the game's joined tile modules."""
import os
import shutil
import subprocess

from bake import ASSETS, HERE, MODELS, PAIRS, companions, model
from biome_charts import prepare


def build_models(source):
    maps = source / "custom/pbr/biome"
    maps.mkdir(parents=True, exist_ok=True)
    subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-File",
                    HERE / "pack-sandstone.ps1", "-Destination", maps / "sandstone_albedo.png"], check=True)
    companions("sandstone", maps)
    for family in ("snow", "basalt"):
        for kind in ("albedo", "normal", "orm"):
            shutil.copy2(HERE / f"{family}_{kind}.png", maps)
    families = {key: stem for stem, (_, key) in PAIRS.items()}
    for prefix, stem, count in (("SandstoneWall", "sandstone", 24), ("PackedSnowWall", "snow", 24),
                                ("BasaltWall", "basalt", 64), ("TileDecorationSnowDriftEdge", "snow", 4)):
        names = [n for n in MODELS if n.startswith(prefix)]
        assert len(names) == count
        families.update(dict.fromkeys(names, stem))
    for name, stem in families.items():
        target = source / MODELS[name].relative_to(ASSETS)
        prefix = os.path.relpath(maps, target.parent).replace(os.sep, "/") + "/"
        model(stem, name, destination=target, prefix=prefix, prepare=prepare)
