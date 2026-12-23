"""Guard the UV0 swatch layout shared with the two Blender generators."""
import json
from pathlib import Path
import sys
import unittest

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import paint_scenery_atlas as scenery
import paint_underwater_atlas as water
from pbr_gltf import ASSETS, Document


ATLASES = {
    "scenery": (scenery.SWATCHES, scenery.GLOWS, scenery.COLUMNS, scenery.ROWS),
    "underwater_decorations": (water.SWATCHES, ("lava_glow",), water.GRID, water.GRID),
}


class PaintedPropTests(unittest.TestCase):
    def test_material_cells(self):
        for family, (swatches, glows, cols, rows) in ATLASES.items():
            maps = {}
            for kind in ("albedo", "normal", "orm", "emissive"):
                width = water.CELL // (4 if kind == "emissive" else 1)
                with Image.open(ASSETS / f"custom/pbr/{family}/{kind}.png") as image:
                    self.assertEqual(image.size, (cols * width, rows * width))
                    self.assertEqual(image.mode, "RGB")
                    maps[kind] = np.asarray(image).reshape(rows, width, cols, width, 3)
            for i, (name, (brush, _, rough, metal)) in enumerate(swatches.items()):
                with self.subTest(family=family, swatch=name):
                    self.assertIn(brush, water.BRUSHES)
                    y, x = divmod(i, cols)
                    c = np.s_[y, :, x]
                    rgb, normal, orm = (maps[k][c] for k in ("albedo", "normal", "orm"))
                    self.assertGreater(np.ptp(rgb, axis=1).max(), 0)
                    self.assertTrue(np.all(normal[..., 2] > 127))
                    length = np.linalg.norm(normal.astype(np.float32) / 127.5 - 1, axis=-1)
                    self.assertLess(abs(length - 1).max(), .008)
                    self.assertGreater(np.ptp(normal[..., 0]), 0)
                    self.assertGreater(np.ptp(orm[..., 0]), 0)
                    self.assertGreater(np.ptp(orm[..., 1]), 0)
                    self.assertAlmostEqual(orm[..., 1].mean()/255, rough, delta=.004)
                    self.assertTrue(np.all(orm[..., 2] == round(255*metal)))
                    self.assertEqual(maps["emissive"][c].any(), name in glows)
                    # The old meshes have a nine-texel UV inset. Keep eight
                    # texels of duplicate colour and relief on all four sides.
                    for layer in (rgb, normal, orm):
                        for edge in (layer, layer[::-1], layer.swapaxes(0, 1), layer.swapaxes(0, 1)[::-1]):
                            self.assertTrue(np.all(edge[:8] == edge[8]))

    def test_triangles_stay_in_their_swatch(self):
        models = json.loads((ASSETS / "manifest.json").read_text(encoding="utf-8"))["models"]
        for model in models:
            path = Path(model["path"])
            family = path.parent.name
            if family not in ATLASES:
                continue
            # These two use the wall material and a purpose-built UV layout.
            if model["name"] in ("SceneryCanyonHoodoo", "SceneryVolcanicBasaltSteps"):
                continue
            swatches, glows, cols, rows = ATLASES[family]
            with self.subTest(model=model["name"]):
                doc = Document(ASSETS / path)
                prim, = doc.data["meshes"][0]["primitives"]
                attrs = prim["attributes"]
                self.assertIn("TANGENT", attrs)
                uv = doc.accessor(attrs["TEXCOORD_0"])
                scaled = uv[doc.accessor(prim["indices"]).reshape(-1, 3)] * [cols, rows]
                cell = np.floor(scaled).astype(int)
                self.assertTrue((cell == cell[:, :1]).all())
                self.assertTrue((cell >= 0).all() and (cell < [cols, rows]).all())
                self.assertTrue((np.abs(scaled - cell - .5) <= .466).all())
                used = np.unique(cell[:, 0, 0] + cols*cell[:, 0, 1])
                self.assertLess(used[-1], len(swatches))
                lit = any(list(swatches)[i] in glows for i in used)
                material = doc.data["materials"][prim["material"]]
                pbr = material["pbrMetallicRoughness"]
                bindings = {"albedo": pbr["baseColorTexture"], "normal": material["normalTexture"],
                            "orm": pbr["metallicRoughnessTexture"]}
                self.assertEqual(bindings["orm"]["index"], material["occlusionTexture"]["index"])
                self.assertEqual("emissiveTexture" in material, lit)
                if lit:
                    bindings["emissive"] = material["emissiveTexture"]
                for kind, binding in bindings.items():
                    self.assertEqual(binding.get("texCoord", 0), 0)
                    texture = doc.data["textures"][binding["index"]]
                    uri = doc.data["images"][texture["source"]]["uri"]
                    self.assertEqual((doc.path.parent / uri).resolve(), ASSETS / f"custom/pbr/{family}/{kind}.png")


if __name__ == "__main__":
    unittest.main()
