"""Share the painted color charts and existing surface relief across small props.

The color sheet is the unmodified albedo from custom/source/biome/painted_props.json.
UV1 selects the corresponding material on the general PBR atlas. Both charts
are scaled and translated copies of UV0 so the same tangent frame fits both.
"""
import json

import numpy as np

from machinery import Model, export
from pbr_gltf import ROOT


# Row-major order in props_albedo.png. The second value names a PBR profile.
PAINT = {
    "lime": "paint", "pearl": "paint", "smoke": "paint", "cyan": "paint",
    "paper": "paper", "ink": "paper", "teal": "leather", "felt": "cloth",
    "leather": "leather", "navy": "leather", "chestnut": "wood", "birch": "wood",
    "thread": "cloth", "gold": "brass", "heartwood": "wood", "wine": "cloth",
}


class PaintedModel(Model):
    def __init__(self):
        super().__init__()
        self.tints = {}

    def tint(self, name, paint, color=(1, 1, 1), glow=(0, 0, 0)):
        """A separate draw material only where color or emission varies."""
        assert paint in PAINT and name not in PAINT
        self.tints[name] = (paint, color, glow)
        return name

    def write(self, name, materials=None, textures=()):
        parts = []
        surfaces = dict(materials or {})
        base = len(textures)
        paths = [*textures, "../machinery/props_albedo.png",
                 "../surface_normal.png", "../surface_orm.png"]
        config = json.loads((ROOT / "tools/pbr_art_pass.json").read_text(encoding="utf-8"))
        cells = {p["name"]: i for i, p in enumerate(config["profiles"])}
        groups = {}
        for finish, attrs, indices in self.primitives():
            if finish not in PAINT and finish not in self.tints:
                parts.append((finish, attrs, indices))
                continue
            paint, color, glow = self.tints.get(finish, (finish, (1, 1, 1), (0, 0, 0)))
            group = finish if finish in self.tints else "painted"
            if group not in groups:
                groups[group] = ([], [], 0)
                pbr = {"baseColorTexture": {"index": base}, "baseColorFactor": [*color, 1],
                       "metallicRoughnessTexture": {"index": base+2, "texCoord": 1},
                       "metallicFactor": .32}
                surfaces[group] = {
                    "name": group, "pbrMetallicRoughness": pbr,
                    "normalTexture": {"index": base+1, "texCoord": 1, "scale": .22},
                    "occlusionTexture": {"index": base+2, "texCoord": 1, "strength": .5},
                }
                if any(glow):
                    surfaces[group].update(emissiveTexture={"index": base}, emissiveFactor=list(glow))
            uv = attrs["TEXCOORD_0"]
            assert uv.min() >= -.001 and uv.max() <= 1.001, (name, paint)
            for i, cell in enumerate((list(PAINT).index(paint), cells[PAINT[paint]])):
                # Inset each face well beyond the bilinear footprint at play scale.
                attrs[f"TEXCOORD_{i}"] = (uv*.78 + .11 + (cell % 4, cell // 4)) / 4
            charts, faces, offset = groups[group]
            charts.append(attrs)
            faces.append(indices + offset)
            groups[group] = charts, faces, offset + len(uv)

        for group, (charts, faces, _) in groups.items():
            joined = {k: np.concatenate([c[k] for c in charts]) for k in charts[0]}
            parts.append((group, joined, np.concatenate(faces)))
        export(name, parts, surfaces, paths if groups else textures)
