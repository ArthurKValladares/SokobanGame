"""The shipped ground body maps suit the shaders that wrap them.

A full bake is too slow for this suite; tools/make_ground_bodies.py --check
compares the shipped maps with what the script bakes.
"""
import importlib.util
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
        return np.asarray(image.convert("RGB")).astype(int)


class GroundBodyTests(unittest.TestCase):
    def test_maps_share_a_size_and_wrap(self):
        for name in bodies.SETS:
            for kind in KINDS:
                pixels = shipped(name, kind)
                self.assertEqual(pixels.shape, (bodies.H, bodies.W, 3))
                for axis in (0, 1):
                    steps = np.abs(np.diff(pixels, axis=axis)).mean(axis=(1 - axis, 2))
                    first, last = pixels.take(0, axis), pixels.take(-1, axis)
                    self.assertLessEqual(np.abs(first - last).mean(), steps.max() + 1, name + kind)

    def test_albedo_is_neutral_at_the_shared_mean(self):
        for name in bodies.SETS:
            value = shipped(name, "") / 255
            linear = np.where(value <= .04045, value / 12.92, ((value + .055) / 1.055) ** 2.4)
            for channel in linear.reshape(-1, 3).mean(axis=0):
                self.assertAlmostEqual(channel, bodies.MEAN, delta=.03, msg=name)

    def test_the_game_reads_the_constants_the_script_bakes_with(self):
        glsl = (ROOT / "shaders/include/GroundBody.glsl").read_text(encoding="utf-8")
        header = (ROOT / "src/engine/GroundBody.hpp").read_text(encoding="utf-8")

        def constant(text, name):
            return float(re.search(name + r"\s*=\s*([\d.]+)", text)[1])
        self.assertEqual(constant(glsl, "GROUND_BODY_INSET"), bodies.INSET)
        self.assertEqual(constant(header, "groundBodyInset"), bodies.INSET)
        self.assertEqual(constant(glsl, "GROUND_BODY_MEAN"), bodies.MEAN)
        self.assertEqual(constant(glsl, "GROUND_BODY_GRID"), constant(header, "groundBodyGrid"))
        self.assertEqual(constant(glsl, "GROUND_BODY_FRINGE"), constant(header, "groundBodyFringeDepth"))


if __name__ == "__main__":
    unittest.main()
