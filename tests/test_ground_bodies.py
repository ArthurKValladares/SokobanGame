"""The shipped ground body maps suit the shaders that wrap them.

A full bake is too slow for this suite; tools/make_ground_bodies.py --check
compares the shipped maps with what the script bakes.
"""
import importlib.util
import json
from pathlib import Path
import re
import unittest

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "make_ground_bodies", ROOT / "tools/make_ground_bodies.py")
bodies = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(bodies)
KINDS = ("", "_normal", "_orm", "_height")


def shipped(name, kind):
    with Image.open(bodies.target(name, kind)) as image:
        return np.asarray(image)


class GroundBodyTests(unittest.TestCase):
    def test_game_samples_the_baked_maps_in_the_right_color_space(self):
        manifest = json.loads((bodies.ASSETS / "manifest.json").read_text(encoding="utf-8"))
        textures = {t["name"]: t for t in manifest["textures"]}
        for name in bodies.SETS:
            for kind in KINDS:
                key = "GroundBody" + name.title() + kind[1:].title()
                entry = textures[key]
                self.assertEqual(bodies.ASSETS / entry["path"], bodies.target(name, kind))
                self.assertTrue(entry["tiling"], key)
                self.assertEqual(entry["filter"], "linear", key)
                self.assertEqual(entry.get("colorSpace", "srgb"), "linear" if kind else "srgb", key)

    def test_maps_share_a_size_and_wrap(self):
        for name in bodies.SETS:
            for kind in KINDS:
                pixels = shipped(name, kind)
                self.assertEqual(pixels.shape, (bodies.H, bodies.W, 3))
                for axis in (0, 1):
                    # The edge texels are one sample apart. Compare their jump
                    # per channel with the three adjacent steps on either side.
                    rows = np.moveaxis(pixels, axis, 0)
                    band = np.concatenate((rows[-4:], rows[:4])).astype(np.int16)
                    steps = np.abs(np.diff(band, axis=0)).mean(axis=1)
                    local = (steps[:3] + steps[4:]).mean(axis=0) / 2
                    with self.subTest(name=name, kind=kind, axis=axis):
                        np.testing.assert_array_less(steps[3], local * 1.6 + .25)

    def test_albedo_varies_locally_but_is_neutral_at_the_shared_mean(self):
        value = np.arange(256) / 255
        linear = np.where(value <= .04045, value / 12.92, ((value + .055) / 1.055) ** 2.4)
        for name in bodies.SETS:
            tiles = linear[shipped(name, "")].reshape(2, bodies.TILE, 4, bodies.TILE, 3)
            means = tiles.mean(axis=(1, 3))
            for channel in means.mean(axis=(0, 1)):
                self.assertAlmostEqual(channel, bodies.MEAN, delta=.03, msg=name)
            # The shader multiplies any board tint by this gain. A warm tile
            # and a cool one can cancel in the global mean but still shift it.
            gain = means / bodies.MEAN
            self.assertLess(np.ptp(gain, axis=-1).max(), .10, name)
            # Average over 1/16 of a tile before checking the warm/cool
            # spread. Pixel noise or a global tint cannot stand in for paint.
            blocks = tiles.reshape(2, 16, 32, 4, 16, 32, 3).mean(axis=(2, 5))
            temperature = (blocks[..., 0] - blocks[..., 2]) / bodies.MEAN
            self.assertGreater(temperature.std(), .05, name)

    def test_earth_stones_have_their_own_colour_variation(self):
        mask = shipped("earth", "_height")[..., 2] > 240
        rgb = shipped("earth", "").astype(np.float32)
        temperature = rgb[..., 0] - rgb[..., 2]
        self.assertTrue(mask.any())
        self.assertGreater(temperature[mask].std(), temperature[~mask].std())
        for name in ("ledges", "crags", "boulders"):
            self.assertFalse(shipped(name, "_height")[..., 2].any(), name)

    def test_rock_normals_and_orm(self):
        for name in bodies.SETS:
            normal = shipped(name, "_normal").astype(np.float32) / 127.5 - 1
            self.assertGreater(normal[..., 2].min(), 0, name)
            self.assertLess(np.max(abs(np.linalg.norm(normal, axis=-1) - 1)), .008, name)
            ao, roughness, metal = np.moveaxis(shipped(name, "_orm"), -1, 0)
            self.assertGreater(np.ptp(ao), 0, name)
            self.assertGreater(np.ptp(roughness), 0, name)
            self.assertGreater(roughness.mean() / 255, .6, name)
            self.assertFalse(metal.any(), name)

    def test_shader_preserves_packed_white(self):
        glsl = (ROOT / "shaders/include/GroundBody.glsl").read_text(encoding="utf-8")
        # packGroundRockColor sends exact RGB24 integers. In float32, adding
        # 0.5 rounds 0xFFFFFF up to 0x1000000, turning all three bytes to zero.
        self.assertRegex(glsl, r"\bunpackGroundRockColor\s*\(float\s+(\w+)\s*\)"
                               r"[^}]*=\s*uint\s*\(\s*\1\s*\)\s*;")

    def test_the_game_reads_the_constants_the_script_bakes_with(self):
        glsl = (ROOT / "shaders/include/GroundBody.glsl").read_text(encoding="utf-8")
        header = (ROOT / "src/engine/GroundBody.hpp").read_text(encoding="utf-8")

        def constant(text, name):
            return float(re.search(name + r"\s*=\s*([\d.]+)", text)[1])
        self.assertEqual(constant(glsl, "GROUND_BODY_INSET"), bodies.INSET)
        self.assertEqual(constant(header, "groundBodyInset"), bodies.INSET)
        self.assertEqual(constant(glsl, "GROUND_BODY_MEAN"), bodies.MEAN)
        self.assertEqual(constant(glsl, "GROUND_BODY_GRID"), constant(header, "groundBodyGrid"))
        # Only the nearest corner can contribute to vertex displacement.
        self.assertLess(constant(glsl, "BODY_FALLOFF"), 0.5)
        self.assertEqual(constant(glsl, "GROUND_BODY_FRINGE"), constant(header, "groundBodyFringeDepth"))


if __name__ == "__main__":
    unittest.main()
