"""Bindings shared by skinned heroes and the separate axe attachment."""
from pathlib import Path
import json
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from pbr_gltf import ASSETS, Document, palette_sample


def material_image(doc, mesh_name):
    mesh = next(m for m in doc.data["meshes"] if m["name"] == mesh_name)
    material = doc.data["materials"][mesh["primitives"][0]["material"]]
    binding = material["pbrMetallicRoughness"]["baseColorTexture"]
    return doc.data["images"][doc.data["textures"][binding["index"]]["source"]]


class PaintedCastTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        manifest = json.loads((ASSETS / "manifest.json").read_text())
        cls.models = {m["name"]: m for m in manifest["models"]}
        cls.textures = {t["name"]: t for t in manifest["textures"]}

    def test_axe_and_enemy_share_the_runtime_palette(self):
        # The renderer merges the axe geometry with the actor. Only the
        # actor's manifest override binds an image to the attachment.
        actor = self.models["Barbarian"]
        self.assertEqual(actor["material"]["mode"], "texture")
        palette = ASSETS / self.textures[actor["material"]["texture"]]["path"]
        axe, = actor["attachments"]
        self.assertEqual(axe["node"], "handslot.r")
        for model, mesh in ((actor, "Barbarian_BearHat"), (axe, "axe_1handed")):
            doc = Document(ASSETS / model["path"])
            image = material_image(doc, mesh)
            self.assertEqual((doc.path.parent / image["uri"]).resolve(), palette)

    def test_hero_crowns_have_paint_and_the_tabard_keeps_its_emblem(self):
        for hero, mesh in (("Knight", "Knight_Helmet"), ("Paladin", "Paladin_Head")):
            model = self.models[hero]
            self.assertNotIn("material", model)
            doc = Document(ASSETS / model["path"])
            self.assertEqual(material_image(doc, mesh)["uri"], "../cast_albedo.png")
        source = Document(ASSETS / "KayKit Paladin/characters/gltf/Paladin.glb")
        paladin = Document(ASSETS / self.models["Paladin"]["path"])

        def tabard(doc):
            return doc.view_bytes(material_image(doc, "Paladin_Body")["bufferView"])

        self.assertEqual(tabard(paladin), tabard(source))

    def test_dark_vents_read_on_both_sides_of_the_visor(self):
        # Test the actual authored colours before lights and shadows.
        doc = Document(ASSETS / self.models["Knight"]["path"])
        visor = next(m for m in doc.data["meshes"] if m["name"] == "Knight_HelmetVisor")
        primitive, = visor["primitives"]
        material = doc.data["materials"][primitive["material"]]
        albedo = doc.image(material["pbrMetallicRoughness"]["baseColorTexture"]["index"])
        faces = doc.accessor(primitive["indices"]).reshape(-1, 3)
        attrs = primitive["attributes"]
        uv = doc.accessor(attrs["TEXCOORD_0"])[faces].mean(axis=1)
        x = doc.accessor(attrs["POSITION"])[faces, 0].mean(axis=1)
        shade = palette_sample(albedo, uv).mean(axis=1)
        for side in (x < 0, x > 0):
            shadow, plate = np.percentile(shade[side], [10, 50])
            self.assertLess(shadow, .55 * plate)

    def test_adventurers_keep_their_signature_colours_inside_the_paint_margins(self):
        # Each hero's most visible feature must still reach its own swatch
        # when the in-game material is resolved through the manifest.
        for hero, part, patch in (
            ("Thief", "RogueHooded_Head", 0), ("Cleric", "Cleric_Head", 1),
            ("Druid", "Druid_Head", 2), ("Witch", "Witch_Hat", 4),
            ("Ranger", "Ranger_Head", 5), ("Bard", "MagicalGirl_Head", 6),
            ("Engineer", "Engineer_Head", 7), ("Lorekeeper", "Lorekeeper_Head", 11),
        ):
            with self.subTest(hero=hero):
                model = self.models[hero]
                self.assertNotIn("material", model)
                doc = Document(ASSETS / model["path"])
                self.assertEqual(material_image(doc, part)["uri"], "../adventurers_albedo.png")
                mesh = next(m for m in doc.data["meshes"] if m["name"] == part)
                primitive, = mesh["primitives"]
                uv = doc.accessor(primitive["attributes"]["TEXCOORD_0"]) * 4
                cells = np.floor(uv)
                self.assertTrue(np.all(np.abs(uv - cells - .5) < .411))
                paint = uv[(cells @ [1, 4]) == patch]
                self.assertGreater(len(paint), 0)
                self.assertTrue(np.all(np.ptp(paint, axis=0) > .45))

    def test_cleric_star_and_transparent_glass_survive_repainting(self):
        for hero in ("Cleric", "Witch", "Lorekeeper"):
            doc = Document(ASSETS / self.models[hero]["path"])
            glass, = (m for m in doc.data["materials"] if m["name"] == "glass")
            self.assertEqual(glass["alphaMode"], "BLEND")
            pbr = glass["pbrMetallicRoughness"]
            self.assertNotIn("baseColorTexture", pbr)
            self.assertAlmostEqual(pbr["baseColorFactor"][3], .2)
        source = Document(ASSETS / "KeyKit Cleric/characters/Cleric.glb")
        cleric = Document(ASSETS / self.models["Cleric"]["path"])
        self.assertEqual(cleric.view_bytes(material_image(cleric, "Cleric_Body")["bufferView"]),
                         source.view_bytes(material_image(source, "Cleric_Body")["bufferView"]))


if __name__ == "__main__":
    unittest.main()
