"""Check the shipped meshes directly, including states absent from the palette."""
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from pbr_gltf import ASSETS, Document


def parts(name):
    doc = Document(ASSETS / "custom/pbr/models" / f"{name}.glb")
    result = {}
    for prim in doc.data["meshes"][0]["primitives"]:
        mat = doc.data["materials"][prim["material"]]
        attrs = prim["attributes"]
        result[mat["name"]] = (doc.accessor(attrs["POSITION"]),
                               doc.accessor(attrs["TEXCOORD_0"]), mat)
    return result


class PaintedDeviceTests(unittest.TestCase):
    def test_lens_alignment_taper_and_power(self):
        for prefix in ("BeamEmitter", "CrystalBeamEmitter"):
            charts = set()
            for color in ("Green", "Orange", "Red", "Yellow", "Blue", "Pink"):
                with self.subTest(prefix=prefix, color=color):
                    lit, off = parts(prefix+color), parts(prefix+color+"Off")
                    # glTF -Z is south. The lamp pole must touch the beam
                    # socket even when the shoulder width or bevel changes.
                    lens, uv, material = lit["LensCore"]
                    tip = lens[:, 2].argmin()
                    np.testing.assert_allclose(lens[tip], (.5, .44, -.89))
                    self.assertTrue(any(material["emissiveFactor"]))
                    self.assertIn("emissiveTexture", material)
                    charts.add(tuple(uv[tip]))
                    for part, (positions, coords, surface) in lit.items():
                        p, t, unpowered = off[part]
                        np.testing.assert_array_equal(p, positions)
                        np.testing.assert_array_equal(t, coords)
                        self.assertFalse(any(unpowered.get("emissiveFactor", ())))
                        if part != "LensCore":
                            self.assertEqual(surface, unpowered)
                    rim = lit["emitter"][0]
                    top = rim[rim[:, 1] > .76]
                    rear = np.ptp(top[top[:, 2] > -.27, 0])
                    front = np.ptp(top[top[:, 2] < -.69, 0])
                    self.assertLess(.70, front / rear)
                    self.assertLess(front / rear, .84)
            self.assertEqual(len(charts), 6)

    def test_timber_and_lens_match_across_emitter_finishes(self):
        normal = parts("BeamEmitterGreen")
        crystal = parts("CrystalBeamEmitterGreen")
        for name in ("LensCore", "fittings"):
            for i in (0, 1):
                np.testing.assert_array_equal(normal[name][i], crystal[name][i])
        # The six charts are paired by finish in row-major order.
        timber = []
        for model, trim in ((normal, {2, 3}), (crystal, {4, 5})):
            points, uv, _ = model["emitter"]
            col, row = (uv * (3, 2)).astype(int).T
            chart = row * 3 + col
            self.assertEqual(set(chart), {0, 1} | trim)
            timber.append(np.column_stack((points, uv))[chart < 2])
        np.testing.assert_array_equal(*timber)

    def test_link_surfaces(self):
        elevator = parts("ElevatorPlatform")
        body = elevator["fittings"]
        np.testing.assert_allclose(np.ptp(body[0], axis=0), (1, .08, 1))
        self.assertFalse(any(body[2].get("emissiveFactor", ())))
        inlays, _, material = elevator["link"]
        self.assertTrue(any(material["emissiveFactor"]))
        corners = inlays[:, (0, 2)]
        self.assertTrue((abs(corners) > .34).all())
        self.assertEqual(len(np.unique(np.sign(corners), axis=0)), 4)
        plate = parts("LockPlate")
        self.assertEqual({name for name, (_, _, mat) in plate.items()
                          if any(mat.get("emissiveFactor", ()))}, {"Enamel", "Keyhole"})


if __name__ == "__main__":
    unittest.main()
