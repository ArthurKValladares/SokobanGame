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
    def test_control_paint_matches_maker_and_play(self):
        from machinery import FINISH, GRID

        finishes = {"Oak": "wood", "Oak bevel": "wood_light", "Brass": "brass",
                    "Forged iron": "iron", "Iron pins": "iron_light", "LeverWood": "wood_light"}
        for preview, base, moving in (("PressurePlate", "PressurePlateBase", "PressurePlatePad"),
                                      ("PulseButton", "PulseButtonBase", "PulseButtonCap"),
                                      ("LeverOff", "LeverBase", "LeverHandle")):
            combined = parts(preview)
            gameplay = {**parts(base), **parts(moving)}
            self.assertEqual(combined.keys(), gameplay.keys())
            self.assertTrue({"Oak", "Oak bevel", "Brass"} <= combined.keys())
            for name, (points, uv, mat) in gameplay.items():
                with self.subTest(preview=preview, material=name):
                    if name in finishes:
                        self.assertFalse(any(mat.get("emissiveFactor", ())))
                        self.assertIn("baseColorTexture", mat["pbrMetallicRoughness"])
                        col, row = (uv * GRID).astype(int).T
                        self.assertEqual(set(row * GRID[0] + col), {list(FINISH).index(finishes[name])})
                        np.testing.assert_array_equal(points, combined[name][0])
                        np.testing.assert_array_equal(uv, combined[name][1])
                    elif any(mat.get("emissiveFactor", ())):
                        # PlateEnergy reads tile XY from UV0, including on the
                        # hidden skirt of a depressed pad or button cap.
                        np.testing.assert_array_equal(uv, points[:, (0, 2)] * (1, -1))
        # The grain must follow the shaft through its 40 degree throw.
        np.testing.assert_array_equal(parts("LeverOn")["LeverWood"][1],
                                      parts("LeverHandle")["LeverWood"][1])

    def test_button_fits_sloping_pedestal(self):
        base, cap = parts("PulseButtonBase"), parts("PulseButtonCap")
        self.assertFalse(any(any(mat.get("emissiveFactor", ())) for _, _, mat in base.values()))

        def bounds(points):
            # Project glTF positions onto the two axes of the 45 degree mounting face.
            x, height, north = points.T
            plane = np.column_stack((x, (north + height) / np.sqrt(2)))
            return plane.min(axis=0), plane.max(axis=0)

        timber = base["Oak bevel"][0]
        low, high = bounds(timber[timber[:, 1] > .3])
        outer_low, outer_high = bounds(base["Forged iron"][0])
        self.assertTrue(np.all(outer_low - low > .02))
        self.assertTrue(np.all(high - outer_high > .02))
        face_low, face_high = bounds(cap["EnergyPanel"][0])
        width, height = face_high - face_low
        self.assertGreater(width, height * 1.3)
        self.assertTrue(np.all((face_high - face_low) > .6 * (outer_high - outer_low)))

        # Measure along the button axis. The grip marks belong to the cap
        # and the enamel itself needs to stand proud of the iron rim.
        normal = np.array([0, 1, -1]) / np.sqrt(2)
        rim = (base["Forged iron"][0] @ normal).max()
        enamel = (cap["EnergyPanel"][0] @ normal).max()
        self.assertGreater(enamel - rim, .045)
        marks = cap["Engraving"][0]
        np.testing.assert_array_equal(marks, parts("PulseButton")["Engraving"][0])
        self.assertTrue(np.all(np.abs(marks @ normal - enamel) < .002))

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
